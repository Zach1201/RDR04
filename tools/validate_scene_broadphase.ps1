param()

# Validate the broadphase/traversal evidence that is compatible with the
# current checkout. The exported Z.ai C differential fixture is intentionally
# not compiled here: it targets an older BroadphaseHooks ABI and an older
# leaf-table capacity contract. Existing native broadphase semantics remain
# covered by validate_geometry.ps1 and the checks below.
$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot\.."
try {
    $checks = @(
        'tools/check_broadphase_loop.py',
        'tools/check_broadphase_indices.py',
        'tools/check_traversal_captures.py',
        'scripts/check_scene_captures.py'
    )
    foreach ($check in $checks) {
        & py -3 -B $check
        if ($LASTEXITCODE) { throw "$check failed" }
    }
} finally {
    Pop-Location
}
