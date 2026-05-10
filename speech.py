import queue
import threading

import numpy as np
from mlx_audio.tts.utils import load_model

from config import REF_AUDIO, REF_TEXT, TTS_SAMPLE_RATE
from external_playback import play_samples_external
from llm import ollama_query
from prompts import VOICE_PROMPT


class SpeechSynthesizer:
    """Весь MLX TTS выполняется в одном потоке (_mlx_worker): иначе «There is no Stream(gpu, 1) in current thread»."""

    def __init__(self):
        self._mlx_queue: queue.Queue = queue.Queue()
        self._model_ready = threading.Event()
        self._stop_flag = False
        self._mlx_worker = threading.Thread(target=self._mlx_worker_loop, daemon=True)
        self._mlx_worker.start()
        if not self._model_ready.wait(timeout=180):
            raise RuntimeError("TTS: модель не загрузилась за отведённое время")

        self._audio_queue: queue.Queue = queue.Queue()
        self._done_event = threading.Event()
        print("🔊 Воспроизведение: внешний процесс (afplay / paplay / aplay).")
        self._player = threading.Thread(target=self._play_worker, daemon=True)
        self._player.start()

    def _mlx_worker_loop(self) -> None:
        print("Загружаю Qwen3-TTS...")
        tts = load_model("mlx-community/Qwen3-TTS-12Hz-0.6B-CustomVoice-8bit")
        self._model_ready.set()

        while not self._stop_flag:
            try:
                item = self._mlx_queue.get(timeout=0.5)
            except queue.Empty:
                continue
            if item is None:
                break

            kind = item[0]
            holder: list = item[-2]
            evt: threading.Event = item[-1]
            try:
                if kind == "quick":
                    text = item[1]
                    results = list(
                        tts.generate(
                            text=text,
                            voice="Ryan",
                            ref_audio=REF_AUDIO,
                            ref_text=REF_TEXT,
                            language="Russian",
                        )
                    )
                    holder.append(results[0].audio)
                elif kind == "full":
                    text = item[1]
                    user_text = item[2]
                    voice_description = item[3]
                    if not voice_description:
                        source = user_text if user_text else text
                        voice_description = get_voice_description(source)
                    print(f"🎭 Интонация: {voice_description}")
                    results = list(
                        tts.generate(
                            text=text,
                            voice="Ryan",
                            instruct=voice_description,
                            ref_audio=REF_AUDIO,
                            ref_text=REF_TEXT,
                            language="Russian",
                        )
                    )
                    holder.append(results[0].audio)
                else:
                    holder.append(ValueError(f"unknown TTS job {kind!r}"))
            except Exception as e:
                holder.append(e)
            finally:
                evt.set()

    def synthesize_quick(self, text: str):
        """Быстрый синтез без адаптивной интонации (безопасно из любого потока)."""
        holder: list = []
        evt = threading.Event()
        self._mlx_queue.put(("quick", text, holder, evt))
        evt.wait()
        if not holder:
            raise RuntimeError("TTS worker завершился до ответа")
        err_or_audio = holder[0]
        if isinstance(err_or_audio, Exception):
            raise err_or_audio
        return err_or_audio

    def synthesize(self, text: str, user_text=None, voice_description=None):
        """Синтез клонированным голосом с адаптивной интонацией (безопасно из любого потока)."""
        holder: list = []
        evt = threading.Event()
        self._mlx_queue.put(("full", text, user_text, voice_description, holder, evt))
        evt.wait()
        if not holder:
            raise RuntimeError("TTS worker завершился до ответа")
        err_or_audio = holder[0]
        if isinstance(err_or_audio, Exception):
            raise err_or_audio
        return err_or_audio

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
                if not play_samples_external(audio_np, TTS_SAMPLE_RATE):
                    print("⚠️ Внешний плеер не воспроизвёл (нет afplay/paplay/aplay или ошибка).")
            except Exception as e:
                print(f"⚠️ Ошибка воспроизведения: {e}")
            if signal_done:
                self._done_event.set()

    def play(self, audio) -> None:
        """Воспроизвести аудио в потоке плеера и дождаться окончания."""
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


def get_voice_description(text: str) -> str:
    return ollama_query(f"{VOICE_PROMPT}\n\nТекст: {text}")
