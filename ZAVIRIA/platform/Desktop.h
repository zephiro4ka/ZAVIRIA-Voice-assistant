#pragma once
// Рабочий стол: открыть ссылку или файл, системное уведомление, стандартные папки пользователя.
// Windows — ShellExecute, трей, SHGetKnownFolderPath (platform/win); Linux — xdg-open, notify-send, XDG user dirs (platform/linux).

#include <string>
#include <vector>

namespace Desktop {
    // Открыть ссылку, файл или папку в программе по умолчанию. false — не открылось
    bool Open(const std::wstring& target);

    // Системное уведомление (Windows — всплывашка у трея, KDE — центр уведомлений)
    void Notify(const std::string& title, const std::string& text);

    // Физические действия Ави. Вызывать только после явного разрешения пользователя (см. Avi::Command)
    bool NudgeCursor();       // слегка дёрнуть курсор и вернуть; false — на этой системе нельзя
    bool GracefulShutdown();  // мягкое выключение: программы сами спросят про несохранённое, ничего не закрывается силой

    enum class Folder { Home, Desktop, Documents, Downloads, Music, Pictures, Videos };
    std::wstring KnownFolder(Folder folder); // пусто — не нашлась

#ifndef _WIN32
    // Запустить программу (первый аргумент ищется в PATH) и не ждать её. Без shell: аргументы передаются как есть
    bool Run(const std::vector<std::string>& args);
#endif
}
