"""Qt desktop entry point: python -m desktop.main.

Only widgets/state live here. Transport uses asynchronous QProcess signals to
the original C TCP/UDP worker; server remains authoritative for moves and clocks.
"""
import json
import re
import sys
import time
import os
from pathlib import Path
from PySide6.QtGui import QFontDatabase, QFont, QColor
from shiboken6 import isValid
from PySide6.QtCore import Qt, QTimer, QProcess, QPropertyAnimation, QEasingCurve
from PySide6.QtWidgets import (QApplication, QMainWindow, QStackedWidget, QMessageBox,
    QListWidgetItem, QTableWidgetItem, QDialog, QVBoxLayout, QPlainTextEdit, QFileDialog, QGraphicsOpacityEffect)
from desktop.core.theme_manager import ThemeManager, load_kaio_fonts, build_stylesheet
from desktop.core.audio_manager import AudioManager
from desktop.core.transport import Transport
from desktop.widgets.common import label, button
from desktop.widgets.board_2d import INITIAL, square
from desktop.widgets.elo_chart import elo_tier_label, elo_tier_color
from desktop.widgets.settings_dialog import SettingsDialog
from desktop.views.auth_view import AuthView
from desktop.views.lobby_view import LobbyView
from desktop.views.match_view import MatchView


def fen_board(fen):
    board = ""
    for char in fen.split(" ")[0]:
        if char.isdigit():
            board += "." * int(char)
        elif char != "/":
            board += char
    return board if len(board) == 64 else INITIAL


class ChessWindow(QMainWindow):
    def __init__(self, config_path=None):
        super().__init__()
        load_kaio_fonts()
        self.setWindowTitle("Cờ Vua Mạng · Kaio Desktop")
        self.resize(1360, 860)
        self.setMinimumSize(1024, 700)
        self.settings = ThemeManager(config_path)
        self.audio = AudioManager(self.settings, self)
        self._last_appearance = ""
        self._fade_anim = None
        self.translations = []
        self.username = ""
        self.elo = 1200
        self.token = ""  # memory only
        self.connected = self.playing = self.watching = self.replaying = False
        self.room = -1
        self.state = {}
        self.initial_board = INITIAL
        self.captured = {"white": [], "black": []}
        self.replay = []
        self.rtt = 0
        self.ping_sent = 0
        self.udp_seq = 0
        self.udp_viewers = 0
        self.legal_request = ""
        self.pending_exit_room = -1
        self.pending_exit_side = ""
        self.pending_sync_moves_room = -1
        self.auth_failed = False
        self.pending_close = False
        self.transport = Transport(self)
        self.transport.event.connect(self.on_event)
        self.transport.failed.connect(self.notice)
        self.transport.closed.connect(self.disconnected)
        self.stack = QStackedWidget()
        self.setCentralWidget(self.stack)
        self.auth = AuthView(self)
        self.lobby = LobbyView(self)
        self.match = MatchView(self)
        for view in (self.auth, self.lobby, self.match):
            self.stack.addWidget(view)
        self.settings.changed.connect(self.retranslate)
        self.ping_timer = QTimer(self)
        self.ping_timer.timeout.connect(self.ping)
        self.ping_timer.start(5000)
        self.apply_appearance()
        self.update_audio_labels()
        self.statusBar().showMessage(self.settings.tr("Sẵn sàng", "Ready"))
        self.lobby_timer = QTimer(self)
        self.lobby_timer.timeout.connect(self.refresh_live)
        self.lobby_timer.start(10000)

    def apply_appearance(self):
        mode = self.settings.data.get("appearance", "light")
        if mode != self._last_appearance:
            self._last_appearance = mode
            self.setStyleSheet(build_stylesheet(mode))

    def toggle_appearance(self):
        cur = self.settings.data.get("appearance", "light")
        self.settings.set(appearance="dark" if cur == "light" else "light")

    def toggle_music(self):
        cur = bool(self.settings.data.get("music", True))
        self.settings.set(music=not cur)

    def toggle_sound(self):
        cur = bool(self.settings.data.get("sound", True))
        self.settings.set(sound=not cur)

    def update_audio_labels(self):
        music_on = bool(self.settings.data.get("music", True))
        sound_on = bool(self.settings.data.get("sound", True))
        auth_music = self.settings.tr(
            "Nhạc nền: Bật" if music_on else "Nhạc nền: Tắt",
            "BGM: On" if music_on else "BGM: Off",
        )
        short_music = self.settings.tr(
            "Nhạc: Bật" if music_on else "Nhạc: Tắt",
            "BGM: On" if music_on else "BGM: Off",
        )
        sound_text = self.settings.tr(
            "Tiếng: Bật" if sound_on else "Tiếng: Tắt",
            "SFX: On" if sound_on else "SFX: Off",
        )
        music_tip = self.settings.tr("Bật / tắt nhạc nền", "Toggle background music")
        sound_tip = self.settings.tr("Bật / tắt hiệu ứng âm thanh (SFX)", "Toggle sound effects (SFX)")

        self.auth.music_btn.setText(auth_music)
        self.lobby.music_btn.setText(short_music)
        self.match.music_btn.setText(short_music)
        for btn in (self.auth.music_btn, self.lobby.music_btn, self.match.music_btn):
            btn.setToolTip(music_tip)

        for btn in (self.auth.sound_btn, self.lobby.sound_btn, self.match.sound_btn):
            btn.setText(sound_text)
            btn.setToolTip(sound_tip)

    update_music_labels = update_audio_labels

    def switch_view(self, widget):
        if self.stack.currentWidget() is widget:
            return
        self.stack.setCurrentWidget(widget)
        if os.environ.get("QT_QPA_PLATFORM") == "offscreen":
            return
        effect = QGraphicsOpacityEffect(widget)
        widget.setGraphicsEffect(effect)
        anim = QPropertyAnimation(effect, b"opacity", self)
        anim.setDuration(170)
        anim.setStartValue(0.35)
        anim.setEndValue(1.0)
        anim.setEasingCurve(QEasingCurve.OutCubic)
        anim.finished.connect(lambda: widget.setGraphicsEffect(None) if isValid(widget) else None)
        self._fade_anim = anim
        anim.start()

    def lab(self, vi, en, role=None):
        w = label(self.settings.tr(vi, en), role)
        if vi:
            self.translations.append((w, vi, en))
        return w

    def btn(self, vi, en, callback=None, primary=False, role=None):
        w = button(self.settings.tr(vi, en), callback, primary, role)
        self.translations.append((w, vi, en))
        return w

    def retranslate(self):
        self.apply_appearance()
        self.translations = [(w, vi, en) for w, vi, en in self.translations if isValid(w)]
        for widget, vi, en in self.translations:
            widget.setText(self.settings.tr(vi, en))
        self.update_music_labels()
        self.update_identity()
        self.match.update_controls()
        if self.state:
            self.match.update_names()

    def toggle_language(self):
        self.settings.set(language="en" if self.settings.data["language"] == "vi" else "vi")

    def open_settings(self):
        dialog = SettingsDialog(self.settings, self)
        dialog.exec()

    def authenticate(self, mode):
        name = self.auth.name.text().strip()
        if mode != 3 and not re.fullmatch(r"[A-Za-z0-9_]{1,24}", name):
            self.notice(self.settings.tr("Tên cần 1–24 chữ ASCII, số hoặc dấu _.", "Use 1–24 ASCII letters, digits or underscores."))
            return
        if mode in (1, 2) and not self.auth.password.text():
            self.notice(self.settings.tr("Vui lòng nhập mật khẩu.", "Enter your password."))
            return
        self.username = name
        self.auth_failed = False
        host, port = self.auth.host.text().strip(), self.auth.port.value()
        self.settings.set(host=host, port=port)
        self.auth.error.setText(self.settings.tr("Đang kết nối…", "Connecting…"))
        self.auth.busy(True)
        if not self.transport.connect_to(dict(host=host, port=port, name=name,
                password=self.auth.password.text(), auth_mode=mode, session_token=self.token)):
            self.auth.busy(False)
        self.auth.password.clear()

    def send(self, kind, **fields):
        if self.connected:
            request = self.transport.send(kind, **fields)
            if kind == "LEGAL_MOVES":
                self.legal_request = request
            return request
        else:
            self.notice(self.settings.tr("Chưa kết nối server.", "Connect to the server first."))

    def notice(self, text):
        self.statusBar().showMessage(text)
        self.auth.error.setText(text)
        self.auth.error.setVisible(bool(text))

    def _rtt_role(self):
        if not self.connected:
            return "rttBad"
        if self.rtt <= 60:
            return "rttGood"
        if self.rtt <= 180:
            return "rttMid"
        return "rttBad"

    def update_identity(self):
        self.lobby.avatar.setText(self.username[:1].upper() if self.username else "?")
        tier = elo_tier_label(self.elo, self.settings.data.get("language", "vi"))
        self.lobby.identity.setText(f"{self.username} · {self.elo} · {tier}")
        self.update_music_labels()
        rtt_role = self._rtt_role()
        ping = f"RTT TCP · {self.rtt} ms" if self.connected else "Offline"
        self.lobby.ping.setObjectName(rtt_role)
        self.lobby.ping.setText("• " + ping)
        self.lobby.ping.style().unpolish(self.lobby.ping)
        self.lobby.ping.style().polish(self.lobby.ping)
        if self.watching:
            seq_txt = f"seq #{self.udp_seq} · " if self.udp_seq > 0 else ""
            view_txt = f"{self.udp_viewers} " + self.settings.tr("khán giả", "viewers") + " · "
            self.match.connection.setObjectName("udpBadge")
            self.match.connection.setText(f"UDP Live · {seq_txt}{view_txt}{ping}")
        else:
            self.match.connection.setObjectName(rtt_role)
            self.match.connection.setText("• " + ping)
        self.match.connection.style().unpolish(self.match.connection)
        self.match.connection.style().polish(self.match.connection)

    def ping(self):
        if self.connected:
            self.ping_sent = int(time.monotonic() * 1000)
            self.send("PING", ts=self.ping_sent, last_rtt_ms=self.rtt)

    def refresh_live(self):
        if self.connected and self.stack.currentWidget() is self.lobby and self.lobby.pages.currentIndex() == 3:
            self.send("LIST_ROOMS")
            self.send("TOURNAMENT_LIST")

    def disconnect(self):
        if self.playing:
            if QMessageBox.question(self, "Disconnect", self.settings.tr("Ngắt kết nối sẽ rời ván đang chơi. Tiếp tục?", "Disconnect from your active game?")) != QMessageBox.Yes:
                return
        self.token = ""
        self.transport.disconnect()

    def disconnected(self):
        self.connected = self.playing = self.watching = self.replaying = False
        self.match.board.interactive = False
        self.room = -1
        self.state = {}
        self.auth.busy(False)
        self.auth.resume.setVisible(bool(self.token))
        self.switch_view(self.auth)
        self.update_identity()
        self.lobby.players.clear()
        self.lobby.invites.clear()
        if self.pending_close:
            self.close()

    def on_event(self, event):
        kind = event.get("type", "")
        if kind in ("WELCOME", "AUTH_OK"):
            self.connected = True
            self.username = event.get("username", self.username)
            self.elo = event.get("elo", 1200)
            self.token = event.get("session_token", "")
            self.auth.busy(False)
            self.lobby.profile_name.setText(self.username)
            self.switch_view(self.lobby)
            self.update_identity()
            self.ping()
            self.send("LIST")
        elif kind == "ERROR":
            # Final STATE can precede GAME_OVER: discard only a stale legal-hint reply.
            if (not self.playing and event.get("code") == "NOT_IN_GAME"
                    and event.get("request_id") == self.legal_request):
                return
            self.notice(f"{event.get('code', '')}: {event.get('detail', '')}")
            if not self.connected:
                self.auth_failed = True
                self.transport.disconnect()
        elif kind == "DISCONNECTED":
            if not self.auth_failed:
                self.notice(self.settings.tr("Đã ngắt kết nối: ", "Disconnected: ") + event.get("detail", ""))
            self.transport.disconnect()
        elif kind == "PONG":
            stamp = event.get("ts", self.ping_sent)
            self.rtt = max(0, int(time.monotonic() * 1000) - int(stamp))
            self.update_identity()
        elif kind == "LOBBY":
            selected = self.lobby.target.text()
            self.lobby.players.clear()
            for player in event.get("players", []):
                name = player.get("name", "")
                item = QListWidgetItem(f"{name}   ·   {player.get('elo', 1200)} Elo   ·   {player.get('status', '')}   ·   {player.get('latency_ms', 0)} ms")
                item.setData(Qt.UserRole, name)
                self.lobby.players.addItem(item)
                if name == selected:
                    item.setSelected(True)
        elif kind == "INVITE":
            control = self.lobby.time_control_label(event.get("time_control", "untimed"))
            per_player = self.settings.tr("mỗi bên", "per player")
            if event.get("time_control") not in (None, "", "untimed"):
                control = f"{control} {per_player}"
            pos = event.get("queue_pos", self.lobby.invites.count() + 1)
            item = QListWidgetItem(f"#{pos} · {event.get('from')} · {event.get('from_elo', 1200)} Elo · {control}")
            item.setData(Qt.UserRole, event["invite_id"])
            self.lobby.invites.addItem(item)
            self.lobby.invites.setCurrentItem(item)
            self.audio.play_sfx("invite")
        elif kind == "INVITE_CLOSED":
            for row in range(self.lobby.invites.count() - 1, -1, -1):
                if self.lobby.invites.item(row).data(Qt.UserRole) == event.get("invite_id"):
                    self.lobby.invites.takeItem(row)
        elif kind == "STATE":
            self.accept_state(event)
        elif kind == "LEGAL_MOVES_LIST":
            if event.get("room_id") == self.room:
                self.match.board.legal = event.get("moves", [])
                self.match.board.update()
        elif kind == "HINT_RESULT":
            self.match.board.hint = event.get("best_uci", "")
            self.match.board.update()
            self.notice(self.settings.tr("Gợi ý: ", "Hint: ") + event.get("best_uci", ""))
        elif kind == "GAME_OVER":
            gid = event.get("room_id")
            if gid == self.pending_exit_room and self.pending_exit_side:
                after = event.get(self.pending_exit_side + "_elo_after", self.elo)
                self.elo = after
                self.pending_exit_room = -1
                self.pending_exit_side = ""
                self.update_identity()
                return
            if gid != self.room:
                return
            is_spec = bool(event.get("spectator")) or self.watching
            self.playing = False
            self.state["terminal"] = True
            self.state["result"] = event.get("result", "")
            self.match.board.interactive = False
            self.match.board.selected = -1
            self.match.board.legal = []
            self.match.board.update()
            self.match.update_controls()
            elo_txt = ""
            if not is_spec:
                side = "white" if self.state.get("white") == self.username else "black"
                before = event.get(side + "_elo_before", self.elo)
                after = event.get(side + "_elo_after", self.elo)
                self.elo = after
                elo_txt = f" · Elo {before} → {after} ({after - before:+d})" if after != before else ""
            self.match.result.setText(f"{event.get('result')} · {event.get('reason')}{elo_txt}")
            self.match.result.show()
            self.match.tick()
            self.audio.play_sfx("gameover")
            self.update_identity()
        elif kind in ("DRAW_OFFERED", "PAUSE_OFFERED", "REMATCH_OFFERED"):
            self.offer(event)
        elif kind == "CHAT_MSG":
            if event.get("room_id") == self.room:
                self.match.chat.appendPlainText(f"{event.get('from')}: {event.get('text')}")
        elif kind == "PGN_DATA":
            self.show_pgn(event.get("pgn", ""))
        elif kind == "PROFILE_DATA":
            elo = int(event.get("elo", 1200))
            tier = elo_tier_label(elo, self.settings.data.get("language", "vi"))
            w, l, d = int(event.get("wins", 0)), int(event.get("losses", 0)), int(event.get("draws", 0))
            tot = w + l + d
            wr = int(event.get("win_rate", (w * 100 // tot) if tot else 0))
            self.lobby.profile.setText(
                f"{event.get('username')} · {elo} Elo ({tier}) · W {w} / L {l} / D {d} · {wr}%"
            )
            hist = event.get("elo_history", [])
            self.lobby.elo_chart.set_history(elo, hist)
            if hist:
                parts = [f"#{h.get('game_id', 0)}: {h.get('old_elo')}→{h.get('new_elo')} ({h.get('delta', 0):+d})" for h in hist[-6:]]
                prefix = self.settings.tr("Biến động Elo gần nhất: ", "Recent Elo history: ")
                self.lobby.elo_trail.setText(prefix + "  ·  ".join(parts))
            else:
                self.lobby.elo_trail.setText(self.settings.tr("Chưa có biến động Elo.", "No Elo history yet."))
        elif kind == "STATS_DATA":
            title = self.settings.tr("Thống kê tải Server", "Server Load Stats")
            max_c = event.get('max_clients', 128)
            max_r = event.get('max_rooms', 64)
            body = "\n".join([
                f"{self.settings.tr('Kết nối TCP hiện tại', 'Active TCP connections')}: {event.get('connections', 0)} / {max_c}",
                f"{self.settings.tr('Phòng đang đấu', 'Active rooms')}: {event.get('active_rooms', 0)} / {max_r}",
                f"{self.settings.tr('Khán giả UDP', 'UDP spectators')}: {event.get('spectators', 0)}",
                f"{self.settings.tr('Độ trễ RTT trung bình', 'Average TCP RTT')}: {event.get('avg_rtt_ms', 0)} ms",
                f"{self.settings.tr('Thời gian hoạt động', 'Server uptime')}: {event.get('uptime_sec', 0)} s",
            ])
            self.show_text(title, body)
        elif kind == "HISTORY_DATA":
            self.lobby.history.clear()
            for game in event.get("games", []):
                item = QListWidgetItem(f"#{game.get('game_id', game.get('id'))}   {game.get('white')} — {game.get('black')}   {game.get('result')}   {game.get('time_control', '')}")
                item.setData(Qt.UserRole, game.get("game_id", game.get("id")))
                self.lobby.history.addItem(item)
        elif kind == "LEADERBOARD_DATA":
            players = event.get("players", [])
            tbl = self.lobby.leaderboard_table
            tbl.setRowCount(len(players))
            lang = self.settings.data.get("language", "vi")
            appearance = self.settings.data.get("appearance", "light")
            medals = {1: "#1", 2: "#2", 3: "#3"}
            for row_idx, p in enumerate(players):
                rank = int(p.get("rank", row_idx + 1))
                elo = int(p.get("elo", 1200))
                w, l, d = int(p.get("wins", 0)), int(p.get("losses", 0)), int(p.get("draws", 0))
                tot = w + l + d
                wr = int(p.get("win_rate", (w * 100 // tot) if tot else 0))
                tier_txt = elo_tier_label(elo, lang)
                bg_hex, fg_hex = elo_tier_color(elo, appearance)
                cells = [
                    medals.get(rank, str(rank)),
                    str(p.get("username", "")),
                    tier_txt,
                    str(elo),
                    f"{w} / {l} / {d}",
                    f"{wr}%",
                ]
                for col_idx, val in enumerate(cells):
                    item = QTableWidgetItem(val)
                    if col_idx in (0, 2, 3, 4, 5):
                        item.setTextAlignment(Qt.AlignCenter)
                    if col_idx == 2:
                        item.setBackground(QColor(bg_hex))
                        item.setForeground(QColor(fg_hex))
                    if col_idx == 3:
                        f = item.font()
                        f.setBold(True)
                        item.setFont(f)
                    tbl.setItem(row_idx, col_idx, item)
            tbl.resizeColumnsToContents()
        elif kind == "REPLAY_DATA":
            if (event.get("game_id") == self.pending_sync_moves_room
                    and (self.playing or self.watching)
                    and event.get("game_id") == self.room):
                self.pending_sync_moves_room = -1
                seen = {}
                for m in event.get("moves", []):
                    ply = int(m.get("ply", 0))
                    if ply > 0:
                        seen[ply] = m.get("san") or m.get("uci") or ""
                lines = [f"{(p + 1) // 2}{'.' if p % 2 else '…'}  {seen[p]}" for p in sorted(seen)]
                self.match.moves.setPlainText("\n".join(lines))
                return
            self.start_replay(event)
        elif kind == "ROOMS_LIST":
            self.lobby.rooms.clear()
            for room in event.get("rooms", []):
                item = QListWidgetItem(f"#{room.get('room_id')}   {room.get('white')} — {room.get('black')}   ·   {room.get('spectators_count', 0)} viewers")
                item.setData(Qt.UserRole, room.get("room_id"))
                self.lobby.rooms.addItem(item)
        elif kind == "WATCH_OK":
            self.watching = True
            self.replaying = False
            self.playing = False
            self.udp_seq = 0
            self.udp_viewers = event.get("state", {}).get("spectators_count", 1)
            self.room = event["room_id"]
            self.match.reset()
            self.accept_state(dict(event.get("state", {}), room_id=self.room), spectator=True)
            self.update_identity()
        elif kind == "UDP_STATE" and self.watching:
            self.udp_seq = event.get("seq", self.udp_seq)
            self.udp_viewers = event.get("spectators_count", self.udp_viewers)
            merged = dict(self.state)
            merged.update(event)
            self.accept_state(merged, spectator=True)
            self.update_identity()
            if event.get("result"):
                self.match.result.setText(f"{event.get('result')} · {event.get('reason')}")
                self.match.result.show()
        elif kind == "TOURNAMENT_LIST_DATA":
            self.lobby.tournaments.clear()
            for tournament in event.get("tournaments", []):
                item = QListWidgetItem(f"#{tournament.get('tournament_id')} · {tournament.get('name')} · {tournament.get('status')}")
                item.setData(Qt.UserRole, tournament.get("tournament_id"))
                self.lobby.tournaments.addItem(item)
        elif kind == "TOURNAMENT_STATE":
            lines = [f"{event.get('name', 'Tournament')} · {event.get('status', '')} · Round {event.get('round', '')}"]
            for game in event.get("matches", []):
                w_txt = f" → {game['winner']}" if game.get("winner") else ""
                lines.append(
                    f"R{game.get('round', '')} · {game.get('white', '—')}  vs  {game.get('black', '—')}   "
                    f"[{game.get('status', '')}]{w_txt}"
                )
            if event.get("winner"):
                lines.append("Winner: " + event["winner"])
            self.lobby.bracket.setPlainText("\n".join(lines))
        elif kind in ("CHALLENGE_SENT", "MATCHMAKE_STATUS", "REMATCH_CLOSED", "PAUSE_DECLINED", "DRAW_DECLINED"):
            self.notice(self.settings.tr("Server: ", "Server: ") + kind + " " + str(event.get("status", event.get("reason", ""))))

    def accept_state(self, event, spectator=False):
        if len(event.get("board", "")) != 64:
            return
        new_game = self.room != event.get("room_id") or not self.state
        if new_game:
            self.match.reset()
            self.captured = {"white": [], "black": []}
            self.initial_board = event["board"]
            self.match.board.set_orientation(event.get("black") == self.username)
        prior = self.state.get("ply", -1) if not new_game else -1
        last = event.get("last_move", "")
        captured_now = False
        if not new_game and len(last) >= 4 and event.get("ply", 0) > prior:
            source, destination = square(last[:2]), square(last[2:4])
            old = self.state.get("board", INITIAL)
            mover, victim = old[source], old[destination]
            if mover.upper() == "P" and source % 8 != destination % 8 and victim == ".":
                victim = "p" if mover.isupper() else "P"  # en passant
            if victim in "PNBRQKpnbrqk":
                self.captured["white" if mover.isupper() else "black"].append(victim)
                captured_now = True
        self.room = event["room_id"]
        self.state = dict(event)
        if not spectator:
            self.playing = True
            self.watching = self.replaying = False
        ours = event.get("turn") == ("white" if event.get("white") == self.username else "black")
        interactive = self.playing and ours and not event.get("paused") and not event.get("game_over") and not spectator
        self.match.set_state(event, interactive)
        if event.get("last_move") and event.get("ply", 0) > prior:
            ply = event.get("ply", 0)
            self.match.moves.appendPlainText(f"{(ply + 1) // 2}{'.' if ply % 2 else '…'}  {event.get('last_move')}")
            if event.get("check"):
                self.audio.play_sfx("check")
            elif captured_now:
                self.audio.play_sfx("capture")
            else:
                self.audio.play_sfx("move")
        if new_game and event.get("ply", 0) > 1:
            self.pending_sync_moves_room = self.room
            self.send("REPLAY", game_id=self.room)
        self.match.replay_slider.hide()
        self.switch_view(self.match)
        if interactive:
            room, ply = self.room, event.get("ply", 0)
            QTimer.singleShot(0, lambda: self.request_legal(room, ply))

    def request_legal(self, room, ply):
        if (self.playing and not self.watching and self.room == room
                and self.state.get("ply", 0) == ply and self.match.board.interactive):
            self.send("LEGAL_MOVES", room_id=room)

    def move(self, uci):
        if self.playing and not self.watching and not self.replaying:
            self.send("MOVE", room_id=self.room, uci=uci)

    def resign(self):
        if self.playing and QMessageBox.question(self, "Resign", self.settings.tr("Bạn muốn đầu hàng ván này?", "Resign this game?")) == QMessageBox.Yes:
            self.send("RESIGN", room_id=self.room)

    def leave_match(self):
        if self.watching:
            self.send("WATCH_LEAVE", room_id=self.room)
        elif self.playing:
            if QMessageBox.question(self, "Leave match", self.settings.tr("Thoát trận sẽ tính đầu hàng. Tiếp tục?", "Leaving counts as resignation. Continue?")) != QMessageBox.Yes:
                return
            self.pending_exit_room = self.room
            self.pending_exit_side = "white" if self.state.get("white") == self.username else "black"
            self.send("RESIGN", room_id=self.room)
        self.playing = self.watching = self.replaying = False
        self.match.board.interactive = False
        self.state = {}
        self.room = -1
        self.switch_view(self.lobby)
        self.send("LIST")

    def offer(self, event):
        kind = event["type"]
        yes = QMessageBox.question(self, self.settings.tr("Đề nghị", "Offer"), f"{event.get('from', '')}: {kind}") == QMessageBox.Yes
        if kind == "DRAW_OFFERED":
            self.send("DRAW_ACCEPT" if yes else "DRAW_DECLINE", room_id=event["room_id"])
        else:
            self.send("PAUSE_RES" if kind == "PAUSE_OFFERED" else "REMATCH_RES", room_id=event["room_id"], accept=yes)

    def show_text(self, title, text):
        dialog = QDialog(self)
        dialog.setWindowTitle(title)
        dialog.resize(700, 550)
        box = QVBoxLayout(dialog)
        editor = QPlainTextEdit(text)
        editor.setReadOnly(True)
        box.addWidget(editor)
        box.addWidget(self.btn("Đóng", "Close", dialog.accept))
        dialog.exec()

    def show_pgn(self, pgn):
        dialog = QDialog(self)
        dialog.setWindowTitle("PGN")
        dialog.resize(700, 550)
        box = QVBoxLayout(dialog)
        editor = QPlainTextEdit(pgn)
        editor.setReadOnly(True)
        box.addWidget(editor)
        def save():
            path, _ = QFileDialog.getSaveFileName(dialog, "Save PGN", f"game-{self.room}.pgn", "PGN (*.pgn)")
            if path:
                try:
                    from pathlib import Path
                    Path(path).write_text(pgn, encoding="utf-8")
                except OSError as exc:
                    QMessageBox.warning(dialog, "Save", str(exc))
        box.addWidget(self.btn("Lưu PGN", "Save PGN", save))
        box.addWidget(self.btn("Đóng", "Close", dialog.accept))
        dialog.exec()

    def start_replay(self, event):
        self.playing = self.watching = False
        self.replaying = True
        self.room = event.get("game_id", -1)
        self.match.reset()
        self.initial_board = fen_board(event.get("initial_fen", ""))
        base = dict(white=event.get("white"), black=event.get("black"), room_id=self.room,
                    board=self.initial_board, turn="black" if " b " in event.get("initial_fen", "") else "white", time_control="untimed")
        self.replay = [base]
        for move in event.get("moves", []):
            s = dict(base, board=fen_board(move.get("fen_after", move.get("fen", ""))))
            fen = move.get("fen_after", move.get("fen", ""))
            s["turn"] = "black" if " b " in fen else "white"
            s["last_move"] = move.get("uci", "")
            s["eval_cp"] = move.get("eval_cp", 0)
            s["check"] = move.get("san", "").endswith(("+", "#"))
            self.replay.append(s)
            self.match.moves.appendPlainText(f"{move.get('ply', '')}  {move.get('san', move.get('uci', ''))}")
        self.match.replay_slider.setRange(0, len(self.replay) - 1)
        self.match.replay_slider.setValue(0)
        self.match.replay_slider.show()
        self.replay_at(0)
        self.stack.setCurrentWidget(self.match)

    def replay_at(self, index):
        if self.replaying and self.replay:
            self.captured = {"white": [], "black": []}
            for before, after in zip(self.replay[:index], self.replay[1:index + 1]):
                uci = after.get("last_move", "")
                if len(uci) >= 4:
                    src, dst = square(uci[:2]), square(uci[2:4])
                    mover, victim = before["board"][src], before["board"][dst]
                    if mover.upper() == "P" and src % 8 != dst % 8 and victim == ".":
                        victim = "p" if mover.isupper() else "P"
                    if victim in "PNBRQKpnbrqk":
                        self.captured["white" if mover.isupper() else "black"].append(victim)
            self.state = self.replay[index]
            self.match.set_state(self.state, False)

    def closeEvent(self, event):
        if self.transport.process.state() != QProcess.NotRunning:
            if self.playing and not self.pending_close:
                if QMessageBox.question(self, "Close", "Disconnect from the active game?") != QMessageBox.Yes:
                    event.ignore()
                    return
            event.ignore()
            self.pending_close = True
            self.audio.stop_all()
            self.transport.disconnect()
        else:
            self.audio.stop_all()
            event.accept()


def main():
    app = QApplication(sys.argv)
    app.setOrganizationName("ChessNetworkLab")
    app.setApplicationName("ChessDesktop")
    window = ChessWindow()
    window.show()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
