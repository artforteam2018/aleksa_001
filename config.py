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

REF_AUDIO = "./reference_voice.wav"
REF_TEXT = (
    "Привет! Меня зовут Райан, и я твой голосовой помощник. "
    "Я могу отвечать на вопросы, рассказывать истории и помогать с разными задачами. "
    "Моя речь звучит естественно и выразительно, с правильными интонациями и паузами. "
    "Надеюсь, тебе понравится общаться со мной!"
)

# --- только то, что задаётся в .env ---
VOICE_LLM_PROVIDER = os.getenv("VOICE_LLM_PROVIDER", "polza").strip().lower()
LOCAL_MODEL = os.getenv("LOCAL_MODEL", "qwen3.5:4b")
POLZA_MODEL = os.getenv("POLZA_MODEL", "google/gemini-3.1-flash-lite-preview")
POLZA_BASE_URL = os.getenv("POLZA_BASE_URL", "https://polza.ai/api/v1")
POLZA_API_KEY = os.getenv("POLZA_API_KEY", "").strip()
POLZA_CHAT_TIMEOUT_SEC = float(os.getenv("POLZA_CHAT_TIMEOUT_SEC", "7"))
POLZA_CHAT_MAX_RETRIES = int(os.getenv("POLZA_CHAT_MAX_RETRIES", "3"))

ESP32_CAM_STREAM_URL = os.getenv("ESP32_CAM_STREAM_URL", "http://192.168.1.113:81").strip()
ESP32_SERIAL_PORT = os.getenv("ESP32_SERIAL_PORT", "").strip()
ESP32_SERIAL_BAUD = int(os.getenv("ESP32_SERIAL_BAUD", "115200"))
