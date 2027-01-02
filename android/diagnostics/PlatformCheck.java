package org.rdr04.diagnostics;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.os.Build;
import android.os.SystemClock;
import android.os.VibrationEffect;
import android.view.InputDevice;
import android.view.KeyEvent;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.Arrays;

/** App-process checks only. No live controls, playback, vibration or save data. */
final class PlatformCheck {
    static void run(File directory) throws IOException {
        long start = SystemClock.elapsedRealtimeNanos();
        long time = SystemClock.uptimeMillis();
        KeyEvent press = new KeyEvent(time, time, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_A,
                0, 0, -1, 0, 0, InputDevice.SOURCE_GAMEPAD);
        KeyEvent release = KeyEvent.changeAction(press, KeyEvent.ACTION_UP);
        if (!press.isFromSource(InputDevice.SOURCE_GAMEPAD) || press.getAction() != KeyEvent.ACTION_DOWN
                || release.getAction() != KeyEvent.ACTION_UP || release.getKeyCode() != press.getKeyCode())
            throw new IOException("Synthetic controller transition failed");
        if (Build.VERSION.SDK_INT >= 26 && VibrationEffect.createOneShot(12, 64) == null)
            throw new IOException("Haptic effect construction failed");

        Bitmap frame = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888);
        try {
            Canvas surface = new Canvas(frame);
            surface.drawColor(Color.BLACK);
            Paint paint = new Paint();
            paint.setColor(Color.GREEN);
            surface.drawRect(8, 8, 24, 24, paint);
            for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
                boolean inside = x >= 8 && x < 24 && y >= 8 && y < 24;
                if (frame.getPixel(x, y) != (inside ? Color.GREEN : Color.BLACK))
                    throw new IOException("Offscreen pixel mismatch");
            }
        } finally {
            frame.recycle();
        }

        short[] silence = new short[2048];
        AudioTrack track = new AudioTrack.Builder()
                .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build())
                .setAudioFormat(new AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                        .setSampleRate(48000).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .setBufferSizeInBytes(2 * silence.length).setTransferMode(AudioTrack.MODE_STATIC).build();
        try {
            if (track.write(silence, 0, silence.length) != silence.length
                    || track.getState() != AudioTrack.STATE_INITIALIZED
                    || track.getPlayState() != AudioTrack.PLAYSTATE_STOPPED)
                throw new IOException("Silent PCM buffer failed");
        } finally {
            track.release();
        }

        File file = File.createTempFile("platform-", ".tmp", directory);
        try {
            byte[] pattern = new byte[4096], result = new byte[pattern.length];
            for (int i = 0; i < pattern.length; ++i) pattern[i] = (byte)(i * 31);
            try (FileOutputStream stream = new FileOutputStream(file)) {
                stream.write(pattern);
                stream.getFD().sync();
            }
            try (FileInputStream stream = new FileInputStream(file)) {
                for (int pos = 0; pos < result.length;) {
                    int count = stream.read(result, pos, result.length - pos);
                    if (count <= 0) throw new IOException("Short cache read");
                    pos += count;
                }
                if (stream.read() != -1 || !Arrays.equals(pattern, result))
                    throw new IOException("Cache round trip failed");
            }
        } finally {
            if (!file.delete()) throw new IOException("Cache cleanup failed");
        }
        if (SystemClock.elapsedRealtimeNanos() <= start)
            throw new IOException("Monotonic clock did not advance");
    }
}
