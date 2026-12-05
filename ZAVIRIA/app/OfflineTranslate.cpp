#include "OfflineTranslate.h"

#include "Http.h"
#include "Json.h"
#include "Log.h"
#include "Sidecar.h"
#include "State.h"

#include <atomic>
#include <mutex>
#include <thread>

namespace {
    constexpr unsigned short kPort = 18083;
    std::atomic<bool> g_ready{ false }, g_started{ false };
    std::mutex g_startMutex;
    HANDLE g_process = nullptr;

    std::wstring Python() { return Sidecar::FindUpwards({ L"third_party\\espeech\\venv\\Scripts\\python.exe", L"ZAVIRIA\\third_party\\espeech\\venv\\Scripts\\python.exe" }); }
    std::wstring Script() { return Sidecar::FindUpwards({ L"third_party\\espeech\\argos_server.py", L"ZAVIRIA\\third_party\\espeech\\argos_server.py" }); }
    std::wstring Packages() { // папка …\models\argos\packages
        const std::wstring marker = Sidecar::FindUpwards({ L"models\\argos\\packages", L"ZAVIRIA\\models\\argos\\packages" });
        return marker;
    }
    bool Healthy() { return Http::Local(kPort, L"GET", L"/health", "", 1500, [](const std::string&) { return true; }) == 200; }

    void StartBlocking() {
        std::lock_guard lock(g_startMutex);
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
    if (g_ready || g_started.exchange(true) || !Installed()) return;
    std::thread([] { StartBlocking(); g_started = false; }).detach();
}

bool OfflineTranslate::Supports(const std::string& to) { return to == "ru" || to == "en"; }

std::optional<std::string> OfflineTranslate::Translate(const std::string& lines, const std::string& to) {
    if (!Supports(to) || !Installed()) return std::nullopt;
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
