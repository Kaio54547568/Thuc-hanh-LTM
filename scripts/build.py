"""Portable build entry point, including Windows workspaces with Unicode names."""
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
CC = shutil.which(os.environ.get('CC', 'gcc'))
if not CC:
    sys.exit('GCC not found. Install build-essential (Ubuntu) or an MSYS2 UCRT64 toolchain (Windows).')
os.environ['PATH'] = str(Path(CC).parent) + os.pathsep + os.environ.get('PATH', '')
PKG = shutil.which('pkg-config')
FLAGS = ['-std=c11', '-O2', '-g', '-Wall', '-Wextra', '-Wpedantic', '-D_POSIX_C_SOURCE=200809L', '-Icommon', '-Iserver', '-Ivendor']
COMMON = ['common/net.c', 'common/protocol.c', 'vendor/cJSON.c']
NET = ['-lws2_32', '-lm'] if os.name == 'nt' else ['-pthread', '-lm']


def package(name, option):
    if not PKG:
        sys.exit('pkg-config not found.')
    result = subprocess.run([PKG, option, name], text=True, capture_output=True)
    if result.returncode:
        sys.exit(f'Missing dependency {name}. See README.md.\n{result.stderr}')
    return shlex.split(result.stdout)


def compile_target(name, sources, packages, extra_libs=()):
    target = str(Path('build') / (name + EXE))
    cflags, libs = [], []
    for dependency in packages:
        cflags += package(dependency, '--cflags')
        libs += package(dependency, '--libs')
    if extra_libs:
        if PKG and subprocess.run([PKG, '--exists', 'libcrypto'], capture_output=True).returncode == 0:
            cflags += package('libcrypto', '--cflags')
            libs += package('libcrypto', '--libs')
        else:
            libs += list(extra_libs)
    subprocess.run([CC, *FLAGS, *cflags, *sources, *COMMON, '-o', target, *libs, *NET], check=True)
    print('Built', target, flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('target', choices=['core', 'gui', 'all', 'test', 'integration', 'python-ui'], nargs='?', default='core')
    args = parser.parse_args()
    Path('build').mkdir(exist_ok=True)
    if args.target in ('python-ui', 'all'):
        compile_target('chess-bridge', ['client/bridge.c'], ['glib-2.0'])
    if args.target in ('core', 'all', 'test', 'integration'):
        compile_target('chess-server', [
            'server/main.c', 'server/match.c', 'server/chess.c', 'server/storage.c', 'server/log.c',
            'server/auth.c', 'server/crypto.c', 'server/udp.c', 'server/tournament.c', 'server/ai.c', 'server/rating.c', 'server/matchmake.c', 'server/clock.c'
        ], ['sqlite3'], extra_libs=['-lcrypto'])
        compile_target('test-core', ['tests/test_core.c', 'server/chess.c', 'server/storage.c', 'server/ai.c', 'server/rating.c', 'server/clock.c', 'server/crypto.c'], ['sqlite3'], extra_libs=['-lcrypto'])
    if args.target in ('gui', 'all'):
        compile_target('chess-client', [
            'client/main.c', 'client/net_worker.c', 'client/i18n.c', 'client/ui_board.c',
            'client/ui_lobby.c', 'client/ui_replay.c', 'client/ui_tournament.c'
        ], ['gtk4'])
    if args.target == 'test':
        subprocess.run([str(ROOT / 'build' / ('test-core' + EXE))], check=True)
    if args.target == 'integration':
        subprocess.run([sys.executable, 'tests/integration.py'], check=True)


if __name__ == '__main__':
    main()
