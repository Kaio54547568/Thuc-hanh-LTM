"""
stress_test.py - Kiểm thử chịu tải đồng thời TCP + UDP và đo năng lực phần cứng máy chủ

Vai trò trong kiến trúc CheckNet:
  Công cụ kiểm thử hiệu năng và độ bền (benchmark/stress) cho máy chủ C
  (build/chess-server) dưới tải hỗn hợp: nhiều phòng PvP song song, khán giả
  nhận luồng UDP Spectator, giải đấu loại trực tiếp và client giả lập mạng WAN trễ cao.
Luồng xử lý chính:
  - Bước 1: Dựng server tạm và kết nối/đăng ký song song N client qua ThreadPoolExecutor.
  - Bước 2: Mở đồng thời nhiều phòng PvP và gắn khán giả UDP Spectator.
  - Bước 3: Chơi song song các nước khai cuộc, kiểm tra client độ trễ cao không chặn
            event loop và xác minh gói UDP_STATE <= 1400 byte có seq tăng đơn điệu.
  - Bước 4: Kết thúc PvP, hoàn tất giải đấu 4 người, đo RSS và kiểm tra toàn vẹn SQLite.
Người phụ trách: Đinh Ngọc Khánh (STT 17f Kiểm thử chịu tải 128 clients / stress 64).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import platform
import socket
import sqlite3
import struct
import subprocess
import tempfile
import time

# Đường dẫn thư mục gốc dự án CheckNet (đi ngược 1 cấp từ tests/stress_test.py).
ROOT = Path(__file__).resolve().parents[1]
# Đường dẫn tệp thực thi chess-server tùy theo hệ điều hành Windows hoặc POSIX.
SERVER = ROOT / 'build' / ('chess-server.exe' if os.name == 'nt' else 'chess-server')


def encode(message):
    """Đóng gói bản tin JSON thành khung TCP có tiền tố độ dài 4 byte (network byte order).

    Tham số:
        message (dict): Nội dung lệnh hoặc sự kiện cần gửi.
    Trả về:
        bytes: Dữ liệu khung hoàn chỉnh để gửi qua socket TCP.
    """
    # Chuyển dict sang chuỗi JSON tối giản (không khoảng trắng sau dấu phẩy/hai chấm).
    data = json.dumps(message, separators=(',', ':')).encode()
    # Ghép tiền tố độ dài 4 byte big-endian ('!I') trước payload JSON.
    return struct.pack('!I', len(data)) + data


def host_hardware_summary():
    """Thu thập thông số phần cứng môi trường chạy benchmark (OS, CPU, RAM, ulimit -n).

    Đọc /proc/meminfo và RLIMIT_NOFILE khi hệ điều hành hỗ trợ (Linux); trên hệ
    khác trả về None ở các trường không truy xuất được để báo cáo vẫn chạy sạch.

    Trả về:
        dict: Tóm tắt cấu hình máy phục vụ đối chiếu năng lực chịu tải.
    """
    # Số luồng CPU logic (fallback về 1 nếu os.cpu_count() trả về None).
    cpu_count = os.cpu_count() or 1
    ram_gb = None
    nofile = None
    try:
        # Phân tích dòng MemTotal (đơn vị KiB) từ /proc/meminfo trên Linux để đổi ra GiB.
        for line in Path('/proc/meminfo').read_text().splitlines():
            if line.startswith('MemTotal:'):
                ram_gb = int(line.split()[1]) / (1024 * 1024)
                break
    except OSError:
        # Trên Windows/macOS không có /proc/meminfo -> bỏ qua an toàn.
        pass
    try:
        import resource
        # Đọc giới hạn số file descriptor tối đa (soft limit) để đánh giá trần socket mở đồng thời.
        nofile = resource.getrlimit(resource.RLIMIT_NOFILE)[0]
    except Exception:
        # Module resource chỉ khả dụng trên POSIX -> giữ None trên Windows.
        pass
    return {
        'os': f'{platform.system()} {platform.release()} ({platform.machine()})',
        'cpu_cores': cpu_count,
        'ram_gb': round(ram_gb, 1) if ram_gb is not None else None,
        'ulimit_nofile': nofile,
    }


def process_rss_mb(pid):
    """Đọc mức bộ nhớ vật lý đang chiếm (VmRSS) của tiến trình server trên Linux.

    Tham số:
        pid (int): Mã tiến trình của chess-server.
    Trả về:
        float | None: Dung lượng RSS theo MB, hoặc None nếu không có /proc/<pid>/status.
    """
    try:
        # Tìm dòng VmRSS (đơn vị KiB) trong /proc/<pid>/status và chia 1024 để ra MB.
        for line in Path(f'/proc/{pid}/status').read_text().splitlines():
            if line.startswith('VmRSS:'):
                return int(line.split()[1]) / 1024.0
    except OSError:
        # Không tồn tại procfs trên Windows -> trả về None.
        pass
    return None


class Peer:
    """Client TCP gọn nhẹ phục vụ sinh tải đồng thời trong stress test."""

    def __init__(self, port):
        """Thiết lập kết nối TCP tới server cục bộ với timeout 10 giây khi chịu tải cao.

        Tham số:
            port (int): Cổng TCP của chess-server.
        """
        # Socket TCP kết nối tới 127.0.0.1 với timeout 10s tránh nghẽn giả khi nhiều luồng gửi cùng lúc.
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.sock.settimeout(10)
        # Bộ đếm request_id nội bộ cho từng client.
        self.seq = 0

    def send(self, kind, **fields):
        """Gửi một lệnh TCP kèm request_id dạng 's-<seq>'.

        Tham số:
            kind (str): Loại bản tin giao thức.
            **fields: Các trường dữ liệu bổ sung.
        Trả về:
            str: Giá trị request_id đã gửi.
        """
        # Tăng số thứ tự và đóng gói bản tin theo chuẩn prefix 4 byte.
        self.seq += 1
        req = dict(type=kind, request_id=f's-{self.seq}', **fields)
        self.sock.sendall(encode(req))
        return req['request_id']

    def exact(self, size):
        """Đọc đủ đúng số byte yêu cầu từ dòng byte TCP.

        Tham số:
            size (int): Số byte cần đọc.
        Trả về:
            bytes: Khối byte hoàn chỉnh độ dài size.
        """
        chunks = bytearray()
        # Tích lũy vào bytearray để tránh chi phí ghép nối chuỗi bytes lặp đi lặp lại.
        while len(chunks) < size:
            part = self.sock.recv(size - len(chunks))
            if not part:
                raise EOFError('Connection closed')
            chunks.extend(part)
        return bytes(chunks)

    def receive(self):
        """Giải mã một khung JSON hoàn chỉnh (đọc header 4 byte trước rồi đọc payload).

        Trả về:
            dict: Bản tin JSON nhận từ server.
        """
        # Đọc 4 byte độ dài (big-endian) rồi đọc phần thân JSON đúng kích thước đó.
        size, = struct.unpack('!I', self.exact(4))
        return json.loads(self.exact(size))

    def until(self, kind, limit=300):
        """Chờ tối đa limit bản tin để thu đúng sự kiện có loại kind.

        Dùng giới hạn lớn (300) vì khi nhiều client cùng hoạt động, lượng thông
        báo quảng bá sảnh chờ (LOBBY) xen kẽ trước sự kiện đích sẽ tăng mạnh.

        Tham số:
            kind (str): Loại sự kiện mong đợi.
            limit (int): Số bản tin tối đa được phép bỏ qua.
        Trả về:
            dict: Bản tin khớp loại kind.
        """
        # Đọc tuần tự tối đa 'limit' khung cho đến khi gặp bản tin có type == kind.
        for _ in range(limit):
            ev = self.receive()
            if ev['type'] == kind:
                return ev
        raise AssertionError(f'Did not receive {kind}')

    def close(self):
        """Đóng kết nối TCP của peer."""
        self.sock.close()


def run_stress(num_clients=64):
    """Chạy kịch bản kiểm thử chịu tải hỗn hợp TCP + UDP + giải đấu + slow-client.

    Tham số:
        num_clients (int): Tổng số client mục tiêu (giới hạn trong khoảng 24..120
                           để luôn chừa đủ slot dưới trần MAX_CLIENTS = 128).
    """
    # Ép số lượng client về dải an toàn [24, 120] để vừa đủ kịch bản hỗn hợp vừa dưới trần 128.
    num_clients = max(24, min(120, num_clients))
    # Bố trí nhóm client: các cặp PvP + khán giả UDP + 4 người đánh giải + 4 client độ trễ cao.
    num_tourney = 4
    num_delayed = 4
    num_spectators = max(4, min(16, num_clients // 4))
    pvp_pairs = max(4, (num_clients - num_tourney - num_delayed - num_spectators) // 2)
    pvp_count = pvp_pairs * 2
    # Tính mốc chỉ số bắt đầu của từng vai trò trong mảng peers.
    spec_start = pvp_count
    tourney_start = spec_start + num_spectators
    delayed_start = tourney_start + num_tourney
    total_clients = delayed_start + num_delayed

    # Xin cổng TCP trống từ OS trước khi khởi chạy chess-server.
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]

    with tempfile.TemporaryDirectory(prefix='chess-stress-') as folder:
        db_path = Path(folder) / 'stress.db'
        log = open(Path(folder) / 'server.log', 'w+')
        proc = subprocess.Popen([str(SERVER), '127.0.0.1', str(port), str(db_path)],
                                stdout=log, stderr=log)
        peers = []
        udp_socks = []
        try:
            # Thăm dò cổng TCP tối đa 3 giây tới khi server sẵn sàng nhận kết nối.
            for _ in range(60):
                try:
                    c = Peer(port)
                    c.close()
                    break
                except OSError:
                    time.sleep(0.05)
            else:
                raise AssertionError('Server did not start')

            # Mốc thời gian bắt đầu đo thông lượng và tổng số khung trao đổi trong phiên stress.
            t_bench_start = time.monotonic()
            total_frames = 0

            # Bước 1: Tạo đồng thời N client bằng thread pool (bao gồm nhóm giả lập độ trễ WAN cao).
            def connect_and_register(idx):
                """Kết nối, đăng ký tài khoản và đo RTT PING/PONG cho một client thứ idx.

                Tham số:
                    idx (int): Chỉ số client; từ delayed_start trở đi sẽ ngủ 120ms trước
                               khi xác thực nhằm giả lập slow-client/mạng WAN trễ cao.
                Trả về:
                    tuple: (Peer, username, bản tin AUTH_OK, độ trễ RTT thực đo theo ms).
                """
                p = Peer(port)
                uname = f'User_{idx:03d}'
                simulated_rtt = 180 if idx >= delayed_start else 8
                if idx >= delayed_start:
                    # Giả lập độ trễ mạng WAN 120ms trước khi gửi lệnh xác thực.
                    time.sleep(0.12)
                p.send('REGISTER', username=uname, password='password123')
                auth = p.until('AUTH_OK')
                # Đo thời gian khứ hồi (RTT) thực tế của cặp lệnh PING/PONG.
                t0 = time.monotonic()
                p.send('PING', ts=int(time.time() * 1000), last_rtt_ms=simulated_rtt)
                p.until('PONG')
                rtt_ms = (time.monotonic() - t0) * 1000.0
                return p, uname, auth, rtt_ms

            # Dùng tối đa 24 worker kết nối song song để tạo áp lực dồn dập vào poll()/accept().
            with ThreadPoolExecutor(max_workers=min(24, total_clients)) as pool:
                results = list(pool.map(connect_and_register, range(total_clients)))

            # Mỗi client trao đổi ít nhất 4 khung (REGISTER, AUTH_OK, PING, PONG).
            total_frames += total_clients * 4
            peers = [r[0] for r in results]
            # Sắp xếp RTT để tính trung bình và các phân vị p95, p99.
            rtts = sorted(r[3] for r in results)
            avg_rtt = sum(rtts) / len(rtts)
            p95 = rtts[min(len(rtts) - 1, int(len(rtts) * 0.95))]
            p99 = rtts[min(len(rtts) - 1, int(len(rtts) * 0.99))]
            # Ngưỡng an toàn: p95 RTT không được vượt quá 1 giây dưới tải đồng thời.
            assert p95 < 1000.0, f'RTT p95 too high: {p95:.1f}ms'

            # Truy vấn SERVER_STATS để xác nhận số kết nối thực tế và trần cấu hình của server.
            peers[0].send('SERVER_STATS')
            stats = peers[0].until('STATS_DATA')
            assert stats['connections'] == total_clients, stats
            max_clients_cap = stats.get('max_clients', 128)
            max_rooms_cap = stats.get('max_rooms', 64)

            # Bước 2: Mở đồng thời toàn bộ các cặp ván đấu PvP (mỗi cặp gồm 6 khung giao thức).
            room_ids = []
            for m in range(pvp_pairs):
                w = peers[m * 2]
                b = peers[m * 2 + 1]
                w.send('CHALLENGE', target=f'User_{m * 2 + 1:03d}', time_control='5+0')
                w.until('CHALLENGE_SENT')
                b.until('INVITE')
                b.send('ACCEPT')
                st = w.until('STATE')
                b.until('STATE')
                room_ids.append(st['room_id'])
                total_frames += 6

            # Bước 3: Gắn các khán giả UDP Spectator theo dõi vòng tròn các phòng đang đấu.
            for k in range(num_spectators):
                sp = peers[spec_start + k]
                rid = room_ids[k % len(room_ids)]
                sp.send('WATCH_JOIN', room_id=rid)
                wok = sp.until('WATCH_OK')
                usock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                usock.settimeout(3.0)
                # Gửi UDP_HELLO để server ghi nhận địa chỉ IP:port của socket khán giả.
                hello = json.dumps({
                    'magic': 'CHESSUDP', 'type': 'UDP_HELLO',
                    'room_id': rid, 'token': wok['token']
                }).encode()
                usock.sendto(hello, ('127.0.0.1', wok['udp_port']))
                raw, _ = usock.recvfrom(2048)
                # Mọi datagram phát ra phải <= 1400 byte nhằm tránh IP fragmentation.
                assert len(raw) <= 1400
                pkt = json.loads(raw.decode())
                assert pkt['magic'] == 'CHESSUDP' and pkt['type'] == 'UDP_STATE'
                udp_socks.append((usock, rid, wok['udp_port'], wok['token']))
                total_frames += 4

            # Bước 4: Đánh đồng thời 4 nửa nước khai cuộc trên mọi phòng PvP.
            opening = [('e2e4', 'e7e5'), ('g1f3', 'b8c6')]
            for wm, bm in opening:
                for m in range(pvp_pairs):
                    rid = room_ids[m]
                    # Trắng đi nước wm -> cả Trắng và Đen đều phải nhận STATE cập nhật.
                    peers[m * 2].send('MOVE', room_id=rid, uci=wm)
                    assert peers[m * 2].until('STATE')['last_move'] == wm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == wm
                    # Đen đáp trả nước bm -> cả hai phía tiếp tục nhận STATE đồng bộ.
                    peers[m * 2 + 1].send('MOVE', room_id=rid, uci=bm)
                    assert peers[m * 2].until('STATE')['last_move'] == bm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == bm
                    total_frames += 6

            # Đảm bảo các client độ trễ cao (slow-client) vẫn phản hồi PING mà không làm nghẽn phòng PvP.
            for d_idx in range(delayed_start, total_clients):
                peers[d_idx].send('PING', ts=int(time.time() * 1000), last_rtt_ms=185)
                peers[d_idx].until('PONG')
                total_frames += 2

            # Xác minh khán giả UDP nhận liên tục các gói <= 1400 byte với số thứ tự seq tăng đơn điệu.
            for usock, _, _, _ in udp_socks:
                seen_seqs = []
                # Rút cạn hàng đợi datagram UDP của từng khán giả bằng timeout ngắn 250ms.
                while True:
                    usock.settimeout(0.25)
                    try:
                        raw, _ = usock.recvfrom(2048)
                        assert len(raw) <= 1400
                        pkt = json.loads(raw.decode())
                        seen_seqs.append(pkt['seq'])
                    except socket.timeout:
                        break
                assert len(seen_seqs) >= 2 and seen_seqs == sorted(seen_seqs), seen_seqs

            # Lấy mẫu RAM vật lý đỉnh (RSS) của tiến trình server ngay sau pha tải nặng nhất.
            rss_peak_mb = process_rss_mb(proc.pid)

            # Bước 5: Kết thúc gọn gàng tất cả các trận PvP bằng lệnh đầu hàng từ phía Đen.
            for m in range(pvp_pairs):
                peers[m * 2 + 1].send('RESIGN', room_id=room_ids[m])
                peers[m * 2].until('GAME_OVER')
                peers[m * 2 + 1].until('GAME_OVER')
                total_frames += 3

            # Bước 6: Vận hành đồng thời một giải đấu loại trực tiếp 4 người (2 vòng).
            peers[tourney_start].send('TOURNAMENT_CREATE', name='StressCup', max_players=4,
                                      time_control='untimed', fill_ai=False)
            t0_state = peers[tourney_start].until('TOURNAMENT_STATE')
            tid = t0_state['tournament_id']
            # Cho cả 4 người chơi đăng ký vào giải và bắt đầu vòng 1 (bán kết).
            for idx in range(tourney_start, tourney_start + 4):
                peers[idx].send('TOURNAMENT_JOIN', tournament_id=tid)
                peers[idx].until('OK')
            peers[tourney_start].send('TOURNAMENT_START', tournament_id=tid)
            peers[tourney_start].until('OK')

            r1 = peers[tourney_start].until('TOURNAMENT_STATE')
            assert r1['status'] == 'running' and r1['round'] == 1, r1
            # Người cầm Đen ở cả 2 cặp bán kết chủ động đầu hàng để chọn 2 người thắng vào chung kết.
            r1_games = {m['black']: m['game_id'] for m in r1['matches'] if m['round'] == 1}
            for idx in range(tourney_start, tourney_start + 4):
                uname = f'User_{idx:03d}'
                if uname in r1_games:
                    peers[idx].send('RESIGN', room_id=r1_games[uname])
                    peers[idx].until('GAME_OVER')

            # Chờ trạng thái giải đấu chuyển sang vòng 2 (trận chung kết).
            r2 = peers[tourney_start].until('TOURNAMENT_STATE')
            while r2['round'] != 2:
                r2 = peers[tourney_start].until('TOURNAMENT_STATE')
            final_match = [m for m in r2['matches'] if m['round'] == 2][0]
            # Tìm người cầm Đen trong trận chung kết để đầu hàng, xác nhận Trắng vô địch.
            loser_idx = next(idx for idx in range(tourney_start, tourney_start + 4)
                             if f'User_{idx:03d}' == final_match['black'])
            peers[loser_idx].send('RESIGN', room_id=final_match['game_id'])
            peers[loser_idx].until('GAME_OVER')

            # Chờ bản tin giải đấu hoàn tất (status == 'finished') và đối chiếu nhà vô địch.
            fin = peers[tourney_start].until('TOURNAMENT_STATE')
            while fin['status'] != 'finished':
                fin = peers[tourney_start].until('TOURNAMENT_STATE')
            assert fin['winner'] == final_match['white'], fin

            # Tính thông lượng khung hình/giây và thu thập cấu hình phần cứng thực tế.
            elapsed = max(0.001, time.monotonic() - t_bench_start)
            throughput = total_frames / elapsed
            hw = host_hardware_summary()

            # Xác minh toàn vẹn CSDL SQLite và trạng thái kết thúc giải đấu sau tải nặng.
            with sqlite3.connect(db_path) as db:
                assert db.execute('PRAGMA integrity_check').fetchone()[0] == 'ok'
                assert db.execute("SELECT status FROM tournaments WHERE id=?", (tid,)).fetchone()[0] == 'finished'

            print(f'PASS STRESS: {total_clients} concurrent clients '
                  f'({pvp_pairs} PvP rooms + {num_spectators} UDP spectators + 4 tournament + {num_delayed} high-latency)')
            print(f'  Latency & Throughput : avg RTT={avg_rtt:.1f}ms, p95={p95:.1f}ms, p99={p99:.1f}ms, '
                  f'~{throughput:.0f} frames/s ({elapsed:.2f}s)')
            rss_txt = f'{rss_peak_mb:.1f} MB' if rss_peak_mb is not None else 'n/a'
            ram_txt = f'{hw["ram_gb"]} GB' if hw['ram_gb'] is not None else 'n/a'
            print(f'  Hardware & Capacity  : {hw["os"]}, {hw["cpu_cores"]} cores, RAM={ram_txt}, '
                  f'ulimit -n={hw["ulimit_nofile"]}')
            print(f'  Server Limits        : MAX_CLIENTS={max_clients_cap}, MAX_ROOMS={max_rooms_cap}, '
                  f'Peak RSS={rss_txt} (~0.5 MB static Stream buffer/slot)')
        except BaseException:
            # Xuất server.log để kiểm tra nguyên nhân nếu benchmark bị lỗi hoặc timeout.
            log.flush(); log.seek(0); print(log.read())
            raise
        finally:
            # Đóng lần lượt toàn bộ socket UDP, socket TCP, tiến trình server và log tạm.
            for usock, _, _, _ in udp_socks:
                usock.close()
            for p in peers:
                try:
                    p.close()
                except OSError:
                    pass
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill(); proc.wait()
            log.close()


# Điểm khởi chạy CLI cho phép truyền số lượng client đồng thời qua tham số --clients.
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Stress & capacity benchmark for Chess Network Lab.')
    parser.add_argument('--clients', type=int, default=64, help='So client dong thoi (24..120, mac dinh 64)')
    args = parser.parse_args()
    run_stress(args.clients)
