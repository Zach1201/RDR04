package org.rdr04.diagnostics;

import android.system.ErrnoException;
import java.io.File;
import java.io.IOException;

final class Checks {
    static {
        System.loadLibrary("rdr_android");
        System.loadLibrary("rdr_diagnostics");
    }

    // One lock per process, including during activity recreation.
    private static native int runNative();

    static synchronized int run(File directory) {
        int failure = runNative();
        if (failure != 0) return failure;
        try {
            return DiscCheck.run(directory) && BootCheck.rejectsMalformedImage(directory) ? 0 : 4;
        } catch (IOException | ErrnoException | SecurityException error) {
            return 4;
        }
    }

    // ADB can also run the signed APK's DEX without installing the activity.
    public static void main(String[] args) {
        if (args.length != 1) throw new IllegalArgumentException("Expected a temporary directory");
        for (int i = 0; i < 2; ++i) {
            int failure = run(new File(args[0]));
            if (failure != 0) throw new AssertionError("Native suite failed: " + failure);
        }
        System.out.println("PASS packaged JNI: runtime, contract, scheduled scene, file reads and fail-closed boot boundary, two consecutive runs");
    }
}
