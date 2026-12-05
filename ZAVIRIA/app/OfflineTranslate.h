#pragma once
// Офлайн-перевод (Argos Translate) — когда нейросеть выключена или ещё не готова. Только русский ↔ английский.
// Маленький сервер third_party/espeech/argos_server.py (Python голоса ESpeech), модели — models\argos\packages.

#include <optional>
#include <string>

namespace OfflineTranslate {
    bool Installed();
    void Prewarm();                                   // запустить заранее (в фоне), чтобы перевод не ждал
    bool Supports(const std::string& toCode);         // "ru" / "en"
    // строки через \n → перевод тех же строк; nullopt — не получилось
    std::optional<std::string> Translate(const std::string& lines, const std::string& toCode);
}
