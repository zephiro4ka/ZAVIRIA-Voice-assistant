#pragma once
// Второй голос — Chatterbox Multilingual (Resemble AI, MIT): тоже повторяет образец Ави (models\espeech\avi.wav), по-русски,
// с живой интонацией. Сервер на Python (third_party/chatterbox, своё окружение; PyTorch берёт у ESpeech), порт 18084.
// Запускается, только когда этот голос выбран. Голос Ави (ESpeech) остаётся по умолчанию.

#include <string>
#include <vector>

namespace ChatterboxVoice {
    constexpr int kSampleRate = 48000;

    bool Installed();   // есть Python, сервер и модель
    void Start();       // в фоне: запустить сервер и загрузить модель
    bool IsReady();
    bool Failed();      // сервер не запустился (или нечего запускать) — тогда можно запасной голос
    std::vector<float> Synthesize(const std::string& text);
}
