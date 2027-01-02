$ErrorActionPreference='Stop'
if (!$Zig) { $Zig="$env:TEMP\opencode\zig-x86_64-windows-0.14.1\zig.exe" }
$flags=@('-std=c11','-O2','-Wall','-Wextra','-Werror','-ffp-contract=off')
$sources=@('native/update.c','native/grid.c','native/simulation.c',
           'native/lifecycle.c','native/geometry.c','native/runtime.c',
           'native/scene.c','native/vector.c','tools/query_test.c')
& $Zig cc @flags @sources -o analysis/query-test.exe
if ($LASTEXITCODE) { throw 'Query fixture compilation failed' }
& analysis/query-test.exe analysis/stage2.bin
if ($LASTEXITCODE) { throw "Query fixture failed: $LASTEXITCODE" }
$sources[-1]='tests/runtime_scene.c'
& $Zig cc @flags -Inative @sources -o analysis/runtime-scene-test.exe
if ($LASTEXITCODE) { throw 'Scheduled scene compilation failed' }
& analysis/runtime-scene-test.exe
if ($LASTEXITCODE) { throw "Scheduled scene failed: $LASTEXITCODE" }
