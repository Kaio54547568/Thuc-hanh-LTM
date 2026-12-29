# start_public_demo.ps1 - Khởi động Web Gateway và Cloudflare Quick Tunnel trên Windows
#
# Mục đích:
#   Dựng nhanh đường hầm HTTPS công khai (không cần tài khoản Cloudflare) nối trình duyệt
#   tới chess-server C chạy trong WSL2 qua adapter WebSocket <-> raw TCP/UDP.
#
# Luồng xử lý chính:
#   1. Dò địa chỉ IP WSL2 và kiểm tra chess-server C đang lắng nghe cổng TCP (tự khởi động nếu thiếu).
#   2. Tìm cổng HTTP trống cục bộ bằng TcpListener và bật web_gateway/server.py.
#   3. Chờ endpoint /health phản hồi 200 OK để bảo đảm Gateway sẵn sàng trước khi công khai.
#   4. Mở Cloudflare Quick Tunnel (hoặc dừng ở chế độ local khi truyền -NoTunnel) và dọn tiến trình khi thoát.
#
# Tham số dòng lệnh (khối param bên dưới):
#   $TcpPort  : Cổng TCP của chess-server C (mặc định 5555; UDP Spectator dùng TcpPort + 1).
#   $WebPort  : Cổng HTTP mong muốn cho Web Gateway (0 = tự chọn cổng trống).
#   $NoTunnel : Bật cờ này để chỉ chạy Web Gateway cục bộ, không mở Cloudflare Quick Tunnel.
#
# Người phụ trách: Đinh Ngọc Khánh (STT 17f Demo công khai Cloudflare & kịch bản chứng minh gói tin mạng).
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

# Giữ script chạy tiếp qua các bước dò cổng/IP khi một lệnh thử kết nối thất bại.
$ErrorActionPreference = "Continue"
# Lấy thư mục gốc dự án CheckNet (thư mục cha của scripts/) và chuyển working directory về đó.
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

# Hàm trợ giúp chọn cổng TCP trống trên loopback.
# Tham số: $Preferred - Cổng ưu tiên kiểm tra trước (<= 0 nếu không chỉ định).
# Giá trị trả về: Số cổng TCP khả dụng trên 127.0.0.1.
function Find-FreeTcpPort([int]$Preferred) {
    # Bước 1: Tạo danh sách cổng ứng viên (ưu tiên $Preferred, sau đó là các cổng dự phòng và 0 để HĐH tự cấp).
    $candidates = @()
    if ($Preferred -gt 0) { $candidates += $Preferred }
    $candidates += @(8765, 8888, 9090, 18080, 0)
    # Bước 2: Thử mở TcpListener trên từng cổng ứng viên; cổng nào Start() thành công thì giải phóng và trả về ngay.
    foreach ($p in $candidates) {
        try {
            $listener = New-Object System.Net.Sockets.TcpListener([System.Net.IPAddress]::Loopback, $p)
            $listener.Start()
            $chosen = ($listener.LocalEndpoint).Port
            $listener.Stop()
            return $chosen
        } catch {
            # Chỉ cảnh báo nếu đúng cổng người dùng ưu tiên chỉ định đang bị chiếm dụng.
            if ($Preferred -gt 0 -and $p -eq $Preferred) {
                Write-Warning "Cong $Preferred dang ban hoac bi he thong giu, tu dong chuyen sang cong trong khac..."
            }
        }
    }
    throw "Khong tim duoc cong TCP trong tren 127.0.0.1"
}

# Bước 1: Dò IP của WSL2 và kiểm tra chess-server C đã mở cổng TCP hay chưa (ưu tiên WSL IP trước loopback).
# Lấy danh sách IP từ `wsl hostname -I` và tách lấy địa chỉ đầu tiên; fallback về 127.0.0.1 nếu trống.
$wslRaw = (wsl hostname -I 2>$null)
$wslIp = if ($wslRaw) { (("$wslRaw").Trim() -split '\s+')[0] } else { "127.0.0.1" }
if (-not $wslIp) { $wslIp = "127.0.0.1" }

# Thử kết nối TCP tới từng địa chỉ ứng viên để xác định host nào đang có chess-server lắng nghe.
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
        # Giải phóng socket probe nếu kết nối thất bại trước khi thử host kế tiếp.
        $probe.Dispose()
    }
}

# Nếu chưa thấy server lắng nghe, tự khởi chạy chess-server trong WSL2 gắn 0.0.0.0 để Gateway truy cập được.
if (-not $serverUp) {
    Write-Host "[INFO] Chua thay chess-server tren cong $TcpPort. Dang tu dong khoi dong trong WSL..." -ForegroundColor Yellow
    Start-Process -FilePath "wsl.exe" -ArgumentList "./build/chess-server", "0.0.0.0", "$TcpPort", "chess.db", "server.log" -WorkingDirectory $root
    Start-Sleep -Seconds 1
}

Write-Host "[OK] chess-server C san sang tai TCP ${wslIp}:${TcpPort} / UDP ${wslIp}:$($TcpPort + 1)" -ForegroundColor Green

# Bước 2: Chọn cổng HTTP còn trống (tránh đụng cổng phổ biến như 8080) và khởi động Web Gateway Python.
$WebPort = Find-FreeTcpPort $WebPort
# Chạy web_gateway/server.py ở chế độ không tạo cửa sổ mới và giữ đối tượng tiến trình $gwProc để quản lý vòng đời.
$gwProc = Start-Process -FilePath "python" `
    -ArgumentList "web_gateway/server.py", "--listen-host", "127.0.0.1", "--listen-port", "$WebPort", "--tcp-host", "$wslIp", "--tcp-port", "$TcpPort" `
    -WorkingDirectory $root -PassThru -NoNewWindow

# Bước 3: Xác nhận endpoint /health trả status='ok' trước khi phơi dịch vụ ra tunnel công khai.
# Thăm dò tối đa 30 lần (mỗi lần nghỉ 200ms) cho tới khi Gateway phản hồi hợp lệ hoặc tiến trình thoát sớm.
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
        # Gateway chưa mở xong cổng HTTP -> chờ ngắn trước lần thử tiếp theo.
        Start-Sleep -Milliseconds 200
    }
}

# Nếu Gateway không lên được sau thời gian chờ thì dọn tiến trình con (nếu còn) rồi thoát mã lỗi 1.
if (-not $ready) {
    if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
    Write-Error "Web Gateway khong khoi dong duoc tren http://127.0.0.1:$WebPort."
    exit 1
}

Write-Host "[OK] Web Gateway da san sang tai: http://127.0.0.1:$WebPort" -ForegroundColor Cyan

# Xử lý chế độ chỉ chạy cục bộ (-NoTunnel): giữ Gateway chạy tới khi người dùng nhấn Ctrl+C.
if ($NoTunnel) {
    Write-Host "[INFO] Che do cuc bo (-NoTunnel). Mo http://127.0.0.1:$WebPort tren trinh duyet (Ctrl+C de dung)."
    try { Wait-Process -Id $gwProc.Id } finally {
        # Đảm bảo dừng Web Gateway khi người dùng ngắt script bằng Ctrl+C.
        if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
    }
    exit 0
}

# Bước 4: Mở Cloudflare Quick Tunnel và tự trích xuất URL trycloudflare.com từ log đầu tiên.
# Kiểm tra xem công cụ `cloudflared` đã có trong PATH chưa; nếu chưa thì giữ Gateway chạy cục bộ.
$cf = Get-Command cloudflared -ErrorAction SilentlyContinue
if (-not $cf) {
    Write-Warning "Khong tim thay cloudflared. Ban van co the dung tai http://127.0.0.1:$WebPort"
    Wait-Process -Id $gwProc.Id
    exit 0
}

Write-Host "[TUNNEL] Dang mo Cloudflare Quick Tunnel -> http://127.0.0.1:$WebPort ..." -ForegroundColor Yellow
# Cờ $printed giúp chỉ in khung link công khai một lần duy nhất ngay khi thấy URL trong log.
$printed = $false
try {
    # Gộp stderr vào stdout (2>&1) vì cloudflared ghi URL đường hầm qua luồng log stderr.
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
    # Luôn tắt tiến trình Web Gateway khi tunnel kết thúc hoặc bị ngắt để giải phóng cổng HTTP.
    if ($gwProc -and -not $gwProc.HasExited) { Stop-Process -Id $gwProc.Id -Force }
}
