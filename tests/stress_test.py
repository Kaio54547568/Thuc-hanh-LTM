"""Concurrent TCP + UDP load, high-latency & hardware capacity benchmark for Chess Network Lab."""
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

ROOT = Path(__file__).resolve().parents[1]
SERVER = ROOT / 'build' / ('chess-server.exe' if os.name == 'nt' else 'chess-server')


def encode(message):
    data = json.dumps(message, separators=(',', ':')).encode()
    return struct.pack('!I', len(data)) + data


def host_hardware_summary():
    cpu_count = os.cpu_count() or 1
    ram_gb = None
    nofile = None
    try:
        for line in Path('/proc/meminfo').read_text().splitlines():
            if line.startswith('MemTotal:'):
                ram_gb = int(line.split()[1]) / (1024 * 1024)
                break
    except OSError:
        pass
    try:
        import resource
        nofile = resource.getrlimit(resource.RLIMIT_NOFILE)[0]
    except Exception:
        pass
    return {
        'os': f'{platform.system()} {platform.release()} ({platform.machine()})',
        'cpu_cores': cpu_count,
        'ram_gb': round(ram_gb, 1) if ram_gb is not None else None,
        'ulimit_nofile': nofile,
    }


def process_rss_mb(pid):
    try:
        for line in Path(f'/proc/{pid}/status').read_text().splitlines():
            if line.startswith('VmRSS:'):
                return int(line.split()[1]) / 1024.0
    except OSError:
        pass
    return None


class Peer:
    def __init__(self, port):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.sock.settimeout(10)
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

    def until(self, kind, limit=300):
        for _ in range(limit):
            ev = self.receive()
            if ev['type'] == kind:
                return ev
        raise AssertionError(f'Did not receive {kind}')

    def close(self):
        self.sock.close()


def run_stress(num_clients=64):
    num_clients = max(24, min(120, num_clients))
    # Layout: PvP pairs + UDP spectators + 4 tournament players + 4 high-latency peers.
    num_tourney = 4
    num_delayed = 4
    num_spectators = max(4, min(16, num_clients // 4))
    pvp_pairs = max(4, (num_clients - num_tourney - num_delayed - num_spectators) // 2)
    pvp_count = pvp_pairs * 2
    spec_start = pvp_count
    tourney_start = spec_start + num_spectators
    delayed_start = tourney_start + num_tourney
    total_clients = delayed_start + num_delayed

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

            t_bench_start = time.monotonic()
            total_frames = 0

            # 1. Spawn N concurrent clients in parallel (including simulated high-latency clients).
            def connect_and_register(idx):
                p = Peer(port)
                uname = f'User_{idx:03d}'
                simulated_rtt = 180 if idx >= delayed_start else 8
                if idx >= delayed_start:
                    time.sleep(0.12)  # Simulate 120ms WAN latency before auth
                p.send('REGISTER', username=uname, password='password123')
                auth = p.until('AUTH_OK')
                t0 = time.monotonic()
                p.send('PING', ts=int(time.time() * 1000), last_rtt_ms=simulated_rtt)
                p.until('PONG')
                rtt_ms = (time.monotonic() - t0) * 1000.0
                return p, uname, auth, rtt_ms

            with ThreadPoolExecutor(max_workers=min(24, total_clients)) as pool:
                results = list(pool.map(connect_and_register, range(total_clients)))

            total_frames += total_clients * 4
            peers = [r[0] for r in results]
            rtts = sorted(r[3] for r in results)
            avg_rtt = sum(rtts) / len(rtts)
            p95 = rtts[min(len(rtts) - 1, int(len(rtts) * 0.95))]
            p99 = rtts[min(len(rtts) - 1, int(len(rtts) * 0.99))]
            assert p95 < 1000.0, f'RTT p95 too high: {p95:.1f}ms'

            peers[0].send('SERVER_STATS')
            stats = peers[0].until('STATS_DATA')
            assert stats['connections'] == total_clients, stats
            max_clients_cap = stats.get('max_clients', 128)
            max_rooms_cap = stats.get('max_rooms', 64)

            # 2. Launch concurrent PvP matches.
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

            # 3. Attach UDP spectators watching active rooms.
            for k in range(num_spectators):
                sp = peers[spec_start + k]
                rid = room_ids[k % len(room_ids)]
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
                total_frames += 4

            # 4. Play 4 half-moves concurrently across all PvP rooms while delayed clients ping.
            opening = [('e2e4', 'e7e5'), ('g1f3', 'b8c6')]
            for wm, bm in opening:
                for m in range(pvp_pairs):
                    rid = room_ids[m]
                    peers[m * 2].send('MOVE', room_id=rid, uci=wm)
                    assert peers[m * 2].until('STATE')['last_move'] == wm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == wm
                    peers[m * 2 + 1].send('MOVE', room_id=rid, uci=bm)
                    assert peers[m * 2].until('STATE')['last_move'] == bm
                    assert peers[m * 2 + 1].until('STATE')['last_move'] == bm
                    total_frames += 6

            # Verify high-latency clients stay responsive without blocking PvP rooms.
            for d_idx in range(delayed_start, total_clients):
                peers[d_idx].send('PING', ts=int(time.time() * 1000), last_rtt_ms=185)
                peers[d_idx].until('PONG')
                total_frames += 2

            # Verify UDP spectators kept receiving updates <= 1400 bytes in monotonic seq order.
            for usock, _, _, _ in udp_socks:
                seen_seqs = []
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

            rss_peak_mb = process_rss_mb(proc.pid)

            # 5. Finish all PvP matches cleanly.
            for m in range(pvp_pairs):
                peers[m * 2 + 1].send('RESIGN', room_id=room_ids[m])
                peers[m * 2].until('GAME_OVER')
                peers[m * 2 + 1].until('GAME_OVER')
                total_frames += 3

            # 6. Run a 4-player Knockout tournament concurrently.
            peers[tourney_start].send('TOURNAMENT_CREATE', name='StressCup', max_players=4,
                                      time_control='untimed', fill_ai=False)
            t0_state = peers[tourney_start].until('TOURNAMENT_STATE')
            tid = t0_state['tournament_id']
            for idx in range(tourney_start, tourney_start + 4):
                peers[idx].send('TOURNAMENT_JOIN', tournament_id=tid)
                peers[idx].until('OK')
            peers[tourney_start].send('TOURNAMENT_START', tournament_id=tid)
            peers[tourney_start].until('OK')

            r1 = peers[tourney_start].until('TOURNAMENT_STATE')
            assert r1['status'] == 'running' and r1['round'] == 1, r1
            r1_games = {m['black']: m['game_id'] for m in r1['matches'] if m['round'] == 1}
            for idx in range(tourney_start, tourney_start + 4):
                uname = f'User_{idx:03d}'
                if uname in r1_games:
                    peers[idx].send('RESIGN', room_id=r1_games[uname])
                    peers[idx].until('GAME_OVER')

            r2 = peers[tourney_start].until('TOURNAMENT_STATE')
            while r2['round'] != 2:
                r2 = peers[tourney_start].until('TOURNAMENT_STATE')
            final_match = [m for m in r2['matches'] if m['round'] == 2][0]
            loser_idx = next(idx for idx in range(tourney_start, tourney_start + 4)
                             if f'User_{idx:03d}' == final_match['black'])
            peers[loser_idx].send('RESIGN', room_id=final_match['game_id'])
            peers[loser_idx].until('GAME_OVER')

            fin = peers[tourney_start].until('TOURNAMENT_STATE')
            while fin['status'] != 'finished':
                fin = peers[tourney_start].until('TOURNAMENT_STATE')
            assert fin['winner'] == final_match['white'], fin

            elapsed = max(0.001, time.monotonic() - t_bench_start)
            throughput = total_frames / elapsed
            hw = host_hardware_summary()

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
    parser = argparse.ArgumentParser(description='Stress & capacity benchmark for Chess Network Lab.')
    parser.add_argument('--clients', type=int, default=64, help='So client dong thoi (24..120, mac dinh 64)')
    args = parser.parse_args()
    run_stress(args.clients)
