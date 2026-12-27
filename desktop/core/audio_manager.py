"""Desktop Audio Manager: Flow Music BGM loop + ElevenLabs chess SFX via QtMultimedia.

Safely disables audio playback under QT_QPA_PLATFORM=offscreen or headless environments
so automated GUI tests stay fast and silent.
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
    def __init__(self, settings, parent=None):
        super().__init__(parent)
        self.settings = settings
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
        self.settings.changed.connect(self.apply_settings)

    def _init_players(self):
        bgm_path = AUDIO_DIR / BGM_FILE
        if bgm_path.is_file():
            self.bgm_output = QAudioOutput(self)
            self.bgm_player = QMediaPlayer(self)
            self.bgm_player.setAudioOutput(self.bgm_output)
            self.bgm_player.setLoops(QMediaPlayer.Infinite)
            self.bgm_player.setSource(QUrl.fromLocalFile(str(bgm_path)))

        # Pool of 4 lightweight players so overlapping SFX never cut each other off.
        for _ in range(4):
            out = QAudioOutput(self)
            player = QMediaPlayer(self)
            player.setAudioOutput(out)
            self.sfx_pool.append((player, out))

    def apply_settings(self):
        if not self.enabled:
            return
        music_on = bool(self.settings.data.get("music", True))
        sound_on = bool(self.settings.data.get("sound", True))
        music_vol = max(0, min(100, int(self.settings.data.get("music_volume", 30)))) / 100.0
        sfx_vol = max(0, min(100, int(self.settings.data.get("sfx_volume", 80)))) / 100.0

        if self.bgm_player and self.bgm_output:
            self.bgm_output.setVolume(music_vol)
            if music_on:
                if self.bgm_player.playbackState() != QMediaPlayer.PlayingState:
                    self.bgm_player.play()
            else:
                if self.bgm_player.playbackState() == QMediaPlayer.PlayingState:
                    self.bgm_player.pause()

        for player, out in self.sfx_pool:
            out.setVolume(sfx_vol)
            if not sound_on and player.playbackState() == QMediaPlayer.PlayingState:
                player.stop()

    def play_sfx(self, name):
        if not self.enabled or not self.settings.data.get("sound", True):
            return
        filename = SFX_FILES.get(name)
        if not filename or not self.sfx_pool:
            return
        path = AUDIO_DIR / filename
        if not path.is_file():
            return
        player, out = self.sfx_pool[self.sfx_index % len(self.sfx_pool)]
        self.sfx_index += 1
        sfx_vol = max(0, min(100, int(self.settings.data.get("sfx_volume", 80)))) / 100.0
        out.setVolume(sfx_vol)
        player.stop()
        player.setSource(QUrl.fromLocalFile(str(path)))
        player.play()

    def stop_all(self):
        if not self.enabled:
            return
        if self.bgm_player:
            self.bgm_player.stop()
        for player, _ in self.sfx_pool:
            player.stop()
