#!/usr/bin/env bash
#
# start_public_demo.sh - Khởi động nhanh toàn bộ stack demo trên macOS/Linux
#
# Luồng hoạt động chính:
#   1. Kiểm tra binary build/chess-server (tự biên dịch nếu thiếu).
#   2. Tái sử dụng chess-server nếu cổng TCP đã mở, ngược lại khởi chạy mới.
#   3. Chọn cổng HTTP trống và bật web_gateway/server.py (adapter raw TCP/UDP).
#   4. Kiểm tra /health của gateway trước khi công khai.
#   5. Mở Cloudflare Quick Tunnel (IPv4 + HTTP/2 ổn định trên 4G/hotspot)
#      và in đường dẫn HTTPS công khai để cả lớp vào chơi / xem trực tiếp.
#   6. Nhấn Ctrl+C để tắt sạch toàn bộ cây tiến trình do script khởi tạo.
#
# Cách dùng:
#   ./scripts/start_public_demo.sh
#   ./scripts/start_public_demo.sh --db chess_demo.db --log server.log
#   ./scripts/start_public_demo.sh --no-tunnel
#   ./scripts/start_public_demo.sh --with-desktop
#
# Người phụ trách: Đinh Ngọc Khánh (STT 17f Demo công khai Cloudflare & kịch bản chứng minh gói tin mạng).

# Bật chế độ dừng sớm khi có lỗi (-e), biến chưa khai báo (-u) hoặc lỗi giữa pipeline (pipefail)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

TCP_PORT=5555
WEB_PORT=8765
DB_PATH="chess.db"
LOG_PATH="server.log"
NO_TUNNEL=0
WITH_DESKTOP=0

# Phân tích các tham số dòng lệnh tùy chọn ghi đè cổng, đường dẫn DB/log và chế độ demo
while [[ $# -gt 0 ]]; do
    case "$1" in
        --tcp-port)
            TCP_PORT="$2"
            shift 2
            ;;
        --web-port)
            WEB_PORT="$2"
            shift 2
            ;;
        --db)
            DB_PATH="$2"
            shift 2
            ;;
        --log)
            LOG_PATH="$2"
            shift 2
            ;;
        --no-tunnel)
            NO_TUNNEL=1
            shift
            ;;
        --with-desktop)
            WITH_DESKTOP=1
            shift
            ;;
        -h|--help)
            sed -n '2,21p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "[LOI] Tham so khong hop le: $1 (dung --help de xem cach dung)" >&2
            exit 1
            ;;
    esac
done

mkdir -p "$ROOT/build"

SERVER_PID=""
GATEWAY_PID=""
TUNNEL_PID=""
DESKTOP_PID=""
GW_LOG="$ROOT/build/gateway-demo.log"
CF_LOG="$ROOT/build/cloudflared-demo.log"

# Hàm đệ quy dừng cả tiến trình con (vd: uvicorn/python con khi chạy qua uv) để tránh tiến trình mồ côi
CLEANED=0
kill_tree() {
    local pid="$1"
    if [[ -z "$pid" ]]; then
        return
    fi
    local child
    for child in $(pgrep -P "$pid" 2>/dev/null || true); do
        kill_tree "$child"
    done
    if kill -0 "$pid" 2>/dev/null; then
        kill "$pid" 2>/dev/null || true
    fi
}

# Hàm dọn dẹp idempotent gắn vào EXIT/INT/TERM để đảm bảo mọi tiến trình con luôn được thu hồi
cleanup() {
    if [[ "$CLEANED" -eq 1 ]]; then
        return
    fi
    CLEANED=1
    trap - EXIT INT TERM
    echo ""
    echo "[DUNG] Dang tat cac tien trinh do script khoi tao..."
    for pid in "$DESKTOP_PID" "$TUNNEL_PID" "$GATEWAY_PID" "$SERVER_PID"; do
        if [[ -n "$pid" ]]; then
            kill_tree "$pid"
            wait "$pid" 2>/dev/null || true
        fi
    done
    echo "[XONG] Da don sach."
}
trap cleanup EXIT
trap 'cleanup; exit 130' INT
trap 'cleanup; exit 143' TERM

# Dò xem một cổng TCP trên loopback đang có tiến trình lắng nghe hay chưa
port_is_open() {
    python3 - "$1" <<'PY'
import socket, sys
port = int(sys.argv[1])
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.settimeout(0.3)
try:
    s.connect(("127.0.0.1", port))
    sys.exit(0)
except OSError:
    sys.exit(1)
finally:
    s.close()
PY
}

# Tìm cổng TCP rảnh để bind Web Gateway (ưu tiên danh sách cổng cố định rồi mới dùng cổng 0 của HĐH)
find_free_port() {
    python3 - "$1" <<'PY'
import socket, sys
preferred = int(sys.argv[1])
candidates = []
if preferred > 0:
    candidates.append(preferred)
candidates.extend([8765, 8888, 9090, 18080, 0])
for port in candidates:
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("0.0.0.0", port))
        print(s.getsockname()[1])
        sys.exit(0)
    except OSError:
        continue
    finally:
        s.close()
sys.exit(1)
PY
}

# Dò địa chỉ IP LAN (macOS dùng ipconfig, Linux dùng hostname -I) để in gợi ý kết nối nội bộ
detect_lan_ip() {
    if command -v ipconfig >/dev/null 2>&1; then
        ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null || true
    elif command -v hostname >/dev/null 2>&1; then
        hostname -I 2>/dev/null | awk '{print $1}' || true
    fi
}

# Bước 1: Đảm bảo binary server C và cầu nối đã được biên dịch sẵn.
if [[ ! -x "$ROOT/build/chess-server" ]]; then
    echo "[1/5] Chua thay build/chess-server, dang chay make core python-ui..."
    make core python-ui
fi

# Bước 2: Khởi động mới hoặc tái sử dụng tiến trình chess-server đang lắng nghe cổng TCP.
if port_is_open "$TCP_PORT"; then
    echo "[1/5] Cong TCP $TCP_PORT da co server dang chay -> tai su dung."
else
    echo "[1/5] Dang bat chess-server tai 0.0.0.0:$TCP_PORT (db=$DB_PATH, log=$LOG_PATH)..."
    ./build/chess-server 0.0.0.0 "$TCP_PORT" "$DB_PATH" "$LOG_PATH" &
    SERVER_PID=$!
    for _ in $(seq 1 50); do
        if ! kill -0 "$SERVER_PID" 2>/dev/null; then
            echo "[LOI] chess-server thoat som. Kiem tra log: $LOG_PATH" >&2
            exit 1
        fi
        if port_is_open "$TCP_PORT"; then
            break
        fi
        sleep 0.1
    done
    if ! port_is_open "$TCP_PORT"; then
        echo "[LOI] Khong thay chess-server nghe cong $TCP_PORT sau 5 giay." >&2
        exit 1
    fi
fi

# Bước 3: Chọn cổng HTTP còn trống, chọn runtime aiohttp/uv và khởi chạy Web Gateway.
CHOSEN_WEB_PORT="$(find_free_port "$WEB_PORT")"
if [[ "$CHOSEN_WEB_PORT" != "$WEB_PORT" ]]; then
    echo "[CANH BAO] Cong $WEB_PORT dang ban, chuyen sang cong $CHOSEN_WEB_PORT."
fi
WEB_PORT="$CHOSEN_WEB_PORT"

if python3 -c "import aiohttp" >/dev/null 2>&1; then
    GW_CMD=(python3 web_gateway/server.py)
elif command -v uv >/dev/null 2>&1; then
    GW_CMD=(uv run --with aiohttp python web_gateway/server.py)
else
    echo "[LOI] Chua co aiohttp va cung chua co uv. Cai: pip install aiohttp (hoac cai uv)." >&2
    exit 1
fi

echo "[2/5] Dang bat Web Gateway tai 0.0.0.0:$WEB_PORT -> TCP 127.0.0.1:$TCP_PORT / UDP 127.0.0.1:$((TCP_PORT + 1))..."
: > "$GW_LOG"
"${GW_CMD[@]}" --listen-host 0.0.0.0 --listen-port "$WEB_PORT" --tcp-host 127.0.0.1 --tcp-port "$TCP_PORT" >>"$GW_LOG" 2>&1 &
GATEWAY_PID=$!

HEALTH_OK=0
for _ in $(seq 1 100); do
    if ! kill -0 "$GATEWAY_PID" 2>/dev/null; then
        echo "[LOI] Web Gateway thoat som. Log:" >&2
        tail -n 20 "$GW_LOG" >&2 || true
        exit 1
    fi
    if curl -4 -fsS -m 1 "http://127.0.0.1:$WEB_PORT/health" >/dev/null 2>&1; then
        HEALTH_OK=1
        break
    fi
    sleep 0.1
done
if [[ "$HEALTH_OK" -ne 1 ]]; then
    echo "[LOI] Web Gateway /health chua san sang sau 10 giay. Log:" >&2
    tail -n 20 "$GW_LOG" >&2 || true
    exit 1
fi
echo "[3/5] Web Gateway san sang: $(curl -4 -fsS "http://127.0.0.1:$WEB_PORT/health")"

# Bước 4: Mở Cloudflare Quick Tunnel (ép IPv4 + HTTP/2 để giảm lỗi rớt kết nối trên mạng 4G/hotspot).
TUNNEL_URL=""
if [[ "$NO_TUNNEL" -eq 0 ]]; then
    if command -v cloudflared >/dev/null 2>&1; then
        echo "[4/5] Dang mo Cloudflare Quick Tunnel (IPv4 + HTTP/2)..."
        : > "$CF_LOG"
        cloudflared tunnel --edge-ip-version 4 --protocol http2 --url "http://127.0.0.1:$WEB_PORT" >>"$CF_LOG" 2>&1 &
        TUNNEL_PID=$!
        for _ in $(seq 1 80); do
            if ! kill -0 "$TUNNEL_PID" 2>/dev/null; then
                echo "[CANH BAO] cloudflared thoat som. Xem log: $CF_LOG" >&2
                break
            fi
            TUNNEL_URL="$(grep -oE 'https://[a-zA-Z0-9-]+\.trycloudflare\.com' "$CF_LOG" | head -n 1 || true)"
            if [[ -n "$TUNNEL_URL" ]]; then
                break
            fi
            sleep 0.25
        done
        if [[ -n "$TUNNEL_URL" ]]; then
            echo "      Dang kiem tra link HTTPS..."
            for _ in $(seq 1 5); do
                if curl -4 -fsS -m 4 "$TUNNEL_URL/health" >/dev/null 2>&1; then
                    echo "      Link HTTPS OK!"
                    break
                fi
                sleep 1
            done
        fi
    else
        echo "[CANH BAO] Chua cai cloudflared (macOS: brew install cloudflared). Chi mo che do LAN/local."
    fi
else
    echo "[4/5] Bo qua Cloudflare Tunnel (--no-tunnel)."
fi

# Bước 5: Tùy chọn mở thêm giao diện Desktop PySide6 nếu có cờ --with-desktop.
if [[ "$WITH_DESKTOP" -eq 1 ]]; then
    echo "[5/5] Dang mo cua so Desktop PySide6..."
    if python3 -c "import PySide6" >/dev/null 2>&1; then
        python3 scripts/run_desktop.py &
        DESKTOP_PID=$!
    elif command -v uv >/dev/null 2>&1; then
        uv run --python 3.13 --with "PySide6>=6.8,<7" python scripts/run_desktop.py &
        DESKTOP_PID=$!
    else
        echo "[CANH BAO] Khong tim thay PySide6 hoac uv -> bo qua mo Desktop."
    fi
else
    echo "[5/5] Bo qua Desktop UI (them --with-desktop neu muon mo kem)."
fi

LAN_IP="$(detect_lan_ip)"

echo ""
echo "=================================================================="
echo "  CHESS NETWORK LAB - DEMO SAN SANG"
echo "=================================================================="
if [[ -n "$TUNNEL_URL" ]]; then
    echo "  Link cong khai (ca lop 4G/Wi-Fi): $TUNNEL_URL"
fi
echo "  Link local (may nay)             : http://127.0.0.1:$WEB_PORT"
if [[ -n "$LAN_IP" ]]; then
    echo "  Link LAN (cung Wi-Fi khong chan) : http://$LAN_IP:$WEB_PORT"
    echo "  Desktop app may khac (Host:Port) : $LAN_IP:$TCP_PORT"
fi
echo "  Server C                         : 0.0.0.0:$TCP_PORT (TCP) / $((TCP_PORT + 1)) (UDP)"
echo "  Database / Server log            : $DB_PATH / $LOG_PATH"
echo "------------------------------------------------------------------"
echo "  Xem log realtime : tail -f \"$LOG_PATH\""
echo "  Proof tang mang  : python3 scripts/demo_network_proof.py --host 127.0.0.1 --port $TCP_PORT --db \"$DB_PATH\""
echo "  Wireshark filter : chess_tcp || chess_udp || tcp.port == $TCP_PORT || udp.port == $((TCP_PORT + 1))"
echo "  Nhan Ctrl+C de tat sach cac tien trinh da mo."
echo "=================================================================="
echo ""

# Vòng lặp giám sát giữ script hoạt động và phát hiện sớm nếu server hoặc Gateway thoát bất thường.
while true; do
    if [[ -n "$SERVER_PID" ]] && ! kill -0 "$SERVER_PID" 2>/dev/null; then
        echo "[LOI] chess-server da dung dot ngot." >&2
        exit 1
    fi
    if [[ -n "$GATEWAY_PID" ]] && ! kill -0 "$GATEWAY_PID" 2>/dev/null; then
        echo "[LOI] Web Gateway da dung dot ngot." >&2
        exit 1
    fi
    sleep 1
done
