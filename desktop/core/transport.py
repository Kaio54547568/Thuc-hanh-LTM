"""Async private IPC to the original C TCP/UDP worker. No Python sockets."""
import json
import os
from pathlib import Path
from PySide6.QtCore import QObject, QProcess, QTimer, Signal

ROOT = Path(__file__).resolve().parents[2]


class Transport(QObject):
    event = Signal(dict)
    failed = Signal(str)
    closed = Signal()

    def __init__(self, parent=None):
        super().__init__(parent)
        self.process = QProcess(self)
        self.process.setWorkingDirectory(str(ROOT))
        self.process.readyReadStandardOutput.connect(self._read)
        self.process.readyReadStandardError.connect(self._stderr)
        self.process.started.connect(self._started)
        self.process.finished.connect(self._finished)
        self.process.errorOccurred.connect(self._error)
        self.buffer = bytearray()
        self.config = {}
        self.request = 0
        self.closing = False
        self.kill_timer = QTimer(self)
        self.kill_timer.setSingleShot(True)
        self.kill_timer.timeout.connect(self.process.kill)

    def connect_to(self, config):
        if self.process.state() != QProcess.NotRunning:
            self.failed.emit("Connection is already active")
            return False
        self.buffer.clear()
        self.config = dict(config)
        self.closing = False
        native = ROOT / "build" / ("chess-bridge.exe" if os.name == "nt" else "chess-bridge")
        if native.exists():
            self.process.start(str(native), [])
        elif os.name == "nt":
            # wsl.exe translates the current Windows directory, including Unicode paths.
            distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
            args = (["-d", distro, "--", "./build/chess-bridge"] if distro
                    else ["--", "./build/chess-bridge"])
            self.process.start("wsl.exe", args)
        else:
            self.failed.emit("Build C transport first: make python-ui")
            return False
        return True

    def _started(self):
        self._write(self.config)
        self.config.clear()  # Do not retain a password after the handshake.

    def _write(self, obj):
        payload = (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        if len(payload) > 65536 or self.process.bytesToWrite() > 262144:
            self.failed.emit("Outgoing queue limit reached")
            return
        self.process.write(payload)

    def send(self, kind, **fields):
        if self.process.state() != QProcess.Running:
            return
        self.request += 1
        request_id = f"qt-{self.request}"
        self._write(dict(type=kind, request_id=request_id, **fields))
        return request_id

    def _read(self):
        self.buffer.extend(bytes(self.process.readAllStandardOutput()))
        if len(self.buffer) > 1048576:
            self.failed.emit("Invalid bridge stream")
            self.disconnect()
            return
        while b"\n" in self.buffer:
            line, _, self.buffer = self.buffer.partition(b"\n")
            try:
                event = json.loads(line)
                if isinstance(event, dict):
                    self.event.emit(event)
            except (ValueError, UnicodeError):
                self.failed.emit("Invalid event from C transport")

    def _stderr(self):
        text = bytes(self.process.readAllStandardError()).decode("utf-8", "replace")
        if text.strip():
            self.failed.emit(text.strip()[-700:])

    def _error(self, error):
        if not self.closing:
            self.config.clear()
            self.failed.emit(self.process.errorString())
            if error == QProcess.FailedToStart:
                self.closed.emit()

    def _finished(self, *_):
        self.kill_timer.stop()
        self.config.clear()
        self.closed.emit()

    def disconnect(self):
        self.closing = True
        if self.process.state() != QProcess.NotRunning:
            self._write({"type": "BRIDGE_CLOSE"})
            self.process.closeWriteChannel()
            self.kill_timer.start(2000)
