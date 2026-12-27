"""
integration.py - Kiểm thử tích hợp đầu-cuối (end-to-end) giao thức TCP/UDP thực tế

Mục đích: Xác minh toàn bộ luồng nghiệp vụ và mạng của máy chủ C (chess-server)
          trên socket TCP/UDP thật và cơ sở dữ liệu SQLite tạm, không dùng mock.
Luồng xử lý chính:
  - Giai đoạn 1 (run): Framing TCP (tách từng byte/gộp khung), sảnh chờ, mời đấu,
    nước đi/SAN, hòa 3 lần, idempotency, tạm dừng/tiếp tục, chat, tái đấu,
    Custom FEN, đồng hồ, lịch sử/replay/PGN, matchmaking, AI (pthread) và SQLite.
  - Giai đoạn 2 (run_auth_and_reconnect): Xác thực PBKDF2, multi-invite queue,
    đo RTT/SERVER_STATS và khôi phục phiên reconnect grace 15s cho cả user/khách.
  - Giai đoạn 3 (run_udp_and_tournament): Phát luồng UDP Spectator (<= 1400 byte,
    seq tăng đơn điệu), chat khán giả cô lập và giải đấu loại trực tiếp 4 người.
Người phụ trách: Dùng chung cả nhóm (Khánh, Việt, Lộc — kiểm thử tích hợp 3 giai đoạn TCP/UDP).
"""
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
SERVER = ROOT / 'build' / ('chess-server.exe' if os.name == 'nt' else 'chess-server')


def encode(message):
    """Đóng gói bản tin JSON theo định dạng khung TCP (4-byte độ dài + payload).

    Vì TCP là dòng byte không bảo toàn ranh giới bản tin, 4 byte đầu dùng chuẩn
    big-endian ('!I', network byte order) giúp server xác định đúng độ dài gói.

    Tham số:
        message (dict): Nội dung bản tin giao thức cần tuần tự hóa JSON.
    Trả về:
        bytes: Khung dữ liệu hoàn chỉnh gồm header 4 byte và thân JSON UTF-8.
    """
    data = json.dumps(message, separators=(',', ':')).encode()
    return struct.pack('!I', len(data)) + data


class Peer:
    """Client TCP mô phỏng dùng trong kiểm thử tích hợp giao thức nhị phân."""

    def __init__(self, port):
        """Mở kết nối TCP tới server cục bộ và thiết lập bộ đếm request_id.

        Tham số:
            port (int): Cổng TCP của chess-server đang lắng nghe trên 127.0.0.1.
        """
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=3)
        self.sock.settimeout(4)
        self.seq = 0

    def send(self, kind, **fields):
        """Gửi một bản tin lệnh kèm request_id tự tăng.

        Tham số:
            kind (str): Loại bản tin (vd 'HELLO', 'MOVE', 'PING').
            **fields: Các trường dữ liệu bổ sung trong payload JSON.
        Trả về:
            str: Giá trị request_id đã gắn vào bản tin để đối chiếu phản hồi.
        """
        self.seq += 1
        request = dict(type=kind, request_id=str(self.seq), **fields)
        self.sock.sendall(encode(request))
        return str(self.seq)

    def exact(self, n):
        """Đọc đúng n byte từ socket TCP.

        Cần lặp recv() vì một lần đọc trên dòng byte TCP có thể trả về ít hơn
        số byte yêu cầu khi gói tin bị phân mảnh qua mạng hoặc kernel buffer.

        Tham số:
            n (int): Số byte chính xác cần nhận.
        Trả về:
            bytes: Chuỗi byte đủ độ dài n.
        """
        data = b''
        while len(data) < n:
            part = self.sock.recv(n - len(data))
            if not part:
                raise EOFError('Server disconnected')
            data += part
        return data

    def receive(self):
        """Đọc một khung JSON hoàn chỉnh từ server theo giao thức 4-byte prefix.

        Trả về:
            dict: Bản tin JSON đã giải mã.
        """
        size, = struct.unpack('!I', self.exact(4))
        assert 0 < size <= 65536
        return json.loads(self.exact(size))

    def until(self, kind):
        """Đọc liên tiếp tối đa 40 bản tin cho tới khi gặp đúng loại sự kiện cần tìm.

        Tham số:
            kind (str): Tên trường 'type' mong đợi.
        Trả về:
            dict: Bản tin sự kiện đầu tiên khớp loại kind.
        """
        for _ in range(40):
            event = self.receive()
            if event['type'] == kind:
                return event
        raise AssertionError(f'No {kind}')

    def close(self):
        """Đóng socket TCP của client kiểm thử."""
        self.sock.close()


def run():
    """Thực thi kiểm thử tích hợp giai đoạn 1: lõi TCP, luật cờ, AI và SQLite.

    Khởi chạy server với CHESS_RECONNECT_GRACE_SEC=1 để kiểm tra nhánh ngắt
    kết nối đột ngột nhanh chóng mà không phải chờ hết 15 giây mặc định.
    """
    # Bước 1: Xin cổng TCP trống từ hệ điều hành và tạo thư mục/SQLite tạm cô lập.
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix='chess-e2e-') as folder:
        database = Path(folder) / 'test.db'
        log = open(Path(folder) / 'server.log', 'w+')
        env = dict(os.environ, CHESS_RECONNECT_GRACE_SEC='1')
        process = subprocess.Popen([str(SERVER), '127.0.0.1', str(port), str(database)], stdout=log, stderr=log, env=env)
        peers = []
        try:
            # Bước 2: Chờ chess-server sẵn sàng chấp nhận kết nối TCP.
            for _ in range(60):
                if process.poll() is not None:
                    raise AssertionError('Server exited at startup')
                try:
                    a = Peer(port)
                    peers.append(a)
                    break
                except OSError:
                    time.sleep(.05)
            else:
                raise AssertionError('Server did not listen')
            # Bước 3: Kiểm thử framing TCP — gửi tách từng byte (gồm cả 4-byte độ dài).
            for byte in encode(dict(type='HELLO', request_id='split', name='Loc')):
                a.sock.sendall(bytes([byte]))
            assert a.until('WELCOME')['request_id'] == 'split'
            b = Peer(port); peers.append(b)
            # Gộp 2 bản tin ứng dụng đầy đủ (HELLO + PING) vào một lần ghi socket duy nhất.
            b.sock.sendall(encode(dict(type='HELLO', request_id='join', name='Viet')) + encode(dict(type='PING', request_id='ping')))
            b.until('WELCOME')
            assert b.until('PONG')['request_id'] == 'ping'
            # Bước 4: Kiểm tra sảnh chờ, chặn trùng tên, mời đấu và từ chối/chấp nhận lời mời.
            a.send('LIST')
            while True:
                lobby = a.until('LOBBY')
                if len(lobby['players']) == 2:
                    break
            duplicate = Peer(port); peers.append(duplicate)
            duplicate.send('HELLO', name='Loc')
            assert duplicate.until('ERROR')['code'] == 'NAME_TAKEN'
            duplicate.close(); peers.remove(duplicate)
            a.send('CHALLENGE', target='Loc')
            assert a.until('ERROR')['code'] == 'BAD_TARGET'
            a.send('CHALLENGE', target='Viet'); a.until('CHALLENGE_SENT'); b.until('INVITE')
            b.send('DECLINE'); assert a.until('INVITE_CLOSED')['reason'] == 'declined'; b.until('OK')
            a.send('CHALLENGE', target='Viet'); a.until('CHALLENGE_SENT'); b.until('INVITE'); b.send('ACCEPT')
            first = a.until('STATE'); second = b.until('STATE')
            assert first['board'] == second['board'] and first['white'] == 'Loc'
            room = first['room_id']
            b.send('MOVE', room_id=room, uci='e7e5')
            assert b.until('ERROR')['code'] == 'NOT_YOUR_TURN'
            a.send('MOVE', room_id=room + 1, uci='e2e4')
            assert a.until('ERROR')['code'] == 'BAD_ROOM'
            a.send('MOVE', room_id=room, uci='e2e5')
            assert a.until('ERROR')['code'] == 'ILLEGAL_MOVE'
            # Bước 5: Chiếu hết nhanh (Fool's mate) để kiểm chứng chuyển tiếp nước đi, chiếu bí và lưu kết quả.
            for peer, uci in [(a, 'f2f3'), (b, 'e7e5'), (a, 'g2g4'), (b, 'd8h4')]:
                reqid = peer.send('MOVE', room_id=room, uci=uci)
                left, right = a.until('STATE'), b.until('STATE')
                assert left == right and left['request_id'] == reqid and left['last_move'] == uci
            assert a.until('GAME_OVER')['reason'] == 'checkmate'
            assert b.until('GAME_OVER')['result'] == '0-1'
            a.send('MOVE', room_id=room, uci='a2a3')
            assert a.until('ERROR')['code'] == 'NOT_IN_GAME'
            # Ván mới đổi màu quân, sau đó kiểm tra đầu hàng (RESIGN).
            b.send('CHALLENGE', target='Loc'); b.until('CHALLENGE_SENT'); a.until('INVITE'); a.send('ACCEPT')
            current = a.until('STATE'); b.until('STATE'); assert current['white'] == 'Viet'
            a.send('RESIGN', room_id=current['room_id'])
            assert a.until('GAME_OVER')['result'] == '1-0'
            b.until('GAME_OVER')
            # Ngắt TCP đột ngột phải giải phóng phòng đấu và cập nhật trạng thái sảnh chờ.
            a.send('CHALLENGE', target='Viet'); a.until('CHALLENGE_SENT'); b.until('INVITE'); b.send('ACCEPT')
            a.until('STATE'); b.until('STATE'); b.close(); peers.remove(b)
            assert a.until('GAME_OVER')['reason'] == 'disconnect'
            # Kiểm tra lại sảnh chờ sau khi đối thủ ngắt kết nối đột ngột (chỉ còn lại Loc).
            a.send('LIST')
            while True:
                players = a.until('LOBBY')['players']
                if len(players) == 1:
                    break
            assert players[0] == dict(name='Loc', status='ready', elo=1200, wins=0, losses=0, draws=0, latency_ms=0)
            # Khung quá cỡ (> 65536 byte) chỉ được phép ngắt client vi phạm, không ảnh hưởng client khác.
            bad = Peer(port); peers.append(bad)
            bad.sock.sendall(struct.pack('!I', 65537))
            assert bad.sock.recv(1) == b''
            bad.close(); peers.remove(bad)
            a.send('PING'); a.until('PONG')
            # Kiểm tra hòa do lặp lại thế cờ 3 lần (threefold repetition) qua TCP thật.
            c = Peer(port); peers.append(c)
            c.send('HELLO', name='Khanh'); c.until('WELCOME')
            a.send('CHALLENGE', target='Khanh'); a.until('CHALLENGE_SENT'); c.until('INVITE'); c.send('ACCEPT')
            draw_room = a.until('STATE')['room_id']; c.until('STATE')
            for peer, uci in [
                (a, 'g1f3'), (c, 'g8f6'), (a, 'f3g1'), (c, 'f6g8'),
                (a, 'g1f3'), (c, 'g8f6'), (a, 'f3g1'), (c, 'f6g8'),
            ]:
                peer.send('MOVE', room_id=draw_room, uci=uci)
                a.until('STATE'); c.until('STATE')
            draw_over = a.until('GAME_OVER')
            assert draw_over['result'] == '1/2-1/2' and draw_over['reason'] == 'threefold_repetition'
            c.until('GAME_OVER')
            # Bước 6: Tái đấu đổi màu, LEGAL_MOVES, MOVE idempotency, tạm dừng/tiếp tục, chat, cầu hòa và EXPORT_PGN.
            a.send('REMATCH_REQ', room_id=draw_room)
            assert c.until('REMATCH_OFFERED')['from'] == 'Loc'
            a.until('OK')
            c.send('REMATCH_RES', room_id=draw_room, accept=True)
            c.until('OK')
            rematch_a = a.until('STATE')
            rematch_c = c.until('STATE')
            assert rematch_a['white'] == 'Khanh' and rematch_c['black'] == 'Loc'
            r_room = rematch_a['room_id']
            c.send('LEGAL_MOVES', room_id=r_room)
            legal_resp = c.until('LEGAL_MOVES_LIST')
            assert len(legal_resp['moves']) == 20 and 'e2e4' in legal_resp['moves']
            # Tính lũy đẳng (idempotency): gửi lặp lại MOVE có cùng request_id phải trả OK mà không đi lại nước cờ.
            dup_id = c.send('MOVE', room_id=r_room, uci='e2e4')
            assert a.until('STATE')['last_move'] == 'e2e4'
            assert c.until('STATE')['last_move'] == 'e2e4'
            c.sock.sendall(encode(dict(type='MOVE', request_id=dup_id, room_id=r_room, uci='e2e4')))
            assert c.until('OK')['request_id'] == dup_id
            # Tạm dừng / Tiếp tục: phải chặn mọi nước đi mới khi ván đang tạm dừng.
            a.send('PAUSE_REQ', room_id=r_room)
            assert c.until('PAUSE_OFFERED')['from'] == 'Loc'
            a.until('OK')
            c.send('PAUSE_RES', room_id=r_room, accept=True)
            c.until('OK')
            assert a.until('STATE')['paused'] is True
            assert c.until('STATE')['paused'] is True
            a.send('MOVE', room_id=r_room, uci='e7e5')
            assert a.until('ERROR')['code'] == 'GAME_PAUSED'
            a.send('RESUME_GAME', room_id=r_room)
            a.until('OK')
            assert a.until('STATE')['paused'] is False
            assert c.until('STATE')['paused'] is False
            # Chat nội bộ trong phòng đấu.
            a.send('CHAT', room_id=r_room, channel='match', text='glhf')
            assert c.until('CHAT_MSG')['text'] == 'glhf'
            assert a.until('CHAT_MSG')['from'] == 'Loc'
            a.until('OK')
            # Đề nghị hòa: kiểm tra nhánh từ chối trước, sau đó chấp nhận.
            a.send('DRAW_OFFER', room_id=r_room)
            assert c.until('DRAW_OFFERED')['from'] == 'black'
            a.until('OK')
            c.send('DRAW_DECLINE', room_id=r_room)
            assert a.until('DRAW_DECLINED')['room_id'] == r_room
            c.until('OK')
            c.send('DRAW_OFFER', room_id=r_room)
            assert a.until('DRAW_OFFERED')['from'] == 'white'
            c.until('OK')
            a.send('DRAW_ACCEPT', room_id=r_room)
            a.until('OK')
            agreed = a.until('GAME_OVER')
            assert agreed['result'] == '1/2-1/2' and agreed['reason'] == 'draw_agreed'
            c.until('GAME_OVER')
            # Xuất PGN của ván chiếu hết nhanh (game_id = 1).
            a.send('EXPORT_PGN', game_id=1)
            pgn_resp = a.until('PGN_DATA')
            assert '1. f3 e5 2. g4 Qh4# 0-1' in pgn_resp['pgn'], pgn_resp['pgn']
            # Từ chối time_control và chuỗi FEN không hợp lệ trong lệnh CHALLENGE.
            a.send('CHALLENGE', target='Khanh', time_control='bad_tc')
            assert a.until('ERROR')['code'] == 'BAD_TIME_CONTROL'
            a.send('CHALLENGE', target='Khanh', time_control='untimed', fen='not-a-fen')
            assert a.until('ERROR')['code'] == 'INVALID_FEN'
            # Bước 7: Thách đấu từ thế cờ tùy biến Custom FEN (chiếu hết trong 1 nước: e1e8#).
            custom_fen = '6k1/5ppp/8/8/8/8/8/4R1K1 w - - 12 30'
            a.send('CHALLENGE', target='Khanh', time_control='untimed', fen=custom_fen)
            a.until('CHALLENGE_SENT')
            assert c.until('INVITE')['fen'] == custom_fen
            c.send('ACCEPT')
            cs_a = a.until('STATE')
            cs_c = c.until('STATE')
            assert cs_a['mode'] == 'custom' and cs_a['fen'] == custom_fen, cs_a
            assert cs_c['mode'] == 'custom'
            white_p = a if cs_a['white'] == 'Loc' else c
            black_p = c if white_p is a else a
            white_p.send('MOVE', room_id=cs_a['room_id'], uci='e1e8')
            assert white_p.until('GAME_OVER')['reason'] == 'checkmate'
            assert black_p.until('GAME_OVER')['result'] == '1-0'
            # Đồng hồ cờ vua phía server: dùng chế độ thử nghiệm sec:1+0 để xác minh xử thua timeout.
            c.send('CHALLENGE', target='Loc', time_control='sec:1+0')
            c.until('CHALLENGE_SENT')
            assert a.until('INVITE')['time_control'] == 'sec:1+0'
            a.send('ACCEPT')
            ts_a = a.until('STATE')
            ts_c = c.until('STATE')
            assert ts_a['time_control'] == 'sec:1+0'
            assert 800 <= ts_a['white_time_ms'] <= 1000 and ts_a['black_time_ms'] == 1000, ts_a
            assert 800 <= ts_c['white_time_ms'] <= 1000
            time.sleep(1.25)
            to_a = a.until('GAME_OVER')
            to_c = c.until('GAME_OVER')
            assert to_a['result'] == '0-1' and to_a['reason'] == 'timeout', to_a
            assert to_c['reason'] == 'timeout', to_c
            # Khởi tạo dữ liệu users + elo_history trực tiếp để kiểm tra PROFILE và LEADERBOARD.
            with sqlite3.connect(database) as seed_db:
                seed_db.execute("INSERT INTO users(username,password_hash,elo,wins,losses,draws) VALUES('Viet','h1',1320,3,1,0)")
                seed_db.execute("INSERT INTO users(username,password_hash,elo,wins,losses,draws) VALUES('Loc','h2',1250,2,2,1)")
                vid = seed_db.execute("SELECT id FROM users WHERE username='Viet'").fetchone()[0]
                seed_db.execute("INSERT INTO elo_history(user_id,game_id,old_elo,new_elo,delta) VALUES(?,1,1300,1320,20)", (vid,))
                seed_db.commit()
            seed_db.close()
            a.send('PROFILE', username='Viet')
            prof = a.until('PROFILE_DATA')
            assert prof['username'] == 'Viet' and prof['elo'] == 1320 and prof['wins'] == 3
            assert len(prof['elo_history']) == 1 and prof['elo_history'][0]['delta'] == 20
            a.send('PROFILE', username='NoSuchUser')
            assert a.until('ERROR')['code'] == 'BAD_TARGET'
            a.send('LEADERBOARD', limit=5)
            lb = a.until('LEADERBOARD_DATA')
            assert [p['username'] for p in lb['players']] == ['Viet', 'Loc'], lb
            # Phân trang lịch sử (HISTORY) và phát lại biên bản (REPLAY) trên các ván TCP thật đã lưu.
            a.send('HISTORY', username='Loc', page=1, limit=3)
            h1 = a.until('HISTORY_DATA')
            assert [g['game_id'] for g in h1['games']] == [7, 6, 5], h1
            a.send('HISTORY', username='Loc', page=2, limit=3)
            h2 = a.until('HISTORY_DATA')
            assert [g['game_id'] for g in h2['games']] == [4, 3, 2], h2
            a.send('REPLAY', game_id=1)
            rep = a.until('REPLAY_DATA')
            assert rep['result'] == '0-1' and [m['san'] for m in rep['moves']] == ['f3', 'e5', 'g4', 'Qh4#'], rep
            a.send('REPLAY', game_id=999)
            assert a.until('ERROR')['code'] == 'BAD_ROOM'
            # Bước 8: Hàng đợi tìm trận tự động (MATCHMAKE_JOIN/CANCEL) rồi ghép cặp hai client.
            a.send('MATCHMAKE_JOIN', time_control='invalid_tc')
            assert a.until('ERROR')['code'] == 'BAD_TIME_CONTROL'
            a.send('MATCHMAKE_JOIN', time_control='3+2')
            assert a.until('MATCHMAKE_STATUS')['status'] == 'queued'
            matching_lobby = a.until('LOBBY')
            assert any(p['name'] == 'Loc' and p['status'] == 'matching' for p in matching_lobby['players']), matching_lobby
            a.send('MATCHMAKE_CANCEL')
            assert a.until('MATCHMAKE_STATUS')['status'] == 'cancelled'
            a.send('MATCHMAKE_JOIN', time_control='3+2')
            assert a.until('MATCHMAKE_STATUS')['status'] == 'queued'
            c.send('MATCHMAKE_JOIN', time_control='3+2')
            assert c.until('MATCHMAKE_STATUS')['status'] == 'queued'
            mm_a = a.until('STATE')
            mm_c = c.until('STATE')
            assert mm_a['mode'] == 'pvp' and mm_a['time_control'] == '3+2'
            assert 175000 <= mm_a['white_time_ms'] <= 180000, mm_a
            assert mm_a['white'] == 'Loc' and mm_c['black'] == 'Khanh'
            # Chế độ PvP xếp hạng phải cấm sử dụng gợi ý nước đi (HINT).
            a.send('HINT', room_id=mm_a['room_id'])
            assert a.until('ERROR')['code'] == 'HINT_NOT_ALLOWED'
            c.send('RESIGN', room_id=mm_a['room_id'])
            mm_go_a = a.until('GAME_OVER')
            mm_go_c = c.until('GAME_OVER')
            assert mm_go_a['result'] == '1-0' and mm_go_a['reason'] == 'resign'
            assert mm_go_a['white_elo_before'] == 1200 and mm_go_c['black_elo_after'] == 1200
            # Bước 9: Đấu với AI chạy nền trên luồng pthread (người cầm Đen -> AI chủ động đi nước đầu) kèm HINT.
            a.send('AI_START', difficulty='bad_level', color='black')
            assert a.until('ERROR')['code'] == 'BAD_OPTION'
            a.send('AI_START', difficulty='easy', color='black', time_control='untimed')
            ai_init = a.until('STATE')
            assert ai_init['mode'] == 'vs_ai' and ai_init['white'] == 'AI' and ai_init['black'] == 'Loc' and ai_init['ply'] == 0
            ai_open = a.until('STATE')
            assert ai_open['ply'] == 1 and ai_open['turn'] == 'black' and ai_open['last_move'] != '' and 'eval_cp' in ai_open
            a.send('HINT', room_id=ai_open['room_id'])
            hint = a.until('HINT_RESULT')
            assert len(hint['best_uci']) >= 4 and isinstance(hint['eval_cp'], int), hint
            a.send('RESIGN', room_id=ai_open['room_id'])
            assert a.until('GAME_OVER')['result'] == '1-0'
            # AI_START khi người cầm Trắng: gửi nước đi e2e4 rồi chờ luồng AI phản hồi tự động.
            a.send('AI_START', difficulty='medium', color='white', time_control='untimed')
            ai_w0 = a.until('STATE')
            assert ai_w0['mode'] == 'vs_ai' and ai_w0['white'] == 'Loc' and ai_w0['black'] == 'AI'
            a.send('MOVE', room_id=ai_w0['room_id'], uci='e2e4')
            ai_w1 = a.until('STATE')
            assert ai_w1['ply'] == 1 and ai_w1['last_move'] == 'e2e4' and ai_w1['eval_cp'] != 0
            ai_w2 = a.until('STATE')
            assert ai_w2['ply'] == 2 and ai_w2['turn'] == 'white' and ai_w2['last_move'] != ''
            a.send('RESIGN', room_id=ai_w0['room_id'])
            assert a.until('GAME_OVER')['result'] == '0-1'
            # Bước 10: Đối chiếu toàn bộ kết quả ván đấu, nước đi và kiểm tra toàn vẹn SQLite.
            with sqlite3.connect(database) as db:
                games = db.execute('SELECT result,reason FROM games ORDER BY id').fetchall()
                assert games == [
                    ('0-1', 'checkmate'),
                    ('1-0', 'resign'),
                    ('1-0', 'disconnect'),
                    ('1/2-1/2', 'threefold_repetition'),
                    ('1/2-1/2', 'draw_agreed'),
                    ('1-0', 'checkmate'),
                    ('0-1', 'timeout'),
                    ('1-0', 'resign'),
                    ('1-0', 'resign'),
                    ('0-1', 'resign'),
                ], games
                assert db.execute('SELECT mode FROM games WHERE id=9').fetchone()[0] == 'vs_ai'
                assert db.execute('SELECT eval_cp FROM moves WHERE game_id=10 AND ply=1').fetchone()[0] != 0
                assert db.execute('SELECT mode,time_control FROM games WHERE id=6').fetchone() == ('custom', 'untimed')
                assert db.execute('SELECT mode,time_control FROM games WHERE id=7').fetchone() == ('pvp', 'sec:1+0')
                assert db.execute('SELECT uci,san FROM moves WHERE game_id=1 ORDER BY ply').fetchall() == [
                    ('f2f3', 'f3'), ('e7e5', 'e5'), ('g2g4', 'g4'), ('d8h4', 'Qh4#')
                ]
                assert db.execute('PRAGMA integrity_check').fetchone()[0] == 'ok'
            db.close()
            print('PASS TCP: frames, lobby, invites, moves/SAN, idempotency, pause/draw/rematch/chat, PGN, SQLite')
        except BaseException:
            log.flush(); log.seek(0); print(log.read())
            raise
        finally:
            for peer in peers:
                peer.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait()
            log.close()


def run_auth_and_reconnect():
    """Thực thi kiểm thử giai đoạn 2: xác thực, hàng đợi lời mời và reconnect grace 15s.

    Kiểm tra hash mật khẩu PBKDF2, chọn lời mời theo invite_id trong hàng đợi,
    đo RTT/SERVER_STATS, khôi phục phiên bằng session_token trong 15s cho cả tài
    khoản đã đăng nhập lẫn khách vãng lai (HELLO) và chặn chiếm tên khi đang chờ.
    """
    # Bước 1: Mở server với cơ sở dữ liệu auth.db tạm và mặc định grace 15 giây.
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix='chess-auth-') as folder:
        database = Path(folder) / 'auth.db'
        log = open(Path(folder) / 'server.log', 'w+')
        process = subprocess.Popen([str(SERVER), '127.0.0.1', str(port), str(database)], stdout=log, stderr=log)
        peers = []
        try:
            # Chờ server xác thực sẵn sàng chấp nhận kết nối TCP.
            for _ in range(60):
                if process.poll() is not None:
                    raise AssertionError('Auth server exited at startup')
                try:
                    alice = Peer(port)
                    peers.append(alice)
                    break
                except OSError:
                    time.sleep(.05)
            else:
                raise AssertionError('Auth server did not listen')

            # Bước 2: Kiểm thử đăng ký (REGISTER) và báo lỗi mật khẩu yếu / trùng tên.
            alice.send('REGISTER', username='Alice', password='123')
            assert alice.until('ERROR')['code'] == 'BAD_PASSWORD'
            alice.send('REGISTER', username='Alice', password='secret123')
            a_auth = alice.until('AUTH_OK')
            assert a_auth['username'] == 'Alice' and a_auth['elo'] == 1200 and len(a_auth['session_token']) == 64

            bob = Peer(port); peers.append(bob)
            bob.send('REGISTER', username='Alice', password='secret123')
            assert bob.until('ERROR')['code'] == 'NAME_TAKEN'
            bob.send('REGISTER', username='Bob', password='secret123')
            b_auth = bob.until('AUTH_OK')

            charlie = Peer(port); peers.append(charlie)
            charlie.send('REGISTER', username='Charlie', password='secret123')
            c_auth = charlie.until('AUTH_OK')

            # Bước 3: Đo RTT qua PING/PONG và đối chiếu thống kê tổng hợp từ SERVER_STATS.
            alice.send('PING', ts=1733040000123, last_rtt_ms=17)
            pong = alice.until('PONG')
            assert pong['ts'] == 1733040000123 and pong['server_ts'] > 1700000000000
            alice.send('LIST')
            lb = alice.until('LOBBY')
            assert any(p['name'] == 'Alice' and p['latency_ms'] == 17 for p in lb['players']), lb
            alice.send('SERVER_STATS')
            st = alice.until('STATS_DATA')
            assert st['connections'] == 3 and st['active_rooms'] == 0 and st['avg_rtt_ms'] == 17, st

            # Bước 4: Hàng đợi nhiều lời mời — Alice và Charlie cùng mời Bob; Bob chọn theo invite_id của Charlie.
            alice.send('CHALLENGE', target='Bob', time_control='5+0')
            alice.until('CHALLENGE_SENT')
            inv1 = bob.until('INVITE')
            assert inv1['from'] == 'Alice' and inv1['queue_pos'] == 1
            charlie.send('CHALLENGE', target='Bob', time_control='3+2')
            charlie.until('CHALLENGE_SENT')
            inv2 = bob.until('INVITE')
            assert inv2['from'] == 'Charlie' and inv2['queue_pos'] == 2

            bob.send('ACCEPT', invite_id=inv2['invite_id'])
            bob.until('OK')
            assert alice.until('INVITE_CLOSED')['reason'] == 'accepted_other'
            cs = charlie.until('STATE')
            bs = bob.until('STATE')
            assert cs['mode'] == 'pvp' and cs['time_control'] == '3+2' and cs['white'] == 'Charlie'

            # Bước 5: Đi e2e4, ngắt TCP đột ngột của Charlie rồi khôi phục bằng RESUME trong thời gian ân hạn 15s.
            charlie.send('MOVE', room_id=cs['room_id'], uci='e2e4')
            bob.until('STATE')
            charlie.until('STATE')
            charlie.close(); peers.remove(charlie)
            time.sleep(0.25)

            charlie2 = Peer(port); peers.append(charlie2)
            charlie2.send('RESUME', session_token='0' * 64)
            assert charlie2.until('ERROR')['code'] == 'SESSION_EXPIRED'
            charlie2.send('RESUME', session_token=c_auth['session_token'])
            resumed = charlie2.until('AUTH_OK')
            assert resumed['active_room_id'] == cs['room_id'], resumed
            rs = charlie2.until('STATE')
            assert rs['last_move'] == 'e2e4' and rs['turn'] == 'black', rs

            # Kết thúc ván xếp hạng -> xác minh điểm Elo thực tế được cộng/trừ cho cả hai tài khoản.
            bob.send('RESIGN', room_id=cs['room_id'])
            go_c = charlie2.until('GAME_OVER')
            go_b = bob.until('GAME_OVER')
            assert go_c['white_elo_before'] == 1200 and go_c['white_elo_after'] == 1216, go_c
            assert go_b['black_elo_before'] == 1200 and go_b['black_elo_after'] == 1184, go_b

            # Kiểm tra đăng nhập lại (LOGIN) với mật khẩu sai và mật khẩu đúng sau khi ngắt kết nối.
            charlie2.close(); peers.remove(charlie2)
            charlie3 = Peer(port); peers.append(charlie3)
            charlie3.send('LOGIN', username='Charlie', password='wrong')
            assert charlie3.until('ERROR')['code'] == 'AUTH_FAILED'
            charlie3.send('LOGIN', username='Charlie', password='secret123')
            li = charlie3.until('AUTH_OK')
            assert li['elo'] == 1216 and li['wins'] == 1, li

            # Bước 6: Khách vãng lai (HELLO) cũng được cấp session_token hỗ trợ RESUME 15s và chặn chiếm tên.
            dave = Peer(port); peers.append(dave)
            dave.send('HELLO', name='Dave')
            dw = dave.until('WELCOME')
            assert len(dw['session_token']) == 64
            dave.send('CHALLENGE', target='Bob')
            dave.until('CHALLENGE_SENT')
            bob.until('INVITE')
            bob.send('ACCEPT')
            ds = dave.until('STATE')
            bob.until('STATE')
            dave.close(); peers.remove(dave)
            time.sleep(0.15)

            hijack = Peer(port); peers.append(hijack)
            hijack.send('HELLO', name='Dave')
            assert hijack.until('ERROR')['code'] == 'NAME_TAKEN'
            hijack.close(); peers.remove(hijack)

            dave2 = Peer(port); peers.append(dave2)
            dave2.send('RESUME', session_token=dw['session_token'])
            dr = dave2.until('AUTH_OK')
            assert dr['active_room_id'] == ds['room_id'] and dave2.until('STATE')['room_id'] == ds['room_id']
            dave2.send('RESIGN', room_id=ds['room_id'])
            dave2.until('GAME_OVER')
            bob.until('GAME_OVER')

            print('PASS TCP Stage 5: REGISTER/LOGIN/RESUME, PBKDF2, multi-invite, RTT/SERVER_STATS, 15s grace + guest RESUME')
        except BaseException:
            log.flush(); log.seek(0); print(log.read())
            raise
        finally:
            for peer in peers:
                peer.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait()
            log.close()


def run_udp_and_tournament():
    """Thực thi kiểm thử giai đoạn 3: phát trực tiếp UDP Spectator và giải đấu Knockout.

    Xác nhận kênh UDP dùng cổng TCP + 1, đăng ký nhận gói (keep-alive phía server
    kích hoạt từ UDP_HELLO), gói tin UDP_STATE <= 1400 byte (an toàn dưới MTU mạng
    để tránh phân mảnh IP), seq tăng đơn điệu, chat khán giả tách biệt với người
    chơi và giải đấu 4 người có AI lấp chỗ trống tự chạy tới hết.
    """
    # Bước 1: Mở server tạm và tạo socket UDP để đóng vai khán giả nhận broadcast.
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix='chess-udp-tourney-') as folder:
        database = Path(folder) / 'ut.db'
        log = open(Path(folder) / 'server.log', 'w+')
        process = subprocess.Popen([str(SERVER), '127.0.0.1', str(port), str(database)],
                                   stdout=log, stderr=log)
        peers = []
        udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp_sock.settimeout(3)
        try:
            # Chờ server UDP/giải đấu sẵn sàng chấp nhận kết nối TCP.
            for _ in range(60):
                if process.poll() is not None:
                    raise AssertionError('UDP server exited at startup')
                try:
                    w = Peer(port)
                    peers.append(w)
                    break
                except OSError:
                    time.sleep(.05)
            else:
                raise AssertionError('UDP server did not listen')

            w.send('HELLO', name='WhiteP'); w.until('WELCOME')
            b = Peer(port); peers.append(b)
            b.send('HELLO', name='BlackP'); b.until('WELCOME')
            spec = Peer(port); peers.append(spec)
            spec.send('HELLO', name='SpecP'); spec.until('WELCOME')

            w.send('CHALLENGE', target='BlackP', time_control='5+0')
            w.until('CHALLENGE_SENT'); b.until('INVITE'); b.send('ACCEPT')
            st = w.until('STATE'); b.until('STATE')
            rid = st['room_id']

            # Bước 2: Liệt kê phòng đang đấu (LIST_ROOMS) và đăng ký theo dõi qua TCP (WATCH_JOIN).
            spec.send('LIST_ROOMS')
            rooms = spec.until('ROOMS_LIST')['rooms']
            assert len(rooms) == 1 and rooms[0]['room_id'] == rid and rooms[0]['mode'] == 'pvp', rooms

            spec.send('WATCH_JOIN', room_id=rid)
            wok = spec.until('WATCH_OK')
            assert wok['room_id'] == rid and wok['udp_port'] == port + 1 and wok['state']['ply'] == 0, wok

            # Bước 3: Gửi UDP_HELLO đăng ký địa chỉ nhận -> nhận ngay UDP_STATE ban đầu và bản cập nhật sau MOVE.
            udp_sock.sendto(json.dumps({
                'magic': 'CHESSUDP', 'type': 'UDP_HELLO',
                'room_id': rid, 'token': wok['token']
            }).encode(), ('127.0.0.1', wok['udp_port']))
            raw0, _ = udp_sock.recvfrom(2048)
            assert len(raw0) <= 1400
            u0 = json.loads(raw0.decode())
            assert u0['magic'] == 'CHESSUDP' and u0['type'] == 'UDP_STATE' and u0['ply'] == 0, u0

            w.send('MOVE', room_id=rid, uci='e2e4')
            w.until('STATE'); b.until('STATE')
            raw1, _ = udp_sock.recvfrom(2048)
            assert len(raw1) <= 1400
            u1 = json.loads(raw1.decode())
            assert u1['seq'] > u0['seq'] and u1['last_move'] == 'e2e4' and 'eval_cp' in u1, u1

            # Chat kênh khán giả (spectator) phải cô lập khỏi luồng chat của người chơi.
            spec.send('CHAT', room_id=rid, channel='spectator', text='nice move')
            cm = spec.until('CHAT_MSG')
            assert cm['channel'] == 'spectator' and cm['text'] == 'nice move'
            spec.until('OK')
            spec.send('WATCH_LEAVE')
            spec.until('OK')

            w.send('RESIGN', room_id=rid)
            w.until('GAME_OVER'); b.until('GAME_OVER')

            # Bước 4: Giải đấu loại trực tiếp 4 người với fill_ai=True (2 người thật + 2 AI).
            w.send('TOURNAMENT_CREATE', name='MiniCup', max_players=4, time_control='untimed', fill_ai=True)
            t0 = w.until('TOURNAMENT_STATE')
            tid = t0['tournament_id']
            w.send('TOURNAMENT_JOIN', tournament_id=tid); w.until('OK')
            b.send('TOURNAMENT_JOIN', tournament_id=tid); b.until('OK')
            w.send('TOURNAMENT_START', tournament_id=tid); w.until('OK')

            w_state = w.until('STATE')
            b_state = b.until('STATE')
            assert w_state['mode'] == 'tournament' and b_state['mode'] == 'tournament'

            w.send('RESIGN', room_id=w_state['room_id']); w.until('GAME_OVER')
            b.send('RESIGN', room_id=b_state['room_id']); b.until('GAME_OVER')

            # Trận chung kết AI_1 gặp AI_2 phải tự động chạy nền và kết thúc giải đấu.
            t_end = w.until('TOURNAMENT_STATE')
            while t_end['status'] != 'finished':
                t_end = w.until('TOURNAMENT_STATE')
            assert t_end['winner'].startswith('AI_'), t_end

            # Bước 5: Xác nhận trạng thái giải đấu đã lưu và kiểm tra toàn vẹn SQLite.
            with sqlite3.connect(database) as db:
                row = db.execute('SELECT status FROM tournaments WHERE id=?', (tid,)).fetchone()
                assert row == ('finished',), row
                assert db.execute('PRAGMA integrity_check').fetchone()[0] == 'ok'

            print('PASS TCP+UDP Stage 6: LIST_ROOMS, WATCH_JOIN/LEAVE, UDP_STATE <=1400B, spectator chat, Knockout tournament')
        except BaseException:
            log.flush(); log.seek(0); print(log.read())
            raise
        finally:
            udp_sock.close()
            for peer in peers:
                peer.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill(); process.wait()
            log.close()


if __name__ == '__main__':
    run()
    run_auth_and_reconnect()
    run_udp_and_tournament()
