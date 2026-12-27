"""
run_desktop.py - Trình khởi chạy giao diện Desktop Qt (PySide6) cho Chess Network Lab.

Mục đích:
  Mở ứng dụng Desktop gốc bằng Python/PySide6; tùy chọn tự động biên dịch và khởi chạy
  kèm chess-server C cục bộ (tự định tuyến qua WSL nếu chạy trên Windows).

Luồng xử lý chính:
  1. Đọc tùy chọn dòng lệnh --server.
  2. Nếu bật --server: chạy make core python-ui và bật chess-server ở chế độ nền nếu chưa chạy.
  3. Nạp module desktop.main và chuyển tiếp mã thoát của vòng lặp sự kiện GUI.

Người phụ trách: Dùng chung cả nhóm (Đinh Ngọc Khánh, Tạ Hoàng Việt, Nguyễn Sĩ Lộc).
"""
import argparse
import os
from pathlib import Path
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def tcp_port_open(host: str, port: int, timeout: float = 0.25) -> bool:
    """Kiểm tra cổng TCP tại `host:port` đã sẵn sàng nhận kết nối hay chưa.

    Tham số:
      host: Địa chỉ máy chủ (mặc định loopback `127.0.0.1`).
      port: Số cổng TCP cần thăm dò.
      timeout: Thời gian chờ tối đa (giây) cho mỗi lần thử kết nối.

    Giá trị trả về:
      True nếu kết nối TCP thành công, False nếu bị từ chối hoặc quá thời gian.
    """
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


def main():
    """Khởi động giao diện Desktop PySide6 và (tùy chọn) biên dịch/chạy kèm server C cục bộ.

    Giá trị trả về:
      Mã thoát (exit code) từ desktop.main.
    """
    # Bước 1: Đọc cờ dòng lệnh và chuyển thư mục làm việc về gốc dự án.
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", action="store_true")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=5555)
    args = parser.parse_args()
    os.chdir(ROOT)
    # Bước 2: Nếu có --server, biên dịch phần lõi và bật tiến trình chess-server chạy tách phiên.
    if args.server:
        # Trên Windows, chuyển lệnh make/pgrep/chess-server vào WSL vì server C dùng POSIX socket/poll.
        distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
        prefix = (["wsl", "-d", distro, "--"] if distro else ["wsl", "--"]) if os.name == "nt" else []
        subprocess.run(prefix + ["make", "core", "python-ui"], check=True)
        # Chỉ bật server mới khi cổng TCP chưa mở để tránh xung đột với tiến trình đang chạy.
        if not tcp_port_open(args.host, args.port):
            # Tách session/ẩn cửa sổ console để server chạy nền độc lập và ghi log vào build/server-run.log.
            with open(ROOT / "build" / "server-run.log", "ab", buffering=0) as log:
                proc = subprocess.Popen(
                    prefix + ["./build/chess-server", args.host, str(args.port), "chess.db"],
                    stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                    creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0,
                    start_new_session=os.name != "nt",
                )
            # Chờ tối đa 5 giây cho tới khi cổng TCP mở hoặc phát hiện server thoát sớm.
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                if tcp_port_open(args.host, args.port):
                    break
                if proc.poll() is not None:
                    raise SystemExit(
                        f"chess-server exited early (code {proc.returncode}); check build/server-run.log"
                    )
                time.sleep(0.1)
    # Bước 3: Bổ sung gốc dự án vào sys.path và chuyển quyền điều khiển cho ứng dụng PySide6.
    sys.path.insert(0, str(ROOT))
    try:
        from desktop.main import main as desktop_main
    except ImportError as exc:
        raise SystemExit(f"Install dependencies: python -m pip install -r desktop/requirements.txt\n{exc}")
    return desktop_main()


if __name__ == "__main__":
    sys.exit(main())
