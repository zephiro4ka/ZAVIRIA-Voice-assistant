#pragma once
// Прошлые чаты (её просьба): каждый разговор сохраняется сам в папку chats рядом с программой
// (один файл на чат), их можно открыть снова, переименовать и удалить.
#include <string>
#include <vector>

namespace ChatHistory {
    struct Item {
        std::string id;      // имя файла без расширения (время начала)
        std::string title;   // своё название или начало первого вопроса
        std::string when;    // «21.11 14:05»
        int messages = 0;
        bool current = false;
    };

    void Tick();                                   // главный цикл: дописать текущий чат через ~1,5 с после изменения
    void NewChat();                                // сохранить текущий и начать пустой
    std::vector<Item> List();                      // новые сверху
    bool Open(const std::string& id);              // показать сохранённый чат и вернуть его в контекст ИИ
    void Rename(const std::string& id, const std::string& title);
    void Remove(const std::string& id);            // удалить файл (если это текущий — начать новый)
    void SaveNow();                                // при выходе
}
