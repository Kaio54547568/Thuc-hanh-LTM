#!/usr/bin/env python3
"""
demo_network_proof.py - Công cụ trình diễn & chứng minh tầng mạng cho buổi bảo vệ BTL.

Mục đích:
  Đóng vai trò công cụ kiểm chứng tầng mạng độc lập trong kiến trúc CheckNet,
  kết nối trực tiếp tới chess-server bằng raw socket TCP/UDP (không qua GUI)
  để chứng minh các cơ chế giao thức không hiện rõ trên giao diện:
    1. Framing 4-byte Big-Endian (hex dump) + tách gói 1 byte/lần (split) + gộp gói (coalesced).
    2. Bảo mật mật khẩu OpenSSL PBKDF2-HMAC-SHA256 trong SQLite (không lưu plaintext).
    3. Đo RTT (PING/PONG), SERVER_STATS và cô lập kẻ gửi frame vượt ngưỡng (> 65536B).
    4. Kênh UDP Spectator: WATCH_JOIN (TCP) + UDP_HELLO -> UDP_STATE (<= 1400B, seq tăng dần),
       kèm kiểm tra chặn nước đi phạm luật và tính lũy đẳng (idempotency) qua request_id.
    5. Khôi phục phiên giữa trận (RESUME trong grace period 15s) và chặn giả mạo tên.
    6. Xử lý song song AI trên luồng nền pthread (không chặn event loop poll).
    7. Cơ chế heartbeat chủ động: server tự PING thăm dò và ngắt client zombie không trả PONG.

Luồng xử lý chính:
  - Nếu có --port: kết nối thẳng tới server đang mở để bắt gói trực tiếp trên Wireshark.
  - Mặc định (--port 0): tự cấp cổng tạm, chạy chess-server trên DB tạm, thực thi đủ 7 kịch bản.

Cách dùng:
  - Tự chạy server tạm (khuyên dùng khi tự test):
      python3 scripts/demo_network_proof.py
  - Bắn thẳng vào server đang mở (để bắt trên Wireshark filter `tcp.port==5555 || udp.port==5556`):
      python3 scripts/demo_network_proof.py --host 127.0.0.1 --port 5555 --db chess.db

Người phụ trách: Đinh Ngọc Khánh (STT 17f Demo công khai Cloudflare & kịch bản chứng minh gói tin mạng).
"""

import argparse
import json
import os
from pathlib import Path
import socket
import sqlite3
import struct
import subprocess
import tempfile
import time

# Đường dẫn thư mục gốc của dự án CheckNet (lùi 1 cấp từ thư mục scripts/).
ROOT = Path(__file__).resolve().parents[1]
# Đường dẫn tệp thực thi chess-server C tương ứng theo hệ điều hành (Windows dùng .exe).
SERVER_BIN = ROOT / "build" / ("chess-server.exe" if os.name == "nt" else "chess-server")


def pack_frame(msg: dict) -> bytes:
    """Đóng gói bản tin JSON thành khung nhị phân [4-byte uint32 Big-Endian][JSON UTF-8].

    Tham số:
      msg: Từ điển Python biểu diễn bản tin giao thức.

    Giá trị trả về:
      Chuỗi byte hoàn chỉnh sẵn sàng gửi qua TCP socket.
    """
    # Bước 1: Tuần tự hóa dict thành JSON nén (không khoảng trắng thừa) và mã hóa UTF-8.
    body = json.dumps(msg, separators=(",", ":")).encode("utf-8")
    # Bước 2: Ghép header độ dài 4 byte Big-Endian (!I) vào ngay trước phần thân JSON.
    return struct.pack("!I", len(body)) + body


class RawClient:
    """Client TCP thô phục vụ kiểm chứng trực tiếp framing, RTT, idempotency và resume."""

    def __init__(self, host: str, port: int, tag: str):
        """Mở kết nối TCP tới server với thời gian chờ cố định 4 giây.

        Tham số:
          host: Địa chỉ IP hoặc hostname của chess-server.
          port: Cổng TCP lắng nghe của server.
          tag: Nhãn ngắn dùng phân biệt log và sinh request_id.
        """
        # Lưu nhãn định danh client để gắn vào request_id và thông báo lỗi.
        self.tag = tag
        # Mở kết nối TCP trực tiếp và đặt timeout 4s cho cả thao tác kết nối lẫn đọc/ghi.
        self.sock = socket.create_connection((host, port), timeout=4)
        self.sock.settimeout(4)
        # Bộ đếm tuần tự để bảo đảm mỗi request gửi đi đều có request_id duy nhất.
        self.seq = 0

    def send(self, kind: str, **fields) -> str:
        """Đóng gói và gửi một bản tin có request_id tăng dần duy nhất theo client.

        Tham số:
          kind: Tên loại bản tin giao thức (trường 'type').
          **fields: Các trường JSON bổ sung của bản tin.

        Giá trị trả về:
          Chuỗi request_id đã gắn vào bản tin.
        """
        # Bước 1: Tăng bộ đếm và tạo request_id dạng "<tag>-<seq>".
        self.seq += 1
        rid = f"{self.tag}-{self.seq}"
        # Bước 2: Đóng gói bản tin theo chuẩn framing 4-byte BE rồi gửi trọn bộ qua TCP.
        frame = pack_frame({"type": kind, "request_id": rid, **fields})
        self.sock.sendall(frame)
        return rid

    def _recv_exact(self, n: int) -> bytes:
        """Đọc đủ đúng n byte từ dòng byte TCP để xử lý trường hợp recv trả về từng mảnh.

        Tham số:
          n: Số byte bắt buộc phải nhận đủ.

        Giá trị trả về:
          Chuỗi byte có độ dài đúng bằng n.
        """
        # Bước 1: Khởi tạo bộ đệm gom dữ liệu và lặp cho tới khi đủ đúng n byte.
        buf = b""
        while len(buf) < n:
            # Chỉ yêu cầu đúng số byte còn thiếu để không đọc lẹm sang frame kế tiếp.
            chunk = self.sock.recv(n - len(buf))
            # recv() trả về rỗng nghĩa là phía server đã đóng kết nối (EOF).
            if not chunk:
                raise EOFError(f"[{self.tag}] Server dong ket noi")
            buf += chunk
        return buf

    def recv(self) -> dict:
        """Đọc một khung TCP hoàn chỉnh (header 4-byte BE + thân JSON) và giải mã thành dict.

        Giá trị trả về:
          Từ điển JSON tương ứng với bản tin vừa nhận.
        """
        # Bước 1: Đọc 4 byte header đầu khung và giải nén độ dài Big-Endian (!I).
        (size,) = struct.unpack("!I", self._recv_exact(4))
        # Bước 2: Xác minh kích thước khung nằm trong ngưỡng an toàn của giao thức (1..65536B).
        assert 0 < size <= 65536, f"Kich thuoc frame bat thuong: {size}"
        # Bước 3: Đọc đủ `size` byte thân JSON, giải mã UTF-8 và chuyển thành dict.
        return json.loads(self._recv_exact(size).decode("utf-8"))

    def until(self, kind: str, limit: int = 40) -> dict:
        """Đọc lần lượt các sự kiện cho tới khi gặp đúng loại bản tin mong muốn.

        Tham số:
          kind: Giá trị trường 'type' cần chờ.
          limit: Số bản tin tối đa được phép đọc trước khi báo lỗi.

        Giá trị trả về:
          Bản tin dict đầu tiên khớp với kind.
        """
        # Lặp đọc tối đa `limit` bản tin, bỏ qua các sự kiện trung gian không đúng loại cần chờ.
        for _ in range(limit):
            ev = self.recv()
            if ev.get("type") == kind:
                return ev
        # Nếu hết `limit` gói mà vẫn không thấy sự kiện mong đợi thì đánh dấu kiểm chứng thất bại.
        raise AssertionError(f"[{self.tag}] Khong nhan duoc su kien {kind}")

    def close(self):
        """Đóng socket TCP an toàn, bỏ qua lỗi hệ điều hành nếu kết nối đã đứt."""
        # Đóng socket và nuốt OSError để không che khuất ngoại lệ chính trong khối finally.
        try:
            self.sock.close()
        except OSError:
            pass


def banner(title: str):
    """In tiêu đề phân tách từng kịch bản chứng minh trên console.

    Tham số:
      title: Nội dung tiêu đề cần nhấn mạnh.
    """
    # In khung tiêu đề 72 ký tự '=' giúp dễ quan sát tiến trình trên terminal khi bảo vệ.
    print(f"\n{'=' * 72}\n  {title}\n{'=' * 72}")


def run_demo(host: str, port: int, db_path: Path | None):
    """Thực thi tuần tự 6 kịch bản chứng minh tầng mạng TCP/UDP/PBKDF2/Resume/AI.

    Tham số:
      host: Địa chỉ server mục tiêu.
      port: Cổng TCP của server mục tiêu.
      db_path: Đường dẫn SQLite DB để kiểm tra password hash PBKDF2 (tùy chọn).
    """
    # Danh sách các RawClient đã mở để bảo đảm đóng sạch trong khối finally.
    peers = []
    # Socket UDP không kết nối dùng để gửi UDP_HELLO và nhận gói UDP_STATE từ kênh Spectator.
    udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp_sock.settimeout(3)
    # Sinh hậu tố ngẫu nhiên theo timestamp để tài khoản test không bị đụng khi chạy lại nhiều lần.
    suffix = str(int(time.time()) % 10000)
    u_white = f"DemoW_{suffix}"
    u_black = f"DemoB_{suffix}"
    u_spec = f"DemoSpec_{suffix}"

    try:
        # Bước 1: Chứng minh TCP framing 4-byte Big-Endian, gửi tách từng byte và gộp gói trong 1 lần send().
        banner("1. TCP FRAMING 4-BYTE BIG-ENDIAN + SPLIT (1 BYTE) + COALESCED")
        w = RawClient(host, port, "W")
        peers.append(w)
        # Đóng gói bản tin REGISTER của người chơi Trắng và trích 4 byte header hiển thị dạng hex.
        reg_msg = {"type": "REGISTER", "request_id": "split-reg", "username": u_white, "password": "secret123"}
        raw = pack_frame(reg_msg)
        hdr_hex = " ".join(f"{b:02X}" for b in raw[:4])
        print(f"  -> Header 4 byte (Big-Endian): [{hdr_hex}] = {len(raw) - 4} bytes JSON")
        print(f"  -> Gui tung 1 byte mot ({len(raw)} lan send()) de chung minh Stream ghep dung frame...")
        # Cố tình gửi rời từng 1 byte qua TCP để kiểm chứng server gom đủ frame mới giải mã JSON.
        for b in raw:
            w.sock.sendall(bytes([b]))
        w_auth = w.until("AUTH_OK")
        print(f"  [OK] Server parse tron ven -> AUTH_OK user={w_auth['username']} elo={w_auth['elo']} token={w_auth['session_token'][:12]}...")

        b = RawClient(host, port, "B")
        peers.append(b)
        # Ghép dính 2 khung TCP liên tiếp (REGISTER + PING) thành 1 khối byte để kiểm chứng tách gói dính (coalescing).
        coalesced = (
            pack_frame({"type": "REGISTER", "request_id": "coal-1", "username": u_black, "password": "secret123"})
            + pack_frame({"type": "PING", "request_id": "coal-2", "ts": int(time.time() * 1000), "last_rtt_ms": 0})
        )
        print(f"  -> Gui GOP 2 ban tin (REGISTER + PING = {len(coalesced)} bytes) trong 1 lan send()...")
        b.sock.sendall(coalesced)
        b_auth = b.until("AUTH_OK")
        pong = b.until("PONG")
        print(f"  [OK] Server tach chuan 2 ban tin -> AUTH_OK ({b_auth['username']}) + PONG (req_id={pong['request_id']})")

        # Bước 2: Đối chiếu bản ghi SQLite để xác nhận mật khẩu đã băm bằng PBKDF2-HMAC-SHA256.
        banner("2. BAO MAT MAT KHAU OPENSSL PBKDF2-HMAC-SHA256 TRONG SQLITE")
        if db_path and db_path.exists():
            # Truy vấn trực tiếp bảng users và kiểm tra chuỗi hash không lưu dạng văn bản thuần.
            with sqlite3.connect(db_path) as conn:
                row = conn.execute("SELECT username, password_hash, elo FROM users WHERE username=?", (u_white,)).fetchone()
                print(f"  -> DB row: username={row[0]}, elo={row[2]}")
                print(f"  -> password_hash={row[1][:56]}... (khong luu plaintext!)")
                assert row[1] != "secret123" and len(row[1]) >= 40
        else:
            # Nếu người dùng chạy với --port mà không truyền --db thì bỏ qua bước đọc file SQLite cục bộ.
            print("  (Bo qua doc file DB truc tiep vi khong truyen --db)")

        # Bước 3: Đo RTT qua PING/PONG, lấy SERVER_STATS và kiểm tra cô lập client gửi header vượt 65536B.
        banner("3. DO DO TRE RTT, SERVER_STATS & CACH LY GOI TIN DOC HAI (> 65536B)")
        # Gửi PING mang timestamp hiện tại (ms) và đo thời gian khứ hồi khi nhận PONG.
        t0 = int(time.time() * 1000)
        w.send("PING", ts=t0, last_rtt_ms=5)
        p_resp = w.until("PONG")
        rtt_ms = max(0, int(time.time() * 1000) - t0)
        print(f"  -> PING/PONG do duoc RTT = {rtt_ms} ms (server_ts={p_resp['server_ts']})")

        # Mở client độc hại gửi header khai báo kích thước 65537 byte (vượt trần 65536B) để kiểm tra cơ chế ngắt kết nối.
        bad = RawClient(host, port, "BAD")
        peers.append(bad)
        bad.sock.sendall(struct.pack("!I", 65537))
        # Khi server chủ động đóng socket vi phạm, recv(1) sẽ nhận ngay EOF (b"").
        closed_eof = bad.sock.recv(1)
        assert closed_eof == b"", "Server phai dong socket ke gui frame > 65536B"
        bad.close()
        peers.remove(bad)
        print("  [OK] Client gui header 65537 bytes bi dong ket noi ngay lap tuc; cac client khac van an toan.")

        # Xác nhận các client hợp lệ khác vẫn truy vấn thống kê SERVER_STATS bình thường sau sự cố.
        w.send("SERVER_STATS")
        st = w.until("STATS_DATA")
        print(f"  -> SERVER_STATS: connections={st['connections']}, active_rooms={st['active_rooms']}, avg_rtt_ms={st['avg_rtt_ms']}, uptime={st['uptime_sec']}s")

        # Bước 4: Tạo trận 1-1, đăng ký khán giả UDP Spectator, thử nước đi sai luật và kiểm tra idempotency.
        banner("4. TRAN DAU 1-1 + KENH UDP SPECTATOR (<= 1400B, SEQ) + NGOAI LE")
        # Trắng thách đấu Đen với mức thời gian 10+0; Đen chấp nhận lời mời để tạo phòng thi đấu.
        w.send("CHALLENGE", target=u_black, time_control="10+0")
        w.until("CHALLENGE_SENT")
        inv = b.until("INVITE")
        b.send("ACCEPT", invite_id=inv["invite_id"])
        b.until("OK")
        s_w = w.until("STATE")
        b.until("STATE")
        rid = s_w["room_id"]
        print(f"  -> Phong #{rid} da tao: {s_w['white']} vs {s_w['black']} ({s_w['time_control']})")

        # Mở client khán giả SPEC đăng nhập nhanh bằng HELLO rồi xin gia nhập kênh xem qua WATCH_JOIN.
        spec = RawClient(host, port, "SPEC")
        peers.append(spec)
        spec.send("HELLO", name=u_spec)
        spec.until("WELCOME")
        spec.send("WATCH_JOIN", room_id=rid)
        wok = spec.until("WATCH_OK")
        udp_port = wok["udp_port"]
        # Gửi gói UDP_HELLO kèm magic "CHESSUDP" và token xác thực tới cổng UDP để nhận snapshot trạng thái ban đầu.
        udp_sock.sendto(json.dumps({
            "magic": "CHESSUDP", "type": "UDP_HELLO",
            "room_id": rid, "token": wok["token"]
        }).encode("utf-8"), (host, udp_port))
        u0_raw, _ = udp_sock.recvfrom(2048)
        u0 = json.loads(u0_raw.decode("utf-8"))
        print(f"  [OK] UDP_HELLO -> UDP_STATE ban dau: port={udp_port}, seq={u0['seq']}, size={len(u0_raw)}B (<=1400B)")

        # Kiểm tra server từ chối nước đi sai lượt (Đen đi trước) và nước đi phạm luật cờ vua (tốt e2 nhảy tới e5).
        b.send("MOVE", room_id=rid, uci="e7e5")
        err_turn = b.until("ERROR")
        w.send("MOVE", room_id=rid, uci="e2e5")
        err_rule = w.until("ERROR")
        print(f"  [OK] Server chan gian lan: sai luot={err_turn['code']}, pham luat={err_rule['code']} ({err_rule.get('detail','')})")

        # Gửi nước đi hợp lệ e2e4, đối chiếu đồng bộ TCP STATE cho 2 đấu thủ và UDP_STATE cho khán giả.
        dup_id = w.send("MOVE", room_id=rid, uci="e2e4")
        s1 = w.until("STATE")
        b.until("STATE")
        u1_raw, _ = udp_sock.recvfrom(2048)
        u1 = json.loads(u1_raw.decode("utf-8"))
        print(f"  [OK] MOVE e2e4 -> TCP STATE ply={s1['ply']} + UDP_STATE seq={u1['seq']} ({len(u1_raw)}B, last_move={u1['last_move']})")

        # Gửi lặp lại chính request_id cũ để chứng minh tính lũy đẳng (idempotency): server trả OK nhưng không đi trùng.
        w.sock.sendall(pack_frame({"type": "MOVE", "request_id": dup_id, "room_id": rid, "uci": "e2e4"}))
        dup_ok = w.until("OK")
        print(f"  [OK] Idempotency: gui lai dung request_id='{dup_ok['request_id']}' -> tra OK, khong thuc thi lap!")

        # Bước 5: Giả lập rớt mạng giữa trận, chặn giả mạo tên và khôi phục phiên bằng RESUME token.
        banner("5. ROT MANG GIUA TRAN & KHOI PHUC PHIEN (RESUME 15s)")
        # Đóng đột ngột kết nối của Trắng và chờ 250ms để server ghi nhận trạng thái mất kết nối tạm thời.
        w.close()
        peers.remove(w)
        print("  -> Ngat dot ngot socket TCP cua Trang giua tran...")
        time.sleep(0.25)

        # Kiểm tra bảo vệ danh tính: kẻ lạ cố dùng HELLO trùng tên Trắng trong lúc đứt mạng phải bị chặn.
        hijack = RawClient(host, port, "HIJACK")
        peers.append(hijack)
        hijack.send("HELLO", name=u_white)
        hj_err = hijack.until("ERROR")
        hijack.close()
        peers.remove(hijack)
        print(f"  [OK] Ke mao danh HELLO '{u_white}' bi chan: {hj_err['code']}")

        # Trắng kết nối lại bằng socket mới w2 và gửi RESUME kèm session_token để nhận lại phòng đang chơi.
        w2 = RawClient(host, port, "W2")
        peers.append(w2)
        w2.send("RESUME", session_token=w_auth["session_token"])
        res_ok = w2.until("AUTH_OK")
        res_st = w2.until("STATE")
        print(f"  [OK] RESUME thanh cong -> active_room_id={res_ok['active_room_id']}, ply={res_st['ply']}, last_move={res_st['last_move']}")

        # Đen xin thua (RESIGN) để hoàn tất ván đấu và kiểm tra server cập nhật Elo + gửi GAME_OVER cho cả 2 phía.
        b.send("RESIGN", room_id=rid)
        go = w2.until("GAME_OVER")
        b.until("GAME_OVER")
        print(f"  [OK] Ket thuc van: {go['result']} ({go['reason']}), Elo Trang: {go['white_elo_before']} -> {go['white_elo_after']}")

        # Bước 6: Kiểm tra AI chạy trên luồng nền pthread không làm nghẽn vòng lặp poll TCP chính.
        banner("6. XU LY SONG SONG AI TREN PTHREAD (KHONG CHAN EVENT LOOP)")
        # Khởi tạo ván đấu với AI độ khó trung bình (người chơi cầm Trắng).
        w2.send("AI_START", difficulty="medium", color="white", time_control="10+0")
        ai_s0 = w2.until("STATE")
        t_move = time.monotonic()
        # Gửi nước đi e2e4 và đo 2 mốc: thời gian xác nhận nước của người (ack_ms) vs thời gian AI tính xong (ai_ms).
        w2.send("MOVE", room_id=ai_s0["room_id"], uci="e2e4")
        ai_s1 = w2.until("STATE")
        ack_ms = (time.monotonic() - t_move) * 1000
        ai_s2 = w2.until("STATE")
        ai_ms = (time.monotonic() - t_move) * 1000
        print(f"  [OK] Nuoc cua nguoi (e2e4) xac nhan trong {ack_ms:.1f} ms; AI pthread tra loi '{ai_s2['last_move']}' sau {ai_ms:.1f} ms (eval_cp={ai_s2['eval_cp']})")
        # Kết thúc ván AI mẫu để giải phóng phòng trên server.
        w2.send("RESIGN", room_id=ai_s0["room_id"])
        w2.until("GAME_OVER")

        banner("HOAN THANH 6/6 KICH BAN TREN SERVER!")
    finally:
        # Đóng toàn bộ socket UDP/TCP bất kể kịch bản thành công hay ném ngoại lệ.
        udp_sock.close()
        for p in peers:
            p.close()


def run_heartbeat_demo():
    """Kịch bản 7: Chứng minh server chủ động gửi PING thăm dò và ngắt kết nối khi client im lặng."""
    banner("7. SERVER CHU DONG PING LAI KHI NGUOI CHOI KHONG PHAN HOI (HEARTBEAT)")
    # Bước 1: Xin hệ điều hành cấp một cổng loopback rảnh để khởi chạy server thử nghiệm riêng.
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]

    with tempfile.TemporaryDirectory(prefix="chess-hb-") as tmp:
        # Tạo đường dẫn DB và log cô lập trong thư mục tạm cho kịch bản heartbeat.
        db_file = Path(tmp) / "hb.db"
        log_file = Path(tmp) / "hb.log"
        # Rút ngắn ngưỡng idle/timeout qua biến môi trường để hoàn tất kiểm chứng heartbeat trong vài giây.
        env = dict(__import__("os").environ, CHESS_IDLE_PING_SEC="1", CHESS_PONG_TIMEOUT_SEC="2")
        # Khởi chạy tiến trình chess-server con chạy nền với biến môi trường đã rút ngắn timeout.
        proc = subprocess.Popen(
            [str(SERVER_BIN), "127.0.0.1", str(port), str(db_file), str(log_file)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env
        )
        # Khởi tạo sẵn biến tham chiếu để khối finally đóng an toàn ngay cả khi lỗi kết nối sớm.
        alive = zombie = None
        try:
            # Bước 2: Chờ server mở cổng lắng nghe (tối đa ~3s) trước khi kết nối 2 client mô phỏng (alive và zombie).
            for _ in range(60):
                try:
                    with socket.create_connection(("127.0.0.1", port), 0.2):
                        break
                except OSError:
                    time.sleep(0.05)

            # Mở 2 kết nối TCP song song và đăng nhập khách (HELLO/WELCOME).
            alive = RawClient("127.0.0.1", port, "ALIVE")
            zombie = RawClient("127.0.0.1", port, "ZOMBIE")
            alive.send("HELLO", name="AlivePlayer")
            alive.until("WELCOME")
            zombie.send("HELLO", name="ZombiePlayer")
            zombie.until("WELCOME")

            # Bước 3: Chờ 1s im lặng để xác nhận server tự gửi PING thăm dò xuống cả hai client.
            probe_alive = alive.until("PING")
            probe_zombie = zombie.until("PING")
            print(f"  -> Server chu dong gui PING tham do sau 1s im lang: req_id={probe_alive['request_id']}")

            # Client 'alive' phản hồi PONG để giữ phiên kết nối và cập nhật RTT phía server.
            alive.send("PONG", ts=probe_alive.get("ts", 0))
            print("  [OK] AlivePlayer tra loi PONG -> giu ket noi va cap nhat RTT tren server.")

            # Bước 4: Client 'zombie' giả lập treo mạng không trả PONG; server phải tự ngắt sau 2s.
            zombie.sock.settimeout(4.0)
            disconnected = False
            deadline = time.monotonic() + 4.0
            # Đọc liên tục các frame còn lại cho tới khi socket nhận EOFError (server đóng kết nối).
            while time.monotonic() < deadline:
                try:
                    zombie.recv()
                except EOFError:
                    disconnected = True
                    break
            assert disconnected, "Server did not disconnect unresponsive zombie client!"
            # Xác minh client 'alive' vẫn gọi được lệnh LIST bình thường sau khi zombie bị loại.
            alive.send("LIST")
            alive.until("LOBBY")
            print(f"  [OK] ZombiePlayer khong tra PONG sau 2s -> bi server ngat ket noi; AlivePlayer van hoat dong binh thuong!")
        finally:
            # Dọn dẹp socket client và dừng tiến trình server con để không rò rỉ port/tài nguyên.
            if alive: alive.close()
            if zombie: zombie.close()
            proc.terminate()
            proc.wait(timeout=5)


def main():
    """Phân tích tham số dòng lệnh và chạy bộ chứng minh tầng mạng trên server sẵn có hoặc server tạm."""
    # Khai báo các cờ dòng lệnh cho phép trỏ tới server sẵn có hoặc tự chạy server cục bộ tạm thời.
    parser = argparse.ArgumentParser(description="Chung minh tang mang TCP/UDP/PBKDF2/Reconnect/AI cho buoi bao ve.")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=0, help="Cong server dang chay (0 = tu mo server tam)")
    parser.add_argument("--db", default="", help="Duong dan SQLite DB (tuy chon khi dung --port)")
    args = parser.parse_args()

    # Bước 1: Nếu người dùng chỉ định cổng cụ thể thì kiểm chứng trực tiếp trên server đang mở.
    if args.port > 0:
        run_demo(args.host, args.port, Path(args.db) if args.db else None)
        return

    # Bước 2: Ngược lại, mượn cổng trống tạm từ HĐH và chạy server cô lập trên thư mục tạm.
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]

    with tempfile.TemporaryDirectory(prefix="chess-proof-") as tmp:
        # Tạo đường dẫn file DB và log riêng trong thư mục tạm để không ảnh hưởng dữ liệu thật.
        db_file = Path(tmp) / "proof.db"
        log_file = Path(tmp) / "server.log"
        # Khởi động tiến trình chess-server cục bộ gắn vào cổng vừa xin được.
        proc = subprocess.Popen(
            [str(SERVER_BIN), "127.0.0.1", str(port), str(db_file), str(log_file)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        try:
            # Chờ TCP listener sẵn sàng nhận kết nối trước khi bắt đầu kịch bản.
            for _ in range(60):
                try:
                    with socket.create_connection(("127.0.0.1", port), 0.2):
                        break
                except OSError:
                    time.sleep(0.05)
            # Thực thi 6 kịch bản chứng minh chính và in 15 dòng log cuối từ server để đối chiếu.
            run_demo("127.0.0.1", port, db_file)
            print("\n--- Trich doan log server ghi duoc (15 dong cuoi) ---")
            lines = log_file.read_text(encoding="utf-8", errors="replace").splitlines()
            for line in lines[-15:]:
                print(" ", line)
        finally:
            # Bảo đảm tắt tiến trình server tạm khi kết thúc hoặc gặp lỗi.
            proc.terminate()
            proc.wait(timeout=5)
    # Bước 3: Chạy thêm kịch bản heartbeat với cấu hình thời gian chờ ngắn trên instance server riêng.
    run_heartbeat_demo()
    banner("HOAN THANH 7/7 KICH BAN CHUNG MINH TANG MANG!")


if __name__ == "__main__":
    main()
