#include "Sidecar.h"

#include "TextUtils.h"
#include "Http.h"
#include "../platform/Crypto.h"

#include <filesystem>
#include <mutex>
#include <system_error>
#include <vector>

#ifdef _WIN32

namespace {
    std::once_flag g_jobOnce;
    HANDLE g_job = nullptr;

    // Всё, что в этом «задании», Windows закроет вместе с Аней
    HANDLE Job() {
        std::call_once(g_jobOnce, [] {
            g_job = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        });
        return g_job;
    }

    bool FileExists(const std::wstring& path) {
        const DWORD a = GetFileAttributesW(path.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }
}

HANDLE Sidecar::Launch(const std::wstring& exe, const std::wstring& arguments, const std::wstring& logName) {
    Http::LocalToken(); // ключ — в окружении до запуска помощника
    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    const std::wstring logPath = Text::LogFile(logName.c_str());
    const HANDLE log = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW si{ sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = si.hStdError = log;
    PROCESS_INFORMATION pi{};
    const std::wstring workDir = exe.substr(0, exe.find_last_of(L'\\'));
    const BOOL ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, workDir.c_str(), &si, &pi);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    if (!ok) return nullptr;

    AssignProcessToJobObject(Job(), pi.hProcess); // до запуска: даже первую миллисекунду процесс «привязан» к Ане
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

void Sidecar::Stop(HANDLE& process) {
    if (!process) return;
    TerminateProcess(process, 0);
    WaitForSingleObject(process, 3000);
    CloseHandle(process);
    process = nullptr;
}

bool Sidecar::HasExited(HANDLE process) { return !process || WaitForSingleObject(process, 0) == WAIT_OBJECT_0; }

#else
// Linux: fork + exec. Помощник получает SIGKILL, когда Аня завершается (PR_SET_PDEATHSIG) — замена Job Object.
// Сигнал приходит, когда умирает ПОТОК, создавший процесс, поэтому запуск идёт из одного постоянного потока.
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <thread>
#include <vector>

namespace {
    // строка аргументов в стиле Windows: пробелы разделяют, кавычки группируют
    std::vector<std::string> SplitArguments(const std::wstring& text) {
        std::vector<std::string> out;
        std::wstring current;
        bool quoted = false, any = false;
        for (const wchar_t c : text) {
            if (c == L'"') { quoted = !quoted; any = true; continue; }
            if (c == L' ' && !quoted) { if (any) out.push_back(Os::ToUtf8(current)); current.clear(); any = false; continue; }
            current += c;
            any = true;
        }
        if (any) out.push_back(Os::ToUtf8(current));
        return out;
    }

    pid_t Spawn(const std::wstring& exe, const std::wstring& arguments, const std::wstring& logName) {
        // всё готовим до fork: после него в многопоточной программе можно только простые системные вызовы
        const std::string program = Os::ToUtf8(exe);
        std::vector<std::string> args = SplitArguments(arguments);
        args.insert(args.begin(), program);
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        const size_t slash = exe.find_last_of(L"\\/");
        const std::string workDir = slash == std::wstring::npos ? std::string(".") : Os::ToUtf8(exe.substr(0, slash));
        const int log = open(Os::ToUtf8(Text::LogFile(logName.c_str())).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        const pid_t parent = getpid();

        const pid_t pid = fork();
        if (pid == 0) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (getppid() != parent) _exit(127); // Аня уже успела завершиться
            const int null = open("/dev/null", O_RDONLY);
            if (null >= 0) dup2(null, STDIN_FILENO);
            if (log >= 0) { dup2(log, STDOUT_FILENO); dup2(log, STDERR_FILENO); }
            if (chdir(workDir.c_str()) != 0) { /* остаёмся в текущей папке */ }
            setpriority(PRIO_PROCESS, 0, 5); // ниже обычного, как BELOW_NORMAL_PRIORITY_CLASS
            execv(argv[0], argv.data());
            _exit(127);
        }
        if (log >= 0) close(log);
        return pid;
    }

    // постоянный поток запуска: живёт, пока жива Аня
    struct Launcher {
        std::mutex mutex;
        std::condition_variable wake;
        std::deque<std::function<void()>> jobs;
        Launcher() {
            std::thread([this] {
                for (;;) {
                    std::function<void()> job;
                    {
                        std::unique_lock lock(mutex);
                        wake.wait(lock, [this] { return !jobs.empty(); });
                        job = std::move(jobs.front());
                        jobs.pop_front();
                    }
                    job();
                }
            }).detach();
        }
        pid_t Run(const std::wstring& exe, const std::wstring& arguments, const std::wstring& logName) {
            std::packaged_task<pid_t()> task([&] { return Spawn(exe, arguments, logName); });
            std::future<pid_t> result = task.get_future();
            {
                std::lock_guard lock(mutex);
                jobs.emplace_back([&task] { task(); });
            }
            wake.notify_one();
            return result.get();
        }
    };

    HANDLE ToHandle(pid_t pid) { return reinterpret_cast<HANDLE>(static_cast<intptr_t>(pid)); }
    pid_t ToPid(HANDLE handle) { return static_cast<pid_t>(reinterpret_cast<intptr_t>(handle)); }

    bool FileExists(const std::wstring& path) {
        std::error_code error;
        return std::filesystem::is_regular_file(Os::FsPath(path), error);
    }
}

HANDLE Sidecar::Launch(const std::wstring& exe, const std::wstring& arguments, const std::wstring& logName) {
    Http::LocalToken(); // ключ — в окружении до запуска помощника (и до запуска процесса-пускача)
    static Launcher launcher;
    if (access(Os::ToUtf8(exe).c_str(), X_OK) != 0) return nullptr; // как CreateProcess: нет файла — не запустилась
    const pid_t pid = launcher.Run(exe, arguments, logName);
    return pid > 0 ? ToHandle(pid) : nullptr;
}

void Sidecar::Stop(HANDLE& process) {
    if (!process) return;
    const pid_t pid = ToPid(process);
    process = nullptr;
    if (waitpid(pid, nullptr, WNOHANG) != 0) return; // уже завершился (или уже собран)
    kill(pid, SIGTERM); // сначала вежливо: Python-серверы успевают закрыть порт
    for (int i = 0; i < 30; ++i) {
        if (waitpid(pid, nullptr, WNOHANG) != 0) return;
        Os::SleepMs(100);
    }
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
}

bool Sidecar::HasExited(HANDLE process) {
    if (!process) return true;
    const pid_t pid = ToPid(process);
    if (kill(pid, 0) != 0) return true;                        // процесса нет
    siginfo_t info{};
    if (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOHANG | WNOWAIT) != 0) return true;
    return info.si_pid == pid; // завершился; зомби не собираем — это сделает Stop
}
#endif

std::wstring Sidecar::FindUpwards(std::initializer_list<const wchar_t*> relativePaths) {
#ifndef _WIN32
    // пути в списках записаны с «\\» — в Linux разделитель «/»
    std::vector<std::wstring> owned;
    for (const wchar_t* relative : relativePaths) { std::wstring r = relative; for (wchar_t& c : r) if (c == L'\\') c = L'/'; owned.push_back(std::move(r)); }
    std::vector<const wchar_t*> fixed;
    for (const std::wstring& r : owned) fixed.push_back(r.c_str());
    const auto& paths = fixed;
#else
    const auto& paths = relativePaths;
#endif
    for (const wchar_t* relative : paths) {
        const std::wstring path = Text::RuntimeDirectory() + Os::kSepStr + std::wstring(relative);
        if (FileExists(path)) return path;
    }
    std::wstring dir = Text::ExecutableDirectory();
    for (int level = 0; level < 5; ++level) {
        for (const wchar_t* relative : paths) {
            const std::wstring path = dir + Os::kSepStr + std::wstring(relative);
            if (FileExists(path)) return path;
        }
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash == std::wstring::npos) break;
        dir.resize(slash);
    }
    return {};
}

const std::string& Http::LocalToken() {
    static const std::string token = [] {
        unsigned char raw[24] = {};
        std::string hex;
        if (Crypto::Random(raw, sizeof(raw))) {
            static const char* kHex = "0123456789abcdef";
            for (unsigned char b : raw) { hex += kHex[b >> 4]; hex += kHex[b & 15]; }
        }
        if (hex.empty()) return hex; // нет источника случайности — без ключа, как раньше
#ifdef _WIN32
        SetEnvironmentVariableW(L"ZAVIRIA_TOKEN", Text::ToWide(hex).c_str());
        SetEnvironmentVariableW(L"LLAMA_API_KEY", Text::ToWide(hex).c_str());
#else
        setenv("ZAVIRIA_TOKEN", hex.c_str(), 1);
        setenv("LLAMA_API_KEY", hex.c_str(), 1);
#endif
        return hex;
    }();
    return token;
}
