# wireshark_wsl.ps1 - Tiện ích bắt gói TCP/UDP từ WSL2 và phát sang Wireshark Windows
#
# Mục đích:
#   Hỗ trợ bắt lưu lượng loopback ('lo') của WSL2 khi server C và chess-bridge chạy trong Linux,
#   đồng thời tự nạp Lua dissector chess_dissector.lua để giải mã khung TCP 4-byte và UDP Spectator.
#
# Luồng xử lý chính:
#   1. Xác định cổng TCP (mặc định 5555), cổng UDP = Port + 1 (5556) và bộ lọc BPF.
#   2. Sao chép chess_dissector.lua vào thư mục plugins của Wireshark Windows nếu tìm thấy.
#   3. Nếu truyền -OutFile: chạy tcpdump trong WSL2 lưu tệp .pcap rồi mở bằng Wireshark.
#   4. Nếu không truyền -OutFile: truyền luồng pcap trực tiếp (stdout -> stdin) sang Wireshark live.
#
# Tham số đầu vào (khối param bên dưới):
#   $Port      : Cổng TCP của chess-server trong WSL2 (mặc định 5555; UDP Spectator dùng Port + 1).
#   $Interface : Giao diện mạng trong WSL2 truyền cho tcpdump (mặc định "any" để bắt cả loopback 'lo').
#   $OutFile   : Đường dẫn file .pcap xuất ra; bỏ trống để stream trực tiếp sang Wireshark live.
#   $Seconds   : Giới hạn thời gian bắt gói (giây) khi dùng -OutFile (0 = không giới hạn).
#
# Người phụ trách: Nguyễn Sĩ Lộc (STT 17a Wireshark Lua Dissector & tiện ích bắt gói WSL).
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

# Bước 1: Tính cổng UDP đi kèm (TCP + 1), bộ lọc BPF và đường dẫn cài đặt plugin Wireshark.
# Kênh UDP Spectator của CheckNet luôn lắng nghe ở cổng kế tiếp cổng TCP.
$udpPort = $Port + 1
# Biểu thức BPF thu hẹp lưu lượng đúng hai cổng giao thức CheckNet.
$filter = "tcp port $Port or udp port $udpPort"
# Đường dẫn thực thi mặc định của Wireshark trên Windows.
$wireshark = "C:\Program Files\Wireshark\Wireshark.exe"
# Đường dẫn nguồn dissector Lua trong repo và thư mục plugins cá nhân của Wireshark.
$pluginSrc = Join-Path $PSScriptRoot "chess_dissector.lua"
$pluginDir = Join-Path $env:APPDATA "Wireshark\plugins"

# Bước 2: Tự động nạp Lua dissector vào thư mục plugins của người dùng để Wireshark nhận diện ngay.
if (Test-Path $pluginSrc) {
    # Tạo sẵn thư mục plugins nếu máy mới cài Wireshark chưa từng tạo, rồi chép đè bản mới nhất.
    New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
    Copy-Item -Path $pluginSrc -Destination (Join-Path $pluginDir "chess_dissector.lua") -Force
    Write-Host "[OK] Da nap dissector: $pluginDir\chess_dissector.lua"
}

# Bước 3: Xác minh Wireshark đã được cài đặt tại đường dẫn chuẩn trên Windows.
if (-not (Test-Path $wireshark)) {
    Write-Error "Khong tim thay Wireshark tai $wireshark. Hay cai dat Wireshark truoc."
    exit 1
}

# Bước 4: Chế độ ghi tệp .pcap qua WSL2 tcpdump (-U ghi unbuffered để không mất gói cuối).
if ($OutFile) {
    # Chuẩn hóa đường dẫn Windows sang đường dẫn đầy đủ rồi đổi sang đường dẫn /mnt/... cho WSL2.
    $absOut = [System.IO.Path]::GetFullPath($OutFile)
    $wslOut = (wsl wslpath -a ($absOut -replace '\\', '/')).Trim()
    # Nếu có -Seconds > 0 thì bọc lệnh tcpdump bằng `timeout` để tự dừng sau số giây chỉ định.
    $timeoutCmd = if ($Seconds -gt 0) { "timeout $Seconds " } else { "" }
    Write-Host "[CAPTURE] Dang bat '$filter' tren WSL ($Interface) -> $absOut ..."
    # Chạy tcpdump với quyền root trong WSL2 (-s 0 bắt trọn kích thước gói, -U xả đĩa ngay từng gói).
    wsl -u root bash -c "${timeoutCmd}tcpdump -i $Interface -s 0 -U -w '$wslOut' '$filter'"
    # Nếu file .pcap đã được tạo thành công thì mở ngay bằng Wireshark kèm bộ lọc hiển thị CheckNet.
    if (Test-Path $absOut) {
        Write-Host "[OK] Da luu $absOut. Mo bang Wireshark..."
        Start-Process -FilePath $wireshark -ArgumentList "`"$absOut`"", "-Y", "chess_tcp || chess_udp || tcp.port == $Port || udp.port == $udpPort"
    }
    exit 0
}

# Bước 5: Chế độ stream trực tiếp luồng pcap từ WSL2 vào stdin của Wireshark (-k -i -).
Write-Host "[LIVE] Dang stream '$filter' tu WSL ($Interface) -> Wireshark Windows (Ctrl+C de dung)..."
# Bộ lọc hiển thị tự áp dụng trên giao diện Wireshark để chỉ hiện gói giao thức CheckNet.
$displayFilter = "chess_tcp || chess_udp || tcp.port == $Port || udp.port == $udpPort"

# Cấu hình ProcessStartInfo cho tcpdump trong WSL2: xuất luồng pcap nhị phân ra stdout (-w -).
$psiTcpdump = New-Object System.Diagnostics.ProcessStartInfo
$psiTcpdump.FileName = "wsl.exe"
$psiTcpdump.Arguments = "-u root tcpdump -i $Interface -s 0 -U -w - `"$filter`""
$psiTcpdump.UseShellExecute = $false
$psiTcpdump.RedirectStandardOutput = $true

# Cấu hình ProcessStartInfo cho Wireshark Windows: bắt ngay (-k) từ stdin (-i -) với display filter.
$psiWs = New-Object System.Diagnostics.ProcessStartInfo
$psiWs.FileName = $wireshark
$psiWs.Arguments = "-k -i - -Y `"$displayFilter`""
$psiWs.UseShellExecute = $false
$psiWs.RedirectStandardInput = $true

# Khởi chạy hai tiến trình song song và nối ống nhị phân BaseStream sạch (không UTF-8 BOM) để không hỏng header pcap.
# Lưu ý: PowerShell 5.1 + Windows Terminal (UTF-8) sẽ ghi kèm BOM (EF BB BF) khi mở Process.StandardInput,
# làm hỏng 4 byte magic pcap (D4 C3 B2 A1) nên phải đặt InputEncoding = UTF8(false) trước khi mở ống.
$origInputEnc = [Console]::InputEncoding
[Console]::InputEncoding = New-Object System.Text.UTF8Encoding($false)

# Khai báo biến tiến trình ngoài khối try để khối finally luôn kiểm tra và dọn dẹp được.
$pTcp = $null
$pWs  = $null
try {
    $pTcp = [System.Diagnostics.Process]::Start($psiTcpdump)
    $pWs  = [System.Diagnostics.Process]::Start($psiWs)
    # Lấy BaseStream nhị phân thuần từ stdout của tcpdump và stdin của Wireshark.
    $src  = $pTcp.StandardOutput.BaseStream
    $dst  = $pWs.StandardInput.BaseStream
    # Bơm dữ liệu theo từng khối 4096 byte và Flush() ngay để gói tin hiển thị theo thời gian thực.
    $buf  = New-Object byte[] 4096
    while (($read = $src.Read($buf, 0, $buf.Length)) -gt 0) {
        $dst.Write($buf, 0, $read)
        $dst.Flush()
    }
} catch {
    # Wireshark đóng trước -> kết thúc việc sao chép luồng và dọn tiến trình tcpdump sạch sẽ.
} finally {
    # Khôi phục InputEncoding ban đầu của console và đóng sạch hai tiến trình con.
    [Console]::InputEncoding = $origInputEnc
    try { if ($pTcp -and -not $pTcp.HasExited) { $pTcp.Kill() } } catch {}
    try { if ($pWs) { $pWs.StandardInput.Close() } } catch {}
}
