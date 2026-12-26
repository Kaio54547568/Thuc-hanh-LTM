CC = gcc
PKG_CONFIG ?= pkg-config
PYTHON ?= python3
CPPFLAGS += -Icommon -Iserver -Ivendor -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra -Wpedantic
COMMON = common/net.c common/protocol.c vendor/cJSON.c
SERVER_SRCS = server/main.c server/match.c server/chess.c server/storage.c server/log.c \
              server/auth.c server/crypto.c server/udp.c server/tournament.c server/ai.c server/rating.c server/matchmake.c server/clock.c
CLIENT_PARTS = client/net_worker.c client/i18n.c client/ui_board.c client/ui_lobby.c client/ui_replay.c client/ui_tournament.c
ifeq ($(OS),Windows_NT)
EXE = .exe
NETLIB = -lws2_32
PTHREAD_LIB =
else
PTHREAD_LIB = -pthread
endif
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
XVFB := $(shell command -v xvfb-run 2>/dev/null)
.PHONY: all core gui python-ui test integration gui-test clean
all: core gui python-ui
python-ui: build/chess-bridge$(EXE)

build/chess-bridge$(EXE): client/bridge.c client/bridge.h client/net_worker.c $(COMMON) common/*.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(shell $(PKG_CONFIG) --cflags glib-2.0) client/bridge.c $(COMMON) -o $@ $(shell $(PKG_CONFIG) --libs glib-2.0) $(NETLIB)
core: build/chess-server$(EXE) build/test-core$(EXE)
gui: build/chess-client$(EXE)
build:
	mkdir -p build
build/chess-server$(EXE): $(SERVER_SRCS) $(COMMON) common/*.h server/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SQL_FLAGS) $(CRYPTO_FLAGS) $(SERVER_SRCS) $(COMMON) -o $@ $(SQL_LIBS) $(CRYPTO_LIBS) $(NETLIB) $(PTHREAD_LIB) -lm
build/chess-client$(EXE): client/main.c $(CLIENT_PARTS) $(COMMON) common/*.h client/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_FLAGS) client/main.c $(CLIENT_PARTS) $(COMMON) -o $@ $(GTK_LIBS) $(NETLIB)
build/test-core$(EXE): tests/test_core.c server/chess.c server/storage.c server/ai.c server/rating.c server/clock.c server/crypto.c $(COMMON) common/*.h server/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SQL_FLAGS) $(CRYPTO_FLAGS) tests/test_core.c server/chess.c server/storage.c server/ai.c server/rating.c server/clock.c server/crypto.c $(COMMON) -o $@ $(SQL_LIBS) $(CRYPTO_LIBS) $(NETLIB) -lm
test: core
	./build/test-core$(EXE)
integration: core
	$(PYTHON) tests/integration.py
build/test-gui$(EXE): tests/test_gui.c client/main.c $(CLIENT_PARTS) $(COMMON) common/*.h client/*.h vendor/cJSON.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GTK_FLAGS) tests/test_gui.c $(CLIENT_PARTS) $(COMMON) -o $@ $(GTK_LIBS) $(NETLIB)
gui-test: core build/test-gui$(EXE)
	GTK_A11Y=none GSK_RENDERER=cairo $(if $(XVFB),$(XVFB) -a ,)$(PYTHON) tests/gui_smoke.py
stress-test: core
	$(PYTHON) tests/stress_test.py
clean:
	rm -rf build/chess-server* build/chess-client* build/chess-bridge* build/test-core* build/test-gui*
