"""Compare Windows and freestanding emulated AArch64 at the public C ABI."""
import argparse
import csv
import ctypes as c
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]
MAX_EXTENDED_STEPS = 10


def check(ok, message):
    if not ok:
        raise ValueError(message)


def require_equal(actual, expected, label):
    if actual != expected:
        raise ValueError(f"{label}: expected {expected!r}, got {actual!r}")


def require_bytes_equal(actual, expected, label):
    actual, expected = bytes(actual), bytes(expected)
    if actual == expected:
        return
    offset = next((i for i, (left, right) in enumerate(zip(actual, expected))
                   if left != right), min(len(actual), len(expected)))
    left = "<end>" if offset >= len(actual) else f"0x{actual[offset]:02x}"
    right = "<end>" if offset >= len(expected) else f"0x{expected[offset]:02x}"
    start = max(0, offset - 4)
    actual_slice = actual[start:offset + 5].hex(" ")
    expected_slice = expected[start:offset + 5].hex(" ")
    raise ValueError(
        f"{label}: first byte mismatch at offset {offset}: "
        f"actual {left}, expected {right}; lengths {len(actual)} vs "
        f"{len(expected)}; actual[{start}:]={actual_slice}, "
        f"expected[{start}:]={expected_slice}")


def read_masks(directory):
    masks = []
    with (directory / "scene.csv").open(newline="", encoding="utf-8-sig") as stream:
        for row in csv.DictReader(stream):
            mask = int(row["pad"])
            check(0 <= mask <= 0xffff and len(masks) < 12000,
                  "invalid or oversized mask sequence")
            masks.append(mask)
    check(masks, "no captured input")
    return masks


def _packet(size, mask):
    modes = {4: 0x41, 8: 0x73, 20: 0x79}
    check(size in modes, f"unsupported extended packet size: {size}")
    encoded = mask ^ 0xffff
    return bytes((0, modes[size], encoded >> 8, encoded & 0xff)) + bytes(size - 4)


def generate_extended_steps(frame_count, current):
    """Yield a fixed legal packet sequence and its expected controller history."""
    transitions = (
        (4, 0x0000), (4, 0x0000),
        (8, 0x1234), (8, 0x1234),
        (20, 0xabcd), (20, 0xabcd),
        (0, None),
        (4, 0x55aa), (20, 0x55aa), (8, 0x0001),
    )
    check(len(transitions) == MAX_EXTENDED_STEPS, "extended sequence bound changed")
    for index, (size, mask) in enumerate(transitions, 1):
        packet = _packet(size, mask) if size else bytes(4)
        frame_count += 1
        previous = current if size else 0
        current = mask if size else 0
        yield (f"extended step {index} ({size}-byte packet)", packet, size,
               frame_count, current, previous)


def generate_extended_queries():
    """Yield bounded query outcomes, including error recovery and repeatability."""
    return (
        ("hit", 1, 4096, 1, struct.pack("<3f", 2, 0, 3)),
        ("miss", 100, 4096, 0, None),
        ("budget error", 1, 1, -1, None),
        ("hit after budget error", 1, 4096, 1, struct.pack("<3f", 2, 0, 3)),
        ("repeated hit", 1, 4096, 1, struct.pack("<3f", 2, 0, 3)),
        ("miss after hit", 100, 4096, 0, None),
    )


def run(masks=(), extended=False):
    # Keep the emulator dependencies out of module import so pure generators and
    # mismatch diagnostics can be tested offline with the standard library.
    from check_assets_arm import (DATA, RETURN, ROOT as CHECK_ROOT, STACK,
                                  UC_ARCH_ARM64, UC_MODE_ARM, UC_ARM64_REG_LR,
                                  UC_ARM64_REG_PC, UC_ARM64_REG_SP,
                                  UC_ARM64_REG_X0, Uc, load)

    dll = c.CDLL(str(CHECK_ROOT / "analysis/rdr_android_host.dll"))
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    symbols = load(cpu, "libapi-fixture.so")
    check(set(symbols) == {"rdr_runtime_" + op for op in
                           ("create", "step", "scene_query", "shutdown")},
          "ABI exports")
    cpu.mem_map(STACK, 0x10000, 3)
    cpu.mem_map(DATA, 4096, 3)
    cpu.mem_map(RETURN, 4096, 5)
    slot = c.c_void_p()
    arm_handle = 0

    def invoke(op, expected, *args, case=None):
        name = "rdr_runtime_" + op
        label = case or f"{name}"
        host, arm, buffers = [], [], []
        for i, arg in enumerate(args):
            if arg is slot:
                host.append(c.byref(slot))
                arm.append(DATA)
            elif arg is None:
                host.append(slot)
                arm.append(arm_handle)
            elif isinstance(arg, bytes):
                buf = c.create_string_buffer(arg, len(arg))
                address = DATA + 64 * (i + 1)
                cpu.mem_write(address, arg)
                buffers.append((i, buf, address))
                host.append(buf)
                arm.append(address)
            else:
                host.append(c.c_uint32(arg))
                arm.append(arg)
        host_status = getattr(dll, name)(*host)
        require_equal(host_status, expected, f"{label} host status")
        sp = STACK + 0xff00
        cpu.reg_write(UC_ARM64_REG_SP, sp)
        cpu.reg_write(UC_ARM64_REG_LR, RETURN)
        for i, value in enumerate(arm[:8]):
            cpu.reg_write(UC_ARM64_REG_X0 + i, value)
        for i, value in enumerate(arm[8:]):
            cpu.mem_write(sp + 8 * i, struct.pack("<Q", value))
        cpu.emu_start(symbols[name], RETURN, count=5000000)
        require_equal(cpu.reg_read(UC_ARM64_REG_PC), RETURN,
                      f"{label} ARM instruction budget")
        arm_status = c.c_int32(cpu.reg_read(UC_ARM64_REG_X0)).value
        require_equal(arm_status, expected, f"{label} ARM status")
        require_equal(host_status, arm_status, f"{label} host/ARM status parity")
        for arg_index, buf, address in buffers:
            require_bytes_equal(buf.raw, cpu.mem_read(address, len(buf)),
                                f"{label} argument {arg_index} buffer parity")
        if buffers:
            return buffers[-1][1].raw

    invoke("create", 1, 4, slot, 8, case="create")
    arm_handle, = struct.unpack("<Q", cpu.mem_read(DATA, 8))
    check(slot.value and arm_handle, "missing handle")
    sentinel = b"\xa5" * 32
    previous = 0
    for frame in range(64):
        mode, size = ((0x41, 4), (0x73, 8), (0x79, 20), (0, 0))[frame % 4]
        packet = bytes((0, mode, 255 - frame, 191)) + bytes(16)

        def step(n, status):
            return invoke("step", status, None, 0x3c800000, packet, n, 20,
                          bytes(12), 3, 3, sentinel, 32,
                          case=f"baseline frame {frame + 1} size {n}")

        if size:
            require_bytes_equal(step(size - 1, -1), sentinel,
                                f"baseline frame {frame + 1} short packet stats")
        stats = struct.unpack("<8I", step(size, 1))
        current = frame * 256 + 64 if size else 0
        require_equal(stats[:4], (32, frame + 1, current, previous if size else 0),
                      f"baseline frame {frame + 1} pad history")
        previous = current

    # The capture contains decoded button masks only. Synthesize digital
    # packets, one tick per sample; no interpolation or implied PS2 timing.
    for frame, mask in enumerate(masks, 65):
        packet = struct.pack(">BBH", 0, 0x41, mask ^ 0xffff)
        raw = invoke("step", 1, None, 0x3c800000, packet, 4, 4,
                     bytes(12), 3, 3, sentinel, 32,
                     case=f"capture sample {frame - 64}")
        require_equal(struct.unpack_from("<4I", raw), (32, frame, mask, previous),
                      f"capture sample {frame - 64} pad history")
        previous = mask

    query_count = 3
    if extended:
        start_frame = 64 + len(masks)
        for label, packet, size, frame, current, prior in generate_extended_steps(
                start_frame, previous):
            raw = invoke("step", 1, None, 0x3c800000, packet, size, size,
                         bytes(12), 3, 3, sentinel, 32, case=label)
            require_equal(struct.unpack_from("<4I", raw), (32, frame, current, prior),
                          f"{label} pad history")
            previous = current

        for label, x, budget, status, expected_hit in generate_extended_queries():
            point = lambda value: struct.pack("<3f", value, 0, 3)
            hit = invoke("scene_query", status, None, point(x), 3, point(x + 2), 3,
                         budget, sentinel[:12], 3, case=f"extended query {label}")
            expected_output = expected_hit if status == 1 else sentinel[:12]
            require_bytes_equal(hit, expected_output,
                                f"extended query {label} output publication")
            query_count += 1

    point = lambda x: struct.pack("<3f", x, 0, 3)
    for x, budget, status in ((100, 4096, 0), (1, 1, -1), (1, 4096, 1)):
        hit = invoke("scene_query", status, None, point(x), 3, point(x + 2), 3,
                     budget, sentinel[:12], 3,
                     case=f"baseline query x={x} budget={budget}")
        require_bytes_equal(hit, (point(2) if status == 1 else sentinel[:12]),
                            f"baseline query x={x} budget={budget} publication")
    invoke("shutdown", 1, slot, 8, case="shutdown")
    check(not slot.value and cpu.mem_read(DATA, 8) == bytes(8), "handle cleanup")
    print("PASS Windows/emulated ARM64: 4 exports, 64 frames, 48 short packets, "
          "miss/error/hit, shutdown")
    if masks:
        print(f"PASS {len(masks)} captured masks, {len(set(masks))} distinct; "
              f"{32 * len(masks)} frame-stat bytes matched")
    if extended:
        print(f"PASS extended parity: {MAX_EXTENDED_STEPS} legal packet transitions, "
              f"{query_count} baseline/extended queries including error recovery")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--capture", type=Path)
    parser.add_argument("--extended", action="store_true",
                        help="also run bounded packet-transition and query-recovery cases")
    args = parser.parse_args()
    run(read_masks(args.capture) if args.capture else (), extended=args.extended)
