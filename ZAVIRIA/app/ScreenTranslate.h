#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Перевод области экрана: сочетание клавиш → выделяешь мышкой место на экране → текст распознаётся (OCR Windows,
// если не вышло — «глазами» нейросети) и переводится на язык из настроек. Перевод — в окошке рядом с выделением.
// [translate] hotkey = «моды|k|код клавиши» (как у кругового меню), по умолчанию Shift+T (её выбор); [translate] lang — код языка.
namespace ScreenTranslate {
    void Start();
    void Reload();                      // поменяли сочетание — перерегистрировать
    void Run();                         // начать выделение сейчас (кнопка в настройках)
    void RunShot();                     // снимок области в буфер обмена (как Ctrl+Alt)
    void RunSearch();                   // то же для поиска по выделению ([search] hotkey, свой выключатель [search] enabled)
    inline constexpr const char* kSearchHotkeyDefault = "2|k|83"; // Alt+S
    inline constexpr const char* kShotHotkeyDefault = "3|k|83";   // Ctrl+Alt+S — снимок области в Linux (в Windows — просто Ctrl+Alt)
    std::string Recognize(const std::vector<uint32_t>& px, int w, int h); // текст с картинки (OCR Windows), пусто — не нашлось
    struct Language { const char* code; const char* name; const char* english; };
    const Language* Languages(int& count);
}
