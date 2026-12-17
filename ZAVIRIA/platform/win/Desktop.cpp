#include "../Desktop.h"
#include "../Os.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#pragma comment(lib, "shell32.lib")

bool Desktop::Open(const std::wstring& target) {
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

// уведомление у трея — в Scenarios (там есть своё окно); здесь тот же путь через него
namespace Scenarios { void SystemNotify(const std::string& title, const std::string& text); }
void Desktop::Notify(const std::string& title, const std::string& text) { Scenarios::SystemNotify(title, text); }

bool Desktop::NudgeCursor() {
    POINT p;
    if (!GetCursorPos(&p)) return false;
    SetCursorPos(p.x + 40, p.y);
    Sleep(180);
    SetCursorPos(p.x, p.y);
    return true;
}

bool Desktop::GracefulShutdown() {
    // без /f: программы сами предложат сохранить данные; 30 секунд, отменить можно «shutdown /a»
    return (INT_PTR)ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 30", nullptr, SW_HIDE) > 32;
}

std::wstring Desktop::KnownFolder(Folder folder) {
    const KNOWNFOLDERID* id = &FOLDERID_Profile;
    switch (folder) {
    case Folder::Home: id = &FOLDERID_Profile; break;
    case Folder::Desktop: id = &FOLDERID_Desktop; break;
    case Folder::Documents: id = &FOLDERID_Documents; break;
    case Folder::Downloads: id = &FOLDERID_Downloads; break;
    case Folder::Music: id = &FOLDERID_Music; break;
    case Folder::Pictures: id = &FOLDERID_Pictures; break;
    case Folder::Videos: id = &FOLDERID_Videos; break;
    }
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &path))) out = path;
    CoTaskMemFree(path);
    return out;
}
