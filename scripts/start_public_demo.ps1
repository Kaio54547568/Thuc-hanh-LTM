<#
.SYNOPSIS
    Khoi dong Web Gateway (WebSocket <-> Raw TCP/UDP) + Cloudflare Quick Tunnel cong khai cho ca lop choi thu.
.DESCRIPTION
    - Khong can tai khoan Cloudflare, 0 dong.
    - Tu dong chon cong HTTP trong (khong bao gio dung cong 8080 dang bi app khac chiem) va kiem tra /health truoc khi mo tunnel.
    - Moi tab trinh duyet ket noi qua Gateway se mo 1 socket raw TCP :5555 va UDP :5556 that toi chess-server C.
.EXAMPLE
    .\scripts\start_public_demo.ps1
    .\scripts\start_public_demo.ps1 -TcpPort 5555 -WebPort 8765
    .\scripts\start_public_demo.ps1 -NoTunnel
#>
param(
    [int]$TcpPort = 5555,
    [int]$WebPort = 0,
    [switch]$NoTunnel
)

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

function Find-FreeTcpPort([int]$Preferred) {
    $candidates = @()
    if ($Preferred -gt 0) { $candidates += $Preferred }
    $candidates += @(8765, 8888, 9090, 18080, 0)
    foreach ($p in $candidates) {
        try {
            $listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, $p)
            $listener.Start()
            $chosen = ($listener.LocalEndpoint).Port
            $listener.Stop()
            return $chosen
        } catch {
            if ($Preferred -gt 0 -and $p -eq $Preferred) {
                Write-Warning "Cong $Preferred dang ban hoac bi he thong giu, tu dong chuyen sang cong trong khac..."
            }
        }
    }
    throw "Khong tim duoc cong TCP trong tren 127.0.0.1"
}

# Buoc 1: Kiem tra chess-server C dang nghe cong TCP hay chua.
$wslRaw = (wsl hostname -I 2>$null)
$wslIp = if ($wslRaw) { (("$wslRaw").Trim() -split '\s+')[0] } else { "127.0.0.1" }
if (-not $wslIp) { $wslIp = "127.0.0.1" }

$serverUp = $false
foreach ($candidateHost in @($wslIp, "127.0.0.1")) {
    $probe = New-Object System.Net.Sockets.TcpClient
    try {
        $probe.Connect($candidateHost, $TcpPort)
        $wslIp = $candidateHost
        $serverUp = $true
        $probe.Dispose()
        break
    } catch {
        $probe.Dispose()
    }
}

if (-not $serverUp) {
    Write-Host "[INFO] Chua thay chess-server tren cong $TcpPort. Dang tu dong khoi dong trong WSL..." -ForegroundColor Yellow
    Start-Process -FilePath "wsl.exe" -ArgumentList "./build/chess-server", "0.0.0.0", "$TcpPort", "chess.db", "server.log" -WorkingDirectory $root
    Start-Sleep -Seconds 1
}

Write-Host "[OK] chess-server C san sang tai TCP ${wslIp}:${TcpPort} / UDP ${wslIp}:$($TcpPort + 1)" -ForegroundColor Green

# Buoc 2: Chon cong HTTP trong va khoi dong Web Gateway Python.
$WebPort = Find-FreeTcpPort $WebPort
$gwProc = Start-Process -FilePath "python" `
    -ArgumentList "web_gateway/server.py", "--listen-host", "127.0.0.1", "--listen-port", "$WebPort", "--tcp-host", "$wslIp", "--tcp-port", "$TcpPort" `
    -WorkingDirectory $root -PassThru -NoNewWindow

# Xac nhan /health tra 200 OK truoc khi mo tunnel.
$ready = $false
for ($k = 0; $k -lt 30; $k++) {
    if ($gwProc.HasExited) { break }
    try {
        $resp = Invoke-RestMethod -Uri "http://127.0.0.1:$WebPort/health" -TimeoutSec 1
        if ($resp.status -eq "ok") {
            $ready = $true
            break
        }
    } catch {
        Start-Sleep -Milliseconds 200
    }
}

if (-not $ready) {
    if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
    Write-Error "Web Gateway khong khoi dong duoc tren http://127.0.0.1:$WebPort."
    exit 1
}

Write-Host "[OK] Web Gateway da san sang tai: http://127.0.0.1:$WebPort" -ForegroundColor Cyan

if ($NoTunnel) {
    Write-Host "[INFO] Che do cuc bo (-NoTunnel). Mo http://127.0.0.1:$WebPort tren trinh duyet (Ctrl+C de dung)."
    try { Wait-Process -Id $gwProc.Id } finally {
        if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
    }
    exit 0
}

$cf = Get-Command cloudflared -ErrorAction SilentlyContinue
if (-not $cf) {
    Write-Warning "Khong tim thay cloudflared. Ban van co the dung tai http://127.0.0.1:$WebPort"
    Wait-Process -Id $gwProc.Id
    exit 0
}

Write-Host "[TUNNEL] Dang mo Cloudflare Quick Tunnel -> http://127.0.0.1:$WebPort ..." -ForegroundColor Yellow
$printed = $false
try {
    & $cf.Source tunnel --url "http://127.0.0.1:$WebPort" 2>&1 | ForEach-Object {
        $line = "$_"
        if (-not $printed -and $line -match "https://[a-z0-9-]+\.trycloudflare\.com") {
            $printed = $true
            $url = $Matches[0]
            Write-Host ""
            Write-Host "========================================================================" -ForegroundColor Green
            Write-Host "  LINK CONG KHAI CHO CA LOP VAO CHOI CHUNG (DIEN THOAI & LAPTOP):" -ForegroundColor Green
            Write-Host "  $url" -ForegroundColor White
            Write-Host "  (Local backup: http://127.0.0.1:$WebPort | Nhan Ctrl+C de tat)" -ForegroundColor Cyan
            Write-Host "========================================================================" -ForegroundColor Green
            Write-Host ""
        }
    }
} finally {
    if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
}
