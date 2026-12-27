"""
gui_smoke.py - Smoke test giao diện GTK 4 với máy chủ TCP chess-server thực tế

Mục đích: Chạy thử hai cửa sổ GTK 4 (test-gui) kết nối trực tiếp tới chess-server
          không dùng mock TCP (thường chạy trong xvfb-run trên Linux).
Luồng xử lý chính:
  - Bước 1: Xin một cổng TCP trống cục bộ và tạo thư mục/SQLite tạm cô lập.
  - Bước 2: Khởi chạy chess-server và chờ đến khi chấp nhận kết nối TCP.
  - Bước 3: Mở song song 2 tiến trình GTK cho 'Loc' và 'Viet' rồi chờ mã thoát.
  - Bước 4: Đảm bảo dọn sạch toàn bộ tiến trình con và server trong khối finally.
Người phụ trách: Nguyễn Sĩ Lộc (Kiểm thử giao diện PySide6 & smoke test GTK 4).
"""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
# Bước 1: Chọn ngẫu nhiên một cổng TCP trống trên 127.0.0.1 để tránh xung đột port.
with socket.socket() as probe:
    probe.bind(('127.0.0.1', 0))
    port = str(probe.getsockname()[1])
# Bước 2: Chạy chess-server trên SQLite tạm để không ảnh hưởng dữ liệu chính.
with tempfile.TemporaryDirectory(prefix='chess-gui-') as folder:
    server = subprocess.Popen(['./build/chess-server', '127.0.0.1', port, str(Path(folder) / 'test.db')], stdout=subprocess.DEVNULL)
    children = []
    try:
        # Chờ tối đa ~3 giây tới khi server mở socket lắng nghe thành công.
        for attempt in range(60):
            try:
                with socket.create_connection(('127.0.0.1', int(port)), timeout=1):
                    break
            except OSError:
                time.sleep(.05)
        else:
            raise AssertionError('Server not ready')
        # Bước 3: Khởi chạy 2 tiến trình GUI GTK 4 song song dùng callback thật để tương tác qua TCP.
        for name in ['Loc', 'Viet']:
            children.append(subprocess.Popen(['./build/test-gui', name, port]))
        codes = [process.wait(timeout=30) for process in children]
        assert codes == [0, 0], codes
        print('PASS two GTK windows with a real server; screenshots in build/gui-Loc.png and build/gui-Viet.png')
    finally:
        # Bước 4: Thu hồi toàn bộ tiến trình con còn sót và tắt server an toàn.
        for process in children:
            if process.poll() is None:
                process.kill(); process.wait()
        server.terminate(); server.wait(timeout=5)
