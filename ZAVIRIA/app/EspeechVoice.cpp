#include "EspeechVoice.h"

#include "Http.h"
#include "IdleUnload.h"
#include "Json.h"
#include "Log.h"
#include "Sidecar.h"
#include "State.h"
#include "TextUtils.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#include "../platform/Os.h"

namespace {
    constexpr unsigned short kPort = 18082;
    constexpr Clock kStartupTimeoutMs = 180000; // первая загрузка PyTorch и модели — до пары минут

    std::atomic<bool> g_started{ false };
    std::atomic<bool> g_ready{ false };
    std::atomic<bool> g_failedStart{ false };
    HANDLE g_process = nullptr;
    std::mutex g_processMutex;          // запуск и выгрузка сервера не пересекаются
    std::atomic<Clock> g_lastUse{ 0 };
    std::atomic<int> g_busy{ 0 };       // идёт озвучка — не выгружать

    std::wstring Script() { return Sidecar::FindUpwards({ L"third_party\\espeech\\espeech_server.py", L"ZAVIRIA\\third_party\\espeech\\espeech_server.py" }); }
    std::wstring Folder(const std::wstring& file) { return file.substr(0, file.find_last_of(L"\\/")); }
    bool Exists(const std::wstring& path) { std::error_code ec; return !path.empty() && std::filesystem::exists(Os::FsPath(path), ec); }
#ifdef _WIN32
    std::wstring Python() { return Sidecar::FindUpwards({ L"third_party\\espeech\\venv\\Scripts\\python.exe", L"ZAVIRIA\\third_party\\espeech\\venv\\Scripts\\python.exe" }); }
    std::wstring Model() { return Sidecar::FindUpwards({ L"models\\espeech\\espeech_tts_rlv2.pt", L"ZAVIRIA\\models\\espeech\\espeech_tts_rlv2.pt" }); }
#else
    // Linux: своё окружение в data/espeech (ставит программа сама, один раз): venv + F5-TTS + модель ESpeech с Hugging Face.
    // Образец голоса (avi.wav + avi.txt) — из папки models/espeech рядом с программой или из data/espeech/models
    std::wstring Home() { return Text::DataDirectory() + L"/espeech"; }
    std::wstring Python() {
        if (const std::wstring p = Home() + L"/venv/bin/python"; Exists(p)) return p;
        return Sidecar::FindUpwards({ L"third_party\\espeech\\venv\\bin\\python", L"ZAVIRIA\\third_party\\espeech\\venv\\bin\\python" });
    }
    std::wstring Model() {
        if (const std::wstring p = Home() + L"/models/espeech_tts_rlv2.pt"; Exists(p)) return p;
        return Sidecar::FindUpwards({ L"models\\espeech\\espeech_tts_rlv2.pt", L"ZAVIRIA\\models\\espeech\\espeech_tts_rlv2.pt" });
    }
    std::atomic<bool> g_setupRunning{ false }, g_setupTried{ false };
    bool WaitStep(HANDLE process, int timeoutMs) {
        const Clock deadline = NowMs() + timeoutMs;
        while (!Sidecar::HasExited(process)) {
            if (!g_app.running || NowMs() > deadline) { Sidecar::Stop(process); return false; }
            Sleep(500);
        }
        Sidecar::Stop(process);
        return true;
    }
    void StartBlocking();
    // в фоне: python3 -m venv → espeech_server.py --setup (pip: F5-TTS, RUAccent; модель, вокодер и словари ударений)
    void Setup() {
        if (g_setupTried.exchange(true) || g_setupRunning.exchange(true)) return;
        std::thread([] {
            std::wstring system;
            for (const wchar_t* p : { L"/usr/bin/python3", L"/usr/local/bin/python3", L"/bin/python3" }) if (Exists(p)) { system = p; break; }
            const std::wstring script = Script();
            if (system.empty() || script.empty()) { Log::Write("ESpeech: нет python3 или espeech_server.py — голос не поставить"); g_setupRunning = false; return; }
            Log::Write("ESpeech: ставлю голос Ави (≈3 ГБ, один раз) — подробности в espeech-setup.log");
            const std::wstring venv = Home() + L"/venv";
            if (!Exists(venv + L"/bin/python")) WaitStep(Sidecar::Launch(system, L"-m venv \"" + venv + L"\"", L"espeech-venv.log"), 180000);
            if (Exists(venv + L"/bin/python"))
                WaitStep(Sidecar::Launch(venv + L"/bin/python", L"\"" + script + L"\" --setup --models \"" + Home() + L"/models\"", L"espeech-setup.log"), 60 * 60000);
            g_setupRunning = false;
            if (!EspeechVoice::Installed()) { Log::Write("ESpeech: установка не удалась — подробности в espeech-setup.log"); return; }
            Log::Write("ESpeech: голос Ави установлен");
            g_failedStart = false;
            std::thread(StartBlocking).detach();
        }).detach();
    }
#endif

    bool Healthy() {
        return Http::Local(kPort, L"GET", L"/health", "", 2000, [](const std::string&) { return true; }) == 200;
    }

    void StartBlocking() {
        std::lock_guard lock(g_processMutex);
        g_lastUse = NowMs();
        const std::wstring python = Python(), script = Script(), model = Model();
        if (python.empty() || script.empty() || model.empty()) {
            g_failedStart = true; // пока ставится — фразы не ждут голос
#ifndef _WIN32
            Setup();
            if (g_setupRunning) return;
#endif
            Log::Write("ESpeech: не найден Python, сервер или модель — голос Ави (ESpeech) недоступен");
            return;
        }
        if (!Exists(Folder(model) + Os::kSepStr + L"avi.wav") || !Exists(Folder(model) + Os::kSepStr + L"avi.txt")) {
            Log::Write("ESpeech: нет образца голоса avi.wav и avi.txt в " + Text::ToUtf8(Folder(model)) + " — скопируй их из папки models/espeech версии для Windows");
            g_failedStart = true;
            return;
        }
        if (Healthy()) { g_ready = true; return; } // уже запущен (например, после перезапуска)
        g_failedStart = false;
        const std::wstring models = Folder(model);
        g_process = Sidecar::Launch(python, L"\"" + script + L"\" --models \"" + models + L"\" --port " + std::to_wstring(kPort) +
                                    L" --accent-dir \"" + models + Os::kSepStr + L"ruaccent\"", L"espeech.log");
        const Clock deadline = NowMs() + kStartupTimeoutMs;
        while (g_app.running && NowMs() < deadline && !Sidecar::HasExited(g_process)) {
            if (Healthy()) {
                g_ready = true;
                Log::Write("ESpeech: голос готов");
                return;
            }
            Sleep(300);
        }
        if (Healthy()) { g_ready = true; Log::Write("ESpeech: голос уже работает (сервер от прошлого запуска)"); return; } // порт занят своим же сервером
        Log::Write("ESpeech: сервер не запустился — подробности в espeech.log");
        g_failedStart = true;
    }
}

bool EspeechVoice::Installed() { return !Python().empty() && !Script().empty() && !Model().empty(); }

namespace {
    // простой → выгрузить сервер (PyTorch и модель держат гигабайты); следующая фраза или «Ави» поднимут его снова
    void IdleWatcher() {
        while (g_app.running) {
            Sleep(10000);
            if (!g_ready || g_busy > 0 || !IdleUnload::Expired(NowMs() - g_lastUse.load())) continue;
            std::lock_guard lock(g_processMutex);
            if (!g_ready || g_busy > 0 || !g_process) continue; // сервер не наш (остался от прошлого запуска) — не трогаем
            g_ready = false;
            Sidecar::Stop(g_process);
            g_process = nullptr;
            g_started = false;
            Log::Write("ESpeech: голос выгружен после простоя — поднимется на «Ави» или к следующей фразе");
        }
    }
}

void EspeechVoice::Start() {
    g_lastUse = NowMs();
    static std::once_flag s_watch;
    std::call_once(s_watch, [] { std::thread(IdleWatcher).detach(); });
    if (g_started.exchange(true)) return;
    std::thread(StartBlocking).detach();
}

void EspeechVoice::Prewarm() {
    if (!Installed()) return; // ставить голос по слову «Ави» не начинаем — это делает запуск программы
    Start();
}

bool EspeechVoice::IsReady() {
    // «не запустился», а сервер голоса всё-таки отвечает (например, остался от прошлого запуска) — подхватываем его
    static std::atomic<Clock> s_checked{ 0 };
    if (!g_ready && g_failedStart && NowMs() - s_checked.load() > 5000) {
        s_checked = NowMs();
        if (Healthy()) { g_ready = true; g_failedStart = false; Log::Write("ESpeech: голос снова на связи"); }
    }
    return g_ready;
}
bool EspeechVoice::Failed() { return g_failedStart && !IsReady(); }

std::vector<float> EspeechVoice::Synthesize(const std::string& text) {
    ++g_busy; // до проверки готовности — чтобы сторож простоя не выгрузил сервер посреди фразы
    struct Done { ~Done() { g_lastUse = NowMs(); --g_busy; } } done;
    if (!g_ready) return {};
    const std::string body = "{\"text\":\"" + Json::Escape(text) + "\",\"rate\":" + std::to_string(kSampleRate) + "}";
    std::string raw;
    const int code = Http::Local(kPort, L"POST", L"/tts", body, 60000, [&](const std::string& chunk) { raw += chunk; return true; });
    if (code != 200) {
        if (code == 0) { g_ready = false; g_started = false; } // сервер пропал — следующий Start поднимет снова
        Log::Write("ESpeech: ошибка " + std::to_string(code) + " " + raw.substr(0, 200));
        return {};
    }
    std::vector<float> samples(raw.size() / sizeof(float));
    std::memcpy(samples.data(), raw.data(), samples.size() * sizeof(float));
    return samples;
}
