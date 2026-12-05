#pragma once
// Уведомления для главной (колонка слева): свои события ZAVIRIA (напоминания, загрузки, обновления)
// и уведомления Windows. Windows не даёт обычным программам подписаться на чужие уведомления,
// поэтому читаем их базу %LOCALAPPDATA%\Microsoft\Windows\Notifications\wpndatabase.db (копию, только чтение)
// через встроенную в Windows winsqlite3.dll. Ничего никуда не отправляется и в журнал не пишется.
// Выключатели: [notify] windows=0 — без уведомлений Windows, [widgets] notify=0 — без колонки.

#include <string>
#include <vector>

namespace Notifications {
    struct Item {
        std::string app, title, body;
        long long time = 0;   // секунды Unix
        bool own = false;     // своё (ZAVIRIA) или из Windows
    };
    void Start();
    void Push(const std::string& title, const std::string& body = ""); // своё уведомление
    std::vector<Item> Latest(size_t count = 20);
    void Clear(); // «очистить»: прятать всё, что пришло раньше
}
