// Local raw stage2.bin, BinaryLoader at 00100000, MIPS:LE:64:64-32addr.
// Run headless with -noanalysis; inspect only standard MIPS instructions.
// @category RDR
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.Set;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.PseudoDisassembler;

public class PhysicsDispatch extends GhidraScript {
    private static final int BASE = 0x100000;
    private static final Set<Integer> TARGETS = Set.of(
        0x2b7030, 0x2b71f8, 0x2b7250, 0x2b7060, 0x3edd08, 0x3ede40,
        0x3ee270, 0x49bb30, 0x4566d8, 0x4589f8, 0x468b18);

    @Override public void run() throws Exception {
        var mem = currentProgram.getMemory();
        if (mem.getMinAddress().getOffset() != BASE || mem.getSize() != 4497384 ||
            !currentProgram.getLanguageID().toString().equals("MIPS:LE:64:64-32addr"))
            throw new IllegalArgumentException("Unexpected stage2 import");
        byte[] raw = new byte[(int)mem.getSize()];
        if (mem.getBytes(toAddr(BASE), raw) != raw.length ||
            !HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(raw))
            .equals("d1756feca6c1c4574afc28b40a718ef68963c40a8b2ad019e880bc8f4abcfc91"))
            throw new IllegalArgumentException("Unexpected image");
        var words = ByteBuffer.wrap(raw).order(ByteOrder.LITTLE_ENDIAN).asIntBuffer();
        var decoder = new PseudoDisassembler(currentProgram);
        for (int i = 0; i < words.limit(); ++i) {
            if ((i & 4095) == 0) monitor.checkCancelled();
            int pc = BASE + 4*i, word = words.get(i), op = word >>> 26;
            if (TARGETS.contains(word))
                printf("WORD %08X => %08X\n", pc, word);
            int target = (word & 0x3ffffff) << 2;
            if ((op == 2 || op == 3) && TARGETS.contains(target)) {
                var call = decoder.disassemble(toAddr(pc));
                if (call.getFlows().length != 1 || call.getFlows()[0].getOffset() != target)
                    throw new IllegalStateException("Unexpected flow at " + call.getAddress());
                printf("FLOW %08X %s ; delay %s\n", pc, call, decoder.disassemble(toAddr(pc+4)));
            }
        }
        // Check the indirect transfer's actual receiver load and delay slot.
        // Do not assign a dynamic target from the slot displacement alone.
        for (int pc : new int[]{0x2b7234, 0x2bc1f0, 0x3eddcc, 0x3ee358, 0x458aa8}) {
            for (int address = pc-12; address <= pc+4; address += 4)
                printf("SITE %08X %s\n", address, decoder.disassemble(toAddr(address)));
        }
    }
}
