"""audio_manager.py - Trình quản lý âm thanh cho ứng dụng desktop CheckNet PySide6.

Mục đích module:
    Phát nhạc nền (BGM) lặp vô hạn và 5 hiệu ứng âm thanh (SFX) cờ vua gồm
    move (đi quân), capture (ăn quân), check (chiếu), gameover (kết thúc ván)
    và invite (lời mời mới) thông qua QtMultimedia, đồng thời đồng bộ tự động
    khi người dùng thay đổi cài đặt âm thanh.

Luồng xử lý chính:
    1. Kiểm tra khả năng hỗ trợ QtMultimedia và biến môi trường headless/offscreen.
    2. Khởi tạo player lặp vô hạn cho BGM và pool gồm 4 player cho SFX.
    3. Lắng nghe tín hiệu `settings.changed` để cập nhật trạng thái bật/tắt và âm lượng.

Người phụ trách: Nguyễn Sĩ Lộc (STT 17b Nhạc nền & 5 hiệu ứng âm thanh SFX).
"""
import os
from pathlib import Path
from PySide6.QtCore import QObject, QUrl

try:
    from PySide6.QtMultimedia import QMediaPlayer, QAudioOutput
    HAS_MULTIMEDIA = True
except ImportError:
    HAS_MULTIMEDIA = False

AUDIO_DIR = Path(__file__).resolve().parents[1] / "assets" / "audio"
SFX_FILES = {
    "move": "sfx_move.mp3",
    "capture": "sfx_capture.mp3",
    "check": "sfx_check.mp3",
    "gameover": "sfx_gameover.mp3",
    "invite": "sfx_invite.mp3",
}
BGM_FILE = "bgm_kaio_chess.mp3"


class AudioManager(QObject):
    """Quản lý phát nhạc nền BGM lặp và hiệu ứng âm thanh SFX qua QtMultimedia.

    Tự động vô hiệu hóa phát âm thanh trong môi trường không có giao diện
    (offscreen/headless) hoặc khi thiếu thư viện QtMultimedia để kiểm thử GUI
    tự động luôn chạy nhanh, không lỗi và giữ yên lặng.
    """

    def __init__(self, settings, parent=None):
        """Khởi tạo trình quản lý âm thanh và gắn lắng nghe cấu hình.

        Tham số:
            settings: Đối tượng ThemeManager cung cấp cấu hình và tín hiệu `changed`.
            parent: QObject cha dùng để quản lý vòng đời bộ nhớ Qt (mặc định None).
        """
        super().__init__(parent)
        self.settings = settings
        # Chỉ bật âm thanh khi có QtMultimedia và không ở chế độ offscreen/tắt âm kiểm thử.
        self.enabled = (
            HAS_MULTIMEDIA
            and os.environ.get("QT_QPA_PLATFORM", "").lower() != "offscreen"
            and os.environ.get("CHESS_DISABLE_AUDIO") != "1"
        )
        self.bgm_player = None
        self.bgm_output = None
        self.sfx_pool = []
        self.sfx_index = 0

        if self.enabled:
            self._init_players()
            self.apply_settings()
        # Đăng ký đồng bộ tự động mỗi khi người dùng thay đổi cài đặt âm nhạc/SFX.
        self.settings.changed.connect(self.apply_settings)

    def _init_players(self):
        """Khởi tạo player nhạc nền lặp vô hạn và pool 4 player cho hiệu ứng SFX."""
        # Bước 1: Tạo player phát lặp vô hạn cho tệp nhạc nền nếu tồn tại trên đĩa.
        bgm_path = AUDIO_DIR / BGM_FILE
        if bgm_path.is_file():
            self.bgm_output = QAudioOutput(self)
            self.bgm_player = QMediaPlayer(self)
            self.bgm_player.setAudioOutput(self.bgm_output)
            self.bgm_player.setLoops(QMediaPlayer.Infinite)
            self.bgm_player.setSource(QUrl.fromLocalFile(str(bgm_path)))

        # Bước 2: Dùng pool 4 player nhẹ xoay vòng để các SFX phát chồng lên nhau không cắt tiếng nhau.
        for _ in range(4):
            out = QAudioOutput(self)
            player = QMediaPlayer(self)
            player.setAudioOutput(out)
            self.sfx_pool.append((player, out))

    def apply_settings(self):
        """Đồng bộ trạng thái bật/tắt nhạc nền và âm lượng BGM/SFX từ đối tượng settings."""
        if not self.enabled:
            return
        # Bước 1: Đọc cờ bật nhạc và chuẩn hóa âm lượng về dải [0.0, 1.0] cho QtMultimedia.
        music_on = bool(self.settings.data.get("music", True))
        sound_on = bool(self.settings.data.get("sound", True))
        music_vol = max(0, min(100, int(self.settings.data.get("music_volume", 30)))) / 100.0
        sfx_vol = max(0, min(100, int(self.settings.data.get("sfx_volume", 80)))) / 100.0

        # Bước 2: Áp dụng âm lượng và chuyển trạng thái phát/tạm dừng cho player nhạc nền.
        if self.bgm_player and self.bgm_output:
            self.bgm_output.setVolume(music_vol)
            if music_on:
                if self.bgm_player.playbackState() != QMediaPlayer.PlayingState:
                    self.bgm_player.play()
            else:
                if self.bgm_player.playbackState() == QMediaPlayer.PlayingState:
                    self.bgm_player.pause()

        # Bước 3: Cập nhật âm lượng đồng bộ và dừng các SFX đang phát khi người dùng tắt tiếng.
        for player, out in self.sfx_pool:
            out.setVolume(sfx_vol)
            if not sound_on and player.playbackState() == QMediaPlayer.PlayingState:
                player.stop()

    def play_sfx(self, name):
        """Phát một hiệu ứng âm thanh cờ vua theo tên bằng cơ chế xoay vòng pool.

        Tham số:
            name (str): Khóa hiệu ứng trong `SFX_FILES`
                ("move", "capture", "check", "gameover", "invite").
        """
        if not self.enabled or not self.settings.data.get("sound", True):
            return
        filename = SFX_FILES.get(name)
        if not filename or not self.sfx_pool:
            return
        path = AUDIO_DIR / filename
        if not path.is_file():
            return
        # Chọn player kế tiếp theo modulo để không làm ngắt đột ngột SFX vừa phát trước đó.
        player, out = self.sfx_pool[self.sfx_index % len(self.sfx_pool)]
        self.sfx_index += 1
        sfx_vol = max(0, min(100, int(self.settings.data.get("sfx_volume", 80)))) / 100.0
        out.setVolume(sfx_vol)
        player.stop()
        player.setSource(QUrl.fromLocalFile(str(path)))
        player.play()

    def stop_all(self):
        """Dừng toàn bộ quá trình phát nhạc nền và hiệu ứng âm thanh (dùng khi thoát ứng dụng)."""
        if not self.enabled:
            return
        if self.bgm_player:
            self.bgm_player.stop()
        for player, _ in self.sfx_pool:
            player.stop()
