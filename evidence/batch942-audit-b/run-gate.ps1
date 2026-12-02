# batch942 audit B: consolidated probe gate.
# Re-runs every probe whose output this audit cites and marks each assertion
# [PASS]/[FAIL]. A defect is only reported when its line reads [FAIL].
# Read-only: links the shipped libraries; product code untouched.
$ErrorActionPreference = 'Continue'
$dir = 'F:\rtsc\evidence\batch942-audit-b'
$out = Join-Path $dir 'probe-gate-run.txt'
Remove-Item -LiteralPath $out -ErrorAction SilentlyContinue

function Run($name, $exe, $expectFail) {
    Add-Content -LiteralPath $out -Value "===== $name ====="
    if (-not (Test-Path -LiteralPath $exe)) {
        Add-Content -LiteralPath $out -Value "[SKIP] $name : exe missing ($exe)"
        return
    }
    $lines = & $exe 2>&1
    foreach ($l in $lines) {
        $s = $l.ToString()
        if ($s -match 'ASSERT ') {
            if ($s -match 'FAIL') { Add-Content -LiteralPath $out -Value "[FAIL] $s" }
            elseif ($s -match 'PASS') { Add-Content -LiteralPath $out -Value "[PASS] $s" }
            else { Add-Content -LiteralPath $out -Value "[INFO] $s" }
        } elseif ($s -match '^\s+\w.*\.\.\.') {
            # raw measurement lines (cursor sizes, thread counts, timings)
            Add-Content -LiteralPath $out -Value "[DATA] $s"
        }
    }
    Add-Content -LiteralPath $out -Value ''
}

Run 'A-1 front buffer (real window: frame0 band must survive full invalidate)' `
    (Join-Path $dir 'probe_realwin.exe') $true
Run 'A-1 fix variant (dirty rows written straight into front)' `
    (Join-Path $dir 'probe_realwin_fix.exe') $false
Run 'A-1 mutant (write front then swap again; must stay red)' `
    (Join-Path $dir 'probe_realwin_mut.exe') $true
Run 'A-2/R2/R3 letterbox + present + draw inside present' `
    (Join-Path $dir 'probe_dirty.exe') $true
Run 'A-2/R1/R3 with coarse removed (control for the above)' `
    (Join-Path $dir 'probe_dirty_fixed.exe') $false
Run 'R11 pointer move dirty by cursor size (coarse removed)' `
    (Join-Path $dir 'probe_gate.exe') $true
Run 'R9 recomputed equal-fit error (>1e-9 hazard)' `
    (Join-Path $dir 'probe_ratio.exe') $false
Run 'R14 equal-fit single-thread + two-pass prototype' `
    (Join-Path $dir 'probe_eqfit.exe') $true
Run 'R14 band-parallel frame time (1/2/4/8 threads)' `
    (Join-Path $dir 'probe_parallel.exe') $true
Run 'R14 band-parallel bit-identity vs single-thread' `
    (Join-Path $dir 'probe_bandeq.exe') $false
Run 'R12 single-Rect amplification vs distance' `
    (Join-Path $dir 'probe_r12_r14.exe') $true
Run 'R10 bilinear is discriminable from nearest' `
    (Join-Path $dir 'probe_bilinear.exe') $false
Run 'multimon cursor dirty is in surface space' `
    (Join-Path $dir 'probe_multimon_cursor.exe') $true
Run 'multimon mutant (coarse removed; must stay red)' `
    (Join-Path $dir 'probe_multimon_mut.exe') $true
Run 'cursor hotspot ghost (coarse removed; must be red)' `
    (Join-Path $dir 'probe_cursor_mut.exe') $true
Run 'cursor hotspot on shipped build (coarse masks it)' `
    (Join-Path $dir 'probe_cursor.exe') $false

Add-Content -LiteralPath $out -Value '===== summary ====='
$fails = Select-String -LiteralPath $out -Pattern '^\[FAIL\]'
$passes = Select-String -LiteralPath $out -Pattern '^\[PASS\]'
Add-Content -LiteralPath $out -Value ("[FAIL] lines = {0}" -f $fails.Count)
Add-Content -LiteralPath $out -Value ("[PASS] lines = {0}" -f $passes.Count)
Write-Output ("gate written: " + $out)
Write-Output ("FAIL={0} PASS={1}" -f $fails.Count, $passes.Count)
$fails | ForEach-Object { Write-Output $_.Line }
