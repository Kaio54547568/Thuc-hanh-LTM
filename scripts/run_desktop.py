"""Start native Qt desktop; optionally build/start the local C server."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", action="store_true")
    args = parser.parse_args()
    os.chdir(ROOT)
    if args.server:
        distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
        prefix = (["wsl", "-d", distro, "--"] if distro else ["wsl", "--"]) if os.name == "nt" else []
        subprocess.run(prefix + ["make", "core", "python-ui"], check=True)
        running = subprocess.run(prefix + ["pgrep", "-x", "chess-server"], stdout=subprocess.DEVNULL, check=False)
        if running.returncode != 0:
            with open(ROOT / "build" / "server-run.log", "ab", buffering=0) as log:
                subprocess.Popen(prefix + ["./build/chess-server", "127.0.0.1", "5555", "chess.db"],
                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                    creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
                    start_new_session=os.name != "nt")
    sys.path.insert(0, str(ROOT))
    try:
        from desktop.main import main as desktop_main
    except ImportError as exc:
        raise SystemExit(f"Install dependencies: python -m pip install -r desktop/requirements.txt\n{exc}")
    return desktop_main()


if __name__ == "__main__":
    sys.exit(main())
