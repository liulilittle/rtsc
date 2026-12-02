$ErrorActionPreference = 'Stop'
$d = 'F:\rtsc\evidence\batch942-audit-a\review-blocker'
$src = 'F:\rtsc\tests\test_rdpusb.cpp'

$bytes = [IO.File]::ReadAllBytes($src)
$t = [Text.Encoding]::UTF8.GetString($bytes)
$lines = $t -split "`n"

$nonAscii = ([regex]::Matches($t, '[\u0080-\uFFFF]')).Count
$utf8lf = ([regex]::Matches($t, "`n")).Count
$gbklf = ([regex]::Matches([Text.Encoding]::GetEncoding(936).GetString($bytes), "`n")).Count

Write-Output ("nonASCII={0}  utf8_lines={1}  gbk_lines={2}  delta={3}" -f $nonAscii, $utf8lf, $gbklf, ($utf8lf - $gbklf))

# pending_channels 全部调用点 + 接收者名
$calls = @()
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '(\w+)\.pending_channels\(\)') {
        $calls += [pscustomobject]@{ Line = $i + 1; Recv = $Matches[1]; Text = $lines[$i].Trim() }
    }
}
Write-Output ("pending_channels call sites = {0}" -f $calls.Count)
Write-Output '--- by receiver ---'
$calls | Group-Object Recv | Sort-Object Name | ForEach-Object {
    Write-Output ("  {0,-12} {1,3} calls  lines: {2}" -f $_.Name, $_.Count, (($_.Group | ForEach-Object { $_.Line }) -join ','))
}

# 对每个接收者找最近的声明，判断它的类型
Write-Output ''
Write-Output '--- receiver declaration type (nearest preceding decl) ---'
function FindType($recv, $uptoLine) {
    for ($i = $uptoLine - 2; $i -ge 0; $i--) {
        if ($lines[$i] -match ("\b" + [regex]::Escape($recv) + "\b") -and
            $lines[$i] -match '(RdpUsbClient|DrdynvcClient|ProtoUsb|auto|UsbTransport|\w+Transport)') {
            return ("L{0}: {1}" -f ($i + 1), $lines[$i].Trim())
        }
    }
    return 'not found'
}
$calls | ForEach-Object {
    Write-Output ("  {0}:{1} recv={2} -> {3}" -f (Split-Path $src -Leaf), $_.Line, $_.Recv, (FindType $_.Recv $_.Line))
}

# C2039 偏移后确认：只有 RdpUsbClient 的调用点编译失败
Write-Output ''
Write-Output '--- compile-probe C2039 lines ---'
Get-Content -LiteralPath (Join-Path $d 'compile-probe.log') |
    Select-String -Pattern 'error C' |
    ForEach-Object { Write-Output ("  {0}" -f $_.Line) } |
    Select-Object -First 30
