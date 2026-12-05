#pragma once
// Окно нагрузки поверх всех окон (блоки показателей, свой поток GDI+). Работает отдельно от главного окна.

#include <string>
#include <vector>

namespace Overlay {
    void Start();
    void Reload();                               // настройки поменялись
    void Dump(const std::string& folder);        // сохранить вид обоих окон в картинки (для проверки)
    bool IslandShown();
    struct Picture { int width = 0, height = 0; std::vector<unsigned char> bgra; }; // premultiplied BGRA, сверху вниз
    // Предпоказ блока для настроек: тем же кодом, что и на экране; look -1 — из [overlay] res_look
    Picture Preview(const std::string& items, const std::string& color, int look);                          // островок сейчас на экране (чёлка Ани тогда прячет полоску)
}
