"""Тест wake word с логами score."""

import numpy as np
import sounddevice as sd
from openwakeword.model import Model as WakeModel

from config import INPUT_DEVICE, SAMPLERATE, WAKE_THRESHOLD

print("Загружаю wake word detector (openwakeword 0.6.0)...")
wakeword = WakeModel(wakeword_models=["alexa"], inference_framework="onnx")

# Прогрев — чтобы prediction_buffer заполнился
wakeword.predict(np.zeros(1280, dtype=np.int16))

# Найдём ключ модели
print(f"Загруженные модели: {list(wakeword.prediction_buffer.keys())}")
model_key = None
for key in wakeword.prediction_buffer.keys():
    if "alexa" in key.lower():
        model_key = key

if not model_key:
    print("ОШИБКА: Модель alexa не загружена!")
    exit(1)

print(f"Используем: {model_key}")
print(f"Threshold: {WAKE_THRESHOLD}")
print(f"Микрофон: {INPUT_DEVICE}")
print()
print("Говори 'Alexa'... (Ctrl+C = выход)")
print("-" * 50)

chunk_size = 1280

with sd.InputStream(
    samplerate=SAMPLERATE,
    channels=1,
    dtype="int16",
    device=INPUT_DEVICE,
    blocksize=chunk_size,
) as stream:
    try:
        while True:
            block, _ = stream.read(chunk_size)
            block_np = block.flatten().astype("int16")
            wakeword.predict(block_np)
            scores = wakeword.prediction_buffer.get(model_key, [0])
            score = scores[-1]

            # Показываем score если > 0.1
            if score > 0.1:
                bar = "█" * int(score * 50)
                status = "🎯 WAKE!" if score > WAKE_THRESHOLD else ""
                print(f"Score: {score:.3f} {bar} {status}")

                if score > WAKE_THRESHOLD:
                    print(">>> АКТИВАЦИЯ <<<")
                    wakeword.reset()
    except KeyboardInterrupt:
        print("\nВыход.")