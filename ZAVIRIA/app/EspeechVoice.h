#pragma once
// Голос Ави на ESpeech (F5-TTS, обучена на русской речи): повторяет голос по образцу models\espeech\avi.wav.
// Работает через маленький сервер на Python (third_party/espeech, PyTorch на видеокарте), который ZAVIRIA запускает
// скрыто и закрывает вместе с собой. Модель занимает память, только пока выбран этот голос.

#include <string>
#include <vector>

namespace EspeechVoice {
    constexpr int kSampleRate = 48000;

    bool Installed();   // есть Python, сервер и модель
    void Start();       // в фоне: запустить сервер и загрузить модель (после простоя сервер сам выгружается — Start поднимет снова)
    void Prewarm();     // услышали обращение к Ави — поднять голос заранее, пока человек договаривает
    bool IsReady();
    bool Failed();      // сервер не запустился (или нечего запускать) — тогда можно запасной голос
    std::vector<float> Synthesize(const std::string& text);
}
