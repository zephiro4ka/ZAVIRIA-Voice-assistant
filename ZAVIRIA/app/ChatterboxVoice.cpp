#include "ChatterboxVoice.h"

#include "Http.h"
#include "Json.h"
#include "Log.h"
#include "Sidecar.h"
#include "State.h"
#include "TextUtils.h"

#include <atomic>
#include <cstring>
#include <thread>

namespace {
    constexpr unsigned short kPort = 18084;
    constexpr Clock kStartupTimeoutMs = 180000; // первая загрузка PyTorch и модели — до пары минут

    std::atomic<bool> g_started{ false };
    std::atomic<bool> g_ready{ false };
    std::atomic<bool> g_failedStart{ false };
    HANDLE g_process = nullptr;

    std::wstring Python() { return Sidecar::FindUpwards({ L"third_party\\chatterbox\\venv\\Scripts\\python.exe", L"ZAVIRIA\\third_party\\chatterbox\\venv\\Scripts\\python.exe" }); }
    std::wstring Script() { return Sidecar::FindUpwards({ L"third_party\\chatterbox\\chatterbox_server.py", L"ZAVIRIA\\third_party\\chatterbox\\chatterbox_server.py" }); }
    std::wstring Model() { return Sidecar::FindUpwards({ L"models\\chatterbox\\t3_mtl23ls_v2.safetensors", L"ZAVIRIA\\models\\chatterbox\\t3_mtl23ls_v2.safetensors" }); }
    std::wstring Sample() { return Sidecar::FindUpwards({ L"models\\espeech\\avi.wav", L"ZAVIRIA\\models\\espeech\\avi.wav" }); }
    std::wstring Folder(const std::wstring& file) { return file.substr(0, file.find_last_of(L"\\/")); }

    bool Healthy() {
        return Http::Local(kPort, L"GET", L"/health", "", 2000, [](const std::string&) { return true; }) == 200;
    }

    void StartBlocking() {
        const std::wstring python = Python(), script = Script(), model = Model();
        if (python.empty() || script.empty() || model.empty() || Sample().empty()) {
            Log::Write("Chatterbox: не найден Python, сервер или модель — голос Chatterbox недоступен");
            g_failedStart = true;
            return;
        }
        if (Healthy()) { g_ready = true; return; } // уже запущен (например, после перезапуска)
        const std::wstring models = Folder(model);
        g_process = Sidecar::Launch(python, L"\"" + script + L"\" --models \"" + models + L"\" --voice \"" + Sample() + L"\" --port " + std::to_wstring(kPort), L"chatterbox.log");
        const Clock deadline = NowMs() + kStartupTimeoutMs;
        while (g_app.running && NowMs() < deadline && !Sidecar::HasExited(g_process)) {
            if (Healthy()) {
                g_ready = true;
                Log::Write("Chatterbox: голос готов");
                return;
            }
            Sleep(300);
        }
        if (Healthy()) { g_ready = true; Log::Write("Chatterbox: голос уже работает (сервер от прошлого запуска)"); return; } // порт занят своим же сервером
        Log::Write("Chatterbox: сервер не запустился — подробности в chatterbox.log");
        g_failedStart = true;
    }
}

bool ChatterboxVoice::Installed() { return !Python().empty() && !Script().empty() && !Model().empty() && !Sample().empty(); }

void ChatterboxVoice::Start() {
    if (g_started.exchange(true)) return;
    std::thread(StartBlocking).detach();
}

bool ChatterboxVoice::IsReady() {
    // «не запустился», а сервер голоса всё-таки отвечает (например, остался от прошлого запуска) — подхватываем его
    static std::atomic<Clock> s_checked{ 0 };
    if (!g_ready && g_failedStart && NowMs() - s_checked.load() > 5000) {
        s_checked = NowMs();
        if (Healthy()) { g_ready = true; g_failedStart = false; Log::Write("Chatterbox: голос снова на связи"); }
    }
    return g_ready;
}
bool ChatterboxVoice::Failed() { return g_failedStart && !IsReady(); }

std::vector<float> ChatterboxVoice::Synthesize(const std::string& text) {
    if (!g_ready) return {};
    const std::string body = "{\"text\":\"" + Json::Escape(text) + "\",\"rate\":" + std::to_string(kSampleRate) + "}";
    std::string raw;
    const int code = Http::Local(kPort, L"POST", L"/tts", body, 60000, [&](const std::string& chunk) { raw += chunk; return true; });
    if (code != 200) {
        if (code == 0) g_ready = false; // сервер пропал
        Log::Write("Chatterbox: ошибка " + std::to_string(code) + " " + raw.substr(0, 200));
        return {};
    }
    std::vector<float> samples(raw.size() / sizeof(float));
    std::memcpy(samples.data(), raw.data(), samples.size() * sizeof(float));
    return samples;
}
