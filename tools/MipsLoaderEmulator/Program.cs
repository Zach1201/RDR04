using System;
using System.IO;
using System.Security.Cryptography;

// Only the instruction subset and memory layout of the SLUS_205.00 stub.
// Compatible with both the SDK project and Windows Framework csc.exe.
sealed class Loader
{
    const uint Text = 0x800000, Input = Text + 0x600, Output = 0x100000;
    const uint Stack = 0x1f00000, Frame = Stack - 16;
    const int SegmentSize = 1823667;
    readonly byte[] ram = new byte[32 * 1024 * 1024];
    readonly uint[] r = new uint[32];
    uint pc = Text + 8, next = Text + 12, source = Input, dest = Output;
    int steps, references;

    static void Check(bool ok, string error)
    {
        if (!ok) throw new InvalidDataException(error);
    }

    uint Word(uint a) { return BitConverter.ToUInt32(ram, (int)a); }

    uint LoadByte(uint a)
    {
        if (a >= Frame && a < Stack) return ram[a];
        if (a >= Output && a < dest) references++;
        else
        {
            Check(a == source && a < Text + SegmentSize, "Unexpected input or back-reference");
            source++;
        }
        return ram[a];
    }

    void StoreByte(uint a, uint value)
    {
        if (a < Frame || a >= Stack)
        {
            Check(a == dest && a < Text, "Non-contiguous or overlapping output");
            dest++;
        }
        ram[a] = (byte)value;
    }

    void Step()
    {
        Check(++steps <= 500000000, "Instruction limit reached");
        Check(pc >= Text && pc < Text + 1496 && (pc & 3) == 0, "Invalid stub PC");
        uint w = Word(pc), op = w >> 26, s = r[(w >> 21) & 31];
        uint t = (w >> 16) & 31, d = (w >> 11) & 31, v = r[t];
        uint imm = (uint)(short)w, addr = s + imm;
        int shift = (int)(w >> 6) & 31;
        // next is the delay slot on a branch; after is the following PC.
        uint after = next + 4;
        switch (op)
        {
            case 0:
                switch (w & 63)
                {
                    case 0: r[d] = v << shift; break;
                    case 2: r[d] = v >> shift; break;
                    case 8: after = s; break;
                    case 10: if (v == 0) r[d] = s; break;
                    case 11: if (v != 0) r[d] = s; break;
                    case 33:
                    case 45: r[d] = s + v; break; // daddu used for register moves
                    case 35: r[d] = s - v; break;
                    case 38: r[d] = s ^ v; break;
                    case 43: r[d] = s < v ? 1u : 0u; break;
                    default: throw new InvalidDataException("Unsupported SPECIAL");
                }
                break;
            case 2:
            case 3:
                if (op == 3) r[31] = pc + 8;
                after = ((pc + 4) & 0xf0000000) | ((w & 0x3ffffff) << 2);
                break;
            case 4:
            case 5:
            case 21:
                if ((s == v) == (op == 4)) after = pc + 4 + (imm << 2);
                else if (op == 21) { next += 4; after += 4; } // annul BNEL slot
                break;
            case 9: r[t] = addr; break;
            case 11: r[t] = s < imm ? 1u : 0u; break;
            case 12: r[t] = s & (w & 65535); break;
            case 15: r[t] = w << 16; break;
            case 35:
                Check(addr == Frame, "Unexpected lw");
                r[t] = Word(addr);
                break;
            case 36: r[t] = LoadByte(addr); break;
            case 40: StoreByte(addr, v); break;
            case 43:
                Check(addr == Frame, "Unexpected sw");
                for (int i = 0; i < 4; i++) ram[(int)addr + i] = (byte)(v >> (8 * i));
                break;
            default: throw new InvalidDataException("Unsupported opcode");
        }
        r[0] = 0;
        pc = next;
        next = after;
    }

    byte[] Run(byte[] elf)
    {
        Check(BitConverter.IsLittleEndian && elf.Length >= 0x1000 + SegmentSize &&
              BitConverter.ToUInt32(elf, 0) == 0x464c457f && elf[4] == 1 && elf[5] == 1 &&
              BitConverter.ToUInt16(elf, 18) == 8 && BitConverter.ToUInt32(elf, 24) == pc &&
              BitConverter.ToUInt32(elf, 28) == 52 && BitConverter.ToUInt16(elf, 44) == 1 &&
              BitConverter.ToUInt32(elf, 52) == 1 && BitConverter.ToUInt32(elf, 56) == 0x1000 &&
              BitConverter.ToUInt32(elf, 60) == Text && BitConverter.ToUInt32(elf, 68) == SegmentSize &&
              BitConverter.ToUInt32(elf, 72) == SegmentSize, "Unexpected ELF layout");
        Buffer.BlockCopy(elf, 0x1000, ram, (int)Text, SegmentSize);
        while (pc != Text + 0x28) Step();
        Check(r[4] == Input && r[5] == Output && r[29] == Stack, "Invalid decoder arguments");
        while (pc != Text + 0x20) Step();
        Check(source == Text + SegmentSize, "Incomplete payload");
        Check(r[29] == Stack && r[31] == pc && Word(Frame) == source, "Invalid decoder return");
        Check(r[2] == dest - Output && r[8] == dest && r[13] == Output, "Length mismatch");
        Step();
        Check(pc == Text + 0x24 && next == Output + 8, "Unexpected jump");
        Step();
        Check(pc == Output + 8 && dest >= pc + 4 && Word(pc) != 0, "Invalid stage 2 entry");
        Console.WriteLine("Instructions {0}; input {1} (end {2:X8}); prior-output reads {3}",
                          steps, source - Input, source, references);
        Console.WriteLine("Output [{0:X8},{1:X8}); v0 {2}; entry {3:X8}", Output, dest, r[2], pc);
        var result = new byte[dest - Output];
        Buffer.BlockCopy(ram, (int)Output, result, 0, result.Length);
        return result;
    }

    static int Main(string[] args)
    {
        var loader = new Loader();
        try
        {
            string dir = Path.GetFullPath(args.Length == 0 ? "analysis" : args[0]);
            var data = loader.Run(File.ReadAllBytes(Path.Combine(dir, "SLUS_205.00")));
            using (var sha = SHA256.Create())
                Console.WriteLine("SHA256 {0}", BitConverter.ToString(sha.ComputeHash(data)).Replace("-", ""));
            File.WriteAllBytes(Path.Combine(dir, "stage2.bin"), data);
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("PC {0:X8}, input {1:X8}, output {2:X8}: {3}",
                                    loader.pc, loader.source, loader.dest, ex.Message);
            return 1;
        }
    }
}
