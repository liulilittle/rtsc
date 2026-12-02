$ErrorActionPreference = 'Stop'
$bat = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$d = 'F:\rtsc\evidence\batch942-audit-a\review-e1'
$mut = Join-Path $d 'mut'

$mutLib = Join-Path $mut 'rtsc_ui_mut.lib'
$obj = 'F:\rtsc\build\ui-main\CMakeFiles\rtsc_ui_tests.dir\tests\test_ui.cpp.obj'
if (-not (Test-Path -LiteralPath $obj)) { throw 'test_ui.cpp.obj missing' }

$outExe = Join-Path $mut 'ui_tests_mut1.exe'

# 链接顺序：用变异 lib 替换 rtsc_ui.lib
$cmd = "`"$bat`" >nul 2>&1 && cl /nologo /EHsc /MD /O2 /DNDEBUG /Fe:`"$outExe`" `"$obj`" /link /LIBPATH:`"$mut`" /LIBPATH:`"F:\rtsc\build\ui-main`" rtsc_ui_mut.lib rtsc_util.lib rtsc_cliprdr.lib rtsc_proto.lib rtsc_crypto.lib user32.lib gdi32.lib d2d1.lib dwmapi.lib secur32.lib crypt32.lib ws2_32.lib bcrypt.lib ntdll.lib dbghelp.lib winmm.lib shell32.lib ole32.lib oleaut32.lib uuid.lib advapi32.lib"
cmd /c $cmd 2>&1 | Out-File -Encoding ascii (Join-Path $d 'link-mut1.log')
Write-Output ("LINK exit={0}" -f $LASTEXITCODE)
Get-Content -LiteralPath (Join-Path $d 'link-mut1.log') | Select-Object -First 15 | ForEach-Object { Write-Output ("  {0}" -f $_) }
Write-Output ("exe exists={0}" -f (Test-Path -LiteralPath $outExe))
