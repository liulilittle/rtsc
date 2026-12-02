$ErrorActionPreference = 'Stop'
$root = 'F:\rtsc'
$out  = 'F:\rtsc\evidence\batch942-audit-a\review-e1-p1'
$bat  = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$uiLib = Join-Path $root 'build\ui-main\rtsc_ui.lib'
$deps = 'rtsc_util.lib rtsc_cliprdr.lib rtsc_proto.lib rtsc_crypto.lib user32.lib gdi32.lib d2d1.lib dwmapi.lib secur32.lib crypt32.lib ws2_32.lib bcrypt.lib ntdll.lib dbghelp.lib winmm.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib'

# ---------- MUTATION A1': make the PresentRect conversion loop body never run ----------
$mutDir = Join-Path $out 'mut-a1'
New-Item -ItemType Directory -Path $mutDir -Force | Out-Null
$src = [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes((Join-Path $root 'src\ui\window_win32.cpp')))

$loop = 'for (int row = y0; row < y1; ++row) {'
$first = $src.IndexOf($loop)
if ($first -lt 0) { throw 'conversion loop not found' }
$lineNo = (($src.Substring(0, $first) -split "`n").Count)
Write-Output ("A1' mutation target (first occurrence) at line {0}; total occurrences = {1}" -f `
    $lineNo, ([regex]::Matches($src, [regex]::Escape($loop))).Count)

$mutated = $src.Substring(0, $first) + 'for (int row = y0; row < y0; ++row) {' + `
           $src.Substring($first + $loop.Length)
$mutSrc = Join-Path $mutDir 'window_win32_muta1b.cpp'
[IO.File]::WriteAllText($mutSrc, $mutated, (New-Object Text.UTF8Encoding($false)))

$mutObj = Join-Path $mutDir 'window_win32_muta1b.obj'
$cmd = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /W4 /I include /I src\ui /I src\client /c `"$mutSrc`" /Fo:`"$mutObj`""
cmd /c $cmd 2>&1 | Out-File -Encoding ascii (Join-Path $out 'build-muta1b.log')
$buildExit = $LASTEXITCODE
$buildErrs = (Select-String -Path (Join-Path $out 'build-muta1b.log') -Pattern 'error C' -ErrorAction SilentlyContinue | Measure-Object).Count
Write-Output ("A1' mutant obj: exit={0} errors={1}" -f $buildExit, $buildErrs)
if ($buildExit -ne 0) { throw 'mutant obj failed to compile' }

$mutLib = Join-Path $mutDir 'rtsc_ui_muta1b.lib'
Copy-Item -LiteralPath $uiLib -Destination $mutLib -Force
$member = 'CMakeFiles\rtsc_ui.dir\src\ui\window_win32.cpp.obj'
$cmdLib = "`"$bat`" >nul 2>&1 && lib /nologo /remove:`"$member`" `"$mutLib`" && lib /nologo `"$mutLib`" `"$mutObj`""
cmd /c $cmdLib 2>&1 | Out-File -Encoding ascii (Join-Path $out 'libreplace-muta1b.log')
Write-Output ("A1' lib replace exit={0}" -f $LASTEXITCODE)

$testObj = Join-Path $root 'build\ui-main\CMakeFiles\rtsc_ui_tests.dir\tests\test_ui.cpp.obj'
$exe = Join-Path $mutDir 'ui_tests_muta1b.exe'
$cmdLink = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /MD /O2 /DNDEBUG /Fe:`"$exe`" `"$testObj`" /link /LIBPATH:`"$mutDir`" /LIBPATH:`"$root\build\ui-main`" rtsc_ui_muta1b.lib $deps"
cmd /c $cmdLink 2>&1 | Out-File -Encoding ascii (Join-Path $out 'link-muta1b.log')
Write-Output ("A1' link exit={0} exe={1}" -f $LASTEXITCODE, (Test-Path -LiteralPath $exe))

# ---------- A-3: rebuild probe against the POST-P1 lib (fresh linkage) ----------
$a3Dir = Join-Path $out 'a3-fresh'
New-Item -ItemType Directory -Path $a3Dir -Force | Out-Null
$variant = Join-Path $root 'evidence\batch942-audit-a\variants\window_win32_d2d_probe_fail.cpp'
if (-not (Test-Path -LiteralPath $variant)) { throw 'A-3 variant source missing' }
$varObj = Join-Path $a3Dir 'window_win32_d2d_probe_fail.obj'
$cmdV = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /W4 /I include /I src\ui /I src\client /c `"$variant`" /Fo:`"$varObj`""
cmd /c $cmdV 2>&1 | Out-File -Encoding ascii (Join-Path $out 'build-a3variant.log')
Write-Output ("A-3 variant obj: exit={0}" -f $LASTEXITCODE)

$a3Lib = Join-Path $a3Dir 'rtsc_ui_a3.lib'
Copy-Item -LiteralPath $uiLib -Destination $a3Lib -Force
$d2dMember = 'CMakeFiles\rtsc_ui.dir\src\ui\window_win32_d2d.cpp.obj'
$cmdA = "`"$bat`" >nul 2>&1 && lib /nologo /remove:`"$d2dMember`" `"$a3Lib`" && lib /nologo `"$a3Lib`" `"$varObj`""
cmd /c $cmdA 2>&1 | Out-File -Encoding ascii (Join-Path $out 'libreplace-a3.log')
Write-Output ("A-3 lib replace exit={0}" -f $LASTEXITCODE)

$probeSrc = Join-Path $root 'evidence\batch942-audit-a\d2d_fallback_probe.cpp'
$a3Exe = Join-Path $a3Dir 'a3_probe_fresh.exe'
$cmdP = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /W4 /I include /I src\ui /I src\client `"$probeSrc`" /Fe:`"$a3Exe`" /link /LIBPATH:`"$a3Dir`" /LIBPATH:`"$root\build\ui-main`" rtsc_ui_a3.lib $deps"
cmd /c $cmdP 2>&1 | Out-File -Encoding ascii (Join-Path $out 'link-a3.log')
Write-Output ("A-3 link exit={0} exe={1}" -f $LASTEXITCODE, (Test-Path -LiteralPath $a3Exe))
Write-Output ("lib mtime = {0}" -f (Get-Item -LiteralPath $uiLib).LastWriteTime)
