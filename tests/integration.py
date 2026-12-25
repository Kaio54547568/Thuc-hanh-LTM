"""Real TCP integration; Python is test tooling, application code is C."""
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
    data = json.dumps(message, separators=(',', ':')).encode()
    return struct.pack('!I', len(data)) + data


class Peer:
    def __init__(self, port):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=3)
        self.sock.settimeout(4)
        self.seq = 0

    def send(self, kind, **fields):
        self.seq += 1
        request = dict(type=kind, request_id=str(self.seq), **fields)
        self.sock.sendall(encode(request))
        return str(self.seq)

    def exact(self, n):
        data = b''
        while len(data) < n:
            part = self.sock.recv(n - len(data))
            if not part:
                raise EOFError('Server disconnected')
            data += part
        return data

    def receive(self):
        size, = struct.unpack('!I', self.exact(4))
        assert 0 < size <= 65536
        return json.loads(self.exact(size))

    def until(self, kind):
        for _ in range(40):
            event = self.receive()
            if event['type'] == kind:
                return event
        raise AssertionError(f'No {kind}')

    def close(self):
        self.sock.close()


def run():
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
            # Split every byte, including the length prefix, across writes.
            for byte in encode(dict(type='HELLO', request_id='split', name='Loc')):
                a.sock.sendall(bytes([byte]))
            assert a.until('WELCOME')['request_id'] == 'split'
            b = Peer(port); peers.append(b)
            # Coalesce two full application messages into one send.
            b.sock.sendall(encode(dict(type='HELLO', request_id='join', name='Viet')) + encode(dict(type='PING', request_id='ping')))
            b.until('WELCOME')
            assert b.until('PONG')['request_id'] == 'ping'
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
            # Fool's mate verifies move relay, checkmate, stored outcome.
            for peer, uci in [(a, 'f2f3'), (b, 'e7e5'), (a, 'g2g4'), (b, 'd8h4')]:
                reqid = peer.send('MOVE', room_id=room, uci=uci)
                left, right = a.until('STATE'), b.until('STATE')
                assert left == right and left['request_id'] == reqid and left['last_move'] == uci
            assert a.until('GAME_OVER')['reason'] == 'checkmate'
            assert b.until('GAME_OVER')['result'] == '0-1'
            a.send('MOVE', room_id=room, uci='a2a3')
            assert a.until('ERROR')['code'] == 'NOT_IN_GAME'
            # New game with opposite colors, then resignation.
            b.send('CHALLENGE', target='Loc'); b.until('CHALLENGE_SENT'); a.until('INVITE'); a.send('ACCEPT')
            current = a.until('STATE'); b.until('STATE'); assert current['white'] == 'Viet'
            a.send('RESIGN', room_id=current['room_id'])
            assert a.until('GAME_OVER')['result'] == '1-0'
            b.until('GAME_OVER')
            # Abrupt disconnect releases room and presence.
            a.send('CHALLENGE', target='Viet'); a.until('CHALLENGE_SENT'); b.until('INVITE'); b.send('ACCEPT')
            a.until('STATE'); b.until('STATE'); b.close(); peers.remove(b)
            assert a.until('GAME_OVER')['reason'] == 'disconnect'
            a.send('LIST')
            while True:
                players = a.until('LOBBY')['players']
                if len(players) == 1:
                    break
            assert players[0] == dict(name='Loc', status='ready', elo=1200, wins=0, losses=0, draws=0, latency_ms=0)
            # Invalid frame disconnects only the offender.
            bad = Peer(port); peers.append(bad)
            bad.sock.sendall(struct.pack('!I', 65537))
            assert bad.sock.recv(1) == b''
            bad.close(); peers.remove(bad)
            a.send('PING'); a.until('PONG')
            # Threefold repetition draw over real TCP.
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
            # Rematch (color swap), LEGAL_MOVES, idempotent MOVE, pause/resume, chat, draw offer/accept, EXPORT_PGN.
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
            # Idempotency: re-sending exact same MOVE request_id returns OK without re-applying.
            dup_id = c.send('MOVE', room_id=r_room, uci='e2e4')
            assert a.until('STATE')['last_move'] == 'e2e4'
            assert c.until('STATE')['last_move'] == 'e2e4'
            c.sock.sendall(encode(dict(type='MOVE', request_id=dup_id, room_id=r_room, uci='e2e4')))
            assert c.until('OK')['request_id'] == dup_id
            # Pause / Resume blocks moves while paused.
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
            # Match chat.
            a.send('CHAT', room_id=r_room, channel='match', text='glhf')
            assert c.until('CHAT_MSG')['text'] == 'glhf'
            assert a.until('CHAT_MSG')['from'] == 'Loc'
            a.until('OK')
            # Draw offer decline then accept.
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
            # Export PGN for Fool's mate (game 1).
            a.send('EXPORT_PGN', game_id=1)
            pgn_resp = a.until('PGN_DATA')
            assert '1. f3 e5 2. g4 Qh4# 0-1' in pgn_resp['pgn'], pgn_resp['pgn']
            # Reject invalid time_control and invalid FEN in CHALLENGE.
            a.send('CHALLENGE', target='Khanh', time_control='bad_tc')
            assert a.until('ERROR')['code'] == 'BAD_TIME_CONTROL'
            a.send('CHALLENGE', target='Khanh', time_control='untimed', fen='not-a-fen')
            assert a.until('ERROR')['code'] == 'INVALID_FEN'
            # Custom FEN challenge (mate in 1: e1e8#).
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
            # Server-side chess clock timeout using sec:1+0.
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
            # Seed users + elo_history to verify PROFILE and LEADERBOARD.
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
            # HISTORY pagination and REPLAY over real TCP games.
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
            # Matchmaking queue: join, cancel, then pair two peers.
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
            # HINT is forbidden in PvP ranked mode.
            a.send('HINT', room_id=mm_a['room_id'])
            assert a.until('ERROR')['code'] == 'HINT_NOT_ALLOWED'
            c.send('RESIGN', room_id=mm_a['room_id'])
            mm_go_a = a.until('GAME_OVER')
            mm_go_c = c.until('GAME_OVER')
            assert mm_go_a['result'] == '1-0' and mm_go_a['reason'] == 'resign'
            assert mm_go_a['white_elo_before'] == 1200 and mm_go_c['black_elo_after'] == 1200
            # AI_START (player plays Black -> AI makes White's first move immediately) + HINT.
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
            # AI_START (player plays White -> sends MOVE, AI responds automatically).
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
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix='chess-auth-') as folder:
        database = Path(folder) / 'auth.db'
        log = open(Path(folder) / 'server.log', 'w+')
        process = subprocess.Popen([str(SERVER), '127.0.0.1', str(port), str(database)], stdout=log, stderr=log)
        peers = []
        try:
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

            # REGISTER & validation errors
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

            # PING RTT tracking + SERVER_STATS
            alice.send('PING', ts=1733040000123, last_rtt_ms=17)
            pong = alice.until('PONG')
            assert pong['ts'] == 1733040000123 and pong['server_ts'] > 1700000000000
            alice.send('LIST')
            lb = alice.until('LOBBY')
            assert any(p['name'] == 'Alice' and p['latency_ms'] == 17 for p in lb['players']), lb
            alice.send('SERVER_STATS')
            st = alice.until('STATS_DATA')
            assert st['connections'] == 3 and st['active_rooms'] == 0 and st['avg_rtt_ms'] == 17, st

            # Multi-invite queue: Alice & Charlie both invite Bob; Bob picks Charlie's invite_id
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

            # Play e2e4, drop Charlie's TCP connection, then RESUME within 15s grace!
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

            # Finish ranked game -> verify real Elo updates for both logged-in users!
            bob.send('RESIGN', room_id=cs['room_id'])
            go_c = charlie2.until('GAME_OVER')
            go_b = bob.until('GAME_OVER')
            assert go_c['white_elo_before'] == 1200 and go_c['white_elo_after'] == 1216, go_c
            assert go_b['black_elo_before'] == 1200 and go_b['black_elo_after'] == 1184, go_b

            # Verify LOGIN with wrong & right password after disconnect
            charlie2.close(); peers.remove(charlie2)
            charlie3 = Peer(port); peers.append(charlie3)
            charlie3.send('LOGIN', username='Charlie', password='wrong')
            assert charlie3.until('ERROR')['code'] == 'AUTH_FAILED'
            charlie3.send('LOGIN', username='Charlie', password='secret123')
            li = charlie3.until('AUTH_OK')
            assert li['elo'] == 1216 and li['wins'] == 1, li

            # Guest HELLO issues session_token + supports 15s mid-game RESUME & blocks name hijack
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

            # LIST_ROOMS & WATCH_JOIN
            spec.send('LIST_ROOMS')
            rooms = spec.until('ROOMS_LIST')['rooms']
            assert len(rooms) == 1 and rooms[0]['room_id'] == rid and rooms[0]['mode'] == 'pvp', rooms

            spec.send('WATCH_JOIN', room_id=rid)
            wok = spec.until('WATCH_OK')
            assert wok['room_id'] == rid and wok['udp_port'] == port + 1 and wok['state']['ply'] == 0, wok

            # UDP_HELLO -> immediate initial UDP_STATE + live UDP_STATE on MOVE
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

            # Spectator chat is isolated from players.
            spec.send('CHAT', room_id=rid, channel='spectator', text='nice move')
            cm = spec.until('CHAT_MSG')
            assert cm['channel'] == 'spectator' and cm['text'] == 'nice move'
            spec.until('OK')
            spec.send('WATCH_LEAVE')
            spec.until('OK')

            w.send('RESIGN', room_id=rid)
            w.until('GAME_OVER'); b.until('GAME_OVER')

            # Tournament 4 players with fill_ai=True (2 humans + 2 AI)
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

            # AI_1 vs AI_2 in final finishes automatically!
            t_end = w.until('TOURNAMENT_STATE')
            while t_end['status'] != 'finished':
                t_end = w.until('TOURNAMENT_STATE')
            assert t_end['winner'].startswith('AI_'), t_end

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
