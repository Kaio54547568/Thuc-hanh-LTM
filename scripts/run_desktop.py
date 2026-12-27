"""Start native Qt desktop; optionally build/start the local C server."""
import argparse
import os
from pathlib import Path
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def tcp_port_open(host: str, port: int, timeout: float = 0.25) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", action="store_true")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=5555)
    args = parser.parse_args()
    os.chdir(ROOT)
    if args.server:
        distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
        prefix = (["wsl", "-d", distro, "--"] if distro else ["wsl", "--"]) if os.name == "nt" else []
        subprocess.run(prefix + ["make", "core", "python-ui"], check=True)
        if not tcp_port_open(args.host, args.port):
            with open(ROOT / "build" / "server-run.log", "ab", buffering=0) as log:
                proc = subprocess.Popen(
                    prefix + ["./build/chess-server", args.host, str(args.port), "chess.db"],
                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                    creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
                    start_new_session=os.name != "nt",
                )
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                if tcp_port_open(args.host, args.port):
                    break
                if proc.poll() is not None:
                    raise SystemExit(
                        f"chess-server exited early (code {proc.returncode}); check build/server-run.log"
                    )
                time.sleep(0.1)
    sys.path.insert(0, str(ROOT))
    try:
        from desktop.main import main as desktop_main
    except ImportError as exc:
        raise SystemExit(f"Install dependencies: python -m pip install -r desktop/requirements.txt\n{exc}")
    return desktop_main()


if __name__ == "__main__":
    sys.exit(main())
