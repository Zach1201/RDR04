package org.rdr04.diagnostics;

import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.zip.Deflater;

/** Generate only the ISO and archive fields exercised by the native readers. */
final class DiscCheck {
    private static final int SECTOR = 2048, BASE = 13, LENGTH = 22 * SECTOR;
    private static native int probe(int fd, long base, long length);

    private static void record(ByteBuffer image, int at, int sector, int size, byte[] name,
                               boolean directory) {
        image.position(BASE + at);
        image.put((byte)((34 + name.length) & ~1)).put((byte)0);
        image.putInt(sector).putInt(Integer.reverseBytes(sector));
        image.putInt(size).putInt(Integer.reverseBytes(size));
        image.put(BASE + at + 25, (byte)(directory ? 2 : 0));
        image.position(BASE + at + 28);
        image.putInt(0x01000001).put((byte)name.length).put(name);
    }

    private static byte[] fixture() throws IOException {
        // Prefix and suffix catch accidental whole-file reads.
        ByteBuffer image = ByteBuffer.allocate(BASE + LENGTH + 3).order(ByteOrder.LITTLE_ENDIAN);
        int volume = 16 * SECTOR;
        image.position(BASE + volume);
        image.put((byte)1).put("CD001".getBytes(StandardCharsets.US_ASCII)).put((byte)1);
        image.putInt(BASE + volume + 128, 0x00080800);
        record(image, volume + 156, 17, SECTOR, new byte[]{0}, true);
        record(image, 17 * SECTOR, 18, 4 * SECTOR,
               "CHECK.DAT;1".getBytes(StandardCharsets.US_ASCII), false);

        byte[] raw = new byte[256];
        for (int i = 0; i < raw.length; ++i) raw[i] = (byte)(i % 7);
        byte[] packed = new byte[256];
        Deflater encoder = new Deflater(6, true);
        int stored;
        try {
            encoder.setInput(raw);
            encoder.finish();
            stored = encoder.deflate(packed);
            if (!encoder.finished() || stored >= raw.length) throw new IOException("Fixture encoding failed");
        } finally {
            encoder.end();
        }
        image.position(BASE + 18 * SECTOR);
        image.putInt(0x45564144).putInt(2).putInt(SECTOR).putInt(SECTOR);
        image.position(BASE + 19 * SECTOR);
        image.putInt(0).putInt(3 * SECTOR).putInt(4).putInt(4);
        image.putInt(2).putInt(3 * SECTOR + 4).putInt(raw.length).putInt(stored);
        image.position(BASE + 20 * SECTOR);
        image.put((byte)'A').put((byte)0).put((byte)'B');
        image.position(BASE + 21 * SECTOR);
        image.put("TEST".getBytes(StandardCharsets.US_ASCII)).put(packed, 0, stored);
        return image.array();
    }

    static boolean run(File directory) throws IOException, ErrnoException {
        if (directory == null || !directory.isDirectory()) return false;
        File test = File.createTempFile("disc-", ".tmp", directory);
        try {
            byte[] data = fixture();
            try (FileOutputStream stream = new FileOutputStream(test)) {
                stream.write(data);
            }
            try (ParcelFileDescriptor writable = ParcelFileDescriptor.open(test, ParcelFileDescriptor.MODE_READ_WRITE)) {
                if (probe(writable.getFd(), BASE, LENGTH) != -1) return false;
            }
            try (ParcelFileDescriptor read = ParcelFileDescriptor.open(test, ParcelFileDescriptor.MODE_READ_ONLY)) {
                int fd = read.getFd();
                Os.lseek(read.getFileDescriptor(), 7, OsConstants.SEEK_SET);
                if (probe(fd, BASE, LENGTH) != 1 || probe(fd, 0, LENGTH) != 0 ||
                    probe(fd, BASE, LENGTH - 1) != 0 || probe(fd, BASE, LENGTH + 4) != -1 ||
                    probe(fd, Long.MAX_VALUE, 2) != -1 || probe(fd, BASE, 0) != -1 ||
                    probe(fd, -1, LENGTH) != -1 || probe(fd, BASE, LENGTH) != 1 ||
                    Os.lseek(read.getFileDescriptor(), 0, OsConstants.SEEK_CUR) != 7) return false;
            }
            // Reserved DEFLATE block type. Keep the surrounding metadata intact.
            data[BASE + 21 * SECTOR + 4] = 7;
            try (FileOutputStream stream = new FileOutputStream(test)) {
                stream.write(data);
            }
            try (ParcelFileDescriptor read = ParcelFileDescriptor.open(test, ParcelFileDescriptor.MODE_READ_ONLY)) {
                return probe(read.getFd(), BASE, LENGTH) == 0;
            }
        } finally {
            if (!test.delete()) throw new IOException("Could not remove the temporary test file");
        }
    }
}
