$ErrorActionPreference = 'Stop'
$root   = 'F:\rtsc'
$out    = 'F:\rtsc\evidence\batch942-audit-a\review-e1-p1'
$mut    = Join-Path $out 'mut-a1'
New-Item -ItemType Directory -Path $mut -Force | Out-Null

$srcPath = Join-Path $root 'src\ui\window_win32.cpp'
$src = [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($srcPath))

# Locate the PresentRect conversion call and neutralise it (mutation M-A1'):
# the published frame then keeps whatever the DIB already holds (zeros on first
# paint), i.e. "the frame nobody reads" — the A-1 window test must go red.
$needle = 'RgbaToBgra(static_cast<uint8_t*>(front_bits_) + offset +'
$idx = $src.IndexOf($needle)
if ($idx -lt 0) { throw 'conversion call not found' }
$lineNo = (($src.Substring(0, $idx) -split "`n").Count)
Write-Output ("mutation target at line {0}" -f $lineNo)

$mutated = $src.Substring(0, $idx) + 'RtscMutNoop(' + $src.Substring($idx + $needle.Length)

# Inject the no-op sink right after the last #include at file scope.
$anchor = '#include "window_win32_d2d.h"'
$ai = $mutated.IndexOf($anchor)
if ($ai -lt 0) { throw 'include anchor not found' }
$ai = $mutated.IndexOf("`n", $ai) + 1
$sink = "`n// PROBE-ONLY mutation: drop the surface->DIB conversion for this TU.`nstatic void RtscMutNoop(uint8_t*, const uint8_t*, size_t) {}`n"
$mutated = $mutated.Substring(0, $ai) + $sink + $mutated.Substring($ai)

$mutSrc = Join-Path $mut 'window_win32_muta1.cpp'
[IO.File]::WriteAllText($mutSrc, $mutated, (New-Object Text.UTF8Encoding($false)))
Write-Output ("mutant source: {0} B" -f (Get-Item -LiteralPath $mutSrc).Length)

$bat = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$obj = Join-Path $mut 'window_win32_muta1.obj'
$cmd = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /std:c++20 /utf-8 /MD /O2 /DNDEBUG /W4 /I include /I src\ui /I src\client /c `"$mutSrc`" /Fo:`"$obj`""
cmd /c $cmd 2>&1 | Out-File -Encoding ascii (Join-Path $out 'build-muta1.log')
$code = $LASTEXITCODE
$errs = (Select-String -Path (Join-Path $out 'build-muta1.log') -Pattern 'error C' -ErrorAction SilentlyContinue | Measure-Object).Count
Write-Output ("mutant obj build exit={0} errors={1}" -f $code, $errs)
if ($code -ne 0) { Get-Content (Join-Path $out 'build-muta1.log') | Select-Object -First 10 | ForEach-Object { Write-Output ("  " + $_) } }

# Build a mutated rtsc_ui.lib with that object substituted.
$libPath = Join-Path $root 'build\ui-main\rtsc_ui.lib'
$mutLib  = Join-Path $mut 'rtsc_ui_muta1.lib'
Copy-Item -LiteralPath $libPath -Destination $mutLib -Force
$cmdLib = "`"$bat`" >nul 2>&1 && lib /nologo /remove:`"CMakeFiles\rtsc_ui.dir\src\ui\window_win32.cpp.obj`" `"$mutLib`" && lib /nologo `"$mutLib`" `"$obj`""
cmd /c $cmdLib 2>&1 | Out-File -Encoding ascii (Join-Path $out 'libreplace-muta1.log')
Write-Output ("lib replace exit={0}" -f $LASTEXITCODE)

# Link the ui tests against the mutated lib.
$testObj = Join-Path $root 'build\ui-main\CMakeFiles\rtsc_ui_tests.dir\tests\test_ui.cpp.obj'
$exe = Join-Path $mut 'ui_tests_muta1.exe'
$cmdLink = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /MD /O2 /DNDEBUG /Fe:`"$exe`" `"$testObj`" /link /LIBPATH:`"$mut`" /LIBPATH:`"$root\build\ui-main`" rtsc_ui_muta1.lib rtsc_util.lib rtsc_cliprdr.lib rtsc_proto.lib rtsc_crypto.lib user32.lib gdi32.lib d2d1.lib dwmapi.lib secur32.lib crypt32.lib ws2_32.lib bcrypt.lib ntdll.lib dbghelp.lib winmm.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib"
cmd /c $cmdLink 2>&1 | Out-File -Encoding ascii (Join-Path $out 'link-muta1.log')
Write-Output ("link exit={0} exe_exists={1}" -f $LASTEXITCODE, (Test-Path -LiteralPath $exe))
