#include "SetupWizard.h"
#include "DevProbe.h"
#include "ScreenTranslate.h"
#include "Theme.h"
#include "LookFile.h"
#include "EcoMode.h"

#include "Brain.h"
#include "Graphics.h"
#include "Log.h"
#include "Settings.h"
#include "ProcessesPage.h"
#include "CozyArt.h"
#include "Ears.h"
#include "ModelStore.h"
#include "Overlay.h"
#include "PieMenu.h"
#include "Notch.h"
#include "RemoteDesktop.h"
#include "Tour.h"
#include "ScenariosPage.h"
#include "SettingsPage.h"
#include "TextUtils.h"
#include "Ui.h"

#include "../ImGui/imgui.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

namespace {
    ImVec2 g_mouse(0, 0);
    bool g_holdMouse = false; // сценарий двигал мышь — держим её там, а не где настоящий курсор
    bool g_enabled = false;
    bool g_perf = false;
    std::deque<std::string> g_queue;
    int g_wait = 0;
    int g_frame = 0;
    std::string g_shot; // снимок, который надо сделать после этого кадра

    // статистика кадров за окно в 5 секунд
    double g_workSum = 0, g_workMax = 0, g_intervalMax = 0, g_elapsed = 0;
    int g_frames = 0;

    std::filesystem::path Dir() { return std::filesystem::path(Text::ExecutableDirectory()); }

    void ReadScript() {
        const auto file = Dir() / "devprobe.txt";
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) return;
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);)
            if (!Text::Trim(line).empty()) g_queue.push_back(Text::Trim(line));
        in.close();
        std::filesystem::remove(file, ec);
        Log::Write("devprobe: команд " + std::to_string(g_queue.size()));
    }

    void Run(const std::string& line) {
        std::istringstream in(line);
        std::string cmd;
        in >> cmd;
        ImGuiIO& io = ImGui::GetIO();
        if (cmd == "wait") { in >> g_wait; return; }
        if (cmd == "wizard") { int n = 0; in >> n; SetupWizard::OpenAt(n); return; }
        if (cmd == "settings") {
            std::string arg;
            in >> arg;
            if (arg == "close") SettingsPage::Close();
            else SettingsPage::Open(std::atoi(arg.c_str()));
            return;
        }
        if (cmd == "quit") { PostQuitMessage(0); return; } // проверка выхода: как «Выйти» в трее
        if (cmd == "winappear") { Ui::WindowAppear(); return; } // проверка проявления окна без сворачивания
        if (cmd == "setpage") { int tab = 0, page = -1; in >> tab >> page; SettingsPage::OpenTab(tab, page); return; } // минимализм: вкладка и страница настроек
        if (cmd == "scenarios") { std::string arg; in >> arg; arg == "close" ? ScenariosPage::Close() : ScenariosPage::Open(); return; }
        if (cmd == "scenlook") { int n = 0; in >> n; ScenariosPage::SetLook(n); return; }
        if (cmd == "scendraw") { std::string arg; in >> arg; ScenariosPage::SetDrawMode(arg != "off"); return; }
        if (cmd == "processes") { std::string arg; in >> arg; arg == "close" ? ProcessesPage::Close() : ProcessesPage::Open(); return; }
        if (cmd == "history") { std::string arg; in >> arg; Ui::SetHistory(arg == "on"); return; }
        if (cmd == "mouse") { float x = 0, y = 0; in >> x >> y; io.AddMousePosEvent(x, y); g_mouse = ImVec2(x, y); g_holdMouse = true; return; }
        if (cmd == "mode") { int n = 0; in >> n; Theme::SetMode(n); Theme::ReloadOptions(); return; }   // 0 тёмная, 1 светлая
        if (cmd == "cozy") { int on = 0, dark = 0; in >> on >> dark; Theme::SetCozy(on != 0, Theme::CozyPattern()); Theme::SetCozyDark(dark != 0); return; }
        if (cmd == "style") { int n = 0; in >> n; Theme::SetStyle(n); return; } // 0 обычная, 1 капли, 2 стикеры
        if (cmd == "release") { g_holdMouse = false; return; } // вернуть мышь владелице
        if (cmd == "down") { io.AddMouseButtonEvent(0, true); return; }   // зажать левую кнопку
        if (cmd == "up") { io.AddMouseButtonEvent(0, false); return; }    // отпустить
        if (cmd == "rclick") { io.AddMouseButtonEvent(1, true); io.AddMouseButtonEvent(1, false); return; } // правый клик
        if (cmd == "scroll") { float n = 0; in >> n; io.AddMouseWheelEvent(0, -n); return; }
        if (cmd == "ini") {
            std::string key, value;
            in >> key >> value;
            Config::SetValue("app", key.c_str(), value);
            Config::Load();
            return;
        }
        if (cmd == "shot") { in >> g_shot; return; }
        if (cmd == "lookpreset") { int n = 0; in >> n; LookFile::ApplyPreset(n); return; }
        if (cmd == "looksave" || cmd == "lookload") { // файл рядом с программой
            std::string name; in >> name;
            const std::wstring path = Text::ExecutableDirectory() + L"\\" + Text::ToWide(name);
            const std::string error = cmd == "looksave" ? LookFile::Save(path) : LookFile::Load(path);
            Log::Write("devprobe: " + cmd + " " + name + (error.empty() ? " — ок" : " — " + error));
            return;
        }
        if (cmd == "perf") { g_perf = true; return; }
        if (cmd == "window") { // window W H — окно этого размера (логические px), window 0 0 — развернуть
            int w = 0, h = 0; in >> w >> h;
            if (const HWND wnd = FindWindowW(L"ZaviriaWindow", nullptr)) {
                if (w <= 0 || h <= 0) ShowWindow(wnd, SW_MAXIMIZE);
                else {
                    ShowWindow(wnd, SW_RESTORE);
                    const UINT dpi = GetDpiForWindow(wnd);
                    SetWindowPos(wnd, nullptr, 0, 0, MulDiv(w, dpi, 96), MulDiv(h, dpi, 96), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            return;
        }
        if (cmd == "eco") { // eco preview | on | off | toggle — режим экономии
            std::string arg; in >> arg;
            if (arg == "preview") EcoMode::OpenPreview();
            else if (arg == "hide") EcoMode::ClosePopup();
            else if (arg == "on") std::thread([] { Log::Write("devprobe: " + EcoMode::Enable()); }).detach();
            else if (arg == "off") std::thread([] { Log::Write("devprobe: " + EcoMode::Disable()); }).detach();
            else EcoMode::RequestToggle();
            return;
        }
        if (cmd == "remote") { // поднять рабочий стол без телеграма — адрес в журнале
            std::thread([] {
                const auto r = RemoteDesktop::Start(Text::Trim(Config::Value("telegram", "token", "")), std::atoll(Config::Value("telegram", "owner", "").c_str()), [](const std::string& m) { Log::Write(m); });
                Log::Write("devprobe: рабочий стол: " + (r.url.empty() ? r.error : r.url));
            }).detach();
            return;
        }
        if (cmd == "asrbench") { std::string file; in >> file; Ears::Bench(file); return; }
        if (cmd == "overlaydump") { std::string folder; in >> folder; Overlay::Dump(folder); return; }
        if (cmd == "pie") { std::string file; int hover = -1; in >> file >> hover; PieMenu::Dump(file, hover); return; }
        if (cmd == "notchdump") { std::string folder; in >> folder; Notch::Dump(folder); return; }
        if (cmd == "numtest") {
            for (const char* t : { "Сегодня 31 октября.", "до 31 октября", "Это было в 1888 году.", "1991 год", "осталось 21 минута", "13 марта", "2 января", "тридцать первый октября" })
                Log::Write(std::string("numtest: ") + t + " → " + Text::NumbersToWords(t));
            return;
        }
        if (cmd == "mascot") { int n = 0; in >> n; CozyArt::SetMascot(n); return; }
        if (cmd == "chats") { Ui::DebugChats(); return; }
        if (cmd == "splash") { float t = -1; in >> t; Ui::DebugSplash(t); return; }
        if (cmd == "tour") { int n = 0; in >> n; Tour::GoTo(n); return; }
        if (cmd == "modeldl") { int n = 0; in >> n; ModelStore::Download(n, false); return; }
        if (cmd == "remote_stop") { RemoteDesktop::Stop(); return; }
        if (cmd == "scrtranslate") { ScreenTranslate::Run(); return; }     // начать выделение для перевода
        if (cmd == "scrsearch") { ScreenTranslate::RunSearch(); return; }  // начать выделение для поиска
        if (cmd == "xback") { io.AddMouseButtonEvent(3, true); io.AddMouseButtonEvent(3, false); return; } // боковая кнопка «назад»
        if (cmd == "ask") { std::string rest; std::getline(in, rest); Brain::Submit(Text::Trim(rest)); return; } // как будто сказали Ане
    }
}

void DevProbe::Start() {
    g_enabled = Config::Value("debug", "probe", "0") == "1";
    g_perf = Config::Value("debug", "perf", "0") == "1";
}

void DevProbe::HoldMouse() {
    if (g_enabled && g_holdMouse) ImGui::GetIO().AddMousePosEvent(g_mouse.x, g_mouse.y);
}

void DevProbe::BeforeFrame() {
    if (!g_enabled) return;
    if (++g_frame % 30 == 0) ReadScript();
    if (g_wait > 0) { --g_wait; return; }
    while (!g_queue.empty() && g_wait == 0 && g_shot.empty()) {
        const std::string line = g_queue.front();
        g_queue.pop_front();
        Run(line);
    }
}

void DevProbe::AfterRender() {
    if (g_shot.empty()) return;
    const auto path = Dir() / (g_shot + ".bmp");
    Log::Write(std::string("devprobe: снимок ") + (Graphics::SaveScreenshot(path.wstring()) ? "" : "НЕ ") + "сохранён — " + g_shot);
    g_shot.clear();
}

void DevProbe::FrameTime(double workMs, double intervalMs) {
    if (!g_perf) return;
    g_workSum += workMs;
    g_workMax = std::max(g_workMax, workMs);
    g_intervalMax = std::max(g_intervalMax, intervalMs);
    g_elapsed += intervalMs;
    ++g_frames;
    if (g_elapsed < 5000.0) return;
    char text[160];
    snprintf(text, sizeof(text), "кадры: %.0f/с, работа на кадр: средняя %.2f мс, худшая %.2f мс; самый долгий кадр %.1f мс",
        g_frames * 1000.0 / g_elapsed, g_workSum / g_frames, g_workMax, g_intervalMax);
    Log::Write(text);
    g_workSum = g_workMax = g_intervalMax = g_elapsed = 0;
    g_frames = 0;
}
