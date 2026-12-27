#!/usr/bin/env python3
"""
demo_network_proof.py - Công cụ trình diễn & chứng minh tầng mạng cho buổi bảo vệ BTL.

Mục đích:
  Kiểm chứng trực tiếp bằng raw socket TCP/UDP các cơ chế tầng mạng không hiện rõ trên GUI:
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

ROOT = Path(__file__).resolve().parents[1]
SERVER_BIN = ROOT / "build" / ("chess-server.exe" if os.name == "nt" else "chess-server")


def pack_frame(msg: dict) -> bytes:
    """Đóng gói bản tin JSON thành khung nhị phân [4-byte uint32 Big-Endian][JSON UTF-8].

    Tham số:
      msg: Từ điển Python biểu diễn bản tin giao thức.

    Giá trị trả về:
      Chuỗi byte hoàn chỉnh sẵn sàng gửi qua TCP socket.
    """
    body = json.dumps(msg, separators=(",", ":")).encode("utf-8")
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
        self.tag = tag
        self.sock = socket.create_connection((host, port), timeout=4)
        self.sock.settimeout(4)
        self.seq = 0

    def send(self, kind: str, **fields) -> str:
        """Đóng gói và gửi một bản tin có request_id tăng dần duy nhất theo client.

        Tham số:
          kind: Tên loại bản tin giao thức (trường 'type').
          **fields: Các trường JSON bổ sung của bản tin.

        Giá trị trả về:
          Chuỗi request_id đã gắn vào bản tin.
        """
        self.seq += 1
        rid = f"{self.tag}-{self.seq}"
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
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise EOFError(f"[{self.tag}] Server dong ket noi")
            buf += chunk
        return buf

    def recv(self) -> dict:
        """Đọc một khung TCP hoàn chỉnh (header 4-byte BE + thân JSON) và giải mã thành dict.

        Giá trị trả về:
          Từ điển JSON tương ứng với bản tin vừa nhận.
        """
        (size,) = struct.unpack("!I", self._recv_exact(4))
        assert 0 < size <= 65536, f"Kich thuoc frame bat thuong: {size}"
        return json.loads(self._recv_exact(size).decode("utf-8"))

    def until(self, kind: str, limit: int = 40) -> dict:
        """Đọc lần lượt các sự kiện cho tới khi gặp đúng loại bản tin mong muốn.

        Tham số:
          kind: Giá trị trường 'type' cần chờ.
          limit: Số bản tin tối đa được phép đọc trước khi báo lỗi.

        Giá trị trả về:
          Bản tin dict đầu tiên khớp với kind.
        """
        for _ in range(limit):
            ev = self.recv()
            if ev.get("type") == kind:
                return ev
        raise AssertionError(f"[{self.tag}] Khong nhan duoc su kien {kind}")

    def close(self):
        """Đóng socket TCP an toàn, bỏ qua lỗi hệ điều hành nếu kết nối đã đứt."""
        try:
            self.sock.close()
        except OSError:
            pass


def banner(title: str):
    """In tiêu đề phân tách từng kịch bản chứng minh trên console.

    Tham số:
      title: Nội dung tiêu đề cần nhấn mạnh.
    """
    print(f"\n{'=' * 72}\n  {title}\n{'=' * 72}")


def run_demo(host: str, port: int, db_path: Path | None):
    """Thực thi tuần tự 6 kịch bản chứng minh tầng mạng TCP/UDP/PBKDF2/Resume/AI.

    Tham số:
      host: Địa chỉ server mục tiêu.
      port: Cổng TCP của server mục tiêu.
      db_path: Đường dẫn SQLite DB để kiểm tra password hash PBKDF2 (tùy chọn).
    """
    peers = []
    udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp_sock.settimeout(3)
    suffix = str(int(time.time()) % 10000)
    u_white = f"DemoW_{suffix}"
    u_black = f"DemoB_{suffix}"
    u_spec = f"DemoSpec_{suffix}"

    try:
        # Bước 1: Chứng minh TCP framing 4-byte Big-Endian, gửi tách từng byte và gộp gói trong 1 lần send().
        banner("1. TCP FRAMING 4-BYTE BIG-ENDIAN + SPLIT (1 BYTE) + COALESCED")
        w = RawClient(host, port, "W")
        peers.append(w)
        reg_msg = {"type": "REGISTER", "request_id": "split-reg", "username": u_white, "password": "secret123"}
        raw = pack_frame(reg_msg)
        hdr_hex = " ".join(f"{b:02X}" for b in raw[:4])
        print(f"  -> Header 4 byte (Big-Endian): [{hdr_hex}] = {len(raw) - 4} bytes JSON")
        print(f"  -> Gui tung 1 byte mot ({len(raw)} lan send()) de chung minh Stream ghep dung frame...")
        for b in raw:
            w.sock.sendall(bytes([b]))
        w_auth = w.until("AUTH_OK")
        print(f"  [OK] Server parse tron ven -> AUTH_OK user={w_auth['username']} elo={w_auth['elo']} token={w_auth['session_token'][:12]}...")

        b = RawClient(host, port, "B")
        peers.append(b)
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
            with sqlite3.connect(db_path) as conn:
                row = conn.execute("SELECT username, password_hash, elo FROM users WHERE username=?", (u_white,)).fetchone()
                print(f"  -> DB row: username={row[0]}, elo={row[2]}")
                print(f"  -> password_hash={row[1][:56]}... (khong luu plaintext!)")
                assert row[1] != "secret123" and len(row[1]) >= 40
        else:
            print("  (Bo qua doc file DB truc tiep vi khong truyen --db)")

        # Bước 3: Đo RTT qua PING/PONG, lấy SERVER_STATS và kiểm tra cô lập client gửi header vượt 65536B.
        banner("3. DO DO TRE RTT, SERVER_STATS & CACH LY GOI TIN DOC HAI (> 65536B)")
        t0 = int(time.time() * 1000)
        w.send("PING", ts=t0, last_rtt_ms=5)
        p_resp = w.until("PONG")
        rtt_ms = max(0, int(time.time() * 1000) - t0)
        print(f"  -> PING/PONG do duoc RTT = {rtt_ms} ms (server_ts={p_resp['server_ts']})")

        bad = RawClient(host, port, "BAD")
        peers.append(bad)
        bad.sock.sendall(struct.pack("!I", 65537))
        closed_eof = bad.sock.recv(1)
        assert closed_eof == b"", "Server phai dong socket ke gui frame > 65536B"
        bad.close()
        peers.remove(bad)
        print("  [OK] Client gui header 65537 bytes bi dong ket noi ngay lap tuc; cac client khac van an toan.")

        w.send("SERVER_STATS")
        st = w.until("STATS_DATA")
        print(f"  -> SERVER_STATS: connections={st['connections']}, active_rooms={st['active_rooms']}, avg_rtt_ms={st['avg_rtt_ms']}, uptime={st['uptime_sec']}s")

        # Bước 4: Tạo trận 1-1, đăng ký khán giả UDP Spectator, thử nước đi sai luật và kiểm tra idempotency.
        banner("4. TRAN DAU 1-1 + KENH UDP SPECTATOR (<= 1400B, SEQ) + NGOAI LE")
        w.send("CHALLENGE", target=u_black, time_control="10+0")
        w.until("CHALLENGE_SENT")
        inv = b.until("INVITE")
        b.send("ACCEPT", invite_id=inv["invite_id"])
        b.until("OK")
        s_w = w.until("STATE")
        b.until("STATE")
        rid = s_w["room_id"]
        print(f"  -> Phong #{rid} da tao: {s_w['white']} vs {s_w['black']} ({s_w['time_control']})")

        spec = RawClient(host, port, "SPEC")
        peers.append(spec)
        spec.send("HELLO", name=u_spec)
        spec.until("WELCOME")
        spec.send("WATCH_JOIN", room_id=rid)
        wok = spec.until("WATCH_OK")
        udp_port = wok["udp_port"]
        udp_sock.sendto(json.dumps({
            "magic": "CHESSUDP", "type": "UDP_HELLO",
            "room_id": rid, "token": wok["token"]
        }).encode("utf-8"), (host, udp_port))
        u0_raw, _ = udp_sock.recvfrom(2048)
        u0 = json.loads(u0_raw.decode("utf-8"))
        print(f"  [OK] UDP_HELLO -> UDP_STATE ban dau: port={udp_port}, seq={u0['seq']}, size={len(u0_raw)}B (<=1400B)")

        # Kiểm tra server từ chối nước đi sai lượt và nước đi phạm luật cờ vua.
        b.send("MOVE", room_id=rid, uci="e7e5")
        err_turn = b.until("ERROR")
        w.send("MOVE", room_id=rid, uci="e2e5")
        err_rule = w.until("ERROR")
        print(f"  [OK] Server chan gian lan: sai luot={err_turn['code']}, pham luat={err_rule['code']} ({err_rule.get('detail','')})")

        # Gửi nước đi hợp lệ kèm kiểm tra gửi trùng request_id (idempotency) không gây thực thi lặp.
        dup_id = w.send("MOVE", room_id=rid, uci="e2e4")
        s1 = w.until("STATE")
        b.until("STATE")
        u1_raw, _ = udp_sock.recvfrom(2048)
        u1 = json.loads(u1_raw.decode("utf-8"))
        print(f"  [OK] MOVE e2e4 -> TCP STATE ply={s1['ply']} + UDP_STATE seq={u1['seq']} ({len(u1_raw)}B, last_move={u1['last_move']})")

        w.sock.sendall(pack_frame({"type": "MOVE", "request_id": dup_id, "room_id": rid, "uci": "e2e4"}))
        dup_ok = w.until("OK")
        print(f"  [OK] Idempotency: gui lai dung request_id='{dup_ok['request_id']}' -> tra OK, khong thuc thi lap!")

        # Bước 5: Giả lập rớt mạng giữa trận, chặn giả mạo tên và khôi phục phiên bằng RESUME token.
        banner("5. ROT MANG GIUA TRAN & KHOI PHUC PHIEN (RESUME 15s)")
        w.close()
        peers.remove(w)
        print("  -> Ngat dot ngot socket TCP cua Trang giua tran...")
        time.sleep(0.25)

        hijack = RawClient(host, port, "HIJACK")
        peers.append(hijack)
        hijack.send("HELLO", name=u_white)
        hj_err = hijack.until("ERROR")
        hijack.close()
        peers.remove(hijack)
        print(f"  [OK] Ke mao danh HELLO '{u_white}' bi chan: {hj_err['code']}")

        w2 = RawClient(host, port, "W2")
        peers.append(w2)
        w2.send("RESUME", session_token=w_auth["session_token"])
        res_ok = w2.until("AUTH_OK")
        res_st = w2.until("STATE")
        print(f"  [OK] RESUME thanh cong -> active_room_id={res_ok['active_room_id']}, ply={res_st['ply']}, last_move={res_st['last_move']}")

        b.send("RESIGN", room_id=rid)
        go = w2.until("GAME_OVER")
        b.until("GAME_OVER")
        print(f"  [OK] Ket thuc van: {go['result']} ({go['reason']}), Elo Trang: {go['white_elo_before']} -> {go['white_elo_after']}")

        # Bước 6: Kiểm tra AI chạy trên luồng nền pthread không làm nghẽn vòng lặp poll TCP chính.
        banner("6. XU LY SONG SONG AI TREN PTHREAD (KHONG CHAN EVENT LOOP)")
        w2.send("AI_START", difficulty="medium", color="white", time_control="10+0")
        ai_s0 = w2.until("STATE")
        t_move = time.monotonic()
        w2.send("MOVE", room_id=ai_s0["room_id"], uci="e2e4")
        ai_s1 = w2.until("STATE")
        ack_ms = (time.monotonic() - t_move) * 1000
        ai_s2 = w2.until("STATE")
        ai_ms = (time.monotonic() - t_move) * 1000
        print(f"  [OK] Nuoc cua nguoi (e2e4) xac nhan trong {ack_ms:.1f} ms; AI pthread tra loi '{ai_s2['last_move']}' sau {ai_ms:.1f} ms (eval_cp={ai_s2['eval_cp']})")
        w2.send("RESIGN", room_id=ai_s0["room_id"])
        w2.until("GAME_OVER")

        banner("HOAN THANH 6/6 KICH BAN TREN SERVER!")
    finally:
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
        db_file = Path(tmp) / "hb.db"
        log_file = Path(tmp) / "hb.log"
        # Rút ngắn ngưỡng idle/timeout qua biến môi trường để hoàn tất kiểm chứng heartbeat trong vài giây.
        env = dict(__import__("os").environ, CHESS_IDLE_PING_SEC="1", CHESS_PONG_TIMEOUT_SEC="2")
        proc = subprocess.Popen(
            [str(SERVER_BIN), "127.0.0.1", str(port), str(db_file), str(log_file)],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env
        )
        alive = zombie = None
        try:
            # Bước 2: Chờ server mở cổng lắng nghe trước khi kết nối 2 client mô phỏng (alive và zombie).
            for _ in range(60):
                try:
                    with socket.create_connection(("127.0.0.1", port), 0.2):
                        break
                except OSError:
                    time.sleep(0.05)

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
            while time.monotonic() < deadline:
                try:
                    zombie.recv()
                except EOFError:
                    disconnected = True
                    break
            assert disconnected, "Server did not disconnect unresponsive zombie client!"
            alive.send("LIST")
            alive.until("LOBBY")
            print(f"  [OK] ZombiePlayer khong tra PONG sau 2s -> bi server ngat ket noi; AlivePlayer van hoat dong binh thuong!")
        finally:
            if alive: alive.close()
            if zombie: zombie.close()
            proc.terminate()
            proc.wait(timeout=5)


def main():
    """Phân tích tham số dòng lệnh và chạy bộ chứng minh tầng mạng trên server sẵn có hoặc server tạm."""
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
        db_file = Path(tmp) / "proof.db"
        log_file = Path(tmp) / "server.log"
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
            run_demo("127.0.0.1", port, db_file)
            print("\n--- Trich doan log server ghi duoc (15 dong cuoi) ---")
            lines = log_file.read_text(encoding="utf-8", errors="replace").splitlines()
            for line in lines[-15:]:
                print(" ", line)
        finally:
            proc.terminate()
            proc.wait(timeout=5)
    # Bước 3: Chạy thêm kịch bản heartbeat với cấu hình thời gian chờ ngắn trên instance server riêng.
    run_heartbeat_demo()
    banner("HOAN THANH 7/7 KICH BAN CHUNG MINH TANG MANG!")


if __name__ == "__main__":
    main()
