"""Adversarial cases for the test-only traversal probe."""
import struct


NODE_BYTES = 4 + 32 * 36
SENTINEL = bytes.fromhex("deadbeef") * 4
U32 = struct.Struct("<I")


def _bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def _node(address, lower, upper, children=0):
    return [address, *(_bits(v) for v in (*lower, *upper)), children, 0]


def _nodes(rows):
    packed = U32.pack(len(rows))
    packed += b"".join(struct.pack("<9I", *row) for row in rows)
    return packed.ljust(NODE_BYTES, b"\0")


def _fixture(*, root_bounds=((-4.0,) * 3, (4.0,) * 3),
             current_bounds=((-1.0,) * 3, (1.0,) * 3),
             point=(0.0, 0.0, 0.0), delta=(1.0, 0.0, 0.0),
             reciprocal=(1.0, 0.0, 0.0), bias=0.5,
             rows="complete", root_children=0x2000, current_children=0,
             target_children=0):
    root_lo, root_hi = root_bounds
    current_lo, current_hi = current_bounds
    result = [_node(0x1000, root_lo, root_hi, root_children)]
    if rows != "missing-current":
        result.append(_node(0x2000, current_lo, current_hi, current_children))
    if rows == "complete":
        result.append(_node(0x2020, (0.0, -4.0, -4.0),
                            (4.0, 4.0, 4.0), target_children))
    args = struct.pack("<10f", *delta, *reciprocal, *point, bias)
    return _nodes(result), args


def run_rejections(invoke):
    """Run malformed and boundary traversal cases through ``probe_traversal``.

    ``invoke`` is the shared Windows/ARM probe adapter.  Each call checks the
    signed status, the geometry-start budget, and atomic preservation of the
    16-byte output on rejection/outside results.
    """
    cases = []

    def add(name, *, expected=-1, budget=2, budget_left=None, untouched=True,
            **fixture):
        nodes, args = _fixture(**fixture)
        initial = budget
        cases.append((name, nodes, args, U32.pack(budget), expected,
                      initial if budget_left is None else budget_left, untouched))

    # These lanes participate in traversal arithmetic and must fail closed.
    add("nan delta", delta=(float("nan"), 0.0, 0.0))
    add("infinite consumed reciprocal", reciprocal=(float("inf"), 0.0, 0.0))
    add("nan point", point=(float("nan"), 0.0, 0.0))
    add("infinite bias", bias=float("inf"))

    add("inverted current box",
        current_bounds=((2.0, -1.0, -1.0), (-2.0, 1.0, 1.0)))
    add("missing current box", rows="missing-current")

    # The candidate enters child index 1 (0x2020); omit that sparse row.
    add("missing selected child", rows="missing-target", budget=4, budget_left=2)

    # At (1.25,0,0), the target selects its own child zero repeatedly.
    add("child cycle", target_children=0x2020, budget=5, budget_left=0)
    add("zero budget", budget=0)
    add("infinite product", reciprocal=(3e38,0,0), point=(-1,0,0))

    # An aligned child pointer whose address range cannot hold an octree node.
    add("child address overflow", root_children=0xFFFFFF20,
        budget=3, budget_left=2)

    # One root visit is allowed; the subsequent leaf visit is exhausted.
    add("exhausted geometry budget", budget=1, budget_left=0)

    # Traversal reaches beyond the root bounds.  This is an ordinary outside
    # result, not an error, and neither result data nor caller output is written.
    add("outside root", point=(3.5, 0.0, 0.0),
        current_bounds=((3.0, -1.0, -1.0), (4.0, 1.0, 1.0)),
        expected=0, budget=2, budget_left=1)

    for name, nodes, args, budget, expected, budget_left, untouched in cases:
        out = SENTINEL
        status, data = invoke("probe_traversal", nodes, args, budget, out)
        if status != expected:
            raise AssertionError(f"{name}: status {status}, expected {expected}")
        remaining, = U32.unpack(data[2].raw)
        if remaining != budget_left:
            raise AssertionError(
                f"{name}: geometry-start budget {remaining}, expected {budget_left}")
        if untouched and data[3].raw != SENTINEL:
            raise AssertionError(f"{name}: rejection/outside result modified output")

    # Reciprocal components for stationary axes are not consumed.  In
    # particular, non-finite values there must not reject a valid traversal.
    nodes, args = _fixture(reciprocal=(1.0, float("nan"), float("inf")))
    status, data = invoke("probe_traversal", nodes, args, U32.pack(2), SENTINEL)
    if status != 1:
        raise AssertionError(f"ignored stationary-axis reciprocals: status {status}")
    if data[3].raw != struct.pack("<3fI", 1.25, 0, 0, 0x2020):
        raise AssertionError("ignored stationary-axis reciprocals changed result")
    remaining, = U32.unpack(data[2].raw)
    if remaining != 0:
        raise AssertionError(
            f"ignored stationary-axis reciprocals: geometry-start budget {remaining}, expected 0")
    print(f"PASS {len(cases)} traversal rejection/outside cases and unused reciprocal control")
