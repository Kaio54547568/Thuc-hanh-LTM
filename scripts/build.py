"""
build.py - Điểm vào biên dịch đa nền tảng cho dự án Chess Network Lab.

Mục đích:
  Biên dịch server C, unit test, GTK4 client và cầu nối Python bridge mà không
  phụ thuộc cú pháp shell đặc thù, hỗ trợ cả đường dẫn chứa ký tự Unicode trên Windows.

Luồng xử lý chính:
  1. Dò trình biên dịch GCC và công cụ pkg-config trên hệ thống hiện tại.
  2. Phân giải cờ biên dịch/liên kết cho từng thư viện phụ thuộc (sqlite3, libcrypto, gtk4, glib-2.0).
  3. Biên dịch các target được chọn (core, gui, python-ui, all) và chạy test/integration nếu yêu cầu.

Người phụ trách: Dùng chung cả nhóm (Đinh Ngọc Khánh, Tạ Hoàng Việt, Nguyễn Sĩ Lộc).
"""
import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
EXE = '.exe' if os.name == 'nt' else ''
# Bước 1: Tìm trình biên dịch C và bổ sung thư mục chứa GCC vào PATH (hữu ích với MSYS2 trên Windows).
CC = shutil.which(os.environ.get('CC', 'gcc'))
if not CC:
    sys.exit('GCC not found. Install build-essential (Ubuntu) or an MSYS2 UCRT64 toolchain (Windows).')
os.environ['PATH'] = str(Path(CC).parent) + os.pathsep + os.environ.get('PATH', '')
PKG = shutil.which('pkg-config')
# Dùng chuẩn C11 nghiêm ngặt cùng bộ cảnh báo cao để phát hiện lỗi sớm khi biên dịch đa nền tảng.
FLAGS = ['-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Wpedantic', '-D_POSIX_C_SOURCE=200809L', '-Icommon', '-Iserver', '-Ivendor']
COMMON = ['common/net.c', 'common/protocol.c', 'vendor/cJSON.c']
# Trên Windows liên kết Winsock (-lws2_32); trên Linux/macOS dùng pthread cho tác vụ nền AI.
NET = ['-lws2_32', '-lm'] if os.name == 'nt' else ['-pthread', '-lm']


def package(name, option):
    """Truy vấn cờ biên dịch hoặc cờ liên kết của một thư viện qua pkg-config.

    Tham số:
      name: Tên gói pkg-config (ví dụ: 'sqlite3', 'gtk4', 'libcrypto').
      option: Tùy chọn truy vấn ('--cflags' hoặc '--libs').

    Giá trị trả về:
      Danh sách chuỗi cờ đã tách an toàn bằng shlex.split.
    """
    if not PKG:
        sys.exit('pkg-config not found.')
    result = subprocess.run([PKG, option, name], text=True, capture_output=True)
    if result.returncode:
        sys.exit(f'Missing dependency {name}. See README.md.\n{result.stderr}')
    return shlex.split(result.stdout)


def compile_target(name, sources, packages, extra_libs=()):
    """Biên dịch một mục tiêu thực thi C cùng nhóm tệp mã nguồn dùng chung.

    Tham số:
      name: Tên tệp đầu ra trong thư mục build/ (không kèm đuôi .exe).
      sources: Danh sách tệp nguồn .c riêng của mục tiêu.
      packages: Danh sách gói thư viện bắt buộc phân giải qua pkg-config.
      extra_libs: Cờ thư viện dự phòng (hiện dùng cho libcrypto khi pkg-config không khai báo).
    """
    target = str(Path('build') / (name + EXE))
    cflags, libs = [], []
    # Bước 1: Thu thập cờ biên dịch và thư viện cho từng gói bắt buộc.
    for dependency in packages:
        cflags += package(dependency, '--cflags')
        libs += package(dependency, '--libs')
    # Bước 2: Ưu tiên dò libcrypto qua pkg-config; nếu không có thì dùng danh sách cờ dự phòng.
    if extra_libs:
        if PKG and subprocess.run([PKG, '--exists', 'libcrypto'], capture_output=True).returncode == 0:
            cflags += package('libcrypto', '--cflags')
            libs += package('libcrypto', '--libs')
        else:
            libs += list(extra_libs)
    # Bước 3: Gọi GCC với danh sách đối số dạng mảng để tránh lỗi tách chuỗi với đường dẫn Unicode/dấu cách.
    subprocess.run([CC, *FLAGS, *cflags, *sources, *COMMON, '-o', target, *libs, *NET], check=True)
    print('Built', target, flush=True)


def main():
    """Phân tích tham số dòng lệnh và điều phối biên dịch/kiểm thử theo target chỉ định."""
    parser = argparse.ArgumentParser()
    parser.add_argument('target', choices=['core', 'gui', 'all', 'test', 'integration', 'python-ui'], nargs='?', default='core')
    args = parser.parse_args()
    Path('build').mkdir(exist_ok=True)
    # Bước 1: Biên dịch cầu nối chess-bridge phục vụ Desktop UI Python (PySide6).
    if args.target in ('python-ui', 'all'):
        compile_target('chess-bridge', ['client/bridge.c'], ['glib-2.0'])
    # Bước 2: Biên dịch server lõi TCP/UDP và binary unit test.
    if args.target in ('core', 'all', 'test', 'integration'):
        compile_target('chess-server', [
            'server/main.c', 'server/match.c', 'server/chess.c', 'server/storage.c', 'server/log.c',
            'server/auth.c', 'server/crypto.c', 'server/udp.c', 'server/tournament.c', 'server/ai.c', 'server/rating.c', 'server/matchmake.c', 'server/clock.c'
        ], ['sqlite3'], extra_libs=['-lcrypto'])
        compile_target('test-core', ['tests/test_core.c', 'server/chess.c', 'server/storage.c', 'server/ai.c', 'server/rating.c', 'server/clock.c', 'server/crypto.c'], ['sqlite3'], extra_libs=['-lcrypto'])
    # Bước 3: Biên dịch ứng dụng GTK4 gốc khi chọn target gui hoặc all.
    if args.target in ('gui', 'all'):
        compile_target('chess-client', [
            'client/main.c', 'client/net_worker.c', 'client/i18n.c', 'client/ui_board.c',
            'client/ui_lobby.c', 'client/ui_replay.c', 'client/ui_tournament.c'
        ], ['gtk4'])
    # Bước 4: Thực thi bộ kiểm thử tương ứng sau khi biên dịch thành công.
    if args.target == 'test':
        subprocess.run([str(ROOT / 'build' / ('test-core' + EXE))], check=True)
    if args.target == 'integration':
        subprocess.run([sys.executable, 'tests/integration.py'], check=True)


if __name__ == '__main__':
    main()
