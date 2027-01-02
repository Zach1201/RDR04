package org.rdr04.diagnostics;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.IOException;

public final class DiagnosticsActivity extends Activity {
    private static final int INK = 0xff102020, PAPER = 0xfff1f8f6;
    private static final int MINT = 0xff83e3c5, MUTED = 0xffb2c8c3, ERROR = 0xffffad92;
    private static final int PICK_BOOT_IMAGE = 0x5244;
    private static final String BOOT_TAG = "RDR04Startup";
    private LinearLayout column;
    private static final String[] LABELS = {"Runtime", "API contract", "Scheduled collision",
            "File access", "Android services"};
    private final TextView[] rows = new TextView[LABELS.length];
    private TextView status, detail, bootStatus, bootDetail;
    private Button start, bootButton;
    private Run run;
    private BootTrace bootTrace;

    private static final class RetainedState {
        final Run checks;
        final BootTrace boot;
        RetainedState(Run checks, BootTrace boot) { this.checks = checks; this.boot = boot; }
    }

    // Retain the borrowed descriptor until the synchronous native read finishes.
    // The document provider's grant is used only after the user selects a file.
    private static final class BootTrace {
        private final Handler main = new Handler(Looper.getMainLooper());
        private DiagnosticsActivity visible;
        private boolean running;
        private String message = "No image selected.";
        private boolean passed;

        void start(DiagnosticsActivity activity, Uri uri) {
            if (running || uri == null) return;
            final ParcelFileDescriptor descriptor;
            try {
                descriptor = activity.getContentResolver().openFileDescriptor(uri, "r");
            } catch (IOException | SecurityException error) {
                finish(false, "Could not open the selected image read-only: " + error);
                return;
            }
            if (descriptor == null || descriptor.getStatSize() <= 0) {
                if (descriptor != null) {
                    try { descriptor.close(); } catch (IOException ignored) {}
                }
                finish(false, "The selected provider did not supply a sized regular file.");
                return;
            }
            running = true;
            message = "Reading local image and preparing the verified startup request…";
            passed = false;
            Log.i(BOOT_TAG, "Android game-startup entry: user-selected local image; read-only load begins");
            render();
            new Thread(() -> {
                int result;
                try {
                    result = BootCheck.prepare(descriptor);
                } catch (RuntimeException | LinkageError error) {
                    result = BootCheck.INVALID_INPUT;
                    Log.e(BOOT_TAG, "Android loader bridge failed closed", error);
                } finally {
                    try { descriptor.close(); }
                    catch (IOException error) { Log.e(BOOT_TAG, "Could not close selected image descriptor", error); }
                }
                String outcome = result == BootCheck.EE_PARTIAL_STOP
                        ? "Executed the bounded EE stage-2 path through SetupThread and SetupHeap, " +
                          "then stopped at the unsupported next platform syscall. No game loop was fabricated."
                        : result == BootCheck.PREPARED_SETUPTHREAD
                        ? "Prepared real image to SetupThread request 0x00100184 (syscall 60). " +
                          "The syscall was not executed; no guest thread or game loop was fabricated."
                        : "Startup stopped safely before guest execution (loader status " + result + ").";
                finish(result == BootCheck.PREPARED_SETUPTHREAD ||
                       result == BootCheck.EE_PARTIAL_STOP, outcome);
            }, "rdr04-image-loader").start();
        }

        private void finish(boolean success, String result) {
            main.post(() -> {
                running = false;
                passed = success;
                message = result;
                render();
            });
        }

        void render() {
            if (visible != null) visible.showBootState(running, passed, message);
        }
    }

    // Keep only the job across rotation. UI ownership changes on the main
    // thread, and the worker never holds the activity or its view hierarchy.
    private static final class Run {
        private final Handler main = new Handler(Looper.getMainLooper());
        private DiagnosticsActivity visible;
        private boolean running;
        private Integer result;
        private String error = "";

        void start(File cache) {
            if (running || (result != null && result != 0)) return;
            running = true;
            result = null;
            error = "";
            render();
            new Thread(() -> {
                int code;
                try {
                    code = Checks.run(cache);
                } catch (LinkageError | RuntimeException e) {
                    finish(-1, e.toString());
                    return;
                }
                if (code == 0) {
                    try {
                        PlatformCheck.run(cache);
                    } catch (IOException | RuntimeException | LinkageError e) {
                        finish(5, e.toString());
                        return;
                    }
                }
                finish(code, "");
            }, "native-checks").start();
        }

        private void finish(int code, String message) {
            main.post(() -> {
                running = false;
                result = code;
                error = message;
                render();
            });
        }

        void render() {
            if (visible == null) return;
            if (running) visible.showRunning();
            else if (result != null) visible.showResult(result, error);
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private TextView line(String text, int size, int color, int space) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setPadding(0, dp(space), 0, 0);
        column.addView(view);
        return view;
    }

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        RetainedState retained = (RetainedState)getLastNonConfigurationInstance();
        run = retained == null ? new Run() : retained.checks;
        bootTrace = retained == null ? new BootTrace() : retained.boot;
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(INK);
        scroll.setFitsSystemWindows(true);
        column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setPadding(dp(24), dp(32), dp(24), dp(32));
        scroll.addView(column);
        setContentView(scroll);

        line("RDR04  /  ARM64", 14, MINT, 0).setTypeface(Typeface.MONOSPACE);
        line("Native diagnostics", 30, PAPER, 8).setTypeface(Typeface.DEFAULT_BOLD);
        line(Build.MODEL + "  ·  Android " + Build.VERSION.RELEASE +
             "  ·  API " + Build.VERSION.SDK_INT, 15, MUTED, 6);
        status = line("Ready to test", 23, PAPER, 36);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        String[] descriptions = {
            "Eight synthetic frames, controller packets, queries and shutdown.",
            "Buffer boundaries, invalid inputs, recovery and independent runtimes.",
            "Mesh hits, timed motion, budget limits and safe stops before impact.",
            "Read-only archive I/O and fail-closed rejection of an unsupported image.",
            "Generated input, clock, offscreen pixels, silent audio buffer and temporary storage."
        };
        for (int i = 0; i < rows.length; i++) {
            rows[i] = line(LABELS[i], 18, PAPER, 20);
            line(descriptions[i], 15, MUTED, 4);
        }
        detail = line("Generated checks use test data. The optional loader trace reads only an image explicitly selected in Android's document picker; no storage permission or write access is requested.", 15, MUTED, 28);
        detail.setTextIsSelectable(true);
        start = new Button(this);
        start.setText("Run checks");
        start.setAllCaps(false);
        start.setTextColor(INK);
        GradientDrawable background = new GradientDrawable();
        background.setColor(MINT);
        background.setCornerRadius(dp(14));
        start.setBackground(background);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, dp(54));
        params.topMargin = dp(24);
        column.addView(start, params);
        start.setOnClickListener(v -> run.start(getCacheDir()));

        line("Real-image startup boundary", 20, PAPER, 32).setTypeface(Typeface.DEFAULT_BOLD);
        bootStatus = line("Not started", 18, PAPER, 12);
        bootDetail = line("Choose a local ISO to run the bounded native EE startup trace. It handles only verified startup services and stops before unsupported platform behavior; it does not boot the game.",
                          15, MUTED, 4);
        bootDetail.setTextIsSelectable(true);
        bootButton = new Button(this);
        bootButton.setText("Choose local ISO and trace startup");
        bootButton.setAllCaps(false);
        bootButton.setTextColor(INK);
        GradientDrawable bootBackground = new GradientDrawable();
        bootBackground.setColor(MINT);
        bootBackground.setCornerRadius(dp(14));
        bootButton.setBackground(bootBackground);
        LinearLayout.LayoutParams bootParams = new LinearLayout.LayoutParams(-1, dp(54));
        bootParams.topMargin = dp(20);
        column.addView(bootButton, bootParams);
        bootButton.setOnClickListener(v -> chooseBootImage());
        bootTrace.render();
    }

    private void chooseBootImage() {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("*/*");
        try {
            startActivityForResult(picker, PICK_BOOT_IMAGE);
        } catch (ActivityNotFoundException error) {
            bootTrace.finish(false, "No document picker is available.");
        }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_BOOT_IMAGE) return;
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            bootTrace.finish(false, "No image was selected; no file was read.");
            return;
        }
        bootTrace.start(this, data.getData());
    }

    private void showBootState(boolean running, boolean passed, String message) {
        if (bootStatus == null || isFinishing() || isDestroyed()) return;
        bootStatus.setText(running ? "Loading selected image…" : passed
                ? "Stopped safely at bounded EE boundary" : "Startup trace stopped");
        bootStatus.setTextColor(running ? PAPER : passed ? MINT : ERROR);
        bootDetail.setText(message);
        bootButton.setEnabled(!running);
        bootButton.setAlpha(running ? 0.6f : 1f);
    }

    @Override public Object onRetainNonConfigurationInstance() {
        return new RetainedState(run, bootTrace);
    }

    @Override protected void onStart() {
        super.onStart();
        run.visible = this;
        bootTrace.visible = this;
        run.render();
        bootTrace.render();
    }

    @Override protected void onStop() {
        if (run.visible == this) run.visible = null;
        if (bootTrace.visible == this) bootTrace.visible = null;
        super.onStop();
    }

    private void showRunning() {
        start.setEnabled(false);
        start.setAlpha(0.6f);
        start.setText("Running…");
        status.setText("Running offline checks…");
        status.setTextColor(PAPER);
        for (int i = 0; i < rows.length; i++) rows[i].setText(LABELS[i]);
    }

    private void showResult(int result, String error) {
        if (isFinishing() || isDestroyed()) return;
        boolean passed = result == 0;
        status.setText(passed ? "All five checks passed" : result == -1 ? "Native checks unavailable" : "Check failed");
        status.setTextColor(passed ? MINT : ERROR);
        for (int i = 0; i < rows.length; i++) {
            String outcome = passed || result > i+1 ? "Passed" : result == i+1 ? "Failed" : "Skipped";
            rows[i].setText(LABELS[i] + "  ·  " + outcome);
            rows[i].setTextColor(result == i+1 ? ERROR : PAPER);
        }
        if (!passed) detail.setText(error.isEmpty()
                ? "Stop the app before retrying. Run the command-line tests for the failing assertion."
                : error);
        start.setEnabled(passed);
        start.setAlpha(passed ? 1f : 0.6f);
        start.setText(passed ? "Run again" : "Checks stopped");
    }
}
