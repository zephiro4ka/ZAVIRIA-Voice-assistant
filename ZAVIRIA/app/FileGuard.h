#pragma once
// Скачанные файлы: проверка Защитником Windows и удаление в корзину.
// Проверка идёт в своём потоке по очереди, файл никуда не отправляется — всё на этом компьютере.
// Защитник выключен (стоит другой антивирус) — проверить нечем, State() вернёт Unknown:
// сторонний антивирус и так смотрит каждый новый файл сам.

#include <string>

namespace FileGuard {
    enum class Verdict { None, Checking, Clean, Threat, Unknown };

    void Check(const std::wstring& path);     // поставить в очередь; уже проверенный и не менявшийся файл — ничего не делает
    Verdict State(const std::wstring& path);  // None — файл не ставили на проверку
    bool Recycle(const std::wstring& path);   // в корзину; false — не вышло (файл занят, его уже нет)
    void Stop();                              // при выходе: прерывает идущую проверку
}
