"""
server.py - Cầu nối giao thức WebSocket <-> Raw TCP/UDP cho Chess Network Lab (CheckNet).

Chức năng & vai trò trong kiến trúc CheckNet:
- Hoạt động như một adapter mỏng: KHÔNG chứa luật cờ vua, KHÔNG truy cập cơ sở
  dữ liệu và KHÔNG lưu trạng thái ván đấu.
- Phục vụ giao diện Web demo công khai (`index.html`) cùng tài nguyên tĩnh
  (`/fonts`, `/audio`) và endpoint kiểm tra sức khỏe (`/health`).
- Với mỗi tab trình duyệt kết nối WebSocket (`/ws`), mở 1 kết nối TCP thô thật
  (đóng khung JSON kèm tiền tố độ dài 4-byte big-endian `uint32`) tới
  `chess-server` (:5555), đồng thời mở 1 socket UDP thô thật (`AF_INET`,
  `SOCK_DGRAM`) tới cổng UDP Spectator (:5556) khi người dùng vào xem trận trực
  tiếp (`WATCH_OK` -> gửi `UDP_HELLO` mỗi 5s -> nhận `UDP_STATE` <= 1400B theo
  thứ tự số hiệu `seq`).

Luồng xử lý chính:
- Khởi tạo ứng dụng `aiohttp` qua `create_app()` với các route `/`, `/ws`,
  `/health`, `/fonts`, `/audio`.
- `handle_ws()` tạo một `ClientBridgeSession` cho từng kết nối WebSocket và chạy
  song song hai chiều: WebSocket -> TCP và `tcp_to_ws_loop()` (TCP/UDP -> WS).
- Khi đóng tab hoặc mất mạng, đóng socket TCP, hủy task keep-alive UDP và giải
  phóng transport an toàn để tránh rò rỉ tài nguyên.

Người phụ trách: Đinh Ngọc Khánh (STT 17f Web Gateway `aiohttp` chuyển tiếp
WebSocket ↔ TCP/UDP framing & giao diện Web demo công khai).
"""
import argparse
import asyncio
import json
import logging
import os
from pathlib import Path
import socket
import struct
import subprocess
from aiohttp import web, WSMsgType

# Thư mục gốc của toàn bộ dự án CheckNet và thư mục chứa Web Gateway hiện tại.
ROOT = Path(__file__).resolve().parents[1]
WEB_DIR = Path(__file__).resolve().parent
# Thư mục chứa phông chữ và âm thanh dùng chung với client desktop để gateway phục vụ tĩnh.
FONTS_DIR = ROOT / "desktop" / "assets" / "fonts"
AUDIO_DIR = ROOT / "desktop" / "assets" / "audio"
# Kích thước payload tối đa của mỗi frame TCP (64 KiB), khớp với bộ đệm phía chess-server C.
FRAME_MAX = 65536

# Cấu hình bộ ghi log chuẩn hóa cho toàn bộ tiến trình Web Gateway.
logging.basicConfig(
    level=logging.INFO,
    format="[%(asctime)s] [GATEWAY] %(levelname)s %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
)
# Logger riêng cho module gateway để phân biệt thông điệp với aiohttp access log.
log = logging.getLogger("chess-gateway")


def detect_wsl_ip():
    """Tự động dò địa chỉ IP `eth0` của WSL2 khi chạy trên Windows.

    Mục đích: đảm bảo cả kết nối TCP thô (:5555) lẫn datagram UDP thô (:5556)
    đều định tuyến tới đúng tiến trình `chess-server` đang chạy trong WSL2.

    Tham số:
        Không có.

    Trả về:
        str: Chuỗi địa chỉ IPv4 hợp lệ của WSL2; trả về `"127.0.0.1"` trên
        Linux/macOS hoặc khi không dò được IP.
    """
    # Bước 1: Trên Linux/macOS dùng trực tiếp loopback 127.0.0.1 vì cùng host với server.
    if os.name != "nt":
        return "127.0.0.1"
    # Bước 2: Trên Windows, gọi WSL lấy IP đầu tiên của `hostname -I` với timeout ngắn (3s).
    try:
        out = subprocess.check_output(
            ["wsl", "bash", "-c", "hostname -I | awk '{print $1}'"],
            text=True, timeout=3, stderr=subprocess.DEVNULL,
        ).strip()
        # Bước 3: Kiểm tra sơ bộ đúng dạng địa chỉ IPv4 (4 octet, 3 dấu chấm) trước khi trả về.
        if out and out.count(".") == 3:
            return out
    except Exception:
        # Bỏ qua nếu máy không cài WSL hoặc WSL chưa khởi động; rơi về localhost bên dưới.
        pass
    # Bước 4: Giá trị dự phòng an toàn khi không dò được IP của WSL2.
    return "127.0.0.1"


def pack_tcp_frame(obj):
    """Đóng gói bản tin JSON thành frame TCP có tiền tố độ dài 4-byte.

    Lý do: TCP là giao thức dòng byte (byte stream) không giữ ranh giới thông
    điệp, nên cần tiền tố độ dài 4-byte big-endian (`!I`, network byte order)
    để server C biết chính xác số byte của từng bản tin JSON.

    Tham số:
        obj (dict): Đối tượng JSON cần tuần tự hóa và gửi qua TCP.

    Trả về:
        bytes: Chuỗi byte gồm 4 byte độ dài tiếp theo là payload UTF-8.

    Ngoại lệ:
        ValueError: Nếu payload rỗng hoặc vượt quá `FRAME_MAX` (65536 byte).
    """
    # Bước 1: Tuần tự hóa JSON gọn (không khoảng trắng thừa) sang UTF-8.
    raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    # Bước 2: Kiểm tra giới hạn khung để khớp bộ đệm an toàn trên chess-server.
    if not raw or len(raw) > FRAME_MAX:
        raise ValueError("Frame exceeds FRAME_MAX")
    # Bước 3: Ghép tiền tố độ dài 4-byte big-endian (`!I`) trước nội dung JSON.
    return struct.pack("!I", len(raw)) + raw


class UdpSpectatorProtocol(asyncio.DatagramProtocol):
    """Giao thức `asyncio.DatagramProtocol` nhận luồng UDP Spectator cho 1 phòng.

    Chịu trách nhiệm xác thực chữ ký giao thức (`magic == "CHESSUDP"`), kiểm tra
    đúng phòng và loại bỏ các datagram cũ/lặp dựa trên số thứ tự `seq` tăng dần.
    """

    def __init__(self, room_id, forward_cb):
        """Khởi tạo bộ thu UDP cho một phòng cụ thể.

        Tham số:
            room_id (int): Mã phòng đang theo dõi trực tiếp.
            forward_cb (Callable[[dict], None]): Hàm gọi lại để đẩy bản tin
                `UDP_STATE` hợp lệ sang WebSocket của trình duyệt.
        """
        # Mã phòng đang xem trực tiếp để lọc bỏ gói UDP thuộc phòng khác.
        self.room_id = room_id
        # Callback đẩy bản tin UDP_STATE hợp lệ sang WebSocket trình duyệt.
        self.forward_cb = forward_cb
        # Số thứ tự gói lớn nhất đã nhận nhằm loại bỏ gói đến trễ/trùng lặp.
        self.last_seq = 0
        # Tham chiếu DatagramTransport do asyncio gán trong connection_made().
        self.transport = None

    def connection_made(self, transport):
        """Lưu lại tham chiếu UDP transport ngay khi asyncio mở socket xong.

        Tham số:
            transport (asyncio.DatagramTransport): Transport UDP đã sẵn sàng gửi/nhận.
        """
        # Bước 1: Giữ tham chiếu transport để có thể đóng hoặc tái sử dụng khi cần.
        self.transport = transport

    def datagram_received(self, data, addr):
        """Xử lý từng gói UDP đến từ `chess-server` và lọc bỏ gói lỗi/cũ.

        Tham số:
            data (bytes): Nội dung thô của datagram vừa nhận.
            addr (tuple): Địa chỉ `(ip, port)` của nguồn gửi.
        """
        # Bước 1: Chặn gói vượt quá kích thước an toàn (1408B, dưới ngưỡng MTU).
        if len(data) > 1408:
            return
        # Bước 2: Giải mã UTF-8 và JSON; bỏ qua gói hỏng thay vì làm sập phiên.
        try:
            msg = json.loads(data.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return
        # Bước 3: Xác thực magic header, loại bản tin và đúng mã phòng đang xem.
        if msg.get("magic") != "CHESSUDP" or msg.get("type") != "UDP_STATE":
            return
        if msg.get("room_id") != self.room_id:
            return
        # Bước 4: UDP không đảm bảo thứ tự, nên bỏ các gói đến trễ hoặc trùng lặp.
        seq = int(msg.get("seq", 0))
        if seq <= self.last_seq:
            return
        # Cập nhật mốc seq cao nhất đã xử lý hợp lệ.
        self.last_seq = seq
        # Bước 5: Chuyển tiếp trạng thái mới nhất lên giao diện Web qua callback.
        self.forward_cb(msg)


class ClientBridgeSession:
    """Quản lý phiên cầu nối 1-1 giữa một WebSocket trình duyệt với TCP/UDP thật.

    Mỗi tab trình duyệt sở hữu một instance riêng nhằm cách ly socket TCP, kênh
    UDP Spectator và vòng đời dọn dẹp tài nguyên khi ngắt kết nối.
    """

    def __init__(self, ws, tcp_host, tcp_port):
        """Khởi tạo trạng thái cầu nối cho một kết nối WebSocket.

        Tham số:
            ws (web.WebSocketResponse): Kết nối WebSocket đã bắt tay với client.
            tcp_host (str): Địa chỉ IP/hostname của `chess-server`.
            tcp_port (int): Cổng TCP chính của `chess-server`.
        """
        # Đối tượng kết nối WebSocket phía trình duyệt.
        self.ws = ws
        # Địa chỉ IP/hostname và cổng TCP của tiến trình chess-server C.
        self.tcp_host = tcp_host
        self.tcp_port = tcp_port
        # Cặp asyncio StreamReader/StreamWriter cho kết nối TCP thô 1-1.
        self.reader = None
        self.writer = None
        # Transport UDP Spectator và tác vụ nền gửi UDP_HELLO định kỳ.
        self.udp_transport = None
        self.udp_keepalive_task = None
        # Mã phòng đang xem qua UDP và bộ đếm request_id khi tự động gia hạn WATCH_JOIN.
        self.watching_room_id = 0
        self.rejoin_seq = 0
        # Cờ đảm bảo close() chỉ dọn tài nguyên đúng 1 lần (idempotent).
        self.closed = False

    async def start(self):
        """Mở kết nối TCP thô tới `chess-server` và bật cờ `TCP_NODELAY`.

        Lý do bật `TCP_NODELAY`: tắt thuật toán Nagle để các bản tin cờ vua kích
        thước nhỏ (nước đi, PING/PONG) được gửi đi ngay mà không bị trễ gom gói.

        Ngoại lệ:
            OSError: Nếu không kết nối được tới địa chỉ `tcp_host:tcp_port`.
        """
        # Bước 1: Thiết lập kết nối TCP không chặn qua asyncio streams.
        self.reader, self.writer = await asyncio.open_connection(self.tcp_host, self.tcp_port)
        # Bước 2: Tinh chỉnh socket để giảm độ trễ truyền gói nhỏ (tắt Nagle).
        sock = self.writer.get_extra_info("socket")
        if sock is not None:
            try:
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                # Một số nền tảng/socket ảo có thể không hỗ trợ TCP_NODELAY; tiếp tục chạy bình thường.
                pass
        log.info("Opened raw TCP -> %s:%d", self.tcp_host, self.tcp_port)

    async def send_tcp(self, obj):
        """Đóng gói và gửi một bản tin JSON qua kết nối TCP tới `chess-server`.

        Tham số:
            obj (dict): Bản tin giao thức cần chuyển tiếp xuống server C.
        """
        # Bước 1: Bỏ qua nếu kết nối TCP chưa khởi tạo hoặc phiên đã đóng.
        if self.writer is None or self.closed:
            return
        # Bước 2: Đóng gói 4-byte length-prefix, ghi vào stream và chờ xả bộ đệm (drain).
        self.writer.write(pack_tcp_frame(obj))
        await self.writer.drain()

    async def stop_udp(self):
        """Dừng task gửi `UDP_HELLO` định kỳ và đóng socket UDP Spectator an toàn.

        Được gọi khi rời phòng xem (`WATCH_LEAVE`), mở kênh xem phòng khác, hoặc
        khi đóng toàn bộ phiên cầu nối.
        """
        # Bước 1: Hủy tác vụ keep-alive UDP nếu đang chạy và đợi nó kết thúc sạch.
        if self.udp_keepalive_task:
            self.udp_keepalive_task.cancel()
            try:
                await self.udp_keepalive_task
            except asyncio.CancelledError:
                pass
            self.udp_keepalive_task = None
        # Bước 2: Đóng UDP transport để giải phóng port ephemeral phía hệ điều hành.
        if self.udp_transport:
            self.udp_transport.close()
            self.udp_transport = None

    async def start_udp(self, room_id, udp_port, token):
        """Khởi tạo socket UDP Spectator và vòng lặp keep-alive `UDP_HELLO`.

        Mục đích: sau khi server chấp nhận vào xem qua TCP (`WATCH_OK`), gateway
        phải chủ động gửi `UDP_HELLO` kèm `token` mỗi 5 giây để server biết địa
        chỉ/cổng UDP của khán giả (giữ phiên không hết hạn và xuyên NAT).

        Tham số:
            room_id (int): Mã phòng cần theo dõi.
            udp_port (int): Cổng UDP Spectator của `chess-server`.
            token (str): Mã xác thực khán giả do server cấp trong `WATCH_OK`.
        """
        # Bước 1: Dọn kênh UDP cũ nếu trước đó người dùng đang xem phòng khác.
        await self.stop_udp()
        loop = asyncio.get_running_loop()

        def forward(msg):
            """Chuyển tiếp gói `UDP_STATE` đã lọc vào hàng đợi gửi WebSocket.

            Tham số:
                msg (dict): Bản tin trạng thái bàn cờ nhận qua UDP.
            """
            # Chỉ tạo tác vụ gửi nếu cả phiên cầu nối lẫn WebSocket trình duyệt vẫn đang mở.
            if not self.closed and not self.ws.closed:
                asyncio.create_task(self.ws.send_str(json.dumps(msg, separators=(",", ":"))))

        # Bước 2: Mở datagram endpoint IPv4 kết nối thẳng tới cổng UDP server.
        transport, _ = await loop.create_datagram_endpoint(
            lambda: UdpSpectatorProtocol(room_id, forward),
            remote_addr=(self.tcp_host, int(udp_port)),
            family=socket.AF_INET,
        )
        self.udp_transport = transport
        # Bước 3: Chuẩn bị gói bắt tay `UDP_HELLO` để phát lại định kỳ mỗi 5 giây.
        hello_bytes = json.dumps({
            "magic": "CHESSUDP",
            "type": "UDP_HELLO",
            "room_id": room_id,
            "token": token,
        }, separators=(",", ":")).encode("utf-8")

        async def keepalive():
            """Gửi lặp `UDP_HELLO` mỗi 5 giây để duy trì đăng ký khán giả UDP."""
            while not self.closed and self.udp_transport:
                try:
                    self.udp_transport.sendto(hello_bytes)
                except OSError:
                    # Thoát vòng lặp nếu socket UDP đã lỗi hoặc bị đóng.
                    break
                await asyncio.sleep(5.0)

        # Bước 4: Khởi chạy tác vụ keep-alive chạy nền song song với vòng lặp TCP/WS.
        self.udp_keepalive_task = asyncio.create_task(keepalive())
        log.info("Opened raw UDP spectator -> %s:%d room=%d", self.tcp_host, int(udp_port), room_id)

    async def tcp_to_ws_loop(self):
        """Vòng lặp đọc frame TCP từ `chess-server` và chuyển tiếp lên WebSocket.

        Xử lý tự động phản hồi `PONG` cho gói `PING` đo heartbeat từ server, kích
        hoạt kênh UDP khi nhận `WATCH_OK`, và đảm bảo dọn kết nối trong `finally`.
        """
        try:
            while not self.closed:
                # Bước 1: Đọc đủ 4 byte header độ dài theo đúng chuẩn framing TCP.
                header = await self.reader.readexactly(4)
                length, = struct.unpack("!I", header)
                # Ngắt kết nối nếu server gửi độ dài rỗng hoặc vượt ngưỡng FRAME_MAX.
                if length == 0 or length > FRAME_MAX:
                    break
                # Bước 2: Đọc chính xác `length` byte payload rồi giải mã JSON UTF-8.
                body = await self.reader.readexactly(length)
                obj = json.loads(body.decode("utf-8"))

                # Bước 3: Tự động phản hồi PONG cho gói kiểm tra heartbeat PING từ server.
                if obj.get("type") == "PING":
                    pong = {"type": "PONG"}
                    # Bảo toàn request_id và ts nếu server đính kèm để đo RTT phía backend.
                    if obj.get("request_id"):
                        pong["request_id"] = obj["request_id"]
                    if "ts" in obj:
                        pong["ts"] = obj["ts"]
                    await self.send_tcp(pong)
                    continue

                # Bước 4: Khi token UDP Spectator hết hạn, tự gửi WATCH_JOIN lại để nối tiếp luồng xem.
                if obj.get("type") == "UDP_EXPIRED":
                    rid = int(obj.get("room_id") or 0)
                    if rid > 0 and rid == self.watching_room_id:
                        self.rejoin_seq += 1
                        await self.send_tcp({
                            "type": "WATCH_JOIN",
                            "request_id": f"gw-udp-rejoin-{rid}-{self.rejoin_seq}",
                            "room_id": rid,
                        })
                    continue

                # Bước 5: Khi trận đang xem kết thúc, đóng socket UDP Spectator và xóa room_id theo dõi.
                if obj.get("type") == "GAME_OVER":
                    if int(obj.get("room_id") or 0) == self.watching_room_id:
                        self.watching_room_id = 0
                        await self.stop_udp()

                # Bước 6: Khi nhận WATCH_OK có đủ thông tin phòng, mở socket UDP Spectator.
                if obj.get("type") == "WATCH_OK":
                    rid = obj.get("room_id")
                    uport = obj.get("udp_port")
                    tok = obj.get("token")
                    if rid and uport and tok:
                        self.watching_room_id = int(rid)
                        try:
                            await self.start_udp(int(rid), int(uport), str(tok))
                        except OSError as exc:
                            # Không làm sập phiên TCP nếu mở socket UDP thất bại.
                            log.warning("UDP spectator socket failed: %s", exc)

                # Bước 7: Chuyển tiếp nguyên vẹn bản tin JSON lên trình duyệt qua WebSocket.
                if not self.ws.closed:
                    await self.ws.send_str(json.dumps(obj, separators=(",", ":")))
        except (asyncio.IncompleteReadError, ConnectionError, OSError, json.JSONDecodeError):
            # Kết thúc vòng đọc êm khi TCP đóng kết nối hoặc dữ liệu frame không hợp lệ.
            pass
        finally:
            # Luôn đảm bảo đóng sạch toàn bộ phiên dù thoát bình thường hay ngoại lệ.
            await self.close()

    async def close(self):
        """Đóng toàn bộ tài nguyên UDP, TCP và WebSocket một cách idempotent.

        Cờ `self.closed` đảm bảo hàm có thể được gọi từ cả hai task mà không gây
        lỗi đóng trùng hoặc rò rỉ socket.
        """
        # Bước 1: Thoát sớm nếu phiên đã được dọn dẹp trước đó.
        if self.closed:
            return
        self.closed = True
        # Bước 2: Dừng task keep-alive và đóng socket UDP Spectator.
        await self.stop_udp()
        # Bước 3: Đóng luồng ghi TCP tới chess-server và chờ đóng hẳn.
        if self.writer:
            try:
                self.writer.close()
                await self.writer.wait_closed()
            except Exception:
                pass
        # Bước 4: Đóng kết nối WebSocket với trình duyệt nếu chưa đóng.
        if not self.ws.closed:
            await self.ws.close()


async def handle_ws(request):
    """Xử lý endpoint `/ws`: ghép nối hai chiều giữa WebSocket và TCP/UDP server.

    Tham số:
        request (web.Request): Yêu cầu nâng cấp kết nối HTTP lên WebSocket.

    Trả về:
        web.WebSocketResponse: Đối tượng phản hồi WebSocket sau khi phiên kết thúc.
    """
    # Bước 1: Chấp nhận nâng cấp WebSocket với heartbeat 25s để phát hiện tab chết.
    ws = web.WebSocketResponse(heartbeat=25.0)
    await ws.prepare(request)
    tcp_host = request.app["tcp_host"]
    tcp_port = request.app["tcp_port"]
    session = ClientBridgeSession(ws, tcp_host, tcp_port)
    # Bước 2: Mở kết nối TCP tới chess-server; nếu thất bại thì báo DISCONNECTED gọn.
    try:
        await session.start()
    except OSError as exc:
        await ws.send_str(json.dumps({
            "type": "DISCONNECTED",
            "detail": f"Cannot reach chess-server at {tcp_host}:{tcp_port} ({exc})",
        }))
        await ws.close()
        return ws

    # Bước 3: Chạy nền tác vụ đọc TCP -> WebSocket và chuyển tiếp chiều ngược lại ở đây.
    reader_task = asyncio.create_task(session.tcp_to_ws_loop())
    try:
        async for msg in ws:
            # Chỉ xử lý khung văn bản (JSON); bỏ qua frame lỗi/đóng để thoát vòng lặp.
            if msg.type == WSMsgType.TEXT:
                try:
                    obj = json.loads(msg.data)
                    if isinstance(obj, dict):
                        # Nếu client chủ động rời chế độ xem, dừng socket UDP ngay lập tức trước khi chuyển tiếp.
                        if obj.get("type") == "WATCH_LEAVE":
                            session.watching_room_id = 0
                            await session.stop_udp()
                        await session.send_tcp(obj)
                except (ValueError, OSError):
                    # Ngắt vòng lặp nếu JSON lỗi hoặc ghi xuống socket TCP thất bại.
                    break
            elif msg.type in (WSMsgType.ERROR, WSMsgType.CLOSE):
                break
    finally:
        # Bước 4: Đóng phiên và hủy task đọc nền khi trình duyệt ngắt kết nối hoặc lỗi.
        await session.close()
        reader_task.cancel()
        try:
            await reader_task
        except asyncio.CancelledError:
            pass
    return ws


async def handle_index(_request):
    """Phục vụ tệp giao diện Web demo tĩnh `index.html` tại đường dẫn gốc `/`.

    Tham số:
        _request (web.Request): Yêu cầu HTTP GET (không sử dụng tham số truy vấn).

    Trả về:
        web.FileResponse: Nội dung tệp `web_gateway/index.html`.
    """
    return web.FileResponse(WEB_DIR / "index.html")


async def handle_health(request):
    """Trả về trạng thái hoạt động và địa chỉ backend TCP/UDP phục vụ giám sát.

    Tham số:
        request (web.Request): Yêu cầu HTTP GET tới `/health`.

    Trả về:
        web.Response: JSON chứa trạng thái `"ok"`, cổng TCP và cổng UDP tương ứng.
    """
    return web.json_response({
        "status": "ok",
        "backend_tcp": f"{request.app['tcp_host']}:{request.app['tcp_port']}",
        "backend_udp": f"{request.app['tcp_host']}:{request.app['tcp_port'] + 1}",
    })


def create_app(tcp_host, tcp_port):
    """Khởi tạo ứng dụng `aiohttp`, đăng ký route WebSocket và static assets.

    Tham số:
        tcp_host (str): Địa chỉ IP/hostname của `chess-server`.
        tcp_port (int): Cổng TCP chính của `chess-server` (UDP mặc định là `tcp_port + 1`).

    Trả về:
        web.Application: Đối tượng ứng dụng đã cấu hình sẵn để chạy server.
    """
    # Bước 1: Lưu cấu hình backend vào state dùng chung của ứng dụng aiohttp.
    app = web.Application()
    app["tcp_host"] = tcp_host
    app["tcp_port"] = tcp_port
    # Bước 2: Gắn các endpoint chính (giao diện, WebSocket cầu nối, health check).
    app.router.add_get("/", handle_index)
    app.router.add_get("/ws", handle_ws)
    app.router.add_get("/health", handle_health)
    # Bước 3: Chỉ gắn đường dẫn tĩnh cho phông chữ/âm thanh nếu thư mục tồn tại.
    if FONTS_DIR.is_dir():
        app.router.add_static("/fonts", FONTS_DIR)
    if AUDIO_DIR.is_dir():
        app.router.add_static("/audio", AUDIO_DIR)
    return app


def main():
    """Đọc tham số dòng lệnh và khởi chạy máy chủ Web Gateway bằng `aiohttp`."""
    # Bước 1: Phân tích các tùy chọn địa chỉ lắng nghe và backend chess-server.
    parser = argparse.ArgumentParser(description="Chess Network Lab WebSocket <-> Raw TCP/UDP Gateway")
    parser.add_argument("--listen-host", default="127.0.0.1")
    parser.add_argument("--listen-port", type=int, default=8080)
    parser.add_argument("--tcp-host", default="auto", help="IP of chess-server ('auto' detects WSL2 IP on Windows)")
    parser.add_argument("--tcp-port", type=int, default=5555)
    args = parser.parse_args()

    # Bước 2: Tự phát hiện IP WSL2 khi dùng chế độ 'auto' trên Windows.
    tcp_host = detect_wsl_ip() if args.tcp_host == "auto" else args.tcp_host
    log.info(
        "Web Gateway http://%s:%d -> raw C chess-server TCP %s:%d / UDP %s:%d",
        args.listen_host, args.listen_port, tcp_host, args.tcp_port, tcp_host, args.tcp_port + 1,
    )
    # Bước 3: Bắt đầu vòng lặp HTTP/WebSocket phục vụ trình duyệt.
    web.run_app(create_app(tcp_host, args.tcp_port), host=args.listen_host, port=args.listen_port, print=None)


if __name__ == "__main__":
    main()
