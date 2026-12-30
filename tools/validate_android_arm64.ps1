param(
    [string]$Ndk = $env:ANDROID_NDK_HOME,
    [string]$CMake,
    [string]$BuildDir,
    [string]$Platform,
    [switch]$RunOnDevice,
    [string]$Adb = 'adb',
    [string]$Serial
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..").Path

if (!$Ndk) { $Ndk = $env:ANDROID_NDK_ROOT }
if (!$Ndk) {
    throw 'Android NDK not found. Install the Android NDK and pass -Ndk C:\path\to\ndk or set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT).'
}
if (!(Test-Path $Ndk -PathType Container)) {
    throw "Android NDK directory not found: $Ndk. Pass -Ndk or set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT)."
}
$Ndk = (Resolve-Path $Ndk).Path
$toolchain = Join-Path $Ndk 'build\cmake\android.toolchain.cmake'
if (!(Test-Path $toolchain -PathType Leaf)) {
    throw "Android NDK toolchain file is missing: $toolchain. Check that -Ndk points to a complete NDK installation."
}

if (!$CMake) {
    $CMake = if ($env:CMAKE) { $env:CMAKE } else { 'cmake' }
}
$cmakeCommand = Get-Command $CMake -ErrorAction SilentlyContinue
if (!$cmakeCommand) {
    throw "CMake was not found. Install CMake 3.16+ or pass -CMake C:\path\to\cmake.exe (or set CMAKE)."
}
$cmakeExe = if ($cmakeCommand.Source) { $cmakeCommand.Source } else { $cmakeCommand.Name }

if (!$BuildDir) {
    $BuildDir = if ($env:RDR_ANDROID_BUILD_DIR) {
        $env:RDR_ANDROID_BUILD_DIR
    } else {
        "$PSScriptRoot\..\analysis\build-android-arm64"
    }
}
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
if (!$Platform) {
    $Platform = if ($env:ANDROID_PLATFORM) { $env:ANDROID_PLATFORM } else { 'android-24' }
}
if ($Platform -notmatch '^android-[0-9]+$') {
    throw "Invalid Android platform '$Platform'. Use the NDK form android-<API>, for example android-24."
}

& $cmakeExe -S $root -B $BuildDir `
    "-DCMAKE_TOOLCHAIN_FILE=$toolchain" `
    '-DANDROID_ABI=arm64-v8a' "-DANDROID_PLATFORM=$Platform" `
    '-DCMAKE_BUILD_TYPE=Release' '-DBUILD_TESTING=OFF'
if ($LASTEXITCODE) { throw 'Android ARM64 CMake configure failed.' }
& $cmakeExe --build $BuildDir --config Release --target rdr_android rdr_api_smoke rdr_api_shared_smoke
if ($LASTEXITCODE) { throw 'Android ARM64 library/smoke cross-compilation failed.' }

function Get-UniqueArtifact([string]$Name) {
    $artifactsFound = @(Get-ChildItem -LiteralPath $BuildDir -Filter $Name -File -Recurse -ErrorAction SilentlyContinue)
    if (!$artifactsFound.Count) { return $null }
    if ($artifactsFound.Count -gt 1) {
        throw "Ambiguous Android build artifact '$Name': found $($artifactsFound.Count) copies under $BuildDir."
    }
    return $artifactsFound[0].FullName
}
$library = Get-UniqueArtifact 'librdr_android.so'
$staticSmoke = Get-UniqueArtifact 'rdr_api_smoke'
$sharedSmoke = Get-UniqueArtifact 'rdr_api_shared_smoke'
if (!$library -or !$staticSmoke -or !$sharedSmoke) {
    throw "Android build completed without all expected artifacts (librdr_android.so, rdr_api_smoke, rdr_api_shared_smoke) under $BuildDir."
}
Write-Output "PASS Android NDK shared-library build: arm64-v8a ($Platform); librdr_android.so and both C ABI smoke executables produced"

if ($RunOnDevice) {
    if (!(Get-Command $Adb -ErrorAction SilentlyContinue)) {
        $candidate = Join-Path $Ndk 'platform-tools\adb.exe'
        if (Test-Path $candidate) { $Adb = $candidate }
        else { throw 'adb was not found. Pass -Adb C:\path\to\adb.exe or add platform-tools to PATH.' }
    }
    $adbCommand = Get-Command $Adb -ErrorAction SilentlyContinue
    if ($adbCommand) {
        $Adb = if ($adbCommand.Source) { $adbCommand.Source } else { $adbCommand.Name }
    }
    $adbArgs = @()
    if ($Serial) { $adbArgs += @('-s',$Serial) }

    & $Adb @adbArgs push $staticSmoke /data/local/tmp/rdr_api_smoke
    if ($LASTEXITCODE) { throw 'Could not push static-linked smoke executable to the Android device.' }
    & $Adb @adbArgs shell chmod 755 /data/local/tmp/rdr_api_smoke
    if ($LASTEXITCODE) { throw 'Could not mark static-linked smoke executable as runnable.' }
    & $Adb @adbArgs shell /data/local/tmp/rdr_api_smoke
    if ($LASTEXITCODE) { throw 'Android static-linked public API smoke test failed.' }

    & $Adb @adbArgs push $library /data/local/tmp/librdr_android.so
    if ($LASTEXITCODE) { throw 'Could not push librdr_android.so to the Android device.' }
    & $Adb @adbArgs push $sharedSmoke /data/local/tmp/rdr_api_shared_smoke
    if ($LASTEXITCODE) { throw 'Could not push shared-library smoke executable to the Android device.' }
    & $Adb @adbArgs shell chmod 755 /data/local/tmp/rdr_api_shared_smoke
    if ($LASTEXITCODE) { throw 'Could not mark shared-library smoke executable as runnable.' }
    & $Adb @adbArgs shell 'LD_LIBRARY_PATH=/data/local/tmp /data/local/tmp/rdr_api_shared_smoke'
    if ($LASTEXITCODE) { throw 'Android shared-library public API smoke test failed.' }
    Write-Output 'PASS Android device public API smoke: static and shared-library links'
}
