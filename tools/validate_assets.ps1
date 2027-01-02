param([string]$Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe",[switch]$HostOnly,
      [switch]$PrivateBoot)
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
    $argsCC=@('-O2','-Wall','-Wextra','-Werror','-std=c11','-shared','native/assets.c','native/inflate.c','native/loader.c')
    & $Zig cc @argsCC -o analysis/asset-test.dll
    if ($LASTEXITCODE) { throw 'Windows asset reader compilation failed' }
    & $Zig cc @argsCC -target aarch64-linux-android -ffreestanding -fPIC -nostdlib '-Wl,--no-undefined' -o analysis/libasset-check.so
    if ($LASTEXITCODE) { throw 'Android asset reader link failed' }
    py -3 tools/check_assets.py
    if ($LASTEXITCODE) { throw 'Asset reader validation failed' }
    if (!$HostOnly) {
        $options=@()
        if ($PrivateBoot) { $options+='--boot' }
        py -3 tools/check_assets_arm.py @options
        if ($LASTEXITCODE) { throw 'ARM64 asset validation failed' }
    }
} finally { Pop-Location }
