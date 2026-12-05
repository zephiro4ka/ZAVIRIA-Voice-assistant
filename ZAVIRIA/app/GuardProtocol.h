#pragma once
// Общие имена для ZAVIRIA и её стража ZaviriaGuard.exe (глубокое управление процессами).
// Страж живёт в Program Files (писать туда может только администратор) и запускается при входе в Windows
// задачей планировщика с наивысшими правами. ZAVIRIA говорит с ним по именованному каналу:
//   ZAVIRIA → страж: "CFG <процессор %> <память %> <exe,exe,…>" (белый список) — раз в 2 с, это же и «я жива»;
//                    "RELEASE" — отпустить всех сейчас и 5 минут никого не трогать.
//   страж → ZAVIRIA: "ST <админ 0|1> <уровень 0..2> <процессор %> <память %> <exe|exe|…>" — ответ на каждое сообщение.
// Пока ZAVIRIA не подключена, страж ничего не ограничивает.

namespace GuardProtocol {
    inline constexpr wchar_t kFolder[] = L"ZAVIRIA Guard";
    inline constexpr wchar_t kExe[] = L"ZaviriaGuard.exe";
    inline constexpr wchar_t kTaskFolder[] = L"\\ZAVIRIA";
    inline constexpr wchar_t kTaskName[] = L"Guard";
    inline constexpr wchar_t kPipePrefix[] = L"\\\\.\\pipe\\ZAVIRIA.Guard."; // + номер сеанса Windows
    inline constexpr wchar_t kQuitEvent[] = L"Local\\ZAVIRIA.Guard.Quit";
    inline constexpr wchar_t kRunningMutex[] = L"Local\\ZAVIRIA.Guard.Running";
    inline constexpr unsigned kMaxMessage = 4096;

    // Коды выхода ZaviriaGuard.exe --install / --uninstall
    enum Exit { Ok = 0, Failed = 1, NotElevated = 2, BadArgs = 3, CopyFailed = 4, TaskFailed = 5 };
}
