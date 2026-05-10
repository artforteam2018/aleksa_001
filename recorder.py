import os
import tempfile

import numpy as np
import sounddevice as sd
import soundfile as sf
from faster_whisper import WhisperModel

from config import (
    INPUT_DEVICE,
    MAX_DURATION,
    SAMPLERATE,
    SILENCE_DURATION,
    SILENCE_THRESHOLD,
)


class SpeechRecognizer:
    def __init__(self):
        print("Загружаю Whisper...")
        self.whisper = WhisperModel("medium", device="cpu", compute_type="int8")

    def record_with_vad(self):
        print("🎤 Говори...")
        chunks = []
        silent_chunks = 0
        speaking_started = False
        silence_chunks_needed = int(SILENCE_DURATION * SAMPLERATE / 1024)
        max_chunks = int(MAX_DURATION * SAMPLERATE / 1024)

        with sd.InputStream(
            samplerate=SAMPLERATE,
            channels=1,
            dtype="float32",
            device=INPUT_DEVICE,
            blocksize=1024,
        ) as stream:
            while len(chunks) < max_chunks:
                block, _ = stream.read(1024)
                volume = np.abs(block).mean()
                chunks.append(block.copy())

                if volume > SILENCE_THRESHOLD:
                    speaking_started = True
                    silent_chunks = 0
                elif speaking_started:
                    silent_chunks += 1
                    if silent_chunks >= silence_chunks_needed:
                        break

        print("✅ Записал!")
        return np.concatenate(chunks, axis=0)

    def transcribe(self, audio):
        with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
            sf.write(f.name, audio, SAMPLERATE)
            segments, _ = self.whisper.transcribe(f.name, language="ru")
            text = " ".join([s.text for s in segments])
            os.unlink(f.name)
        return text.strip()
