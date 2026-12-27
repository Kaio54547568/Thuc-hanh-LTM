<#
.SYNOPSIS
    Mo Wireshark tren Windows va bat goi TCP/UDP truc tiep tu giao dien loopback cua WSL2.
.DESCRIPTION
    Khi server va chess-bridge chay trong WSL2 tren 127.0.0.1, luu luong di qua card 'lo' cua Linux
    nen Wireshark tren Windows khong tu thay duoc. Script nay dung tcpdump trong WSL2 day luong pcap
    truc tiep sang Wireshark Windows (hoac luu ra file .pcap de mo lai).
.EXAMPLE
    .\scripts\wireshark_wsl.ps1
    .\scripts\wireshark_wsl.ps1 -Port 5555 -Interface any
    .\scripts\wireshark_wsl.ps1 -OutFile build\demo_capture.pcap -Seconds 20
#>
param(
    [int]$Port = 5555,
    [string]$Interface = "any",
    [string]$OutFile = "",
    [int]$Seconds = 0
)

$udpPort = $Port + 1
$filter = "tcp port $Port or udp port $udpPort"
$wireshark = "C:\Program Files\Wireshark\Wireshark.exe"
$pluginSrc = Join-Path $PSScriptRoot "chess_dissector.lua"
$pluginDir = Join-Path $env:APPDATA "Wireshark\plugins"

if (Test-Path $pluginSrc) {
    New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
    Copy-Item -Path $pluginSrc -Destination (Join-Path $pluginDir "chess_dissector.lua") -Force
    Write-Host "[OK] Da nap dissector: $pluginDir\chess_dissector.lua"
}

if (-not (Test-Path $wireshark)) {
    Write-Error "Khong tim thay Wireshark tai $wireshark. Hay cai dat Wireshark truoc."
    exit 1
}

if ($OutFile) {
    $absOut = [System.IO.Path]::GetFullPath($OutFile)
    $wslOut = (wsl wslpath -a ($absOut -replace '\\', '/')).Trim()
    $timeoutCmd = if ($Seconds -gt 0) { "timeout $Seconds " } else { "" }
    Write-Host "[CAPTURE] Dang bat '$filter' tren WSL ($Interface) -> $absOut ..."
    wsl -u root bash -c "${timeoutCmd}tcpdump -i $Interface -s 0 -U -w '$wslOut' '$filter'"
    if (Test-Path $absOut) {
        Write-Host "[OK] Da luu $absOut. Mo bang Wireshark..."
        Start-Process -FilePath $wireshark -ArgumentList "`"$absOut`"", "-Y", "chess_tcp || chess_udp || tcp.port == $Port || udp.port == $udpPort"
    }
    exit 0
}

Write-Host "[LIVE] Dang stream '$filter' tu WSL ($Interface) -> Wireshark Windows (Ctrl+C de dung)..."
$displayFilter = "chess_tcp || chess_udp || tcp.port == $Port || udp.port == $udpPort"

$psiTcpdump = New-Object System.Diagnostics.ProcessStartInfo
$psiTcpdump.FileName = "wsl.exe"
$psiTcpdump.Arguments = "-u root tcpdump -i $Interface -s 0 -U -w - `"$filter`""
$psiTcpdump.UseShellExecute = $false
$psiTcpdump.RedirectStandardOutput = $true

$psiWs = New-Object System.Diagnostics.ProcessStartInfo
$psiWs.FileName = $wireshark
$psiWs.Arguments = "-k -i - -Y `"$displayFilter`""
$psiWs.UseShellExecute = $false
$psiWs.RedirectStandardInput = $true

# Quan trong: PowerShell 5.1 + Windows Terminal (UTF-8) se ghi kem UTF-8 BOM (EF BB BF)
# khi khoi tao Process.StandardInput, lam hong 4 byte magic pcap (D4 C3 B2 A1).
# Dat InputEncoding thanh UTF8 khong BOM truoc khi mo StandardInput de pipe binary sach 100%.
$origInputEnc = [Console]::InputEncoding
[Console]::InputEncoding = New-Object System.Text.UTF8Encoding($false)

$pTcp = $null
$pWs  = $null
try {
    $pTcp = [System.Diagnostics.Process]::Start($psiTcpdump)
    $pWs  = [System.Diagnostics.Process]::Start($psiWs)
    $src  = $pTcp.StandardOutput.BaseStream
    $dst  = $pWs.StandardInput.BaseStream
    $buf  = New-Object byte[] 4096
    while (($read = $src.Read($buf, 0, $buf.Length)) -gt 0) {
        $dst.Write($buf, 0, $read)
        $dst.Flush()
    }
} catch {
    # Wireshark dong truoc -> ket thuc sach.
} finally {
    [Console]::InputEncoding = $origInputEnc
    try { if ($pTcp -and -not $pTcp.HasExited) { $pTcp.Kill() } } catch {}
    try { if ($pWs) { $pWs.StandardInput.Close() } } catch {}
}
