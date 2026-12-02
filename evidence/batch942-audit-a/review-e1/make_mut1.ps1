$ErrorActionPreference = 'Stop'
$srcPath = 'F:\rtsc\src\ui\window_win32.cpp'
$mutDir  = 'F:\rtsc\evidence\batch942-audit-a\review-e1\mut'
New-Item -ItemType Directory -Path $mutDir -Force | Out-Null

$src = [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($srcPath))

$needle = 'RgbaToBgra(static_cast<uint8_t*>(front_bits_) + offset +'
$idx = $src.IndexOf($needle)
if ($idx -lt 0) { throw 'needle not found' }
$prefix = $src.Substring(0, $idx)
$lineNo = ($prefix -split "`n").Count
Write-Output ("first front_bits_ write at line {0}" -f $lineNo)

$replacement = 'RgbaToBgra(static_cast<uint8_t*>(back_bits_) + offset +'
$mutated = $prefix + $replacement + $src.Substring($idx + $needle.Length)

$anchor = 'InvalidateRect(hwnd_, &r, FALSE);'
$ai = $mutated.IndexOf($anchor, $idx)
Write-Output ("invalidate anchor idx {0}" -f $ai)
if ($ai -lt 0) { throw 'anchor not found after write' }

$ins = "std::swap(front_bitmap_, back_bitmap_); std::swap(front_bits_, back_bits_);" + "`r`n            "
$mutated = $mutated.Substring(0, $ai) + $ins + $mutated.Substring($ai)

$target = Join-Path $mutDir 'window_win32_mut1.cpp'
[IO.File]::WriteAllText($target, $mutated, (New-Object Text.UTF8Encoding($false)))

$bytes = (Get-Item -LiteralPath $target).Length
$backCount = ([regex]::Matches($mutated, 'static_cast<uint8_t\*>\(back_bits_\)')).Count
$swapCount = ([regex]::Matches($mutated, 'std::swap\(front_bitmap_')).Count
$frontCount = ([regex]::Matches($mutated, 'static_cast<uint8_t\*>\(front_bits_\)')).Count

Write-Output ("written {0} B" -f $bytes)
Write-Output ("mut: back_bits_={0} front_bits_={1} swap={2}" -f $backCount, $frontCount, $swapCount)
