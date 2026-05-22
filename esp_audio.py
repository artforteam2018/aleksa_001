"""Стриминг PCM на ESP32 (Max98357): TCP :8081, int16 LE mono, префикс sample rate."""

from __future__ import annotations

import socket
import struct
import time

import numpy as np

from config import ESP32_AUDIO_HOST, ESP32_AUDIO_PORT

ESP_AUDIO_RATE = 24000


def stream_samples(samples: np.ndarray, sample_rate: int) -> bool:
    host = ESP32_AUDIO_HOST.strip()
    if not host:
        raise RuntimeError("ESP32_AUDIO_HOST не задан в .env")

    if int(sample_rate) != ESP_AUDIO_RATE:
        print(f"⚠️  TTS {sample_rate} Hz → ресэмпл на {ESP_AUDIO_RATE} для ESP")
        duration = len(samples) / float(sample_rate)
        n = max(1, int(duration * ESP_AUDIO_RATE))
        x_old = np.linspace(0.0, 1.0, num=len(samples), endpoint=False)
        x_new = np.linspace(0.0, 1.0, num=n, endpoint=False)
        samples = np.interp(x_new, x_old, np.asarray(samples, dtype=np.float32).reshape(-1))

    samples = np.asarray(samples, dtype=np.float32).reshape(-1)
    if samples.size == 0:
        return False

    peak = float(np.max(np.abs(samples)))
    if peak > 1e-6:
        samples = samples * (0.92 / peak if peak > 0.92 else 1.0)

    pcm = (samples * 32767.0).astype(np.int16)
    payload = pcm.tobytes()
    chunk = 2048

    try:
        sock = socket.create_connection((host, ESP32_AUDIO_PORT), timeout=10)
        sock.settimeout(120)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.sendall(struct.pack("<I", ESP_AUDIO_RATE))

        for i in range(0, len(payload), chunk):
            sock.sendall(payload[i : i + chunk])

        time.sleep(len(pcm) / ESP_AUDIO_RATE + 0.5)
        sock.shutdown(socket.SHUT_WR)
        sock.close()
        return True
    except OSError as e:
        print(f"⚠️  ESP audio ({host}:{ESP32_AUDIO_PORT}): {e}")
        return False
