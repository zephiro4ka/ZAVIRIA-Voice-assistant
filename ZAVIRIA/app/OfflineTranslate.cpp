#include "OfflineTranslate.h"

#include "Http.h"
#include "IdleUnload.h"
#include "Json.h"
#include "Log.h"
#include "Sidecar.h"
#include "State.h"
#include "TextUtils.h"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>

namespace {
    constexpr unsigned short kPort = 18083;
    std::atomic<bool> g_ready{ false }, g_started{ false };
    std::mutex g_startMutex;
    HANDLE g_process = nullptr;
    std::atomic<Clock> g_lastUse{ 0 };
    std::atomic<int> g_busy{ 0 };

    std::wstring Script() { return Sidecar::FindUpwards({ L"third_party\\espeech\\argos_server.py", L"ZAVIRIA\\third_party\\espeech\\argos_server.py" }); }
#ifdef _WIN32
    std::wstring Python() { return Sidecar::FindUpwards({ L"third_party\\espeech\\venv\\Scripts\\python.exe", L"ZAVIRIA\\third_party\\espeech\\venv\\Scripts\\python.exe" }); }
    std::wstring Packages() { // папка …\models\argos\packages
        const std::wstring marker = Sidecar::FindUpwards({ L"models\\argos\\packages", L"ZAVIRIA\\models\\argos\\packages" });
        return marker;
    }
#else
    // Linux: своё маленькое окружение в data/argos (ставит программа сама: CTranslate2 + модели, без PyTorch)
    std::wstring Home() { return Text::DataDirectory() + L"/argos"; }
    std::wstring VenvPython() { return Home() + L"/venv/bin/python"; }
    bool Exists(const std::wstring& path) { std::error_code ec; return std::filesystem::exists(Os::FsPath(path), ec); }
    std::wstring Python() { const std::wstring p = VenvPython(); return Exists(p) ? p : std::wstring(); }
    std::wstring Packages() { const std::wstring p = Home() + L"/packages"; return Exists(p + L"/ready") ? p : std::wstring(); }

    std::atomic<bool> g_setupRunning{ false }, g_setupFailed{ false };

    // ждёт процесс установки; true — завершился сам (не по таймауту и не при выходе программы)
    bool WaitStep(HANDLE process, int timeoutMs) {
        const Clock deadline = NowMs() + timeoutMs;
        while (!Sidecar::HasExited(process)) {
            if (!g_app.running || NowMs() > deadline) { Sidecar::Stop(process); return false; }
            Sleep(500);
        }
        Sidecar::Stop(process); // собрать завершившийся процесс
        return true;
    }

    // в фоне: python3 -m venv → pip install ctranslate2 sentencepiece → скачать модели en↔ru
    void Setup() {
        if (g_setupFailed || g_setupRunning.exchange(true)) return;
        std::thread([] {
            const std::wstring script = Script();
            std::wstring system;
            for (const wchar_t* p : { L"/usr/bin/python3", L"/usr/local/bin/python3", L"/bin/python3" }) if (Exists(p)) { system = p; break; }
            if (script.empty() || system.empty()) { Log::Write("офлайн-перевод: нет python3 или argos_server.py"); g_setupFailed = true; g_setupRunning = false; return; }
            Log::Write("офлайн-перевод: ставлю Argos (≈200 МБ, один раз) — подробности в argos-setup.log");
            if (!Exists(VenvPython())) WaitStep(Sidecar::Launch(system, L"-m venv \"" + Home() + L"/venv\"", L"argos-venv.log"), 120000);
            if (Exists(VenvPython()))
                WaitStep(Sidecar::Launch(VenvPython(), L"\"" + script + L"\" --setup --packages \"" + Home() + L"/packages\"", L"argos-setup.log"), 20 * 60000);
            if (OfflineTranslate::Installed()) { Log::Write("офлайн-перевод: Argos установлен"); OfflineTranslate::Prewarm(); }
            else { Log::Write("офлайн-перевод: установка не удалась — подробности в argos-setup.log"); g_setupFailed = true; } // повтор — после перезапуска
            g_setupRunning = false;
        }).detach();
    }
#endif
    bool Healthy() { return Http::Local(kPort, L"GET", L"/health", "", 1500, [](const std::string&) { return true; }) == 200; }

    void IdleWatcher() {
        while (g_app.running) {
            Sleep(15000);
            if (!g_ready || g_busy > 0 || !IdleUnload::Expired(NowMs() - g_lastUse.load())) continue;
            std::lock_guard lock(g_startMutex);
            if (!g_ready || g_busy > 0 || !g_process) continue;
            g_ready = false;
            Sidecar::Stop(g_process);
            g_process = nullptr;
            Log::Write("офлайн-перевод: выгружен после простоя");
        }
    }

    void StartBlocking() {
        std::lock_guard lock(g_startMutex);
        g_lastUse = NowMs();
        static std::once_flag s_watch;
        std::call_once(s_watch, [] { std::thread(IdleWatcher).detach(); });
        if (g_ready) return;
        if (Healthy()) { g_ready = true; return; }
        const std::wstring python = Python(), script = Script(), packages = Packages();
        if (python.empty() || script.empty() || packages.empty()) { Log::Write("офлайн-перевод: не найден Python, сервер или модели Argos"); return; }
        g_process = Sidecar::Launch(python, L"\"" + script + L"\" --packages \"" + packages + L"\" --port " + std::to_wstring(kPort), L"argos.log");
        const Clock deadline = NowMs() + 60000;
        while (g_app.running && NowMs() < deadline && !Sidecar::HasExited(g_process)) {
            if (Healthy()) { g_ready = true; Log::Write("офлайн-перевод: готов"); return; }
            Sleep(250);
        }
        Log::Write("офлайн-перевод: сервер не запустился — подробности в argos.log");
    }
}

bool OfflineTranslate::Installed() { return !Python().empty() && !Script().empty() && !Packages().empty(); }

void OfflineTranslate::Prewarm() {
#ifndef _WIN32
    if (!Installed()) { Setup(); return; }
#endif
    if (g_ready || g_started.exchange(true) || !Installed()) return;
    std::thread([] { StartBlocking(); g_started = false; }).detach();
}

bool OfflineTranslate::Supports(const std::string& to) { return to == "ru" || to == "en"; }

std::optional<std::string> OfflineTranslate::Translate(const std::string& lines, const std::string& to) {
    if (!Supports(to) || !Installed()) return std::nullopt;
    ++g_busy;
    struct Done { ~Done() { g_lastUse = NowMs(); --g_busy; } } done;
    if (!g_ready) StartBlocking();
    if (!g_ready) return std::nullopt;
    std::string response;
    const std::string body = "{\"text\":\"" + Json::Escape(lines) + "\",\"to\":\"" + to + "\"}";
    const int code = Http::Local(kPort, L"POST", L"/translate", body, 30000, [&](const std::string& chunk) { response += chunk; return true; });
    if (code != 200) { if (code == 0) g_ready = false; Log::Write("офлайн-перевод: ошибка " + std::to_string(code)); return std::nullopt; }
    const auto text = Json::FindStrings(response, "text", 1);
    if (text.empty()) return std::nullopt;
    return text[0];
}
