from config import VOICE_LLM_PROVIDER
from eyes import Eyes
from llm import AssistantLLM
from recorder import SpeechRecognizer
from speech import SpeechSynthesizer
from wakeword import WakeWordListener

print("Подключаю глаза...")
eyes = Eyes()
eyes.set_emotion("n")

print("Загружаю синтез речи...")
synthesizer = SpeechSynthesizer()

llm = AssistantLLM(VOICE_LLM_PROVIDER)
recognizer = SpeechRecognizer()
wake_listener = WakeWordListener()

print("✅ Готово! Скажи 'Alexa' (Ctrl+C = выход)")
eyes.start_dozing()

try:
    while True:
        wake_listener.listen()

        eyes.stop_dozing()
        eyes.set_emotion("t")
        synthesizer.play_ack()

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
                response_audio = synthesizer.synthesize(response)

            llm.remember(text, response)
            eyes.set_emotion(emotion)

            if response_audio is not None:
                synthesizer.play(response_audio)
        else:
            print("Не расслышал")
            eyes.set_emotion("s")

        eyes.start_dozing()
        print("👂 Слушаю wake word...")
finally:
    eyes.stop_dozing()
    synthesizer.close()
    eyes.close()
