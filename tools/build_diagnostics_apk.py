"""Build and verify a local ARM64 test APK on Windows using the offline SDK."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile

from check_android_elf import ET_DYN, PUBLIC_EXPORTS, validate_elf, validate_page_policy


ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "android_tools"
APP = ROOT / "android" / "diagnostics"
OUT = ROOT / "analysis" / "diagnostics"
JNI = {"Java_org_rdr04_diagnostics_Checks_runNative", "Java_org_rdr04_diagnostics_DiscCheck_probe",
       "Java_org_rdr04_diagnostics_BootCheck_prepareNative"}


def run(*args):
    subprocess.run(args, check=True)


def build_native(cmake, ndk):
    build = OUT / "build"
    make = ndk / "prebuilt/windows-x86_64/bin/make.exe"
    toolchain = ndk / "build/cmake/android.toolchain.cmake"
    run(cmake, "-S", ROOT, "-B", build, "-G", "MinGW Makefiles",
        f"-DCMAKE_MAKE_PROGRAM:FILEPATH={make}", f"-DCMAKE_TOOLCHAIN_FILE={toolchain}",
        "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-24",
        "-DCMAKE_BUILD_TYPE=Release", "-DBUILD_TESTING=OFF")
    run(cmake, "--build", build, "--target", "rdr_diagnostics", "--parallel", "4")
    core = build / "librdr_android.so"
    bridge = build / "android/diagnostics/librdr_diagnostics.so"
    for path, exports in [(core, PUBLIC_EXPORTS), (bridge, JNI)]:
        elf = validate_elf(path, allowed_types=(ET_DYN,), label="APK library")
        validate_page_policy(elf, 16384)
        if elf.dynamic_symbols() != exports:
            raise ValueError(f"{path}: unexpected exports: {elf.dynamic_symbols()}")
        if path == bridge and core.name not in elf.needed_libraries():
            raise ValueError("JNI bridge must depend on the packaged public library")
    return core, bridge


def package(work, jdk, sdk, platform, version, libraries):
    tools = sdk / "build-tools" / version
    jar = sdk / "platforms" / platform / "android.jar"
    java = jdk / "bin/java.exe"
    aapt = tools / "aapt2.exe"
    classes = work / "classes"
    classes.mkdir()
    run(jdk / "bin/javac.exe", "-encoding", "UTF-8", "-source", "8", "-target", "8",
        "-Xlint:-options", "-bootclasspath", f"{tools / 'core-lambda-stubs.jar'};{jar}",
         "-d", classes, APP / "Checks.java", APP / "DiscCheck.java",
         APP / "BootCheck.java", APP / "PlatformCheck.java", APP / "DiagnosticsActivity.java")
    run(java, "-cp", tools / "lib/d8.jar", "com.android.tools.r8.D8", "--release",
        "--min-api", "24", "--lib", jar, "--output", work, *sorted(classes.rglob("*.class")))
    resources = work / "resources.zip"
    unsigned = work / "unsigned.apk"
    aligned = work / "aligned.apk"
    run(aapt, "compile", "--dir", APP / "res", "-o", resources)
    run(aapt, "link", "-I", jar, "--manifest", APP / "AndroidManifest.xml",
        "-o", unsigned, resources)
    with zipfile.ZipFile(unsigned, "a") as apk:
        apk.write(work / "classes.dex", "classes.dex")
        for lib in libraries:
            apk.write(lib, f"lib/arm64-v8a/{lib.name}", compress_type=zipfile.ZIP_STORED)
    run(tools / "zipalign.exe", "-P", "16", "4", unsigned, aligned)

    # Dedicated disposable debug identity, never an Android release key.
    key = OUT / "diagnostics-debug.p12"
    if not key.exists():
        run(jdk / "bin/keytool.exe", "-genkeypair", "-keystore", key, "-storetype", "PKCS12",
            "-storepass", "android", "-alias", "diagnostics", "-keyalg", "RSA",
            "-keysize", "2048", "-validity", "3650", "-dname", "CN=Local Diagnostics Debug")
    signed = work / "diagnostics.apk"
    signer = [java, "-jar", tools / "lib/apksigner.jar"]
    run(*signer, "sign", "--ks", key, "--ks-pass", "pass:android", "--ks-key-alias",
        "diagnostics", "--v4-signing-enabled", "false", "--out", signed, aligned)
    run(*signer, "verify", "--verbose", signed)
    run(tools / "zipalign.exe", "-c", "-P", "16", "4", signed)
    badging = subprocess.check_output([aapt, "dump", "badging", signed], text=True)
    if ("launchable-activity: name='org.rdr04.diagnostics.DiagnosticsActivity'" not in badging
            or "native-code: 'arm64-v8a'" not in badging or "uses-permission" in badging):
        raise ValueError("Unexpected launch activity, ABI or permission in signed APK")
    with zipfile.ZipFile(signed) as apk:
        expected = {"AndroidManifest.xml", "classes.dex", "resources.arsc",
                    "res/drawable/diagnostics.xml", *(f"lib/arm64-v8a/{lib.name}" for lib in libraries)}
        if sorted(n for n in apk.namelist() if not n.startswith("META-INF/")) != sorted(expected):
            raise ValueError("Unexpected diagnostic APK contents")
        for lib in libraries:
            entry = apk.getinfo(f"lib/arm64-v8a/{lib.name}")
            if entry.compress_type != zipfile.ZIP_STORED or apk.read(entry) != lib.read_bytes():
                raise ValueError(f"Native payload mismatch: {lib.name}")
        if apk.read("classes.dex") != (work / "classes.dex").read_bytes():
            raise ValueError("DEX payload mismatch")
    output = OUT / "rdr04-diagnostics-arm64.apk"
    signed.replace(output)
    print(f"PASS signed ARM64 diagnostic APK, 16 KiB aligned: {output}")
    return output


def test_on_device(adb, serial, apk):
    # Pin all steps (including cleanup) to the same USB device or explicit serial.
    if not serial:
        serial = subprocess.check_output([adb, "-d", "get-serialno"], text=True).strip()
    device = [adb, "-s", serial]
    directory = subprocess.check_output(
        [*device, "shell", "mktemp", "-d", "/data/local/tmp/rdr04-diag.XXXXXXXX"],
        text=True).strip()
    if not re.fullmatch(r"/data/local/tmp/rdr04-diag\.[a-zA-Z0-9]{8}", directory):
        raise ValueError("Unexpected temporary directory returned by device")
    remote = directory + "/test.apk"
    try:
        run(*device, "push", apk, remote)
        run(*device, "shell", "chmod", "444", remote)
        result = subprocess.check_output(
            [*device, "shell", f"CLASSPATH={remote} app_process64 "
             f"-Djava.library.path={remote}!/lib/arm64-v8a /system/bin org.rdr04.diagnostics.Checks {directory}"],
            text=True, timeout=60)
        print(result, end="")
        if "PASS packaged JNI: runtime, contract, scheduled scene, file reads and fail-closed boot boundary, two consecutive runs" not in result.splitlines():
            raise RuntimeError("Missing completion marker from the APK's Java entry point")
    finally:
        run(*device, "shell", "rm", "-f", remote)
        run(*device, "shell", "rmdir", directory)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ndk", type=Path, default=TOOLS / "android-ndk-r30")
    parser.add_argument("--cmake", type=Path, default=TOOLS / "cmake-4.5.2-windows-x86_64/bin/cmake.exe")
    parser.add_argument("--jdk", type=Path, default=TOOLS / "Android Studio/jbr")
    parser.add_argument("--sdk", type=Path, default=os.environ.get("ANDROID_HOME") or
                        Path.home() / "AppData/Local/Android/Sdk")
    parser.add_argument("--platform", default="android-37.0")
    parser.add_argument("--build-tools", default="36.0.0")
    parser.add_argument("--run-on-device", action="store_true",
                        help="Run packaged tests via ADB without installing the launcher")
    parser.add_argument("--serial", help="ADB serial; defaults to a single connected USB device")
    parser.add_argument("--adb", type=Path, default=TOOLS / "platform-tools/adb.exe")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    libraries = build_native(args.cmake.resolve(), args.ndk.resolve())
    with tempfile.TemporaryDirectory(dir=OUT) as work:
        apk = package(Path(work), args.jdk.resolve(), args.sdk.resolve(), args.platform,
                      args.build_tools, libraries)
    if args.run_on_device:
        test_on_device(args.adb.resolve(), args.serial, apk)


if __name__ == "__main__":
    main()
