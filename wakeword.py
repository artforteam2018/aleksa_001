import time

import numpy as np
import sounddevice as sd
from openwakeword.model import Model as WakeModel

from config import INPUT_DEVICE, SAMPLERATE, WAKE_START_DELAY_SEC, WAKE_THRESHOLD


class WakeWordListener:
    def __init__(self):
        print("Загружаю wake word detector...")
        self.wakeword = WakeModel(wakeword_models=["alexa"], inference_framework="onnx")
        self.wakeword.predict(np.zeros(1280, dtype=np.int16))
        self._model_key = self._find_model_key()

    def _find_model_key(self) -> str:
        for key in self.wakeword.prediction_buffer.keys():
            if "alexa" in key.lower():
                return key
        return "alexa_v0.1"

    def listen(self) -> None:
        chunk_size = 1280
        t0 = time.monotonic()

        with sd.InputStream(
            samplerate=SAMPLERATE,
            channels=1,
            dtype="int16",
            device=INPUT_DEVICE,
            blocksize=chunk_size,
        ) as stream:
            while True:
                block, _ = stream.read(chunk_size)
                block_np = block.flatten().astype("int16")
                self.wakeword.predict(block_np)
                scores = self.wakeword.prediction_buffer.get(self._model_key, [0])

                can_wake = (time.monotonic() - t0) >= WAKE_START_DELAY_SEC
                if can_wake and scores[-1] > WAKE_THRESHOLD:
                    self.wakeword.reset()
                    return
