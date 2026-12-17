#pragma once
// Системные регуляторы для кругового меню: яркость, микрофон, Wi‑Fi, Bluetooth, ночной свет, «Не беспокоить».
// Программа подстраивается под систему: чего нет на этом компьютере (нет Bluetooth, монитор без управления яркостью) —
// Read() вернёт available = false, и пункт покажется серым. Где переключить нельзя (ночной свет в Windows) —
// Toggle() откроет нужную страницу настроек системы.
// Все функции могут ждать систему (десятки миллисекунд) — вызывать не из потока рисования.
#include <string>

namespace SysCtl {
    enum class Kind { None, Brightness, Mic, Wifi, Bluetooth, NightLight, Dnd };

    struct Info {
        bool available = false;  // есть на этом компьютере
        bool hasLevel = false;   // есть уровень 0…100 (яркость, микрофон) — колесо меняет его
        int level = -1;
        bool on = false;         // включено (микрофон — не выключен)
        bool canToggle = false;  // переключается отсюда; false — щелчок откроет настройки системы
    };

    Kind FromName(const std::string& name);        // «brightness», «mic», «wifi», «bluetooth», «nightlight», «dnd»
    const char* Name(Kind kind);
    const char* Title(Kind kind);                  // «Яркость» — для подписи (по-русски, через Lang::Tr)
    Info Read(Kind kind);
    bool SetLevel(Kind kind, int percent);
    bool Toggle(Kind kind);                        // вкл/выкл; нельзя — открыть настройки
    void OpenSettings(Kind kind);
}
