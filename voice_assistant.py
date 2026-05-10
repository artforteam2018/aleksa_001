from config import VOICE_LLM_PROVIDER
from eyes import Eyes
from face_tracker import FaceTracker
from llm import AssistantLLM
from recorder import SpeechRecognizer
from speech import SpeechSynthesizer
from wakeword import WakeWordListener

print("Подключаю глаза...")
eyes = Eyes()
eyes.set_emotion("n")

print("Загружаю синтез речи...")
synthesizer = SpeechSynthesizer()

def on_face_found() -> None:
    try:
        audio = synthesizer.synthesize_quick("Я тебя вижу")
        synthesizer.play(audio)
    except Exception as e:
        print(f"⚠️  Фраза при обнаружении лица: {e}")


face_tracker = FaceTracker(
    eyes=eyes,
    on_face_detected=lambda x, y: eyes.look_at(x, y),
    on_face_found=on_face_found,
)

llm = AssistantLLM(VOICE_LLM_PROVIDER)
recognizer = SpeechRecognizer()
wake_listener = WakeWordListener()

print("✅ Готово! Скажи 'Alexa' чтобы начать (Ctrl+C = выход)")

print("👂 Слушаю wake word...")
face_tracker.start()

try:
    while True:
        wake_listener.listen()

        eyes.set_emotion("t")
        ack_audio = synthesizer.synthesize_quick("Да?")
        synthesizer.play(ack_audio)

        eyes.set_emotion("i")
        audio = recognizer.record_with_vad()

        eyes.set_emotion("t")
        print("⏳ Распознаю...")
        text = recognizer.transcribe(audio)

        if text:
            print(f"🗣 Ты: {text}")
            print(f"🤖 Думаю ({llm.provider})...")
            assistant_response = llm.respond(text)
            response = assistant_response.answer.strip()
            print(f"💬 Ответ: {response}")

            emotion = assistant_response.emotion
            print(f"😊 Эмоция: {emotion}")

            response_audio = None
            if response:
                response_audio = synthesizer.synthesize(
                    response,
                    user_text=text,
                    voice_description=assistant_response.voice_description,
                )

            llm.remember(text, response)

            eyes.set_emotion(emotion)

            if response_audio is not None:
                synthesizer.play(response_audio)
        else:
            print("Не расслышал")
            eyes.set_emotion("s")

        print("👂 Слушаю wake word...")
finally:
    face_tracker.stop()
    synthesizer.close()
    eyes.close()
