#include "KeyBinds.h"
// Windows: перехват клавиатуры WH_KEYBOARD_LL в своём потоке (реализация Linux — platform/linux/KeyBinds.cpp)
#ifdef _WIN32
#include "Input.h"
#include "Notch.h"
#include "Settings.h"
#include "TextUtils.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace {
    struct Chord { int mods = 0, vk = 0; };
    struct Bind { Chord chord; std::string action, app; };
    std::mutex g_mutex;
    Chord g_mouseKey;
    bool g_mouseOn = true;
    Bind g_binds[3];
    std::atomic<int> g_heldBind{ -1 };   // какое своё сочетание сейчас держат
    std::atomic<bool> g_mouseHeld{ false };
    HHOOK g_hook = nullptr;
    DWORD g_thread = 0;
    HWND g_before = nullptr;             // окно игры до «мыши поверх игры»

    Chord Parse(const std::string& s) {
        Chord c;
        char kind = 0;
        if (std::sscanf(s.c_str(), "%d|%c|%d", &c.mods, &kind, &c.vk) != 3 || kind != 'k') c = {};
        return c;
    }
    int Mods() {
        int m = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) m |= 1;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) m |= 2;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) m |= 4;
        if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) m |= 8;
        return m;
    }
    std::string ForegroundApp() { // имя exe активного окна, маленькими буквами
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        std::string out;
        if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH];
            DWORD n = MAX_PATH;
            if (QueryFullProcessImageNameW(p, 0, path, &n)) {
                std::wstring w(path, n);
                w = w.substr(w.find_last_of(L"\\/") + 1);
                out = Text::ToUtf8(Text::LowerRu(w));
            }
            CloseHandle(p);
        }
        return out;
    }
    bool AppMatches(const std::string& want) {
        if (want.empty()) return true;
        const std::string app = ForegroundApp(), w = Text::ToUtf8(Text::LowerRu(Text::ToWide(want)));
        return !app.empty() && app.find(w) != std::string::npos;
    }

    void Do(const std::string& a) {
        INPUT in[2]{};
        in[0].type = in[1].type = INPUT_MOUSE;
        if (a == "wheel_down" || a == "wheel_up") {
            in[0].mi.dwFlags = MOUSEEVENTF_WHEEL;
            in[0].mi.mouseData = static_cast<DWORD>(a == "wheel_down" ? -WHEEL_DELTA : WHEEL_DELTA);
            SendInput(1, in, sizeof(INPUT));
        } else if (a == "lclick" || a == "rclick" || a == "mclick") {
            in[0].mi.dwFlags = a == "lclick" ? MOUSEEVENTF_LEFTDOWN : a == "rclick" ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_MIDDLEDOWN;
            in[1].mi.dwFlags = a == "lclick" ? MOUSEEVENTF_LEFTUP : a == "rclick" ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_MIDDLEUP;
            SendInput(2, in, sizeof(INPUT));
        } else if (a == "page_down") Input::Tap(VK_NEXT);
        else if (a == "page_up") Input::Tap(VK_PRIOR);
        else if (a == "space") Input::Tap(VK_SPACE);
        else if (a == "enter") Input::Tap(VK_RETURN);
        else if (a == "media_next") Input::Tap(VK_MEDIA_NEXT_TRACK);
        else if (a == "media_play") Input::Tap(VK_MEDIA_PLAY_PAUSE);
    }

    void MouseMode(bool on) {
        if (on) {
            g_before = GetForegroundWindow();
            ClipCursor(nullptr); // игра держит курсор в своём окне — отпускаем
            Notch::MouseMode(true);
        } else {
            Notch::MouseMode(false);
            if (g_before && IsWindow(g_before)) { Input::Tap(VK_MENU); SetForegroundWindow(g_before); }
            g_before = nullptr;
        }
    }

    LRESULT CALLBACK Hook(int code, WPARAM wp, LPARAM lp) {
        if (code != HC_ACTION) return CallNextHookEx(nullptr, code, wp, lp);
        const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        if (k->flags & LLKHF_INJECTED) return CallNextHookEx(nullptr, code, wp, lp); // свои же нажатия не ловим
        const bool down = wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN, up = wp == WM_KEYUP || wp == WM_SYSKEYUP;
        const int vk = static_cast<int>(k->vkCode);
        std::lock_guard lock(g_mutex);
        if (g_mouseOn && g_mouseKey.vk && vk == g_mouseKey.vk) {
            if (down && !g_mouseHeld && Mods() == g_mouseKey.mods) { g_mouseHeld = true; PostThreadMessageW(g_thread, WM_APP + 1, 1, 0); return 1; }
            if (down && g_mouseHeld) return 1; // автоповтор
            if (up && g_mouseHeld) { g_mouseHeld = false; PostThreadMessageW(g_thread, WM_APP + 1, 0, 0); return 1; }
        }
        for (int i = 0; i < 3; ++i) {
            const Bind& b = g_binds[i];
            if (!b.chord.vk || vk != b.chord.vk || b.action.empty()) continue;
            if (down && g_heldBind == i) return 1;
            if (down && g_heldBind < 0 && Mods() == b.chord.mods && AppMatches(b.app)) { g_heldBind = i; PostThreadMessageW(g_thread, WM_APP + 2, i, 0); return 1; }
            if (up && g_heldBind == i) { g_heldBind = -1; return 1; }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }

    void Loop() {
        g_thread = GetCurrentThreadId();
        g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, Hook, GetModuleHandleW(nullptr), 0);
        MSG msg;
        for (;;) {
            const int held = g_heldBind.load();
            // пока держат своё сочетание — действие каждые 60 мс (как автоповтор клавиши, но ровно)
            if (held >= 0) {
                std::string action;
                { std::lock_guard lock(g_mutex); action = g_binds[held].action; }
                Do(action);
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 60, QS_ALLINPUT);
            } else MsgWaitForMultipleObjects(0, nullptr, FALSE, 500, QS_ALLINPUT);
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_APP + 1) MouseMode(msg.wParam != 0);
                // WM_APP + 2 только будит цикл: первое действие — сразу
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
    }
}

void KeyBinds::Reload() {
    std::lock_guard lock(g_mutex);
    g_mouseOn = Config::Value("keys", "mouse", "1") == "1";
    g_mouseKey = Parse(Config::Value("keys", "mouse_key", "1|k|192"));
    for (int i = 0; i < 3; ++i) {
        const std::string n = std::to_string(i + 1);
        g_binds[i].chord = Parse(Config::Value("keys", ("bind" + n + "_key").c_str(), ""));
        g_binds[i].action = Config::Value("keys", ("bind" + n + "_do").c_str(), "wheel_down");
        g_binds[i].app = Config::Value("keys", ("bind" + n + "_app").c_str(), "");
    }
}
void KeyBinds::Start() {
    static std::once_flag once;
    std::call_once(once, [] { Reload(); std::thread(Loop).detach(); });
}
bool KeyBinds::HasAccess() { return true; }
void KeyBinds::RequestAccess() {}
std::string KeyBinds::AccessStatus() { return {}; }
void KeyBinds::OnMiddleHold(void (*)()) {}
#endif
