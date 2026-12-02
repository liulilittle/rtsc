$ErrorActionPreference = 'Continue'
$bat  = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$d    = 'F:\rtsc\evidence\batch942-audit-a\review-blocker'
$root = 'F:\rtsc'

function Compile($srcFile, $objName, $logName) {
    $log = Join-Path $d $logName
    $obj = Join-Path $d $objName
    $cmd = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /W0 /I include /I src\channel /I src\proto /I tests /DRTSC_SOURCE_DIR=\`"F:/rtsc\`" /c `"$srcFile`" /Fo:`"$obj`""
    cmd /c $cmd 2>&1 | Out-File -Encoding ascii $log
    $exit = $LASTEXITCODE
    $errors = (Select-String -Path $log -Pattern 'error C' -ErrorAction SilentlyContinue | Measure-Object).Count
    $c2039 = (Select-String -Path $log -Pattern 'C2039' -ErrorAction SilentlyContinue | Measure-Object).Count
    return [pscustomobject]@{ Exit = $exit; Errors = $errors; C2039 = $c2039; Log = $log }
}

Write-Output '=== BLOCKER PROBE: worktree test_rdpusb.cpp ==='
$w = Compile (Join-Path $root 'tests\test_rdpusb.cpp') 'probe_worktree.obj' 'probe-worktree.log'
Write-Output ("worktree: exit={0} error_lines={1} C2039={2}" -f $w.Exit, $w.Errors, $w.C2039)
Select-String -Path $w.Log -Pattern 'error C' | Select-Object -First 4 | ForEach-Object { Write-Output ("  " + $_.Line) }

Write-Output ''
Write-Output '=== CONTROL: HEAD blob test_rdpusb.cpp ==='
$headCopy = Join-Path $d 'head_ctrl.cpp'
cmd /c "git -C $root show HEAD:tests/test_rdpusb.cpp > `"$headCopy`" 2>nul"
$h = Compile $headCopy 'probe_head.obj' 'probe-head.log'
Write-Output ("HEAD    : exit={0} error_lines={1} C2039={2}" -f $h.Exit, $h.Errors, $h.C2039)

Write-Output ''
Write-Output '=== VERDICT ==='
if ($w.Exit -ne 0 -and $w.C2039 -gt 0) {
    Write-Output "[RED] BLOCKER CONFIRMED: worktree tests/test_rdpusb.cpp does not compile"
    Write-Output ("       C2039 count = {0} (member 'pending_channels' missing on RdpUsbClient)" -f $w.C2039)
} else {
    Write-Output '[GREEN] worktree compiles; blocker not reproduced'
}
if ($h.Exit -eq 0) {
    Write-Output '[GREEN] CONTROL PASS: HEAD blob compiles with 0 errors -> HEAD is NOT the cause'
} else {
    Write-Output '[RED] CONTROL FAIL: HEAD blob also fails -> would indicate a HEAD-level defect'
}
Write-Output ''
Write-Output '=== PROBE VERDICT LINE ==='
if ($w.Exit -ne 0 -and $h.Exit -eq 0) {
    Write-Output 'BLOCKER_PROBE: worktree=RED head=GREEN -> defect introduced by uncommitted work, not HEAD'
} else {
    Write-Output 'BLOCKER_PROBE: INCONCLUSIVE'
}
