#include "Watchdog.h"

#include "Log.h"
#include "TextUtils.h"
#include "../platform/Os.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace {
    using Clock = std::chrono::steady_clock;
    std::mutex g_mutex;
    std::map<std::string, Clock::time_point> g_beats;
    constexpr auto kHung = std::chrono::seconds(20);

    std::filesystem::path StampFile() { return Os::FsPath(Text::DataDirectory()) / "watchdog.stamp"; }

    bool RestartedRecently() { // время прошлого перезапуска — в файле, чтобы пережить сам перезапуск
        std::ifstream in(StampFile());
        long long at = 0;
        in >> at;
        const long long now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        return at > 0 && now - at < 600;
    }

    void Restart(const std::string& module) {
        if (RestartedRecently()) { Log::Write("сторож: «" + module + "» снова завис, но перезапуск был недавно — жду"); return; }
        {
            std::error_code ec;
            std::filesystem::create_directories(StampFile().parent_path(), ec);
            std::ofstream out(StampFile(), std::ios::trunc);
            out << std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }
        Log::Write("сторож: «" + module + "» не отвечает 20 с — перезапускаю ZAVIRIA");
        const std::wstring exe = Os::ExecutablePath();
#ifdef _WIN32
        // новая копия стартует через 2 с — когда эта уже закрылась (вторую копию программа не пускает)
        std::wstring cmd = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & start \"\" \"" + exe + L"\"";
        STARTUPINFOW si{ sizeof(si) };
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        TerminateProcess(GetCurrentProcess(), 3);
#else
        const std::string path = Os::ToUtf8(exe);
        if (fork() == 0) { // отдельная сессия: не умрёт вместе с нами
            setsid();
            execl("/bin/sh", "sh", "-c", "sleep 2; exec \"$0\" >/dev/null 2>&1 </dev/null", path.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        _exit(3);
#endif
    }

    void Loop() {
        auto last = Clock::now();
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            const auto now = Clock::now();
            std::string hung;
            {
                std::lock_guard lock(g_mutex);
                if (now - last > std::chrono::seconds(10)) { // сторож сам проспал — компьютер спал: всем начинаем отсчёт заново
                    for (auto& [name, at] : g_beats) at = now;
                } else {
                    for (const auto& [name, at] : g_beats)
                        if (now - at > kHung) { hung = name; break; }
                }
                last = now;
            }
            if (!hung.empty()) {
                Restart(hung);
                std::lock_guard lock(g_mutex);
                for (auto& [name, at] : g_beats) at = Clock::now(); // перезапуск отложен — не спамим журнал каждые 3 с
            }
        }
    }
}

void Watchdog::Start() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(Loop).detach(); });
}

void Watchdog::Beat(const char* module) {
    std::lock_guard lock(g_mutex);
    g_beats[module] = Clock::now();
}

void Watchdog::Done(const char* module) {
    std::lock_guard lock(g_mutex);
    g_beats.erase(module);
}
