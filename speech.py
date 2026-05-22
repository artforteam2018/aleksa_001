import queue
import threading
from pathlib import Path

import numpy as np
import soundfile as sf
from mlx_audio.tts.utils import load_model

from config import ESP32_AUDIO_HOST, ESP32_AUDIO_PORT, REF_AUDIO, REF_TEXT, TTS_SAMPLE_RATE, YES_ACK_WAV
from esp_audio import stream_samples


def load_wav(path: Path) -> np.ndarray:
    data, sr = sf.read(str(path), dtype="float32")
    if data.ndim > 1:
        data = data.mean(axis=1)
    if int(sr) != TTS_SAMPLE_RATE:
        n = max(1, int(len(data) * TTS_SAMPLE_RATE / sr))
        x_old = np.linspace(0.0, 1.0, num=len(data), endpoint=False)
        x_new = np.linspace(0.0, 1.0, num=n, endpoint=False)
        data = np.interp(x_new, x_old, np.asarray(data, dtype=np.float32))
    return np.asarray(data, dtype=np.float32)


class SpeechSynthesizer:
    """Весь MLX TTS выполняется в одном потоке (_mlx_worker): иначе «There is no Stream(gpu, 1) in current thread»."""

    def __init__(self):
        self._mlx_queue: queue.Queue = queue.Queue()
        self._model_ready = threading.Event()
        self._stop_flag = False
        self._mlx_worker = threading.Thread(target=self._mlx_worker_loop, daemon=True)
        self._mlx_worker.start()
        self._model_ready.wait()

        self._audio_queue: queue.Queue = queue.Queue()
        self._done_event = threading.Event()
        if not ESP32_AUDIO_HOST:
            raise RuntimeError("Задай ESP32_AUDIO_HOST в .env")
        print(f"🔊 Воспроизведение: ESP {ESP32_AUDIO_HOST}:{ESP32_AUDIO_PORT}")
        self._player = threading.Thread(target=self._play_worker, daemon=True)
        self._player.start()
        self._ack_audio = load_wav(YES_ACK_WAV)

    def _mlx_worker_loop(self) -> None:
        print("Загружаю Qwen3-TTS...")
        tts = load_model("mlx-community/Qwen3-TTS-12Hz-0.6B-Base-8bit")
        self._model_ready.set()

        while not self._stop_flag:
            try:
                item = self._mlx_queue.get(timeout=0.5)
            except queue.Empty:
                continue
            if item is None:
                break

            text, holder, evt = item
            try:
                results = list(
                    tts.generate(
                        text=text,
                        ref_audio=REF_AUDIO,
                        ref_text=REF_TEXT,
                        language="Russian",
                    )
                )
                holder.append(results[0].audio)
            except Exception as e:
                holder.append(e)
            finally:
                evt.set()

    def synthesize(self, text: str):
        """Синтез голосом из reference_voice.wav (безопасно из любого потока)."""
        holder: list = []
        evt = threading.Event()
        self._mlx_queue.put((text, holder, evt))
        evt.wait()
        if not holder:
            raise RuntimeError("TTS worker завершился до ответа")
        result = holder[0]
        if isinstance(result, Exception):
            raise result
        return result

    def play_ack(self) -> None:
        self.play(self._ack_audio)

    def _play_worker(self):
        while not self._stop_flag:
            try:
                item = self._audio_queue.get(timeout=0.5)
            except queue.Empty:
                continue
            if item is None:
                break
            audio, signal_done = item
            try:
                audio_np = np.asarray(audio, dtype=np.float32)
                ok = stream_samples(audio_np, TTS_SAMPLE_RATE)
                if not ok:
                    print("⚠️ Звук на ESP не воспроизведён — проверь Wi‑Fi, IP и Max98357 (SD→GND).")
            except Exception as e:
                print(f"⚠️ Ошибка воспроизведения: {e}")
            if signal_done:
                self._done_event.set()

    def play(self, audio) -> None:
        audio_np = np.asarray(audio, dtype=np.float32)
        self._done_event.clear()
        self._audio_queue.put((audio_np, True))
        self._done_event.wait()

    def close(self) -> None:
        self._stop_flag = True
        self._mlx_queue.put(None)
        self._mlx_worker.join(timeout=30)
        self._audio_queue.put(None)
        self._player.join(timeout=5)
