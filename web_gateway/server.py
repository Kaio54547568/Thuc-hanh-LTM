"""Thin WebSocket <-> Raw TCP/UDP Protocol Adapter for Chess Network Lab.

Architecture note (Networking Course):
- This gateway contains ZERO chess rules, ZERO database access, and ZERO game state.
- For each browser tab connected via WebSocket (/ws), this adapter opens a real
  raw TCP connection (4-byte big-endian uint32 length-prefixed JSON) to chess-server
  (:5555), and opens a real raw UDP socket (AF_INET, SOCK_DGRAM) to chess-server
  (:5556) whenever the client joins a live room (WATCH_OK -> UDP_HELLO every 5s ->
  ordered UDP_STATE <= 1400B).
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

ROOT = Path(__file__).resolve().parents[1]
WEB_DIR = Path(__file__).resolve().parent
FONTS_DIR = ROOT / "desktop" / "assets" / "fonts"
AUDIO_DIR = ROOT / "desktop" / "assets" / "audio"
FRAME_MAX = 65536

logging.basicConfig(
    level=logging.INFO,
    format="[%(asctime)s] [GATEWAY] %(levelname)s %(message)s",
    datefmt="%Y-%m-%d %H:%M:%S",
)
log = logging.getLogger("chess-gateway")


def detect_wsl_ip():
    """On Windows, detect WSL2 eth0 IP so both raw TCP and raw UDP reach chess-server."""
    if os.name != "nt":
        return "127.0.0.1"
    try:
        out = subprocess.check_output(
            ["wsl", "bash", "-c", "hostname -I | awk '{print $1}'"],
            text=True, timeout=3, stderr=subprocess.DEVNULL,
        ).strip()
        if out and out.count(".") == 3:
            return out
    except Exception:
        pass
    return "127.0.0.1"


def pack_tcp_frame(obj):
    raw = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    if not raw or len(raw) > FRAME_MAX:
        raise ValueError("Frame exceeds FRAME_MAX")
    return struct.pack("!I", len(raw)) + raw


class UdpSpectatorProtocol(asyncio.DatagramProtocol):
    def __init__(self, room_id, forward_cb):
        self.room_id = room_id
        self.forward_cb = forward_cb
        self.last_seq = 0
        self.transport = None

    def connection_made(self, transport):
        self.transport = transport

    def datagram_received(self, data, addr):
        if len(data) > 1408:
            return
        try:
            msg = json.loads(data.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return
        if msg.get("magic") != "CHESSUDP" or msg.get("type") != "UDP_STATE":
            return
        if msg.get("room_id") != self.room_id:
            return
        seq = int(msg.get("seq", 0))
        if seq <= self.last_seq:
            return
        self.last_seq = seq
        self.forward_cb(msg)


class ClientBridgeSession:
    """Bridges one browser WebSocket to one real raw TCP + optional UDP session."""

    def __init__(self, ws, tcp_host, tcp_port):
        self.ws = ws
        self.tcp_host = tcp_host
        self.tcp_port = tcp_port
        self.reader = None
        self.writer = None
        self.udp_transport = None
        self.udp_keepalive_task = None
        self.watching_room_id = 0
        self.rejoin_seq = 0
        self.closed = False

    async def start(self):
        self.reader, self.writer = await asyncio.open_connection(self.tcp_host, self.tcp_port)
        sock = self.writer.get_extra_info("socket")
        if sock is not None:
            try:
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            except OSError:
                pass
        log.info("Opened raw TCP -> %s:%d", self.tcp_host, self.tcp_port)

    async def send_tcp(self, obj):
        if self.writer is None or self.closed:
            return
        self.writer.write(pack_tcp_frame(obj))
        await self.writer.drain()

    async def stop_udp(self):
        if self.udp_keepalive_task:
            self.udp_keepalive_task.cancel()
            try:
                await self.udp_keepalive_task
            except asyncio.CancelledError:
                pass
            self.udp_keepalive_task = None
        if self.udp_transport:
            self.udp_transport.close()
            self.udp_transport = None

    async def start_udp(self, room_id, udp_port, token):
        await self.stop_udp()
        loop = asyncio.get_running_loop()

        def forward(msg):
            if not self.closed and not self.ws.closed:
                asyncio.create_task(self.ws.send_str(json.dumps(msg, separators=(",", ":"))))

        transport, _ = await loop.create_datagram_endpoint(
            lambda: UdpSpectatorProtocol(room_id, forward),
            remote_addr=(self.tcp_host, int(udp_port)),
            family=socket.AF_INET,
        )
        self.udp_transport = transport
        hello_bytes = json.dumps({
            "magic": "CHESSUDP",
            "type": "UDP_HELLO",
            "room_id": room_id,
            "token": token,
        }, separators=(",", ":")).encode("utf-8")

        async def keepalive():
            while not self.closed and self.udp_transport:
                try:
                    self.udp_transport.sendto(hello_bytes)
                except OSError:
                    break
                await asyncio.sleep(5.0)

        self.udp_keepalive_task = asyncio.create_task(keepalive())
        log.info("Opened raw UDP spectator -> %s:%d room=%d", self.tcp_host, int(udp_port), room_id)

    async def tcp_to_ws_loop(self):
        try:
            while not self.closed:
                header = await self.reader.readexactly(4)
                length, = struct.unpack("!I", header)
                if length == 0 or length > FRAME_MAX:
                    break
                body = await self.reader.readexactly(length)
                obj = json.loads(body.decode("utf-8"))

                # Automatically respond PONG to server-initiated heartbeat PING_PROBE.
                if obj.get("type") == "PING":
                    pong = {"type": "PONG"}
                    if obj.get("request_id"):
                        pong["request_id"] = obj["request_id"]
                    if "ts" in obj:
                        pong["ts"] = obj["ts"]
                    await self.send_tcp(pong)
                    continue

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

                if obj.get("type") == "GAME_OVER":
                    if int(obj.get("room_id") or 0) == self.watching_room_id:
                        self.watching_room_id = 0
                        await self.stop_udp()

                if obj.get("type") == "WATCH_OK":
                    rid = obj.get("room_id")
                    uport = obj.get("udp_port")
                    tok = obj.get("token")
                    if rid and uport and tok:
                        self.watching_room_id = int(rid)
                        try:
                            await self.start_udp(int(rid), int(uport), str(tok))
                        except OSError as exc:
                            log.warning("UDP spectator socket failed: %s", exc)

                if not self.ws.closed:
                    await self.ws.send_str(json.dumps(obj, separators=(",", ":")))
        except (asyncio.IncompleteReadError, ConnectionError, OSError, json.JSONDecodeError):
            pass
        finally:
            await self.close()

    async def close(self):
        if self.closed:
            return
        self.closed = True
        await self.stop_udp()
        if self.writer:
            try:
                self.writer.close()
                await self.writer.wait_closed()
            except Exception:
                pass
        if not self.ws.closed:
            await self.ws.close()


async def handle_ws(request):
    ws = web.WebSocketResponse(heartbeat=25.0)
    await ws.prepare(request)
    tcp_host = request.app["tcp_host"]
    tcp_port = request.app["tcp_port"]
    session = ClientBridgeSession(ws, tcp_host, tcp_port)
    try:
        await session.start()
    except OSError as exc:
        await ws.send_str(json.dumps({
            "type": "DISCONNECTED",
            "detail": f"Cannot reach chess-server at {tcp_host}:{tcp_port} ({exc})",
        }))
        await ws.close()
        return ws

    reader_task = asyncio.create_task(session.tcp_to_ws_loop())
    try:
        async for msg in ws:
            if msg.type == WSMsgType.TEXT:
                try:
                    obj = json.loads(msg.data)
                    if isinstance(obj, dict):
                        if obj.get("type") == "WATCH_LEAVE":
                            session.watching_room_id = 0
                            await session.stop_udp()
                        await session.send_tcp(obj)
                except (ValueError, OSError):
                    break
            elif msg.type in (WSMsgType.ERROR, WSMsgType.CLOSE):
                break
    finally:
        await session.close()
        reader_task.cancel()
        try:
            await reader_task
        except asyncio.CancelledError:
            pass
    return ws


async def handle_index(_request):
    return web.FileResponse(WEB_DIR / "index.html")


async def handle_health(request):
    return web.json_response({
        "status": "ok",
        "backend_tcp": f"{request.app['tcp_host']}:{request.app['tcp_port']}",
        "backend_udp": f"{request.app['tcp_host']}:{request.app['tcp_port'] + 1}",
    })


def create_app(tcp_host, tcp_port):
    app = web.Application()
    app["tcp_host"] = tcp_host
    app["tcp_port"] = tcp_port
    app.router.add_get("/", handle_index)
    app.router.add_get("/ws", handle_ws)
    app.router.add_get("/health", handle_health)
    if FONTS_DIR.is_dir():
        app.router.add_static("/fonts", FONTS_DIR)
    if AUDIO_DIR.is_dir():
        app.router.add_static("/audio", AUDIO_DIR)
    return app


def main():
    parser = argparse.ArgumentParser(description="Chess Network Lab WebSocket <-> Raw TCP/UDP Gateway")
    parser.add_argument("--listen-host", default="127.0.0.1")
    parser.add_argument("--listen-port", type=int, default=8080)
    parser.add_argument("--tcp-host", default="auto", help="IP of chess-server ('auto' detects WSL2 IP on Windows)")
    parser.add_argument("--tcp-port", type=int, default=5555)
    args = parser.parse_args()

    tcp_host = detect_wsl_ip() if args.tcp_host == "auto" else args.tcp_host
    log.info(
        "Web Gateway http://%s:%d -> raw C chess-server TCP %s:%d / UDP %s:%d",
        args.listen_host, args.listen_port, tcp_host, args.tcp_port, tcp_host, args.tcp_port + 1,
    )
    web.run_app(create_app(tcp_host, args.tcp_port), host=args.listen_host, port=args.listen_port, print=None)


if __name__ == "__main__":
    main()
