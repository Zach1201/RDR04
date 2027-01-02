package org.rdr04.diagnostics;

import android.os.ParcelFileDescriptor;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/** Private Android bridge for a read-only game-image startup trace. */
final class BootCheck {
    static final int PREPARED_SETUPTHREAD = 1;
    static final int INVALID_INPUT = -1;
    static final int UNSUPPORTED_DESCRIPTOR = -2;
    static final int OUT_OF_MEMORY = -3;
    static final int IMAGE_REJECTED = -4;
    static final int STARTUP_BOUNDARY_REJECTED = -5;
    static final int UNEXPECTED_REQUEST = -6;
    static final int EE_PARTIAL_STOP = 2;

    static {
        System.loadLibrary("rdr_android");
        System.loadLibrary("rdr_diagnostics");
    }

    private static native int prepareNative(int fd, long length);

    static int prepare(ParcelFileDescriptor descriptor) {
        if (descriptor == null || descriptor.getStatSize() <= 0) return INVALID_INPUT;
        return prepareNative(descriptor.getFd(), descriptor.getStatSize());
    }

    static boolean rejectsMalformedImage(File directory) throws IOException {
        File image = File.createTempFile("boot-reject-", ".bin", directory);
        try {
            try (FileOutputStream output = new FileOutputStream(image)) {
                output.write(new byte[]{'N', 'O', 'T', '-', 'A', '-', 'D', 'I', 'S', 'C'});
            }
            try (ParcelFileDescriptor descriptor = ParcelFileDescriptor.open(
                    image, ParcelFileDescriptor.MODE_READ_ONLY)) {
                return prepare(descriptor) == IMAGE_REJECTED;
            }
        } finally {
            if (!image.delete()) throw new IOException("Could not remove boot rejection fixture");
        }
    }

    private BootCheck() {}
}
