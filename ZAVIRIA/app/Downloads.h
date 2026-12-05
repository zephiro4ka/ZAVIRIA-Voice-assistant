#pragma once
// Слежение за папкой «Загрузки»: что сейчас скачивается и что скачалось последним.
// Свой поток (ReadDirectoryChangesW + опрос размеров). Браузерные временные файлы
// (.crdownload, .part, .partial, .download, .opdownload, .tmp) и просто растущие новые файлы.
// Общий размер у браузерных загрузок узнать неоткуда — total = 0 («сколько скачано» без процентов).

#include <cstdint>
#include <string>
#include <vector>

namespace Downloads {
    struct Item {
        uint64_t id = 0;
        std::wstring name, path;   // как будет называться и где лежит (после завершения — готовый файл)
        uint64_t bytes = 0, total = 0;
        double speed = 0;          // байт в секунду
        bool done = false;
        unsigned long long doneAt = 0; // GetTickCount64 завершения
    };
    struct Recent { std::wstring name, path; uint64_t size = 0; unsigned long long time = 0; }; // time — FILETIME создания

    void Start(const std::wstring& folder = L""); // пусто — папка «Загрузки» пользователя; повторный вызов ничего не делает
    void Stop();
    std::vector<Item> Active();      // идут и закончились за последние 10 с
    std::vector<Recent> Latest();    // последние 5 готовых файлов в папке, новые сверху
    std::wstring Folder();
}
