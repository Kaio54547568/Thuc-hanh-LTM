#!/usr/bin/env python3
"""regression_astra.py - Bộ kiểm thử hồi quy P1/P2/P3 sau đợt audit ngày 27/12/2026.

Mục đích:
  Kiểm chứng 5 nhóm sửa lỗi quan trọng trên `chess-server` C:
    1. P1-1: Chống chạy trùng 2 server mở cùng tệp SQLite (`*.db.lock`).
    2. P1-2: Cập nhật Elo & kết quả ván nguyên tử (atomic transaction + rollback khi lỗi DB).
    3. P1-3/P1-4: Giải đấu Knockout (khôi phục trận chung kết khi `RESUME`, rollback DB lỗi, chặn `BUSY`).
    4. P2 Giao thức: Idempotency qua `RESUME`/`GAME_OVER`, khôi phục `PAUSE_OFFERED`, khán giả TCP nhận
       `GAME_OVER`, cách ly lịch sử ván theo `user_id`.
    5. P2 Luật cờ, AI, FEN, PGN: Hòa lặp lại 3 lần có ô en passant không ăn được, từ chối FEN sai/thế chết,
       đánh số nước PGN từ Custom FEN, hết giờ gặp Vua đơn độc → hòa, AI ở `halfmove=99` chọn `Qg7#`.

Vai trò trong kiến trúc CheckNet:
  - Đóng vai trò bộ kiểm thử hồi quy cấp hệ thống (black-box TCP + kiểm tra trực tiếp SQLite)
    tác động trực tiếp lên binary `build/chess-server` sau các bản vá ổn định giao thức và DB.
Luồng xử lý chính:
  - Mỗi hàm kiểm thử khởi chạy một tiến trình `chess-server` cô lập trên thư mục tạm và cặp cổng riêng.
  - Kết nối các client `Peer` qua giao thức TCP 4-byte length-prefixed JSON để mô phỏng ván đấu, giải đấu,
    ngắt kết nối/`RESUME`, chèn trigger SQLite gây lỗi nhân tạo và xác minh trạng thái cuối trong DB lẫn bản tin.

Người phụ trách: Đinh Ngọc Khánh & cả nhóm (Khánh, Việt, Lộc — kiểm thử hồi quy sau audit).
"""

from __future__ import annotations

import json
import os
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

# Đường dẫn thư mục gốc dự án CheckNet (tính từ vị trí file trong `tests/`).
ROOT = Path(__file__).resolve().parents[1]
# Đường dẫn tới binary máy chủ C cần kiểm thử hồi quy.
SERVER_BIN = ROOT / "build" / "chess-server"


def free_port_pair() -> int:
    """Tìm cặp cổng `(TCP, TCP + 1 UDP)` còn trống trên loopback `127.0.0.1`.

    Trả về:
        int: Số hiệu cổng TCP trống (đồng thời đảm bảo cổng `port + 1` cho UDP cũng chưa bị chiếm).
    """
    # Bước 1: Thử tối đa 100 lần xin cổng ephemeral từ hệ điều hành rồi kiểm tra cổng kế tiếp.
    for _ in range(100):
        s1 = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s1.bind(("127.0.0.1", 0))
        port = s1.getsockname()[1]
        s1.close()
        # Bỏ qua nếu cổng sát ngưỡng 65535 để tránh tràn số khi lấy `port + 1` cho UDP.
        if port >= 65534:
            continue
        # Bước 2: Thử bind socket UDP vào `port + 1` theo đúng quy ước cổng kép của `chess-server`.
        s2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s2.bind(("127.0.0.1", port + 1))
            s2.close()
            return port
        except OSError:
            # Cổng UDP `port + 1` đang bận, đóng socket thử và lặp lại.
            s2.close()
    raise RuntimeError("No free port pair")


class Peer:
    """Client TCP kiểm thử giao tiếp với `chess-server` theo framing 4-byte độ dài BE + JSON."""

    def __init__(self, port: int):
        """Mở kết nối TCP tới `127.0.0.1:port` và khởi tạo bộ đệm đọc dòng byte.

        Tham số:
            port (int): Cổng TCP mà tiến trình `chess-server` đang lắng nghe.
        """
        # Socket TCP kết nối tới server với timeout mặc định 5 giây cho mỗi thao tác mạng.
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5.0)
        self.sock.settimeout(5.0)
        # Bộ đệm tích lũy byte thô phục vụ tách khung bản tin 4-byte + payload JSON.
        self.buf = bytearray()
        # Bộ đếm tuần tự để tự sinh `request_id` duy nhất khi caller không truyền vào.
        self.seq = 0

    def send(self, msg_type: str, req_id: str | None = None, **fields) -> str:
        """Đóng gói và gửi một bản tin JSON kèm tiền tố độ dài 4-byte network byte order.

        Tham số:
            msg_type (str): Tên loại bản tin giao thức (vd: `HELLO`, `MOVE`, `RESIGN`).
            req_id (str | None): Mã định danh yêu cầu dùng cho kiểm tra idempotency; tự sinh nếu `None`.
            **fields: Các trường dữ liệu bổ sung đi kèm trong thân JSON.

        Trả về:
            str: Giá trị `request_id` đã gắn vào bản tin gửi đi.
        """
        # Bước 1: Tăng bộ đếm và xác định `request_id` cho bản tin.
        self.seq += 1
        rid = req_id or f"r-{self.seq}"
        # Bước 2: Tuần tự hóa JSON UTF-8 và gắn header độ dài 4-byte big-endian (`!I`).
        payload = json.dumps({"type": msg_type, "request_id": rid, **fields}).encode("utf-8")
        self.sock.sendall(struct.pack("!I", len(payload)) + payload)
        return rid

    def recv(self, timeout: float = 4.0) -> dict:
        """Đọc và giải mã đúng một khung bản tin JSON hoàn chỉnh từ bộ đệm TCP.

        Tham số:
            timeout (float): Thời gian chờ tối đa cho mỗi lần `recv()` trên socket.

        Trả về:
            dict: Đối tượng JSON đã giải mã của khung bản tin kế tiếp.
        """
        self.sock.settimeout(timeout)
        while True:
            # Bước 1: Nếu bộ đệm đã có đủ 4 byte đầu, giải nén độ dài `n` và kiểm tra đủ khung chưa.
            if len(self.buf) >= 4:
                n = struct.unpack("!I", self.buf[:4])[0]
                if len(self.buf) >= 4 + n:
                    # Cắt đúng payload `n` byte, xóa khung đã tiêu thụ khỏi `self.buf` và parse JSON.
                    body = bytes(self.buf[4 : 4 + n])
                    del self.buf[: 4 + n]
                    return json.loads(body.decode("utf-8"))
            # Bước 2: Chưa đủ byte cho một khung hoàn chỉnh, đọc thêm từ socket TCP.
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("Connection closed")
            self.buf.extend(chunk)

    def wait_for(self, wanted_types: set[str], timeout: float = 4.0) -> dict:
        """Đọc liên tiếp các bản tin cho tới khi gặp `type` thuộc `wanted_types` hoặc hết giờ.

        Tham số:
            wanted_types (set[str]): Tập các `type` bản tin cần chờ (vd: `{"STATE", "ERROR"}`).
            timeout (float): Tổng thời gian chờ tối đa tính bằng giây.

        Trả về:
            dict: Bản tin đầu tiên khớp `wanted_types` nhận được trước khi hết hạn.
        """
        # Bước 1: Tính mốc thời gian hết hạn tuyệt đối theo đồng hồ đơn điệu.
        deadline = time.monotonic() + timeout
        # Bước 2: Đọc lần lượt từng khung với phần thời gian còn lại cho tới khi khớp loại mong muốn.
        while time.monotonic() < deadline:
            ev = self.recv(max(0.2, deadline - time.monotonic()))
            if ev.get("type") in wanted_types:
                return ev
        raise TimeoutError(f"Timed out waiting for {wanted_types}")

    def close(self) -> None:
        """Đóng socket TCP an toàn, bỏ qua lỗi nếu socket đã đóng trước đó."""
        try:
            self.sock.close()
        except OSError:
            pass


def start_server(port: int, db_path: Path, extra_env: dict[str, str] | None = None) -> subprocess.Popen:
    """Khởi chạy `chess-server` tạm trên `127.0.0.1:port` và chờ cổng TCP sẵn sàng.

    Tham số:
        port (int): Cổng TCP chính cho server (server tự mở thêm UDP ở `port + 1`).
        db_path (Path): Đường dẫn tệp cơ sở dữ liệu SQLite tạm của ca kiểm thử.
        extra_env (dict[str, str] | None): Biến môi trường bổ sung truyền cho tiến trình con nếu có.

    Trả về:
        subprocess.Popen: Đối tượng tiến trình `chess-server` đã sẵn sàng nhận kết nối.
    """
    # Bước 1: Chuẩn bị biến môi trường và khởi chạy tiến trình `chess-server` ở chế độ nền.
    env = os.environ.copy()
    if extra_env:
        env.update(extra_env)
    proc = subprocess.Popen(
        [str(SERVER_BIN), "127.0.0.1", str(port), str(db_path)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=env,
    )
    # Bước 2: Thăm dò cổng TCP tối đa 5 giây cho tới khi server nhận kết nối hoặc thoát sớm kèm lỗi.
    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.15):
                return proc
        except OSError:
            # Nếu tiến trình đã thoát trước khi mở cổng, đọc stderr để báo nguyên nhân cụ thể.
            if proc.poll() is not None:
                err = proc.stderr.read().decode("utf-8", errors="replace")
                raise RuntimeError(f"Server failed to start: {err}")
            time.sleep(0.05)
    # Bước 3: Hết thời gian khởi động mà cổng vẫn chưa mở thì buộc dừng tiến trình.
    proc.kill()
    raise RuntimeError("Server startup timeout")


def stop_server(proc: subprocess.Popen) -> None:
    """Dừng tiến trình `chess-server` tạm (terminate trước, quá 3 giây thì kill).

    Tham số:
        proc (subprocess.Popen): Tiến trình server cần dọn dẹp sau khi chạy xong test.
    """
    # Chỉ gửi tín hiệu kết thúc nếu tiến trình vẫn đang chạy.
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            # Nếu không kịp thoát êm sau 3 giây thì ép dừng bằng `kill()`.
            proc.kill()
            proc.wait(timeout=2)


def test_p1_1_duplicate_launch():
    """P1-1: Đảm bảo khởi chạy trùng server cùng DB bị chặn và không làm hỏng ván đang đấu."""
    # Bước 1: Tạo thư mục tạm, cấp 2 cổng trống và bật server chính trên `p1` với tệp DB `dup.db`.
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "dup.db"
        p1 = free_port_pair()
        p2 = free_port_pair()
        srv = start_server(p1, dbp)
        try:
            # Bước 2: Kết nối 2 khách Alice và Bob rồi tạo một ván đấu đang diễn ra.
            a, b = Peer(p1), Peer(p1)
            a.send("HELLO", name="Alice"); a.wait_for({"WELCOME"})
            b.send("HELLO", name="Bob"); b.wait_for({"WELCOME"})
            a.send("CHALLENGE", target="Bob")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = a.wait_for({"STATE"})
            gid = st["room_id"]

            # Bước 3a: Khởi chạy trùng trên CÙNG cổng + CÙNG DB → phải thất bại ngay với mã thoát != 0.
            dup1 = subprocess.run([str(SERVER_BIN), "127.0.0.1", str(p1), str(dbp)], capture_output=True, timeout=5)
            assert dup1.returncode != 0, "Duplicate server (same port) should fail"

            # Bước 3b: Khởi chạy trùng trên KHÁC cổng + CÙNG DB (bảo vệ bằng lockfile `*.db.lock`).
            dup2 = subprocess.run([str(SERVER_BIN), "127.0.0.1", str(p2), str(dbp)], capture_output=True, timeout=5)
            assert dup2.returncode != 0, "Duplicate server (different port, same DB) should fail"

            # Bước 4: Xác nhận ván đang đấu vẫn có result='*' trong DB và đi nước tiếp theo bình thường.
            con = sqlite3.connect(str(dbp))
            row = con.execute("SELECT result, reason FROM games WHERE id=?", (gid,)).fetchone()
            con.close()
            assert row == ("*", ""), f"Game was corrupted by duplicate launch: {row}"

            # Trắng đi `e2e4` để chắc chắn server gốc vẫn phục vụ ván đấu trơn tru.
            a.send("MOVE", room_id=gid, uci="e2e4")
            st2 = a.wait_for({"STATE", "ERROR"})
            assert st2["type"] == "STATE" and st2["ply"] == 1, f"Move failed after dup launch: {st2}"
            a.close(); b.close()
        finally:
            stop_server(srv)


def test_p1_2_atomic_elo_settlement():
    """P1-2: Đảm bảo chốt kết quả ván + cập nhật Elo + lịch sử là giao dịch nguyên tử (rollback toàn bộ khi lỗi)."""
    # Bước 1: Khởi chạy server tạm với DB `elo.db` để kiểm chứng giao dịch tính điểm Elo.
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "elo.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            # Bước 2: Đăng ký 2 tài khoản xếp hạng `rankW` và `rankB`, sau đó ghép cặp đấu.
            a, b = Peer(port), Peer(port)
            a.send("REGISTER", username="rankW", password="password123")
            aw = a.wait_for({"AUTH_OK"})
            b.send("REGISTER", username="rankB", password="password123")
            bw = b.wait_for({"AUTH_OK"})
            a.send("CHALLENGE", target="rankB")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = a.wait_for({"STATE"})
            gid = st["room_id"]

            # Bước 3: Gây lỗi nhân tạo bằng SQLite TRIGGER khi ghi dòng `elo_history` của người chơi thứ 2.
            con = sqlite3.connect(str(dbp))
            con.execute(
                f"CREATE TRIGGER fail_second_elo BEFORE INSERT ON elo_history "
                f"WHEN NEW.user_id = {bw['user_id']} "
                f"BEGIN SELECT RAISE(ABORT, 'injected_second_elo_fail'); END;"
            )
            con.commit()

            # Khi Đen đầu hàng, server phải báo `STORAGE_ERROR` thay vì ghi nhận kết quả nửa vời.
            b.send("RESIGN", room_id=gid)
            err = b.wait_for({"ERROR", "GAME_OVER"})
            assert err["type"] == "ERROR" and err["code"] == "STORAGE_ERROR", f"Expected STORAGE_ERROR, got {err}"

            # Bước 4: Xác nhận SQLite đã rollback toàn bộ (không rò rỉ Elo/lịch sử/kết quả một phần).
            u_rows = con.execute("SELECT username, elo, wins, losses FROM users ORDER BY id").fetchall()
            h_cnt = con.execute("SELECT COUNT(*) FROM elo_history").fetchone()[0]
            g_row = con.execute("SELECT result FROM games WHERE id=?", (gid,)).fetchone()
            assert u_rows == [("rankW", 1200, 0, 0), ("rankB", 1200, 0, 0)], f"Partial Elo leak: {u_rows}"
            assert h_cnt == 0, f"Partial elo_history leak: {h_cnt}"
            assert g_row == ("*",), f"Game result committed despite Elo rollback: {g_row}"

            # Bước 5: Gỡ trigger lỗi và gửi lại `RESIGN` → commit nguyên tử thành công cả 2 dòng `elo_history`.
            con.execute("DROP TRIGGER fail_second_elo;")
            con.commit()
            b.send("RESIGN", room_id=gid)
            go = a.wait_for({"GAME_OVER"})
            assert go["white_elo_after"] == 1216 and go["black_elo_after"] == 1184, f"Bad GAME_OVER Elo: {go}"
            h_cnt2 = con.execute("SELECT COUNT(*) FROM elo_history").fetchone()[0]
            assert h_cnt2 == 2, f"Expected 2 elo_history rows, got {h_cnt2}"
            con.close()
            a.close(); b.close()
        finally:
            stop_server(srv)


def test_p1_3_and_p1_4_tournament_fixes():
    """P1-3/P1-4: Kiểm tra rollback khi bắt đầu giải lỗi DB, chính sách `BUSY` và mở trận chung kết sau `RESUME`."""
    # Bước 1: Khởi chạy server tạm với DB `tour.db` cho các kịch bản giải đấu Knockout.
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "tour.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            # --- Bước 2 (P1-4): Lỗi DB khi TOURNAMENT_START không được bịa ra người thắng/vô địch ---
            host = Peer(port)
            host.send("REGISTER", username="thost", password="password123")
            host.wait_for({"AUTH_OK"})
            host.send("TOURNAMENT_CREATE", name="FailCup", max_players=4, time_control="untimed", fill_ai=True)
            tstate = host.wait_for({"TOURNAMENT_STATE"})
            tid_fail = tstate["tournament_id"]
            host.send("TOURNAMENT_JOIN", tournament_id=tid_fail); host.wait_for({"OK"})

            # Kiểm tra chính sách bận: người đã đăng ký giải không được mở ván đấu AI (`BUSY`).
            host.send("AI_START", difficulty="easy", color="white")
            busy_ev = host.wait_for({"ERROR", "OK"})
            assert busy_ev["type"] == "ERROR" and busy_ev["code"] == "BUSY", f"Expected BUSY during tournament: {busy_ev}"

            # Cài trigger chặn chèn vào bảng `games` để mô phỏng lỗi DB lúc khai mạc giải.
            con = sqlite3.connect(str(dbp))
            con.execute("CREATE TRIGGER block_games BEFORE INSERT ON games BEGIN SELECT RAISE(ABORT, 'db_fail'); END;")
            con.commit()
            host.send("TOURNAMENT_START", tournament_id=tid_fail)
            res = host.wait_for({"ERROR", "OK"})
            assert res["type"] == "ERROR" and res["code"] == "STORAGE_ERROR", f"Expected STORAGE_ERROR on failed start: {res}"
            # Trạng thái giải trong DB phải giữ nguyên `waiting` và `winner_id = None`.
            db_status = con.execute("SELECT status, winner_id FROM tournaments WHERE id=?", (tid_fail,)).fetchone()
            assert db_status == ("waiting", None), f"Tournament status corrupted: {db_status}"
            # Dọn trigger lỗi và rời giải thử nghiệm trước khi sang kịch bản P1-3.
            con.execute("DROP TRIGGER block_games;")
            con.commit()
            host.send("TOURNAMENT_LEAVE", tournament_id=tid_fail); host.wait_for({"OK"})
            host.close()

            # --- Bước 3 (P1-3): Người chơi RESUME ở bán kết rồi thắng → phải mở trận Chung kết thật (game_id > 0) ---
            peers = []
            tokens = []
            # Đăng ký 4 người chơi thật `tpA..tpD` và lưu `session_token` phục vụ `RESUME`.
            for uname in ("tpA", "tpB", "tpC", "tpD"):
                p = Peer(port)
                p.send("REGISTER", username=uname, password="password123")
                ok = p.wait_for({"AUTH_OK"})
                peers.append(p)
                tokens.append(ok["session_token"])

            # Tạo giải 4 người không điền AI, cho cả 4 tham gia rồi bắt đầu giải.
            peers[0].send("TOURNAMENT_CREATE", name="RealCup", max_players=4, time_control="untimed", fill_ai=False)
            ts = peers[0].wait_for({"TOURNAMENT_STATE"})
            tid = ts["tournament_id"]
            for p in peers:
                p.send("TOURNAMENT_JOIN", tournament_id=tid)
                p.wait_for({"OK"})
            peers[0].send("TOURNAMENT_START", tournament_id=tid)
            peers[0].wait_for({"OK"})

            # Xác nhận trạng thái giải trong DB chuyển sang 'running' ngay sau START.
            st_db = con.execute("SELECT status FROM tournaments WHERE id=?", (tid,)).fetchone()
            assert st_db == ("running",), f"Tournament DB status mismatch: {st_db}"

            # Lấy `room_id` của hai trận bán kết A-D và B-C.
            st_a = peers[0].wait_for({"STATE"})
            st_b = peers[1].wait_for({"STATE"})
            g_ad = st_a["room_id"]
            g_bc = st_b["room_id"]

            # Bước 4: Người chơi A ngắt kết nối và `RESUME` trong cửa sổ grace 15s để kiểm tra khôi phục slot giải.
            peers[0].close()
            time.sleep(0.25)
            peers[0] = Peer(port)
            peers[0].send("RESUME", session_token=tokens[0])
            resumed = peers[0].wait_for({"AUTH_OK"})
            assert resumed["active_room_id"] == g_ad, f"Expected active_room_id={g_ad}, got {resumed}"
            peers[0].wait_for({"STATE"})

            # Bước 5: D đầu hàng A, C đầu hàng B → trận Chung kết A vs B phải mở với `game_id > 0`.
            peers[3].send("RESIGN", room_id=g_ad); peers[3].wait_for({"GAME_OVER"})
            peers[2].send("RESIGN", room_id=g_bc); peers[2].wait_for({"GAME_OVER"})

            final_st = peers[0].wait_for({"STATE"}, timeout=4.0)
            final_gid = final_st["room_id"]
            assert final_gid > 0 and final_gid not in (g_ad, g_bc), f"Final room did not open: {final_st}"
            assert {final_st["white"], final_st["black"]} == {"tpA", "tpB"}, f"Unexpected finalists: {final_st}"

            # Bước 6: Đi một nước thật (`e2e4`) trong trận Chung kết để chắc chắn phòng đấu hoạt động bình thường.
            mover = peers[0] if final_st["white"] == "tpA" else peers[1]
            mover.send("MOVE", room_id=final_gid, uci="e2e4")
            st_after = mover.wait_for({"STATE"})
            assert st_after["ply"] == 1, f"Final move failed: {st_after}"

            con.close()
            for p in peers:
                p.close()
        finally:
            stop_server(srv)


def test_p2_protocol_udp_offers_history():
    """P2 Giao thức: Cách ly lịch sử theo `user_id`, idempotency qua `RESUME`/`GAME_OVER`, khôi phục `PAUSE_OFFERED` và khán giả TCP."""
    # Bước 1: Khởi chạy server tạm với DB `proto.db` để kiểm thử các ca giao thức P2.
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "proto.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            # --- Bước 2: Cách ly lịch sử tài khoản: khách chơi trước, tài khoản mới trùng tên vẫn có 0 ván ---
            g1, g2 = Peer(port), Peer(port)
            g1.send("HELLO", name="sharedName"); g1.wait_for({"WELCOME"})
            g2.send("HELLO", name="oppGuest"); g2.wait_for({"WELCOME"})
            g1.send("CHALLENGE", target="oppGuest")
            inv = g2.wait_for({"INVITE"})
            g2.send("ACCEPT", invite_id=inv["invite_id"])
            gst = g1.wait_for({"STATE"})
            g1.send("RESIGN", room_id=gst["room_id"]); g1.wait_for({"GAME_OVER"})
            g1.close(); g2.close()
            time.sleep(0.15)

            # Đăng ký tài khoản chính thức mang đúng tên khách `sharedName` và truy vấn `HISTORY`.
            reg = Peer(port)
            reg.send("REGISTER", username="sharedName", password="password123")
            reg.wait_for({"AUTH_OK"})
            reg.send("HISTORY")
            hist = reg.wait_for({"HISTORY_DATA"})
            assert len(hist["games"]) == 0, f"New account inherited guest games: {hist['games']}"
            reg.close()

            # --- Bước 3: Idempotency qua RESUME & sau RESIGN + khôi phục PAUSE_OFFERED + khán giả TCP nhận GAME_OVER ---
            w, b, spec = Peer(port), Peer(port), Peer(port)
            w.send("REGISTER", username="idempW", password="password123"); wt = w.wait_for({"AUTH_OK"})["session_token"]
            b.send("REGISTER", username="idempB", password="password123"); bt = b.wait_for({"AUTH_OK"})["session_token"]
            spec.send("HELLO", name="specUser"); spec.wait_for({"WELCOME"})

            # Ghép cặp Trắng và Đen để lấy `room_id`.
            w.send("CHALLENGE", target="idempB")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = w.wait_for({"STATE"})
            gid = st["room_id"]

            # Bước 4: Khán giả tham gia qua TCP `WATCH_JOIN` (cố tình không gửi `UDP_HELLO`).
            spec.send("WATCH_JOIN", room_id=gid)
            wok = spec.wait_for({"WATCH_OK"})
            assert wok["state"]["paused"] is False and wok["state"]["terminal"] is False

            # Trắng đi `e2e4` với `request_id='move-1'`.
            w.send("MOVE", req_id="move-1", room_id=gid, uci="e2e4")
            w.wait_for({"STATE"})

            # Bước 5: Trắng ngắt kết nối rồi `RESUME` và gửi lại `MOVE 'move-1'` → phải trả `OK` thay vì `NOT_YOUR_TURN`.
            w.close(); time.sleep(0.2)
            w = Peer(port)
            w.send("RESUME", session_token=wt); w.wait_for({"AUTH_OK"}); w.wait_for({"STATE"})
            w.send("MOVE", req_id="move-1", room_id=gid, uci="e2e4")
            rep_m = w.wait_for({"OK", "ERROR"})
            assert rep_m["type"] == "OK", f"Idempotent MOVE after RESUME failed: {rep_m}"

            # Bước 6: Trắng xin tạm dừng, Đen ngắt kết nối rồi `RESUME` → phải khôi phục lại `PAUSE_OFFERED`.
            w.send("PAUSE_REQ", room_id=gid); w.wait_for({"OK"})
            b.wait_for({"PAUSE_OFFERED"})
            b.close(); time.sleep(0.2)
            b = Peer(port)
            b.send("RESUME", session_token=bt); b.wait_for({"AUTH_OK"})
            bst = b.wait_for({"STATE"})
            assert bst.get("pause_offer_from") == "white", f"Missing pause_offer_from on RESUME: {bst}"
            poff = b.wait_for({"PAUSE_OFFERED"})
            assert poff["room_id"] == gid

            # Bước 7: Trắng đầu hàng với `req_id='resign-1'` → khán giả TCP vẫn nhận `GAME_OVER` dù không bind UDP.
            w.send("RESIGN", req_id="resign-1", room_id=gid)
            w.wait_for({"GAME_OVER"})
            sgo = spec.wait_for({"GAME_OVER"})
            assert sgo["room_id"] == gid and sgo.get("spectator") is True, f"Spectator missed TCP GAME_OVER: {sgo}"

            # Bước 8: Trắng gửi lại `RESIGN 'resign-1'` sau khi phòng đã đóng → phải trả `OK` thay vì `NOT_IN_GAME`.
            w.send("RESIGN", req_id="resign-1", room_id=gid)
            rep_r = w.wait_for({"OK", "ERROR"})
            assert rep_r["type"] == "OK", f"Idempotent RESIGN after GAME_OVER failed: {rep_r}"

            w.close(); b.close(); spec.close()
        finally:
            stop_server(srv)


def test_p2_chess_rules_ai_fen_pgn():
    """P2 Luật cờ/AI/FEN/PGN: Kiểm tra FEN lỗi, hòa lặp 3 lần (EP ảo), PGN từ Custom FEN, hết giờ Vua đơn độc và AI `halfmove=99`."""
    # Bước 1: Khởi chạy server tạm với DB `chess_rules.db` và kết nối 2 khách `ruleW`, `ruleB`.
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "chess_rules.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            a, b = Peer(port), Peer(port)
            a.send("HELLO", name="ruleW"); a.wait_for({"WELCOME"})
            b.send("HELLO", name="ruleB"); b.wait_for({"WELCOME"})

            # Trường hợp 1: Từ chối Custom FEN đã ở trạng thái kết thúc ván (chiếu hết sẵn).
            a.send("CHALLENGE", target="ruleB", fen="7k/6Q1/5K2/8/8/8/8/8 b - - 0 32")
            err = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err["type"] == "ERROR" and err["code"] == "INVALID_FEN", f"Terminal FEN accepted: {err}"

            # Trường hợp 2: Từ chối FEN có ô en passant không hợp lệ (không có tốt đối phương vừa nhảy 2 ô).
            a.send("CHALLENGE", target="ruleB", fen="7k/8/8/8/8/8/2Pp4/7K w - d3 0 2")
            err_ep = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err_ep["type"] == "ERROR" and err_ep["code"] == "INVALID_FEN", f"Bad EP FEN accepted: {err_ep}"

            # Trường hợp 3: Từ chối FEN thế chết (chỉ còn 2 Vua và 2 Tượng cùng màu ô → bất khả chiếu hết).
            a.send("CHALLENGE", target="ruleB", fen="4k3/8/8/8/8/8/8/2B1K1B1 w - - 0 1")
            err_bb = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err_bb["type"] == "ERROR" and err_bb["code"] == "INVALID_FEN", f"Dead 2-bishop FEN accepted: {err_bb}"

            # Trường hợp 4: Hòa lặp lại 3 lần sau nước e2e4 (ô ep e3 không thể bắt hợp lệ nên khóa lặp bỏ qua ep).
            a.send("CHALLENGE", target="ruleB")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = a.wait_for({"STATE"}); gid = st["room_id"]
            # Xả STATE khởi đầu ở phía b để các nước sau không đọc nhầm khung cũ còn tồn trong buffer.
            b.wait_for({"STATE"})
            seq_moves = ["e2e4", "g8f6", "g1f3", "f6g8", "f3g1", "g8f6", "g1f3", "f6g8", "f3g1"]
            for idx, uci in enumerate(seq_moves):
                p = a if idx % 2 == 0 else b
                p.send("MOVE", room_id=gid, uci=uci)
                # Chờ đồng bộ STATE ở cả hai phía trước khi gửi nước kế tiếp để tránh lệch thứ tự trên loopback.
                a.wait_for({"STATE"})
                b.wait_for({"STATE"})
            go3 = a.wait_for({"GAME_OVER"})
            b.wait_for({"GAME_OVER"})
            assert go3["result"] == "1/2-1/2" and go3["reason"] == "threefold_repetition", f"3-fold missed on ply 9: {go3}"

            # Trường hợp 5: Xuất PGN từ Custom FEN giữ đúng số nước khởi đầu và ký hiệu '...' khi Đen đi trước.
            fen_b23 = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 23"
            a.send("CHALLENGE", target="ruleB", fen=fen_b23)
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = b.wait_for({"STATE"}); gid_pgn = st["room_id"]
            a.wait_for({"STATE"})
            # Đen đi `e7e5` rồi Trắng đầu hàng để kết thúc ván và xuất PGN đối chiếu.
            b.send("MOVE", room_id=gid_pgn, uci="e7e5")
            a.wait_for({"STATE"}); b.wait_for({"STATE"})
            a.send("RESIGN", room_id=gid_pgn)
            a.wait_for({"GAME_OVER"}); b.wait_for({"GAME_OVER"})
            a.send("EXPORT_PGN", game_id=gid_pgn)
            pgn = a.wait_for({"PGN_DATA"})["pgn"]
            assert "23... e5 0-1" in pgn, f"Bad custom-FEN PGN: {pgn!r}"

            # Trường hợp 6: Hết giờ gặp đối thủ chỉ còn Vua đơn độc → xử hòa (`timeout_insufficient_material`).
            fen_bk = "7k/8/8/8/8/8/4R3/4K3 w - - 0 42"
            a.send("CHALLENGE", target="ruleB", time_control="0+0", fen=fen_bk)
            # Xả phản hồi thách đấu `0+0` không hợp lệ trước khi dùng đồng hồ kiểm thử nhanh 1 giây (`sec:1`).
            a.wait_for({"ERROR", "CHALLENGE_SENT"})
            a.send("CHALLENGE", target="ruleB", time_control="sec:1", fen=fen_bk)
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            a.wait_for({"STATE"}); b.wait_for({"STATE"})
            # Chờ Trắng hết 1 giây; vì Đen chỉ còn Vua đơn độc nên phải xử hòa thay vì cho Đen thắng.
            go_to = a.wait_for({"GAME_OVER"}, timeout=4.0)
            b.wait_for({"GAME_OVER"}, timeout=4.0)
            assert go_to["result"] == "1/2-1/2" and go_to["reason"] == "timeout_insufficient_material", f"Bare king won on time: {go_to}"

            # Trường hợp 7: AI/HINT ở `halfmove=99` phải ưu tiên chiếu hết `Qg7#` (`g6g7`), không chọn hòa pat `f6e7`.
            fen_hm99 = "7k/8/5KQ1/8/8/8/8/8 w - - 99 23"
            a.send("AI_START", difficulty="medium", color="white", fen=fen_hm99)
            a.wait_for({"OK"})
            st_ai = a.wait_for({"STATE"})
            a.send("HINT", room_id=st_ai["room_id"])
            hint = a.wait_for({"HINT_RESULT"})
            assert hint["best_uci"] == "g6g7", f"AI chose {hint['best_uci']} instead of Qg7# at halfmove 99!"

            a.close(); b.close()
        finally:
            stop_server(srv)


def main() -> int:
    """Chạy tuần tự cả 5 bộ kiểm thử hồi quy Astra và trả về mã thoát 0 nếu đạt toàn bộ.

    Trả về:
        int: `0` khi mọi ca kiểm thử đều vượt qua.
    """
    # Bước 1: Liệt kê 5 bộ kiểm thử hồi quy theo đúng nhóm P1/P2 đã sửa sau audit.
    tests = [
        ("P1-1 Duplicate server launch DB isolation", test_p1_1_duplicate_launch),
        ("P1-2 Atomic Elo settlement & rollback", test_p1_2_atomic_elo_settlement),
        ("P1-3/P1-4 Tournament RESUME final, DB failure rollback, DB running & BUSY policy", test_p1_3_and_p1_4_tournament_fixes),
        ("P2 Protocol idempotency across RESUME/GAME_OVER, Pause restore, TCP Watcher GAME_OVER, History by user_id", test_p2_protocol_udp_offers_history),
        ("P2 Chess rules: 3-fold EP key, terminal/bad-EP/2-bishop FEN, PGN move num, bare-King timeout, AI halfmove=99 mate", test_p2_chess_rules_ai_fen_pgn),
    ]
    # Bước 2: Thực thi lần lượt từng hàm kiểm thử và in kết quả `[PASS]` ra stdout.
    for name, fn in tests:
        fn()
        print(f"  [PASS] {name}")
    print(f"\nALL {len(tests)}/{len(tests)} ASTRA REGRESSION SUITES PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
