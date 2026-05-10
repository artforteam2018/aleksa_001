"""
Воспроизведение PCM через отдельный процесс ОС (afplay / paplay / aplay).
Python только пишет временный WAV и ждёт завершения дочернего процесса — без sounddevice на выводе.
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
import soundfile as sf


def play_samples_external(samples: np.ndarray, samplerate: int) -> bool:
    """
    Возвращает True, если звук отдан внешнему плееру (процесс другой, не Python).
    """
    samples = np.asarray(samples, dtype=np.float32)
    if samples.ndim > 1:
        samples = samples.reshape(-1)
    if samples.size == 0:
        return False

    fd, path = tempfile.mkstemp(suffix=".wav")
    os.close(fd)
    try:
        sf.write(path, samples, int(samplerate), subtype="PCM_16")
        cmd = _player_command(path)
        if not cmd:
            return False
        subprocess.run(cmd, check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return True
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def _player_command(wav_path: str) -> list[str] | None:
    if sys.platform == "darwin":
        exe = shutil.which("afplay")
        return [exe, wav_path] if exe else None
    paplay = shutil.which("paplay")
    if paplay:
        return [paplay, wav_path]
    aplay = shutil.which("aplay")
    if aplay:
        return [aplay, "-q", wav_path]
    return None
