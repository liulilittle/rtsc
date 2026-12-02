$ErrorActionPreference='Stop'
$D='F:\rtsc\evidence\batch942-audit-a\review-e3\probe'
$B='F:\rtsc\build\ui-main'
$BAT='C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat'
$GF='/nologo /c /DWIN32 /D_WINDOWS /EHsc /O2 /Ob2 /DNDEBUG -std:c++20 /MD /W4 /WX /permissive- /Zc:__cplusplus /utf-8 /IF:\rtsc\include /IF:\rtsc\src\client'

function Mut($id,$from,$to){
  $t=[IO.File]::ReadAllText('F:\rtsc\src\client\graphics.cpp',[Text.Encoding]::UTF8) -replace "`r`n","`n"
  $f=$from -replace "`r`n","`n"; $tt=$to -replace "`r`n","`n"
  if(-not $t.Contains($f)){ "  $id PATCH_NOT_FOUND"; return $null }
  $m=$t.Replace($f,$tt)
  $cpp="$D\$id.cpp"; $obj="$D\$id.obj"
  [IO.File]::WriteAllText($cpp,$m,(New-Object Text.UTF8Encoding($false)))
  cmd /c "`"$BAT`" >nul 2>&1 && cl $GF /Fo:`"$obj`" `"$cpp`"" 2>&1 | Out-File -Encoding ascii "$D\$id-compile.log"
  if($LASTEXITCODE -ne 0){ "  $id COMPILE_FAIL"; return $null }
  $exe="$D\tests_$id.exe"
  cmd /c "`"$D\..\mut\linkmut.bat`" `"$D`" `"$obj`" `"$exe`"" > "$D\$id-link.log" 2>&1
  if($LASTEXITCODE -ne 0){ "  $id LINK_FAIL"; return $null }
  & $exe 2>&1 | Out-File -Encoding utf8 "$D\$id-run.txt"
  $ex=$LASTEXITCODE
  $sum=(Get-Content "$D\$id-run.txt" -Encoding utf8 | Select-String 'tests, .* checks, ' | Select-Object -Last 1).Line
  $f2=(Get-Content "$D\$id-run.txt" -Encoding utf8 | Select-String '^  FAIL ' | Select-Object -First 4 | ForEach-Object {$_.Line.Trim()}) -join ' | '
  "  $id exit=$ex  $(($sum -replace '\s+',' ').Trim())"
  if($f2){ "      $f2" }
  return $ex
}

"=== M8: R14 分带漏一行（y1 减 1）==="
Mut 'M8' '            const int y1 = cy0 + rows * static_cast<int>(b + 1) /
                                    static_cast<int>(bands);' '            const int y1 = cy0 + rows * static_cast<int>(b + 1) /
                                    static_cast<int>(bands) - 1;'

"=== M9: cap 硬编码 3（验证 cap=8 是否被钉死）==="
Mut 'M9' '    if (dirty_regions_.size() < kMaxDirtyRegions) {' '    if (dirty_regions_.size() < 3) {'