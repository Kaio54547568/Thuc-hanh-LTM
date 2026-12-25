"""Concurrent TCP + UDP load and latency stress test for Chess Network Lab."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import socket
import sqlite3
import struct
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / 'build' / ('chess-server.exe' if __import__('os').name == 'nt' else 'chess-server')


def encode(message):
    data = json.dumps(message, separators=(',', ':')).encode()
    return struct.pack('!I', len(data)) + data


class Peer:
    def __init__(self, port):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=5)
        self.sock.settimeout(5)
        self.seq = 0

    def send(self, kind, **fields):
        self.seq += 1
        req = dict(type=kind, request_id=f's-{self.seq}', **fields)
        self.sock.sendall(encode(req))
        return req['request_id']

    def exact(self, size):
        chunks = bytearray()
        while len(chunks) < size:
            part = self.sock.recv(size - len(chunks))
            if not part:
                raise EOFError('Connection closed')
            chunks.extend(part)
        return bytes(chunks)

    def receive(self):
        size, = struct.unpack('!I', self.exact(4))
        return json.loads(self.exact(size))

    def until(self, kind, limit=120):
        for _ in range(limit):
            ev = self.receive()
            if ev['type'] == kind:
                return ev
        raise AssertionError(f'Did not receive {kind}')

    def close(self):
        self.sock.close()


def run_stress():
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
            for _ in range(60):
                try:
                    c = Peer(port)
                    c.close()
                    break
                except OSError:
                    time.sleep(0.05)
            else:
                raise AssertionError('Server did not start')

            # 1. Spawn 24 concurrent clients (16 players + 4 UDP spectators + 4 tournament).
            def connect_and_register(idx):
                p = Peer(port)
                uname = f'User_{idx:02d}'
                p.send('REGISTER', username=uname, password='password123')
                auth = p.until('AUTH_OK')
                t0 = time.monotonic()
                p.send('PING', ts=int(time.time() * 1000), last_rtt_ms=5)
                p.until('PONG')
                rtt_ms = (time.monotonic() - t0) * 1000.0
                return p, uname, auth, rtt_ms

            with ThreadPoolExecutor(max_workers=12) as pool:
                results = list(pool.map(connect_and_register, range(24)))

            peers = [r[0] for r in results]
            rtts = sorted(r[3] for r in results)
            p95 = rtts[int(len(rtts) * 0.95)]
            assert p95 < 500.0, f'RTT p95 too high: {p95:.1f}ms'

            peers[0].send('SERVER_STATS')
            stats = peers[0].until('STATS_DATA')
            assert stats['connections'] == 24, stats

            # 2. Launch 8 concurrent PvP matches (clients 0..15).
            room_ids = []
            for m in range(8):
                w = peers[m * 2]
                b = peers[m * 2 + 1]
                w.send('CHALLENGE', target=f'User_{m * 2 + 1:02d}', time_control='5+0')
                w.until('CHALLENGE_SENT')
                b.until('INVITE')
                b.send('ACCEPT')
                st = w.until('STATE')
                b.until('STATE')
                room_ids.append(st['room_id'])

            # 3. Attach 4 UDP spectators (clients 16..19) watching rooms 0..3.
            for k in range(4):
                sp = peers[16 + k]
                rid = room_ids[k]
                sp.send('WATCH_JOIN', room_id=rid)
                wok = sp.until('WATCH_OK')
                usock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                usock.settimeout(3.0)
                hello = json.dumps({
                    'magic': 'CHESSUDP', 'type': 'UDP_HELLO',
                    'room_id': rid, 'token': wok['token']
                }).encode()
                usock.sendto(hello, ('127.0.0.1', wok['udp_port']))
                raw, _ = usock.recvfrom(2048)
                assert len(raw) <= 1400
                pkt = json.loads(raw.decode())
                assert pkt['magic'] == 'CHESSUDP' and pkt['type'] == 'UDP_STATE'
                udp_socks.append((usock, rid, wok['udp_port'], wok['token']))

            # 4. Play 4 half-moves concurrently across all 8 matches.
            opening = [('e2e4', 'e7e5'), ('g1f3', 'b8c6')]
            for wm, bm in opening:
                for m in range(8):
                    rid = room_ids[m]
                    peers[m * 2].send('MOVE', room_id=rid, uci=wm)
                    assert peers[m * 2].until('STATE')['last_move'] == wm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == wm
                    peers[m * 2 + 1].send('MOVE', room_id=rid, uci=bm)
                    assert peers[m * 2].until('STATE')['last_move'] == bm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == bm

            # Verify UDP spectators kept receiving updates <= 1400 bytes.
            for usock, _, _, _ in udp_socks:
                seen_seqs = []
                while True:
                    usock.settimeout(0.3)
                    try:
                        raw, _ = usock.recvfrom(2048)
                        assert len(raw) <= 1400
                        pkt = json.loads(raw.decode())
                        seen_seqs.append(pkt['seq'])
                    except socket.timeout:
                        break
                assert len(seen_seqs) >= 2 and seen_seqs == sorted(seen_seqs), seen_seqs

            # 5. Finish all 8 matches cleanly.
            for m in range(8):
                peers[m * 2 + 1].send('RESIGN', room_id=room_ids[m])
                peers[m * 2].until('GAME_OVER')
                peers[m * 2 + 1].until('GAME_OVER')

            # 6. Run a 4-player tournament using clients 20..23 concurrently.
            peers[20].send('TOURNAMENT_CREATE', name='StressCup', max_players=4,
                           time_control='untimed', fill_ai=False)
            t0_state = peers[20].until('TOURNAMENT_STATE')
            tid = t0_state['tournament_id']
            for idx in range(20, 24):
                peers[idx].send('TOURNAMENT_JOIN', tournament_id=tid)
                peers[idx].until('OK')
            peers[20].send('TOURNAMENT_START', tournament_id=tid)
            peers[20].until('OK')

            # Collect round 1 rooms and resolve by resignation -> auto advances final!
            r1 = peers[20].until('TOURNAMENT_STATE')
            assert r1['status'] == 'running' and r1['round'] == 1, r1
            r1_games = {m['black']: m['game_id'] for m in r1['matches'] if m['round'] == 1}
            for idx in range(20, 24):
                uname = f'User_{idx:02d}'
                if uname in r1_games:
                    peers[idx].send('RESIGN', room_id=r1_games[uname])
                    peers[idx].until('GAME_OVER')

            r2 = peers[20].until('TOURNAMENT_STATE')
            while r2['round'] != 2:
                r2 = peers[20].until('TOURNAMENT_STATE')
            final_match = [m for m in r2['matches'] if m['round'] == 2][0]
            loser_idx = next(idx for idx in range(20, 24) if f'User_{idx:02d}' == final_match['black'])
            peers[loser_idx].send('RESIGN', room_id=final_match['game_id'])
            peers[loser_idx].until('GAME_OVER')

            fin = peers[20].until('TOURNAMENT_STATE')
            while fin['status'] != 'finished':
                fin = peers[20].until('TOURNAMENT_STATE')
            assert fin['winner'] == final_match['white'], fin

            with sqlite3.connect(db_path) as db:
                assert db.execute('PRAGMA integrity_check').fetchone()[0] == 'ok'
                assert db.execute("SELECT status FROM tournaments WHERE id=?", (tid,)).fetchone()[0] == 'finished'

            print(f'PASS STRESS: 24 concurrent clients, avg RTT={sum(rtts)/len(rtts):.1f}ms, '
                  f'p95={p95:.1f}ms, 8 active rooms + 4 UDP spectators + 4-player Knockout tournament')
        except BaseException:
            log.flush(); log.seek(0); print(log.read())
            raise
        finally:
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


if __name__ == '__main__':
    run_stress()
