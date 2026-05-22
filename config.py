import os
from pathlib import Path

from dotenv import load_dotenv

load_dotenv(Path(__file__).resolve().parent / ".env")

# --- не в .env: фиксированные значения ---
INPUT_DEVICE = 0  # микрофон
TTS_SAMPLE_RATE = 24000

SAMPLERATE = 16000
SILENCE_THRESHOLD = 0.01
SILENCE_DURATION = 1.5
MAX_DURATION = 15

WAKE_THRESHOLD = 0.6
WAKE_START_DELAY_SEC = 1.0

# REF_AUDIO = "./voice2.wav"
REF_AUDIO = "./reference_voice.wav"
YES_ACK_WAV = Path(__file__).resolve().parent / "yes.wav"
REF_TEXT = (
    "Я готов. Аааааа! Да господин? Чего? Опять работа? Да. Угу. Хорошо. Хорошо. Ну, я пошел. Прощайте. Вам меня не жалко? Придется драться. Ну вот, меня убьют. Ты чтоль король? А я за тебя не голосовал! Тебя бы так! Помогите, на меня давят! Работа не волк, в лес не убежит. Мы поймали ведьму, можно мы её сожжем?"
)
# REF_TEXT = "Орудие к бою! Прикажете открыть огонь? Ну что-ж приказывайте! Укажите цель! Здравия желаю! Я иду, Я тоже! Давай, пошевеливайся! Уух. Хороший ход! Истинно так! Ты можешь быстрее? Ах, иду иду. Мы уже идем! Выходим! Считай что мы уже победили. Хорошо смеется тот, у кого большая пушка! Им конец! Ага! Эй ты! Лови! Лови ядро! Ты, я, и мортира - вот и все что нужно для победы! Если бы не мы б с тобой - ничего бы не вышло. Мы должны разгромить гномов! Дак мы и есть гномы! А, ну да. Батарея, ооооогонь! Прицел пятнадцать, труп к сто двадцать. Бац бац и мимо. Скажи-ка дядя, ведь недаром? Ну конечно недаром! Дед, а как было во втором варкрафте? Солнце светило ярче, небо было выше, да и орки были не четааа нынешним эх. Неистов и упрям гориии запал гориии! Получай сволочь! За казмадан!"
# --- только то, что задаётся в .env ---
VOICE_LLM_PROVIDER = os.getenv("VOICE_LLM_PROVIDER", "polza").strip().lower()
LOCAL_MODEL = os.getenv("LOCAL_MODEL", "qwen3.5:4b")
POLZA_MODEL = os.getenv("POLZA_MODEL", "google/gemini-3.1-flash-lite-preview")
POLZA_BASE_URL = os.getenv("POLZA_BASE_URL", "https://polza.ai/api/v1")
POLZA_API_KEY = os.getenv("POLZA_API_KEY", "").strip()
POLZA_CHAT_TIMEOUT_SEC = float(os.getenv("POLZA_CHAT_TIMEOUT_SEC", "7"))
POLZA_CHAT_MAX_RETRIES = int(os.getenv("POLZA_CHAT_MAX_RETRIES", "3"))

ESP32_SERIAL_PORT = os.getenv("ESP32_SERIAL_PORT", "").strip()
ESP32_SERIAL_BAUD = int(os.getenv("ESP32_SERIAL_BAUD", "115200"))
# Звук на Max98357: TCP PCM (тот же Wi‑Fi, что у ESP)
ESP32_AUDIO_HOST = os.getenv("ESP32_AUDIO_HOST", "voice-robot.local").strip()
ESP32_AUDIO_PORT = int(os.getenv("ESP32_AUDIO_PORT", "8081"))
