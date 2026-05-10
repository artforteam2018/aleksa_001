import soundfile as sf
import numpy as np
from mlx_audio.tts.utils import load_model

print("Загружаю Qwen3-TTS...")
tts = load_model('mlx-community/Qwen3-TTS-12Hz-0.6B-CustomVoice-8bit')

REFERENCE_TEXT = """
Привет! Меня зовут Райан, и я твой голосовой помощник. 
Я могу отвечать на вопросы, рассказывать истории и помогать с разными задачами.
Моя речь звучит естественно и выразительно, с правильными интонациями и паузами.
Надеюсь, тебе понравится общаться со мной!
""".strip().replace('\n', ' ')

OUTPUT_FILE = "reference_voice.wav"

print(f"📝 Текст эталона:\n{REFERENCE_TEXT}\n")
print("🎙 Генерирую эталонный голос...")

results = list(tts.generate(
    text=REFERENCE_TEXT,
    voice='Ryan',
    language='Russian'
))

audio = results[0].audio

if hasattr(audio, 'tolist'):
    audio = np.array(audio)

sf.write(OUTPUT_FILE, audio, 24000)

duration = len(audio) / 24000
print(f"✅ Эталон сохранён: {OUTPUT_FILE}")
print(f"⏱ Длительность: {duration:.1f} сек")
print(f"\nТеперь используй в voice_assistant.py:")
print(f'  ref_audio="{OUTPUT_FILE}"')
print(f'  ref_text="{REFERENCE_TEXT[:50]}..."')
