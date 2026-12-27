"""transport.py - Kênh IPC bất đồng bộ giữa giao diện Qt và worker C `chess-bridge`.

Mục đích module:
    Khởi chạy binary C `chess-bridge` dưới dạng tiến trình con thông qua `QProcess`
    và trao đổi các bản tin JSON line qua cặp pipe stdin/stdout. Python hoàn toàn
    không mở socket TCP/UDP trực tiếp.

Luồng xử lý chính:
    1. Tách riêng tiến trình C để mọi thao tác I/O mạng (TCP/UDP, framing, reconnect)
       chạy độc lập, tuyệt đối không gây chặn (freeze) luồng sự kiện giao diện Qt.
    2. Sau khi tiến trình con khởi động, gửi cấu hình bắt tay (handshake) rồi xóa
       ngay khỏi bộ nhớ để không giữ lại mật khẩu.
    3. Tích lũy dữ liệu stdout vào bộ đệm byte và tách từng dòng theo ký tự `\\n`
       (vì pipe stdout là dòng byte, có thể bị chia mảnh hoặc gộp nhiều bản tin).
    4. Khi ngắt kết nối, gửi `BRIDGE_CLOSE`, đóng stdin và đặt hẹn giờ cưỡng bức
       kết thúc tiến trình sau 2 giây nếu worker chưa tự thoát.

Người phụ trách: Nguyễn Sĩ Lộc (STT 18 Giao diện CheckNet PySide6 & chess-bridge).
"""
import json
import os
from pathlib import Path
from PySide6.QtCore import QObject, QProcess, QTimer, Signal

ROOT = Path(__file__).resolve().parents[2]


class Transport(QObject):
    """Lớp bọc bất đồng bộ quản lý tiến trình con `chess-bridge` qua `QProcess`.

    Tín hiệu (Signal):
        event (dict): Phát ra mỗi khi giải mã thành công một bản tin JSON từ worker C.
        failed (str): Phát ra khi gặp lỗi khởi chạy, tràn bộ đệm, stderr hoặc dữ liệu hỏng.
        closed (): Phát ra khi tiến trình con đã kết thúc hoặc khởi động thất bại.
    """
    event = Signal(dict)
    failed = Signal(str)
    closed = Signal()

    def __init__(self, parent=None):
        """Khởi tạo đối tượng `QProcess`, nối các tín hiệu I/O và hẹn giờ kill an toàn.

        Tham số:
            parent: QObject cha để quản lý vòng đời đối tượng (mặc định None).
        """
        super().__init__(parent)
        # Bước 1: Tạo QProcess và gắn đầy đủ slot bất đồng bộ để không chặn luồng UI Qt.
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
        # Bước 2: Hẹn giờ one-shot làm phương án dự phòng nếu worker không tự thoát sau BRIDGE_CLOSE.
        self.kill_timer = QTimer(self)
        self.kill_timer.setSingleShot(True)
        self.kill_timer.timeout.connect(self.process.kill)

    def connect_to(self, config):
        """Khởi chạy binary C `chess-bridge` và lưu tạm cấu hình bắt tay.

        Tham số:
            config (dict): Thông tin kết nối và xác thực (host, port, name, password,
                auth_mode, session_token).

        Trả về:
            bool: True nếu đã phát lệnh khởi chạy tiến trình con, False nếu đang bận
                hoặc không tìm thấy binary C để chạy.
        """
        # Bước 1: Không cho phép mở song song hai kết nối trên cùng một tiến trình bridge.
        if self.process.state() != QProcess.NotRunning:
            self.failed.emit("Connection is already active")
            return False
        self.buffer.clear()
        self.config = dict(config)
        self.closing = False
        # Bước 2: Ưu tiên chạy binary native; trên Windows có thể fallback qua WSL nếu chưa build native.
        native = ROOT / "build" / ("chess-bridge.exe" if os.name == "nt" else "chess-bridge")
        if native.exists():
            self.process.start(str(native), [])
        elif os.name == "nt":
            # wsl.exe tự động chuyển đổi thư mục làm việc Windows hiện tại, kể cả đường dẫn Unicode.
            distro = os.environ.get("CHESS_WSL_DISTRO", "").strip()
            args = (["-d", distro, "--", "./build/chess-bridge"] if distro
                    else ["--", "./build/chess-bridge"])
            self.process.start("wsl.exe", args)
        else:
            self.failed.emit("Build C transport first: make python-ui")
            return False
        return True

    def _started(self):
        """Gửi bản tin cấu hình bắt tay ngay khi tiến trình C khởi chạy thành công."""
        self._write(self.config)
        # Xóa ngay cấu hình sau handshake để không giữ mật khẩu người dùng lâu hơn cần thiết trong RAM.
        self.config.clear()

    def _write(self, obj):
        """Đóng gói một dict thành JSON line và ghi không chặn vào stdin của worker C.

        Tham số:
            obj (dict): Dữ liệu bản tin cần gửi.
        """
        payload = (json.dumps(obj, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        # Giới hạn kích thước từng bản tin và hàng đợi ghi để tránh phình bộ nhớ khi worker bị chậm.
        if len(payload) > 65536 or self.process.bytesToWrite() > 262144:
            self.failed.emit("Outgoing queue limit reached")
            return
        self.process.write(payload)

    def send(self, kind, **fields):
        """Gửi một lệnh giao thức kèm mã `request_id` tăng dần tới worker C.

        Tham số:
            kind (str): Loại bản tin giao thức (vd "MOVE", "LIST", "PING").
            **fields: Các trường JSON bổ sung của bản tin.

        Trả về:
            str | None: Chuỗi `request_id` vừa tạo nếu đang chạy, hoặc None nếu tiến trình đã dừng.
        """
        if self.process.state() != QProcess.Running:
            return
        self.request += 1
        request_id = f"qt-{self.request}"
        self._write(dict(type=kind, request_id=request_id, **fields))
        return request_id

    def _read(self):
        """Đọc stdout từ worker C theo dòng byte, tách từng JSON line và phát tín hiệu `event`."""
        # Bước 1: Nối mảnh dữ liệu mới vào buffer vì pipe OS có thể chia nhỏ hoặc gộp nhiều bản tin JSON.
        self.buffer.extend(bytes(self.process.readAllStandardOutput()))
        # Giới hạn buffer 1 MiB để phòng thủ trước luồng dữ liệu lỗi không chứa ký tự xuống dòng.
        if len(self.buffer) > 1048576:
            self.failed.emit("Invalid bridge stream")
            self.disconnect()
            return
        # Bước 2: Giải mã lần lượt mọi dòng hoàn chỉnh kết thúc bằng '\n'.
        while b"\n" in self.buffer:
            line, _, self.buffer = self.buffer.partition(b"\n")
            try:
                event = json.loads(line)
                if isinstance(event, dict):
                    self.event.emit(event)
            except (ValueError, UnicodeError):
                self.failed.emit("Invalid event from C transport")

    def _stderr(self):
        """Chuyển tiếp đoạn cuối thông báo lỗi từ stderr của worker C lên tín hiệu `failed`."""
        text = bytes(self.process.readAllStandardError()).decode("utf-8", "replace")
        if text.strip():
            self.failed.emit(text.strip()[-700:])

    def _error(self, error):
        """Xử lý lỗi vòng đời tiến trình QProcess khi không phải do người dùng chủ động đóng.

        Tham số:
            error (QProcess.ProcessError): Mã lỗi do Qt phát sinh.
        """
        if not self.closing:
            self.config.clear()
            self.failed.emit(self.process.errorString())
            if error == QProcess.FailedToStart:
                self.closed.emit()

    def _finished(self, *_):
        """Dọn dẹp bộ đếm kill, xóa cấu hình tạm và báo đóng kết nối khi worker C kết thúc."""
        self.kill_timer.stop()
        self.config.clear()
        self.closed.emit()

    def disconnect(self):
        """Đóng kết nối êm dịu bằng bản tin `BRIDGE_CLOSE` và hẹn giờ kill dự phòng sau 2 giây."""
        self.closing = True
        if self.process.state() != QProcess.NotRunning:
            # Bước 1: Báo cho worker C chủ động đóng socket TCP/UDP rồi đóng kênh ghi stdin.
            self._write({"type": "BRIDGE_CLOSE"})
            self.process.closeWriteChannel()
            # Bước 2: Cưỡng bức kết thúc tiến trình nếu sau 2000 ms worker vẫn chưa thoát hẳn.
            self.kill_timer.start(2000)
