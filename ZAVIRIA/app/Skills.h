#pragma once
// Навыки Ани — всё, что она делает сама, без ИИ:
// программы, медиа, громкость, окна, горячие клавиши, печать под диктовку, таймеры, счёт, время.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Skills {
    // Если фраза — команда, выполнить её и вернуть, что сказать в ответ (пустая строка — молча).
    std::optional<std::string> Handle(const std::string& command);

    // Режим диктовки: всё сказанное печатается в активное окно
    bool IsDictating();
    void HandleDictation(const std::string& spoken);

    // Короткая справка «что ты умеешь»
    std::string Help();

    // Идущие таймеры и напоминания (для островка): что, когда кончится и сколько длится, по NowMs()
    // end — когда сработает (на паузе не идёт: осталось pausedLeft мс), length — вся длина (для кольца), id — свой номер
    struct Countdown { std::string about; uint64_t end = 0, length = 0, id = 0, pausedLeft = 0; bool paused = false; };
    std::vector<Countdown> Countdowns();
    void CancelCountdown(uint64_t id);              // «Стоп» / крестик в островке
    void PauseCountdown(uint64_t id, bool pause);   // «Пауза» / «Дальше»
    void ExtendCountdown(uint64_t id, uint64_t ms); // «+ 1 мин»
}
