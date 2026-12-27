#!/usr/bin/env python3
"""Regression test suite verifying all P1 and P2/P3 fixes from Astra's 27/12/2026 audit."""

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

ROOT = Path(__file__).resolve().parents[1]
SERVER_BIN = ROOT / "build" / "chess-server"


def free_port_pair() -> int:
    for _ in range(100):
        s1 = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s1.bind(("127.0.0.1", 0))
        port = s1.getsockname()[1]
        s1.close()
        if port >= 65534:
            continue
        s2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s2.bind(("127.0.0.1", port + 1))
            s2.close()
            return port
        except OSError:
            s2.close()
    raise RuntimeError("No free port pair")


class Peer:
    def __init__(self, port: int):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5.0)
        self.sock.settimeout(5.0)
        self.buf = bytearray()
        self.seq = 0

    def send(self, msg_type: str, req_id: str | None = None, **fields) -> str:
        self.seq += 1
        rid = req_id or f"r-{self.seq}"
        payload = json.dumps({"type": msg_type, "request_id": rid, **fields}).encode("utf-8")
        self.sock.sendall(struct.pack("!I", len(payload)) + payload)
        return rid

    def recv(self, timeout: float = 4.0) -> dict:
        self.sock.settimeout(timeout)
        while True:
            if len(self.buf) >= 4:
                n = struct.unpack("!I", self.buf[:4])[0]
                if len(self.buf) >= 4 + n:
                    body = bytes(self.buf[4 : 4 + n])
                    del self.buf[: 4 + n]
                    return json.loads(body.decode("utf-8"))
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("Connection closed")
            self.buf.extend(chunk)

    def wait_for(self, wanted_types: set[str], timeout: float = 4.0) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            ev = self.recv(max(0.2, deadline - time.monotonic()))
            if ev.get("type") in wanted_types:
                return ev
        raise TimeoutError(f"Timed out waiting for {wanted_types}")

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def start_server(port: int, db_path: Path, extra_env: dict[str, str] | None = None) -> subprocess.Popen:
    env = os.environ.copy()
    if extra_env:
        env.update(extra_env)
    proc = subprocess.Popen(
        [str(SERVER_BIN), "127.0.0.1", str(port), str(db_path)],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=env,
    )
    deadline = time.monotonic() + 5.0
    while time.monotonic() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.15):
                return proc
        except OSError:
            if proc.poll() is not None:
                err = proc.stderr.read().decode("utf-8", errors="replace")
                raise RuntimeError(f"Server failed to start: {err}")
            time.sleep(0.05)
    proc.kill()
    raise RuntimeError("Server startup timeout")


def stop_server(proc: subprocess.Popen) -> None:
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=2)


def test_p1_1_duplicate_launch():
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "dup.db"
        p1 = free_port_pair()
        p2 = free_port_pair()
        srv = start_server(p1, dbp)
        try:
            a, b = Peer(p1), Peer(p1)
            a.send("HELLO", name="Alice"); a.wait_for({"WELCOME"})
            b.send("HELLO", name="Bob"); b.wait_for({"WELCOME"})
            a.send("CHALLENGE", target="Bob")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = a.wait_for({"STATE"})
            gid = st["room_id"]

            # 1a. Duplicate server on SAME port + SAME DB
            dup1 = subprocess.run([str(SERVER_BIN), "127.0.0.1", str(p1), str(dbp)], capture_output=True, timeout=5)
            assert dup1.returncode != 0, "Duplicate server (same port) should fail"

            # 1b. Duplicate server on DIFFERENT port + SAME DB (lockfile protection!)
            dup2 = subprocess.run([str(SERVER_BIN), "127.0.0.1", str(p2), str(dbp)], capture_output=True, timeout=5)
            assert dup2.returncode != 0, "Duplicate server (different port, same DB) should fail"

            # Verify ongoing game is STILL '*' in DB and legal move succeeds!
            con = sqlite3.connect(str(dbp))
            row = con.execute("SELECT result, reason FROM games WHERE id=?", (gid,)).fetchone()
            con.close()
            assert row == ("*", ""), f"Game was corrupted by duplicate launch: {row}"

            a.send("MOVE", room_id=gid, uci="e2e4")
            st2 = a.wait_for({"STATE", "ERROR"})
            assert st2["type"] == "STATE" and st2["ply"] == 1, f"Move failed after dup launch: {st2}"
            a.close(); b.close()
        finally:
            stop_server(srv)


def test_p1_2_atomic_elo_settlement():
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "elo.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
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

            # Inject failure on 2nd player's elo_history insert
            con = sqlite3.connect(str(dbp))
            con.execute(
                f"CREATE TRIGGER fail_second_elo BEFORE INSERT ON elo_history "
                f"WHEN NEW.user_id = {bw['user_id']} "
                f"BEGIN SELECT RAISE(ABORT, 'injected_second_elo_fail'); END;"
            )
            con.commit()

            b.send("RESIGN", room_id=gid)
            err = b.wait_for({"ERROR", "GAME_OVER"})
            assert err["type"] == "ERROR" and err["code"] == "STORAGE_ERROR", f"Expected STORAGE_ERROR, got {err}"

            # Verify ALL-OR-NOTHING rollback in SQLite!
            u_rows = con.execute("SELECT username, elo, wins, losses FROM users ORDER BY id").fetchall()
            h_cnt = con.execute("SELECT COUNT(*) FROM elo_history").fetchone()[0]
            g_row = con.execute("SELECT result FROM games WHERE id=?", (gid,)).fetchone()
            assert u_rows == [("rankW", 1200, 0, 0), ("rankB", 1200, 0, 0)], f"Partial Elo leak: {u_rows}"
            assert h_cnt == 0, f"Partial elo_history leak: {h_cnt}"
            assert g_row == ("*",), f"Game result committed despite Elo rollback: {g_row}"

            # Drop trigger and retry -> clean atomic commit!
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
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "tour.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            # --- P1-4: DB failure on TOURNAMENT_START must NOT fabricate winner/champion ---
            host = Peer(port)
            host.send("REGISTER", username="thost", password="password123")
            host.wait_for({"AUTH_OK"})
            host.send("TOURNAMENT_CREATE", name="FailCup", max_players=4, time_control="untimed", fill_ai=True)
            tstate = host.wait_for({"TOURNAMENT_STATE"})
            tid_fail = tstate["tournament_id"]
            host.send("TOURNAMENT_JOIN", tournament_id=tid_fail); host.wait_for({"OK"})

            # Availability policy check: enrolled player cannot start AI game!
            host.send("AI_START", difficulty="easy", color="white")
            busy_ev = host.wait_for({"ERROR", "OK"})
            assert busy_ev["type"] == "ERROR" and busy_ev["code"] == "BUSY", f"Expected BUSY during tournament: {busy_ev}"

            con = sqlite3.connect(str(dbp))
            con.execute("CREATE TRIGGER block_games BEFORE INSERT ON games BEGIN SELECT RAISE(ABORT, 'db_fail'); END;")
            con.commit()
            host.send("TOURNAMENT_START", tournament_id=tid_fail)
            res = host.wait_for({"ERROR", "OK"})
            assert res["type"] == "ERROR" and res["code"] == "STORAGE_ERROR", f"Expected STORAGE_ERROR on failed start: {res}"
            db_status = con.execute("SELECT status, winner_id FROM tournaments WHERE id=?", (tid_fail,)).fetchone()
            assert db_status == ("waiting", None), f"Tournament status corrupted: {db_status}"
            con.execute("DROP TRIGGER block_games;")
            con.commit()
            host.send("TOURNAMENT_LEAVE", tournament_id=tid_fail); host.wait_for({"OK"})
            host.close()

            # --- P1-3: RESUME in semifinal + win semifinal -> plays REAL Final (game_id > 0) ---
            peers = []
            tokens = []
            for uname in ("tpA", "tpB", "tpC", "tpD"):
                p = Peer(port)
                p.send("REGISTER", username=uname, password="password123")
                ok = p.wait_for({"AUTH_OK"})
                peers.append(p)
                tokens.append(ok["session_token"])

            peers[0].send("TOURNAMENT_CREATE", name="RealCup", max_players=4, time_control="untimed", fill_ai=False)
            ts = peers[0].wait_for({"TOURNAMENT_STATE"})
            tid = ts["tournament_id"]
            for p in peers:
                p.send("TOURNAMENT_JOIN", tournament_id=tid)
                p.wait_for({"OK"})
            peers[0].send("TOURNAMENT_START", tournament_id=tid)
            peers[0].wait_for({"OK"})

            # Verify DB status is 'running' immediately after START (P2 fix)
            st_db = con.execute("SELECT status FROM tournaments WHERE id=?", (tid,)).fetchone()
            assert st_db == ("running",), f"Tournament DB status mismatch: {st_db}"

            st_a = peers[0].wait_for({"STATE"})
            st_b = peers[1].wait_for({"STATE"})
            g_ad = st_a["room_id"]
            g_bc = st_b["room_id"]

            # Player A disconnects & RESUMEs within grace!
            peers[0].close()
            time.sleep(0.25)
            peers[0] = Peer(port)
            peers[0].send("RESUME", session_token=tokens[0])
            resumed = peers[0].wait_for({"AUTH_OK"})
            assert resumed["active_room_id"] == g_ad, f"Expected active_room_id={g_ad}, got {resumed}"
            peers[0].wait_for({"STATE"})

            # D resigns to A, C resigns to B -> Final A vs B MUST open with game_id > 0!
            peers[3].send("RESIGN", room_id=g_ad); peers[3].wait_for({"GAME_OVER"})
            peers[2].send("RESIGN", room_id=g_bc); peers[2].wait_for({"GAME_OVER"})

            final_st = peers[0].wait_for({"STATE"}, timeout=4.0)
            final_gid = final_st["room_id"]
            assert final_gid > 0 and final_gid not in (g_ad, g_bc), f"Final room did not open: {final_st}"
            assert {final_st["white"], final_st["black"]} == {"tpA", "tpB"}, f"Unexpected finalists: {final_st}"

            # Play a real move in the Final!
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
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "proto.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            # --- Account history isolation: guest plays, then new account of same name has 0 games ---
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

            reg = Peer(port)
            reg.send("REGISTER", username="sharedName", password="password123")
            reg.wait_for({"AUTH_OK"})
            reg.send("HISTORY")
            hist = reg.wait_for({"HISTORY_DATA"})
            assert len(hist["games"]) == 0, f"New account inherited guest games: {hist['games']}"
            reg.close()

            # --- Idempotency across RESUME & post-RESIGN + Pending PAUSE_OFFERED on RESUME + TCP watcher GAME_OVER ---
            w, b, spec = Peer(port), Peer(port), Peer(port)
            w.send("REGISTER", username="idempW", password="password123"); wt = w.wait_for({"AUTH_OK"})["session_token"]
            b.send("REGISTER", username="idempB", password="password123"); bt = b.wait_for({"AUTH_OK"})["session_token"]
            spec.send("HELLO", name="specUser"); spec.wait_for({"WELCOME"})

            w.send("CHALLENGE", target="idempB")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = w.wait_for({"STATE"})
            gid = st["room_id"]

            # Watcher joins via TCP WATCH_JOIN (deliberately does NOT send UDP_HELLO)
            spec.send("WATCH_JOIN", room_id=gid)
            wok = spec.wait_for({"WATCH_OK"})
            assert wok["state"]["paused"] is False and wok["state"]["terminal"] is False

            # White commits e2e4 with req_id='move-1'
            w.send("MOVE", req_id="move-1", room_id=gid, uci="e2e4")
            w.wait_for({"STATE"})

            # White disconnects & RESUMEs -> re-sends MOVE req_id='move-1' -> must get OK (not NOT_YOUR_TURN)!
            w.close(); time.sleep(0.2)
            w = Peer(port)
            w.send("RESUME", session_token=wt); w.wait_for({"AUTH_OK"}); w.wait_for({"STATE"})
            w.send("MOVE", req_id="move-1", room_id=gid, uci="e2e4")
            rep_m = w.wait_for({"OK", "ERROR"})
            assert rep_m["type"] == "OK", f"Idempotent MOVE after RESUME failed: {rep_m}"

            # Now White sends PAUSE_REQ, then recipient Black disconnects & RESUMEs -> must restore PAUSE_OFFERED!
            w.send("PAUSE_REQ", room_id=gid); w.wait_for({"OK"})
            b.wait_for({"PAUSE_OFFERED"})
            b.close(); time.sleep(0.2)
            b = Peer(port)
            b.send("RESUME", session_token=bt); b.wait_for({"AUTH_OK"})
            bst = b.wait_for({"STATE"})
            assert bst.get("pause_offer_from") == "white", f"Missing pause_offer_from on RESUME: {bst}"
            poff = b.wait_for({"PAUSE_OFFERED"})
            assert poff["room_id"] == gid

            # White resigns with req_id='resign-1' -> Watcher gets TCP GAME_OVER (even without UDP bind!)
            w.send("RESIGN", req_id="resign-1", room_id=gid)
            w.wait_for({"GAME_OVER"})
            sgo = spec.wait_for({"GAME_OVER"})
            assert sgo["room_id"] == gid and sgo.get("spectator") is True, f"Spectator missed TCP GAME_OVER: {sgo}"

            # White retries RESIGN req_id='resign-1' AFTER room closed -> must get OK (not NOT_IN_GAME)!
            w.send("RESIGN", req_id="resign-1", room_id=gid)
            rep_r = w.wait_for({"OK", "ERROR"})
            assert rep_r["type"] == "OK", f"Idempotent RESIGN after GAME_OVER failed: {rep_r}"

            w.close(); b.close(); spec.close()
        finally:
            stop_server(srv)


def test_p2_chess_rules_ai_fen_pgn():
    with tempfile.TemporaryDirectory() as tmp:
        dbp = Path(tmp) / "chess_rules.db"
        port = free_port_pair()
        srv = start_server(port, dbp)
        try:
            a, b = Peer(port), Peer(port)
            a.send("HELLO", name="ruleW"); a.wait_for({"WELCOME"})
            b.send("HELLO", name="ruleB"); b.wait_for({"WELCOME"})

            # 1. Terminal custom FEN rejected
            a.send("CHALLENGE", target="ruleB", fen="7k/6Q1/5K2/8/8/8/8/8 b - - 0 32")
            err = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err["type"] == "ERROR" and err["code"] == "INVALID_FEN", f"Terminal FEN accepted: {err}"

            # 2. Invalid en passant FEN rejected
            a.send("CHALLENGE", target="ruleB", fen="7k/8/8/8/8/8/2Pp4/7K w - d3 0 2")
            err_ep = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err_ep["type"] == "ERROR" and err_ep["code"] == "INVALID_FEN", f"Bad EP FEN accepted: {err_ep}"

            # 3. Same-color two bishops insufficient material rejected as already dead position
            a.send("CHALLENGE", target="ruleB", fen="4k3/8/8/8/8/8/8/2B1K1B1 w - - 0 1")
            err_bb = a.wait_for({"ERROR", "CHALLENGE_SENT"})
            assert err_bb["type"] == "ERROR" and err_bb["code"] == "INVALID_FEN", f"Dead 2-bishop FEN accepted: {err_bb}"

            # 4. Threefold repetition after initial e2e4 (ep e3 not legally capturable)
            a.send("CHALLENGE", target="ruleB")
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = a.wait_for({"STATE"}); gid = st["room_id"]
            seq_moves = ["e2e4", "g8f6", "g1f3", "f6g8", "f3g1", "g8f6", "g1f3", "f6g8", "f3g1"]
            for idx, uci in enumerate(seq_moves):
                p = a if idx % 2 == 0 else b
                p.send("MOVE", room_id=gid, uci=uci)
                p.wait_for({"STATE"})
            go3 = a.wait_for({"GAME_OVER"})
            assert go3["result"] == "1/2-1/2" and go3["reason"] == "threefold_repetition", f"3-fold missed on ply 9: {go3}"

            # 5. Custom FEN PGN move number & Black-to-move '...' notation
            fen_b23 = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 23"
            a.send("CHALLENGE", target="ruleB", fen=fen_b23)
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            st = b.wait_for({"STATE"}); gid_pgn = st["room_id"]
            b.send("MOVE", room_id=gid_pgn, uci="e7e5"); b.wait_for({"STATE"})
            a.send("RESIGN", room_id=gid_pgn); a.wait_for({"GAME_OVER"})
            a.send("EXPORT_PGN", game_id=gid_pgn)
            pgn = a.wait_for({"PGN_DATA"})["pgn"]
            assert "23... e5 0-1" in pgn, f"Bad custom-FEN PGN: {pgn!r}"

            # 6. Timeout vs bare King -> DRAW (timeout_insufficient_material)
            fen_bk = "7k/8/8/8/8/8/4R3/4K3 w - - 0 42"
            a.send("CHALLENGE", target="ruleB", time_control="0+0", fen=fen_bk)
            # Use 1-second custom clock (sec:1)
            a.wait_for({"ERROR", "CHALLENGE_SENT"})
            a.send("CHALLENGE", target="ruleB", time_control="sec:1", fen=fen_bk)
            inv = b.wait_for({"INVITE"})
            b.send("ACCEPT", invite_id=inv["invite_id"])
            a.wait_for({"STATE"})
            go_to = a.wait_for({"GAME_OVER"}, timeout=4.0)
            assert go_to["result"] == "1/2-1/2" and go_to["reason"] == "timeout_insufficient_material", f"Bare king won on time: {go_to}"

            # 7. AI/HINT at halfmove 99 must choose Qg7# (g6g7), NOT stalemate f6e7!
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
    tests = [
        ("P1-1 Duplicate server launch DB isolation", test_p1_1_duplicate_launch),
        ("P1-2 Atomic Elo settlement & rollback", test_p1_2_atomic_elo_settlement),
        ("P1-3/P1-4 Tournament RESUME final, DB failure rollback, DB running & BUSY policy", test_p1_3_and_p1_4_tournament_fixes),
        ("P2 Protocol idempotency across RESUME/GAME_OVER, Pause restore, TCP Watcher GAME_OVER, History by user_id", test_p2_protocol_udp_offers_history),
        ("P2 Chess rules: 3-fold EP key, terminal/bad-EP/2-bishop FEN, PGN move num, bare-King timeout, AI halfmove=99 mate", test_p2_chess_rules_ai_fen_pgn),
    ]
    for name, fn in tests:
        fn()
        print(f"  [PASS] {name}")
    print(f"\nALL {len(tests)}/{len(tests)} ASTRA REGRESSION SUITES PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
