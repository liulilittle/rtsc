$ErrorActionPreference = 'Stop'
$bat = 'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$d = 'F:\rtsc\evidence\batch942-audit-a\review-e1'
$mut = Join-Path $d 'mut'

$libPath = 'F:\rtsc\build\ui-main\rtsc_ui.lib'
$mutObj  = Join-Path $mut 'window_win32_mut1.obj'
$mutLib  = Join-Path $mut 'rtsc_ui_mut.lib'

if (-not (Test-Path -LiteralPath $mutObj)) { throw 'mutant obj missing' }
Write-Output ("orig lib  = {0} B" -f (Get-Item -LiteralPath $libPath).Length)
Write-Output ("mutant obj= {0} B" -f (Get-Item -LiteralPath $mutObj).Length)

Copy-Item -LiteralPath $libPath -Destination $mutLib -Force

# 找出 lib 里 window_win32 的成员确切名字
$cmdList = "`"$bat`" >nul 2>&1 && lib /nologo /list `"$mutLib`""
$members = cmd /c $cmdList 2>&1
$ww = $members | Where-Object { $_ -match 'window_win32' }
Write-Output '--- members matching window_win32 ---'
$ww | ForEach-Object { Write-Output ("  {0}" -f $_) }

$targetName = ($ww | Where-Object { $_ -match 'window_win32\.cpp\.obj$' -and $_ -notmatch 'd2d' } | Select-Object -First 1)
if (-not $targetName) { $targetName = ($ww | Where-Object { $_ -notmatch 'd2d' } | Select-Object -First 1) }
if (-not $targetName) { throw 'window_win32 member not found in lib' }
Write-Output ("replacing member: {0}" -f $targetName)

$cmd = "`"$bat`" >nul 2>&1 && lib /nologo /remove:`"$targetName`" `"$mutLib`" && lib /nologo `"$mutLib`" `"$mutObj`""
cmd /c $cmd 2>&1 | Out-File -Encoding ascii (Join-Path $d 'build-mutlib.log')
Write-Output ("lib_replace exit={0}" -f $LASTEXITCODE)
Get-Content -LiteralPath (Join-Path $d 'build-mutlib.log') | ForEach-Object { Write-Output ("  {0}" -f $_) }

$after = (cmd /c "`"$bat`" >nul 2>&1 && lib /nologo /list `"$mutLib`"") 2>&1
Write-Output ("members now: {0}" -f ($after | Measure-Object).Count)

