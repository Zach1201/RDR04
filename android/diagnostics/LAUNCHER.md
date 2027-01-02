# Diagnostic launcher verification

Build the local signed debug APK with `tools/build_diagnostics_apk.py`. Its
output is `analysis/diagnostics/rdr04-diagnostics-arm64.apk`. The launcher
verifier uses Android SDK Build Tools `36.0.0` by default; SDK discovery uses
`ANDROID_HOME`, then `ANDROID_SDK_ROOT`, then the standard per-user Windows SDK
path. If `JAVA_HOME` is unset, the verifier uses the local
`android_tools/Android Studio/jbr` when present. Override paths when needed:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_diagnostics_launcher.ps1 `
  -Apk .\analysis\diagnostics\rdr04-diagnostics-arm64.apk `
  -Sdk C:\Android\Sdk -BuildToolsVersion 36.0.0
```

The command first asks SDK `apksigner` to verify the APK signature and `aapt`
to confirm package `org.rdr04.diagnostics` and launcher
`org.rdr04.diagnostics.DiagnosticsActivity`. It rejects declared permissions.
Use only a trusted local build: signature verification checks integrity and
does not pin a specific signer. It then selects the explicitly provided
`-Serial`, or uses `adb -d get-serialno` to select one authorized USB device.
Emulators are rejected, and adb actions after selection are pinned to the same
target. Serial values are not printed by the verifier.

By default, the command does **not install** anything. If the diagnostics
package is already installed, it launches the activity with `am start -W` and
requires both a successful status and a matching started activity. If the app is
absent, the command stops and tells you to opt in. To install the verified local
APK only when the package is absent, pass `-Install`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\validate_diagnostics_launcher.ps1 `
  -Install
```

The verifier checks the current user's package list with an exact name check
and refuses ambiguous results. It uses `adb install -R --user current` to
forbid replacing an existing app, even if another install races it. A newly
installed APK is left installed. The verifier never uninstalls the app or
cleans up app data. It does not tap the UI, capture the screen, inspect other
apps' data, or press the **Run checks** button. Launcher startup alone does not
run the diagnostics checks. If an older copy is present, the script tests
that installed copy; it does not compare the installed APK to the local file.

On the installed screen, tap **Run checks**. The expected summary is
**All five checks passed**, with **Passed** beside Runtime, API contract,
Scheduled collision, File access and Android services. **Run again** repeats
them within the same process. The worker retains its result across rotation
and reattaches to the visible activity after background/resume. Process death
resets the screen. These lifecycle behaviors still need device validation. The
separate ADB no-install tests run under the shell user, so they cannot verify
the app's cache directory or the visible result display.

Run the offline test suite with fake SDK and adb runners (no real adb/device):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tests\test_diagnostics_launcher.ps1
```
