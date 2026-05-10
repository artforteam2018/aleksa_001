from __future__ import annotations

from collections import deque
from dataclasses import dataclass
import json
import re
import subprocess

from openai import OpenAI

from config import (
    LOCAL_MODEL,
    POLZA_API_KEY,
    POLZA_BASE_URL,
    POLZA_CHAT_MAX_RETRIES,
    POLZA_CHAT_TIMEOUT_SEC,
    POLZA_MODEL,
)
from prompts import EMOTION_LETTERS, EMOTION_PROMPT, SYSTEM_PROMPT

_JSON_RESP_INSTRUCTION = (
    "Верни СТРОГО JSON без markdown и пояснений:\n"
    "{\n"
    '  "spoken_text": "основной ответ пользователю — его озвучит голос",\n'
    '  "emotion": "одна буква: n/h/s/a/u/y/l",\n'
    '  "voice_description": "one short English sentence for TTS intonation или null"\n'
    "}\n"
    "spoken_text формулируй так, чтобы звучало естественно вслух.\n"
    "emotion и voice_description — только по текущему вопросу и ответу, не по истории."
)


@dataclass
class AssistantResponse:
    answer: str
    emotion: str
    voice_description: str | None = None


class AssistantLLM:
    def __init__(self, provider: str):
        self.provider = provider
        self.history = deque(maxlen=5)
        self.polza_client = None

        if provider == "polza":
            if not POLZA_API_KEY:
                raise RuntimeError("Для polza задай POLZA_API_KEY в .env или окружении")
            self.polza_client = OpenAI(
                api_key=POLZA_API_KEY,
                base_url=POLZA_BASE_URL,
                timeout=POLZA_CHAT_TIMEOUT_SEC,
                max_retries=POLZA_CHAT_MAX_RETRIES,
            )

    def answer(self, user_text: str) -> str:
        if self.provider == "polza":
            return self._polza_answer(user_text)

        prompt = f"{SYSTEM_PROMPT}\n\n{self._format_history_for_local()}Вопрос: {user_text}"
        return ollama_query(prompt)

    def respond(self, user_text: str) -> AssistantResponse:
        if self.provider == "polza":
            return self._polza_respond(user_text)

        return self._local_respond(user_text)

    def remember(self, user_text: str, assistant_text: str) -> None:
        self.history.append({"role": "user", "content": user_text})
        self.history.append({"role": "assistant", "content": assistant_text})

    def _polza_answer(self, user_text: str) -> str:
        if self.polza_client is None:
            raise RuntimeError("Polza client is not initialized")

        messages = [
            {"role": "system", "content": SYSTEM_PROMPT},
            *list(self.history),
            {"role": "user", "content": user_text},
        ]
        result = self.polza_client.chat.completions.create(
            model=POLZA_MODEL,
            messages=messages,
            temperature=0.5,
        )
        return (result.choices[0].message.content or "").strip()

    def _polza_respond(self, user_text: str) -> AssistantResponse:
        if self.polza_client is None:
            raise RuntimeError("Polza client is not initialized")

        messages = [
            {
                "role": "system",
                "content": f"{SYSTEM_PROMPT}\n\n{_JSON_RESP_INSTRUCTION}",
            },
            *list(self.history),
            {"role": "user", "content": user_text},
        ]
        result = self.polza_client.chat.completions.create(
            model=POLZA_MODEL,
            messages=messages,
            temperature=0.5,
        )
        raw = (result.choices[0].message.content or "").strip()
        data = _parse_json_object(raw)

        answer = str(data.get("spoken_text") or data.get("answer") or raw).strip()
        emotion = str(data.get("emotion") or "n").strip().lower()[:1]
        if emotion not in EMOTION_LETTERS:
            emotion = "n"
        voice_description = str(data.get("voice_description") or "").strip() or None

        return AssistantResponse(
            answer=answer,
            emotion=emotion,
            voice_description=voice_description,
        )

    def _local_respond(self, user_text: str) -> AssistantResponse:
        prompt = (
            f"{SYSTEM_PROMPT}\n\n"
            f"{self._format_history_for_local()}"
            f"{_JSON_RESP_INSTRUCTION}\n"
            f"Вопрос пользователя: {user_text}"
        )
        raw = ollama_query(prompt)
        data = _parse_json_object(raw)

        answer = str(data.get("spoken_text") or data.get("answer") or raw).strip()
        emotion = str(data.get("emotion") or "n").strip().lower()[:1]
        if emotion not in EMOTION_LETTERS:
            emotion = get_emotion(answer, user_text)

        return AssistantResponse(
            answer=answer,
            emotion=emotion,
            voice_description=_none_if_empty(data.get("voice_description")),
        )

    def _format_history_for_local(self) -> str:
        if not self.history:
            return ""

        lines = []
        for msg in self.history:
            speaker = "Пользователь" if msg["role"] == "user" else "Ассистент"
            lines.append(f"{speaker}: {msg['content']}")
        return "История последних сообщений:\n" + "\n".join(lines) + "\n\n"


def ollama_query(prompt: str) -> str:
    result = subprocess.run(
        ["ollama", "run", LOCAL_MODEL, "--think=false", prompt],
        capture_output=True,
        text=True,
    )
    raw = result.stdout
    clean = re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", raw)
    clean = re.sub(r"[\x00-\x1f\x7f-\x9f]", " ", clean)
    clean = re.sub(r" +", " ", clean).strip()
    return clean


def _parse_json_object(raw: str) -> dict:
    try:
        return json.loads(raw)
    except json.JSONDecodeError:
        pass

    match = re.search(r"\{.*\}", raw, re.DOTALL)
    if not match:
        return {}
    try:
        return json.loads(match.group(0))
    except json.JSONDecodeError:
        return {}


def _none_if_empty(value) -> str | None:
    if value is None:
        return None
    text = str(value).strip()
    if not text or text.lower() in {"none", "null", "нет", "не нужно"}:
        return None
    return text


def get_emotion(response_text: str, user_text: str) -> str:
    raw = ollama_query(
        f"{EMOTION_PROMPT}\nВопрос пользователя: {user_text}\nОтвет ассистента: {response_text}"
    ).lower()
    for ch in raw:
        if ch in EMOTION_LETTERS:
            return ch
    return "n"
