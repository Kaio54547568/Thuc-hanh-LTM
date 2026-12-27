# Makefile - Cấu hình biên dịch và kiểm thử dự án Chess Network Lab
#
# Mục đích:
#   Điều phối biên dịch toàn bộ thành phần C (server, GTK client, Python bridge,
#   unit test, GUI test) và chạy các bộ kiểm thử/integration/stress test.
#
# Luồng xử lý chính:
#   1. Khai báo trình biên dịch, cờ chuẩn C11 nghiêm ngặt và danh sách mã nguồn.
#   2. Dò thư viện phụ thuộc theo hệ điều hành (Windows/POSIX) qua pkg-config.
#   3. Định nghĩa các target build (core, gui, python-ui) và target kiểm thử.
#
# Người phụ trách: Dùng chung cả nhóm (Đinh Ngọc Khánh, Tạ Hoàng Việt, Nguyễn Sĩ Lộc).

# Cấu hình trình biên dịch, công cụ phụ trợ và cờ cảnh báo chuẩn C11
CC = gcc
PKG_CONFIG ?= pkg-config
PYTHON ?= python3
CPPFLAGS += -Icommon -Iserver -Ivendor -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra -Wpedantic

# Nhóm tệp mã nguồn dùng chung, server C và GTK client
COMMON = common/net.c common/protocol.c vendor/cJSON.c
SERVER_SRCS = server/main.c server/match.c server/chess.c server/storage.c server/log.c \
              server/auth.c server/crypto.c server/udp.c server/tournament.c server/ai.c server/rating.c server/matchmake.c server/clock.c
CLIENT_PARTS = client/net_worker.c client/i18n.c client/ui_board.c client/ui_lobby.c client/ui_replay.c client/ui_tournament.c

# Phân tách thư viện socket/luồng theo nền tảng (Winsock trên Windows, pthread trên POSIX)
ifeq ($(OS),Windows_NT)
EXE = .exe
NETLIB = -lws2_32
PTHREAD_LIB =
else
PTHREAD_LIB = -pthread
endif

# Dò cờ biên dịch/liên kết cho sqlite3, OpenSSL libcrypto và GTK4 qua pkg-config
ifeq ($(shell command -v $(PKG_CONFIG) >/dev/null 2>&1 && echo ok),ok)
SQL_FLAGS := $(shell $(PKG_CONFIG) --cflags sqlite3)
SQL_LIBS := $(shell $(PKG_CONFIG) --libs sqlite3)
CRYPTO_FLAGS := $(shell $(PKG_CONFIG) --cflags libcrypto 2>/dev/null)
CRYPTO_LIBS := $(shell $(PKG_CONFIG) --libs libcrypto 2>/dev/null || echo -lcrypto)
GTK_FLAGS = $(shell $(PKG_CONFIG) --cflags gtk4)
GTK_LIBS = $(shell $(PKG_CONFIG) --libs gtk4)
else
SQL_FLAGS :=
SQL_LIBS := -lsqlite3
CRYPTO_FLAGS :=
CRYPTO_LIBS := -lcrypto
GTK_FLAGS =
GTK_LIBS = -lgtk-4
endif

# Tự động dùng xvfb-run nếu có để chạy GUI smoke test ở môi trường không màn hình
XVFB := $(shell command -v xvfb-run 2>/dev/null)

# Các target ảo và nhóm biên dịch mặc định (all, core, gui, python-ui)
.PHONY: all core gui python-ui test integration gui-test clean
all: core gui python-ui
python-ui: build/chess-bridge$(EXE)

# Cầu nối C (shared/executable bridge) kết nối Desktop PySide6 với socket TCP/UDP lõi
build/chess-bridge$(EXE): client/bridge.c client/bridge.h client/net_worker.c $(COMMON) common/*.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(shell $(PKG_CONFIG) --cflags glib-2.0) client/bridge.c $(COMMON) -o $@ $(shell $(PKG_CONFIG) --libs glib-2.0) $(NETLIB)

# Target gom nhóm lõi (server + unit test) và giao diện GTK4
core: build/chess-server$(EXE) build/test-core$(EXE)
gui: build/chess-client$(EXE)

# Tạo thư mục đầu ra build trước khi liên kết các binary
build:
	mkdir -p build

# Biên dịch server cờ vua C (TCP poll event loop, UDP spectator, SQLite, OpenSSL, AI pthread)
build/chess-server$(EXE): $(SERVER_SRCS) $(COMMON) common/*.h server/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SQL_FLAGS) $(CRYPTO_FLAGS) $(SERVER_SRCS) $(COMMON) -o $@ $(SQL_LIBS) $(CRYPTO_LIBS) $(NETLIB) $(PTHREAD_LIB) -lm

# Biên dịch GTK4 desktop client gốc
build/chess-client$(EXE): client/main.c $(CLIENT_PARTS) $(COMMON) common/*.h client/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_FLAGS) client/main.c $(CLIENT_PARTS) $(COMMON) -o $@ $(GTK_LIBS) $(NETLIB)

# Biên dịch bộ unit test kiểm chứng luật cờ, DB, AI, rating, đồng hồ và crypto
build/test-core$(EXE): tests/test_core.c server/chess.c server/storage.c server/ai.c server/rating.c server/clock.c server/crypto.c $(COMMON) common/*.h server/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SQL_FLAGS) $(CRYPTO_FLAGS) tests/test_core.c server/chess.c server/storage.c server/ai.c server/rating.c server/clock.c server/crypto.c $(COMMON) -o $@ $(SQL_LIBS) $(CRYPTO_LIBS) $(NETLIB) -lm

# Khối kiểm thử đơn vị (unit test) chạy trên binary test-core
test: core
	./build/test-core$(EXE)

# Khối kiểm thử tích hợp end-to-end tầng mạng TCP/UDP và giao thức JSON
integration: core
	$(PYTHON) tests/integration.py

# Biên dịch chương trình kiểm thử giao diện GTK4 tự động
build/test-gui$(EXE): tests/test_gui.c client/main.c $(CLIENT_PARTS) $(COMMON) common/*.h client/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_FLAGS) tests/test_gui.c $(CLIENT_PARTS) $(COMMON) -o $@ $(GTK_LIBS) $(NETLIB)

# Chạy smoke test giao diện GTK4 với renderer cairo (hỗ trợ headless qua xvfb-run)
gui-test: core build/test-gui$(EXE)
	GTK_A11Y=none GSK_RENDERER=cairo $(if $(XVFB),$(XVFB) -a ,)$(PYTHON) tests/gui_smoke.py

# Chạy kiểm thử chịu tải đồng thời nhiều client TCP/UDP
stress-test: core
	$(PYTHON) tests/stress_test.py

# Dọn dẹp toàn bộ binary build để đảm bảo biên dịch lại sạch
clean:
	rm -rf build/chess-server* build/chess-client* build/chess-bridge* build/test-core* build/test-gui*
