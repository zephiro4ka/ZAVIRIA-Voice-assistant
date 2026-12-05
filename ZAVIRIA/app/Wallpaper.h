#pragma once
// Свои обои на фоне Ани и цвета, подобранные по картинке: любимый цвет — самый яркий заметный оттенок,
// тема — затемнённый средний цвет. Картинку читает Windows (WIC), рисует QML.

#include "ThemeCore.h"

#include <string>

namespace Wallpaper {
    bool Load(const std::string& path);  // false — файл не открылся (тогда обоев нет)
    void Unload();
    bool Loaded();

    std::string Path();                  // путь загруженной картинки (QML рисует её сам, «заполнить с обрезкой»)

    struct Colors { Theme::Color accent, base; };
    Colors Suggested();                   // цвета по текущей картинке
    float Brightness();                   // средняя яркость картинки 0..1

    // Включить/выключить цвета по обоям: включение запоминает прежние цвета, выключение их возвращает
    void ApplyAutoColors(bool enable);

    // Выбор картинки в окне Windows — в фоне; Picked() вернёт путь один раз, когда выбор сделан
    void PickAsync();
    bool Picked(std::string& path);
}
