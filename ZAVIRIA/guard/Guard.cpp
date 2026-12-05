// ZaviriaGuard.exe — страж глубокого управления процессами ZAVIRIA.
//   --install <SID> "<путь к ZAVIRIA.exe>"  (через окно UAC) копирует себя в Program Files, запоминает, какой ZAVIRIA.exe
//                                           ему можно слушаться, и ставит задачу планировщика «при входе, с наивысшими правами».
//   --uninstall                             (через окно UAC) отпускает всех, убирает задачу и файлы.
//   --run                                   сам страж (запускает планировщик).
// Пока подключена ZAVIRIA, страж держит её выше обычных программ, а при долгой нагрузке по шагам притормаживает
// самых прожорливых фоновых: приоритет и экономный режим, затем жёсткий потолок процессора (Job Object).
// Никогда не трогает: системные и критичные процессы, всё из папки Windows, другие сеансы (службы), саму ZAVIRIA
// и её помощников, окно впереди, то, что играет звук, и белый список. Всё обратимо: нагрузка спала, ZAVIRIA
// отключилась, нажали «отпустить всех» или страж упал (состояние в state.txt, восстановится при следующем запуске).

#include "../app/GuardProtocol.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <psapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <taskschd.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {
    using namespace GuardProtocol;

    // ---------------------------------------------------------------- мелочи
    template <class T> struct ComPtr {
        T* p = nullptr;
        ~ComPtr() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

    struct Bstr {
        BSTR s;
        explicit Bstr(const std::wstring& text) : s(SysAllocStringLen(text.data(), static_cast<UINT>(text.size()))) {}
        ~Bstr() { SysFreeString(s); }
        operator BSTR() const { return s; }
    };

    std::wstring Lower(std::wstring s) {
        if (!s.empty()) CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
        return s;
    }

    std::wstring FileName(const std::wstring& path) {
        const size_t slash = path.find_last_of(L'\\');
        return slash == std::wstring::npos ? path : path.substr(slash + 1);
    }

    std::wstring Folder(const std::wstring& path) {
        const size_t slash = path.find_last_of(L'\\');
        return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash + 1); // с «\» на конце
    }

    bool StartsWith(const std::wstring& text, const std::wstring& prefix) {
        return !prefix.empty() && text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
    }

    std::wstring SelfPath() {
        wchar_t buffer[MAX_PATH * 2] = {};
        const DWORD n = GetModuleFileNameW(nullptr, buffer, ARRAYSIZE(buffer));
        return std::wstring(buffer, n);
    }

    std::wstring InstallDir() {
        PWSTR known = nullptr;
        std::wstring dir;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &known))) dir = known;
        CoTaskMemFree(known);
        return dir.empty() ? dir : dir + L"\\" + kFolder;
    }

    std::wstring ImagePath(HANDLE process) {
        wchar_t buffer[MAX_PATH * 2] = {};
        DWORD n = ARRAYSIZE(buffer);
        return QueryFullProcessImageNameW(process, 0, buffer, &n) ? std::wstring(buffer, n) : std::wstring();
    }

    std::wstring ImagePathOf(DWORD pid) {
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return {};
        std::wstring path = ImagePath(process);
        CloseHandle(process);
        return path;
    }

    bool IsElevated() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        TOKEN_ELEVATION elevation{};
        DWORD size = 0;
        const bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
        CloseHandle(token);
        return ok;
    }

    void EnablePrivilege(const wchar_t* name) {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return;
        TOKEN_PRIVILEGES tp{ 1 };
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) AdjustTokenPrivileges(token, FALSE, &tp, 0, nullptr, nullptr);
        CloseHandle(token);
    }

    std::string Utf8(const std::wstring& w) {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    std::wstring Wide(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }

    bool ReadText(const std::wstring& path, std::string& out) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(file, &size) && size.QuadPart < (1 << 20);
        if (ok) {
            out.resize(static_cast<size_t>(size.QuadPart));
            DWORD read = 0;
            ok = out.empty() || (ReadFile(file, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size());
        }
        CloseHandle(file);
        return ok;
    }

    // Записать целиком: сначала во временный файл, потом подменить — при сбое питания не останется половины файла
    bool WriteText(const std::wstring& path, const std::string& text) {
        const std::wstring temp = path + L".tmp";
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size() && FlushFileBuffers(file);
        CloseHandle(file);
        return ok && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    std::vector<std::string> Lines(const std::string& text) {
        std::vector<std::string> lines;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(start, end - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
            start = end + 1;
        }
        return lines;
    }

    std::wstring XmlEscape(const std::wstring& text) {
        std::wstring out;
        for (const wchar_t c : text) {
            switch (c) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            default: out += c;
            }
        }
        return out;
    }

    // ---------------------------------------------------------------- планировщик заданий
    bool ConnectScheduler(ComPtr<ITaskService>& service, ComPtr<ITaskFolder>& root) {
        if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService, reinterpret_cast<void**>(&service))))
            return false;
        const VARIANT empty{};
        return SUCCEEDED(service->Connect(empty, empty, empty, empty)) && SUCCEEDED(service->GetFolder(Bstr(L"\\"), &root));
    }

    void StopTask(ITaskFolder* root) {
        ComPtr<IRegisteredTask> task;
        if (SUCCEEDED(root->GetTask(Bstr(std::wstring(kTaskFolder) + L"\\" + kTaskName), &task))) task->Stop(0);
    }

    // Попросить работающего стража отпустить всех и выйти (он сам всё вернёт), подождать до 8 с
    void StopRunningGuard() {
        if (HANDLE quit = OpenEventW(EVENT_MODIFY_STATE, FALSE, kQuitEvent)) {
            SetEvent(quit);
            CloseHandle(quit);
        }
        for (int i = 0; i < 80; ++i) {
            HANDLE running = OpenMutexW(SYNCHRONIZE, FALSE, kRunningMutex);
            if (!running) return;
            CloseHandle(running);
            Sleep(100);
        }
    }

    int Install(int argc, wchar_t** argv) {
        if (!IsElevated()) return NotElevated;
        if (argc < 4) return BadArgs;
        const std::wstring sid = argv[2], client = argv[3];
        PSID parsed = nullptr;
        if (!ConvertStringSidToSidW(sid.c_str(), &parsed)) return BadArgs;
        LocalFree(parsed);
        const DWORD attributes = GetFileAttributesW(client.c_str());
        if (client.size() < 4 || client[1] != L':' || attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            _wcsicmp(FileName(client).c_str(), L"ZAVIRIA.exe") != 0)
            return BadArgs;

        const std::wstring dir = InstallDir();
        if (dir.empty()) return CopyFailed;
        ComPtr<ITaskService> service;
        ComPtr<ITaskFolder> root;
        if (!ConnectScheduler(service, root)) return TaskFailed;

        StopRunningGuard();
        StopTask(root.p);
        // Своя папка в Program Files: права наследуются оттуда, писать может только администратор
        if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return CopyFailed;
        const std::wstring target = dir + L"\\" + kExe;
        if (_wcsicmp(SelfPath().c_str(), target.c_str()) != 0) {
            bool copied = false;
            for (int i = 0; i < 20 && !copied; ++i) { // старый страж мог ещё не отпустить файл
                copied = CopyFileW(SelfPath().c_str(), target.c_str(), FALSE) != FALSE;
                if (!copied) Sleep(250);
            }
            if (!copied) return CopyFailed;
        }
        if (!WriteText(dir + L"\\guard.cfg", Utf8(sid) + "\n" + Utf8(client) + "\n")) return CopyFailed;

        ComPtr<ITaskFolder> folder;
        if (FAILED(root->GetFolder(Bstr(kTaskFolder), &folder))) {
            const VARIANT empty{};
            if (FAILED(root->CreateFolder(Bstr(kTaskFolder), empty, &folder))) return TaskFailed;
        }
        const std::wstring xml =
            L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
            L"<Task version=\"1.3\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
            L"<RegistrationInfo><Description>ZAVIRIA: deep process control. Turn off: ZAVIRIA settings, process control, simple.</Description></RegistrationInfo>"
            L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + XmlEscape(sid) + L"</UserId></LogonTrigger></Triggers>"
            L"<Principals><Principal id=\"Author\"><UserId>" + XmlEscape(sid) + L"</UserId><LogonType>InteractiveToken</LogonType>"
            L"<RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
            L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
            L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>false</StartWhenAvailable>"
            L"<RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable><IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
            L"<AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Hidden>false</Hidden><RunOnlyIfIdle>false</RunOnlyIfIdle>"
            L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>4</Priority>"
            L"<RestartOnFailure><Interval>PT1M</Interval><Count>3</Count></RestartOnFailure></Settings>"
            L"<Actions Context=\"Author\"><Exec><Command>\"" + XmlEscape(target) + L"\"</Command><Arguments>--run</Arguments></Exec></Actions>"
            L"</Task>";
        ComPtr<IRegisteredTask> task;
        const VARIANT empty{};
        if (FAILED(folder->RegisterTask(Bstr(kTaskName), Bstr(xml), TASK_CREATE_OR_UPDATE, empty, empty, TASK_LOGON_INTERACTIVE_TOKEN, empty, &task)))
            return TaskFailed;
        ComPtr<IRunningTask> running;
        task->Run(empty, &running); // не вышло сейчас — запустится при следующем входе
        return Ok;
    }

    void RemoveFile(const std::wstring& path) {
        if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
            MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }

    int Uninstall() {
        if (!IsElevated()) return NotElevated;
        StopRunningGuard();
        ComPtr<ITaskService> service;
        ComPtr<ITaskFolder> root;
        bool ok = ConnectScheduler(service, root);
        if (ok) {
            StopTask(root.p);
            bool hadFolder = false;
            {
                ComPtr<ITaskFolder> folder;
                if (SUCCEEDED(root->GetFolder(Bstr(kTaskFolder), &folder))) {
                    hadFolder = true;
                    const HRESULT hr = folder->DeleteTask(Bstr(kTaskName), 0);
                    ok = SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
                }
            }
            if (hadFolder) root->DeleteFolder(Bstr(kTaskFolder), 0); // не пустая (чужие задачи) — останется, и это нормально
        }
        const std::wstring dir = InstallDir();
        if (!dir.empty()) {
            for (const wchar_t* name : { L"guard.cfg", L"state.txt", L"state.txt.tmp", L"guard.cfg.tmp" }) RemoveFile(dir + L"\\" + name);
            RemoveFile(dir + L"\\" + kExe);
            if (!RemoveDirectoryW(dir.c_str())) MoveFileExW(dir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        return ok ? Ok : TaskFailed;
    }

    // ---------------------------------------------------------------- сам страж
    using NtSetInfo = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG);
    using NtQueryInfo = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    constexpr ULONG kProcessIoPriority = 33; // PROCESS_INFORMATION_CLASS::ProcessIoPriority
    constexpr ULONG kIoLow = 1, kIoNormal = 2, kIoHigh = 3;
    NtSetInfo g_ntSet = nullptr;
    NtQueryInfo g_ntQuery = nullptr;

    ULONG IoPriority(HANDLE process) {
        ULONG value = kIoNormal;
        if (!g_ntQuery || g_ntQuery(process, kProcessIoPriority, &value, sizeof(value), nullptr) < 0) return kIoNormal;
        return value;
    }
    void SetIoPriority(HANDLE process, ULONG value) {
        if (g_ntSet) g_ntSet(process, kProcessIoPriority, &value, sizeof(value));
    }

    ULONG MemoryPriority(HANDLE process) {
        MEMORY_PRIORITY_INFORMATION info{ MEMORY_PRIORITY_NORMAL };
        GetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info));
        return info.MemoryPriority;
    }
    void SetMemoryPriority(HANDLE process, ULONG value) {
        MEMORY_PRIORITY_INFORMATION info{ value };
        SetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info));
    }

    // EcoQoS: true — Windows держит процесс на экономных ядрах; false — снова решает сама (как было по умолчанию)
    void SetEco(HANDLE process, bool on) {
        PROCESS_POWER_THROTTLING_STATE state{ PROCESS_POWER_THROTTLING_CURRENT_VERSION };
        state.ControlMask = on ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
        state.StateMask = on ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
        SetProcessInformation(process, ProcessPowerThrottling, &state, sizeof(state));
    }
    void ForbidEco(HANDLE process) {
        PROCESS_POWER_THROTTLING_STATE state{ PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0 };
        SetProcessInformation(process, ProcessPowerThrottling, &state, sizeof(state));
    }

    ULONGLONG CreatedAt(HANDLE process) {
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
        return (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    }

    ULONGLONG CpuTime(HANDLE process) {
        FILETIME created{}, exited{}, kernel{}, user{};
        if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
        return ((static_cast<ULONGLONG>(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime) +
               ((static_cast<ULONGLONG>(user.dwHighDateTime) << 32) | user.dwLowDateTime);
    }

    std::wstring JobName(DWORD pid, ULONGLONG created) {
        return L"Local\\ZAVIRIA.Guard.Job." + std::to_wstring(pid) + L"." + std::to_wstring(created);
    }

    void UncapJob(HANDLE job) {
        JOBOBJECT_CPU_RATE_CONTROL_INFORMATION info{}; // ControlFlags = 0 — потолок снят
        SetInformationJobObject(job, JobObjectCpuRateControlInformation, &info, sizeof(info));
    }

    // Кого не трогаем никогда (вдобавок ко всему из папки Windows)
    const std::set<std::wstring>& NeverTouch() {
        static const std::set<std::wstring> names = {
            L"system", L"registry", L"memory compression", L"smss.exe", L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe",
            L"lsass.exe", L"lsaiso.exe", L"dwm.exe", L"fontdrvhost.exe", L"audiodg.exe", L"explorer.exe", L"sihost.exe", L"ctfmon.exe",
            L"msmpeng.exe", L"nissrv.exe", L"mpdefendercoreservice.exe", L"securityhealthservice.exe", L"securityhealthsystray.exe",
            L"taskmgr.exe", L"procexp.exe", L"procexp64.exe", L"zaviriaguard.exe", L"zaviria.exe" };
        return names;
    }

    struct Limited {
        HANDLE process = nullptr;
        DWORD pid = 0;
        ULONGLONG created = 0;
        DWORD priority = NORMAL_PRIORITY_CLASS;
        ULONG io = kIoNormal, memory = MEMORY_PRIORITY_NORMAL;
        HANDLE job = nullptr;
        std::wstring name;
        ULONGLONG trimmedAt = 0;
    };

    struct Config {
        int cpu = 85, ram = 85;
        std::set<std::wstring> whitelist;
    };

    class Guard {
    public:
        bool Init() {
            const std::wstring dir = InstallDir();
            if (dir.empty() || _wcsicmp(Folder(SelfPath()).c_str(), (dir + L"\\").c_str()) != 0) return false; // только копия из Program Files
            std::string cfg;
            if (!ReadText(dir + L"\\guard.cfg", cfg)) return false;
            const auto lines = Lines(cfg);
            if (lines.size() < 2) return false;
            userSid_ = Wide(lines[0]);
            clientPath_ = Lower(Wide(lines[1]));
            if (userSid_.empty() || clientPath_.empty()) return false;
            statePath_ = dir + L"\\state.txt";
            self_ = Lower(SelfPath());
            ProcessIdToSessionId(GetCurrentProcessId(), &session_);
            wchar_t windows[MAX_PATH] = {};
            GetWindowsDirectoryW(windows, MAX_PATH);
            windowsDir_ = Lower(std::wstring(windows) + L"\\");
            SYSTEM_INFO si{};
            GetSystemInfo(&si);
            cores_ = std::max<DWORD>(1, si.dwNumberOfProcessors);
            elevated_ = IsElevated();
            if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
                g_ntSet = reinterpret_cast<NtSetInfo>(GetProcAddress(ntdll, "NtSetInformationProcess"));
                g_ntQuery = reinterpret_cast<NtQueryInfo>(GetProcAddress(ntdll, "NtQueryInformationProcess"));
            }
            EnablePrivilege(SE_INC_BASE_PRIORITY_NAME); // высокий приоритет диска для ZAVIRIA
            EnablePrivilege(SE_INCREASE_QUOTA_NAME);
            return true;
        }

        void Run(HANDLE quit) {
            Recover();
            std::thread([this] { PipeLoop(); }).detach();
            int hot = 0, ramHot = 0, calm = 0, capCalm = 0, tick = 0;
            while (WaitForSingleObject(quit, 1000) == WAIT_TIMEOUT) {
                const int cpu = SystemCpu(), ram = SystemRam();
                Config cfg;
                DWORD client = 0;
                bool release = false;
                {
                    std::lock_guard lock(mutex_);
                    cfg = config_;
                    client = client_;
                    release = release_;
                    release_ = false;
                    cpu_ = cpu;
                    ram_ = ram;
                }
                if (client != boosted_) { Unboost(); if (client) Boost(client); }
                DropExited();
                const ULONGLONG now = GetTickCount64();
                if (release) holdUntil_ = now + 5 * 60 * 1000;
                if (!client || now < holdUntil_) {
                    if (!limited_.empty()) RestoreAll();
                    SetLevel(0);
                    hot = ramHot = calm = capCalm = 0;
                    samples_.clear();
                    continue;
                }
                const bool cpuOver = cpu >= cfg.cpu, ramOver = ram >= cfg.ram;
                hot = cpuOver ? hot + 1 : 0;
                ramHot = ramOver ? ramHot + 1 : 0;
                calm = (!cpuOver && !ramOver && cpu < cfg.cpu - 15 && ram < cfg.ram - 5) ? calm + 1 : 0;
                capCalm = cpuOver ? 0 : capCalm + 1;
                int level = level_;
                if (level == 0 && (hot >= 5 || ramHot >= 3)) level = 1;  // 5 с подряд забит процессор или 3 с — память
                if (level == 1 && hot >= 15) level = 2;                     // ещё 10 с не помогло — жёсткий потолок
                if (level == 2 && capCalm >= 10) { UncapAll(); level = 1; } // процессор отпустило — потолки снять
                if (level > 0 && calm >= 15) { RestoreAll(); level = 0; }   // 15 с спокойно — вернуть всех
                SetLevel(level);

                // Замер по процессам — раз в 2 с и только когда нагрузка рядом с порогом (иначе страж сам ест процессор)
                const bool nearLoad = cpu >= cfg.cpu - 10 || ramOver || level > 0;
                if (!nearLoad) { samples_.clear(); continue; }
                if (++tick % 2) continue;
                Act(cfg, level, ramOver);
            }
            RestoreAll();
            Unboost();
            DeleteFileW(statePath_.c_str());
        }

    private:
        struct Sample { ULONGLONG created = 0, cpu = 0, at = 0; };
        struct Candidate { DWORD pid; std::wstring path; float cpu; SIZE_T memory; };

        std::mutex mutex_;
        DWORD client_ = 0;
        Config config_;
        bool release_ = false;
        int level_ = 0, cpu_ = 0, ram_ = 0;
        std::vector<std::wstring> limitedNames_;

        std::wstring userSid_, clientPath_, statePath_, self_, windowsDir_;
        DWORD session_ = 0, cores_ = 1;
        bool elevated_ = false;
        ULONGLONG holdUntil_ = 0;
        std::map<DWORD, Limited> limited_;
        std::map<DWORD, Sample> samples_;
        HANDLE boostHandle_ = nullptr;
        DWORD boosted_ = 0, boostPriority_ = NORMAL_PRIORITY_CLASS;
        ULONG boostIo_ = kIoNormal;
        ULONGLONG lastIdle_ = 0, lastTotal_ = 0;

        void SetLevel(int level) {
            std::vector<std::wstring> names;
            for (const auto& [pid, l] : limited_) if (std::find(names.begin(), names.end(), l.name) == names.end()) names.push_back(l.name);
            std::lock_guard lock(mutex_);
            level_ = level;
            limitedNames_ = std::move(names);
        }

        int SystemCpu() {
            FILETIME idle{}, kernel{}, user{};
            if (!GetSystemTimes(&idle, &kernel, &user)) return 0;
            const auto v = [](const FILETIME& f) { return (static_cast<ULONGLONG>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
            const ULONGLONG i = v(idle), total = v(kernel) + v(user); // kernel уже включает простой
            int load = 0;
            if (lastTotal_ && total > lastTotal_) load = static_cast<int>(100 - (i - lastIdle_) * 100 / (total - lastTotal_));
            lastIdle_ = i;
            lastTotal_ = total;
            return std::clamp(load, 0, 100);
        }

        static int SystemRam() {
            MEMORYSTATUSEX m{ sizeof(m) };
            return GlobalMemoryStatusEx(&m) ? static_cast<int>(m.dwMemoryLoad) : 0;
        }

        // ---------------- ZAVIRIA выше обычных: приоритет «выше среднего» (не «высокий» и не «реального времени» —
        // иначе нейросеть на процессоре заморозит рабочий стол), без экономного режима, диск — в первую очередь
        void Boost(DWORD pid) {
            boostHandle_ = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
            if (!boostHandle_) return;
            boosted_ = pid;
            boostPriority_ = GetPriorityClass(boostHandle_);
            boostIo_ = IoPriority(boostHandle_);
            if (boostPriority_ == NORMAL_PRIORITY_CLASS || boostPriority_ == BELOW_NORMAL_PRIORITY_CLASS) SetPriorityClass(boostHandle_, ABOVE_NORMAL_PRIORITY_CLASS);
            ForbidEco(boostHandle_);
            SetIoPriority(boostHandle_, kIoHigh);
        }

        void Unboost() {
            if (boostHandle_) {
                if (WaitForSingleObject(boostHandle_, 0) == WAIT_TIMEOUT) {
                    if (GetPriorityClass(boostHandle_) == ABOVE_NORMAL_PRIORITY_CLASS) SetPriorityClass(boostHandle_, boostPriority_);
                    SetEco(boostHandle_, false);
                    SetIoPriority(boostHandle_, boostIo_);
                }
                CloseHandle(boostHandle_);
            }
            boostHandle_ = nullptr;
            boosted_ = 0;
        }

        // ---------------- кого сейчас нельзя трогать: окно впереди и то, что играет звук (по пути к exe — вместе со всеми его процессами)
        std::set<std::wstring> KeepPaths() {
            std::set<std::wstring> keep;
            DWORD fg = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &fg);
            if (fg) keep.insert(Lower(ImagePathOf(fg)));
            ComPtr<IMMDeviceEnumerator> devices;
            ComPtr<IMMDevice> speakers;
            ComPtr<IAudioSessionManager2> manager;
            ComPtr<IAudioSessionEnumerator> sessions;
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) ||
                FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &speakers)) ||
                FAILED(speakers->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&manager))) ||
                FAILED(manager->GetSessionEnumerator(&sessions)))
                return keep;
            int count = 0;
            sessions->GetCount(&count);
            for (int i = 0; i < count; ++i) {
                ComPtr<IAudioSessionControl> control;
                ComPtr<IAudioSessionControl2> control2;
                if (FAILED(sessions->GetSession(i, &control)) ||
                    FAILED(control->QueryInterface(__uuidof(IAudioSessionControl2), reinterpret_cast<void**>(&control2))))
                    continue;
                AudioSessionState state = AudioSessionStateInactive;
                DWORD pid = 0;
                if (SUCCEEDED(control->GetState(&state)) && state == AudioSessionStateActive && SUCCEEDED(control2->GetProcessId(&pid)) && pid)
                    keep.insert(Lower(ImagePathOf(pid)));
            }
            keep.erase(L"");
            return keep;
        }

        bool Allowed(DWORD pid, const std::wstring& lowerPath, const Config& cfg, const std::set<std::wstring>& keep) const {
            if (pid <= 4 || pid == GetCurrentProcessId() || pid == boosted_ || lowerPath.empty()) return false;
            DWORD session = 0;
            if (!ProcessIdToSessionId(pid, &session) || session != session_) return false; // службы и чужие сеансы
            if (StartsWith(lowerPath, windowsDir_)) return false;
            if (StartsWith(lowerPath, Folder(clientPath_)) || lowerPath == self_) return false; // ZAVIRIA и её помощники
            const std::wstring name = FileName(lowerPath);
            return !NeverTouch().count(name) && !cfg.whitelist.count(name) && !keep.count(lowerPath);
        }

        void Act(const Config& cfg, int level, bool ramOver) {
            const auto keep = KeepPaths();
            // кого держали, а он вышел вперёд или заиграл — отпустить сразу
            for (auto it = limited_.begin(); it != limited_.end();) {
                const std::wstring path = Lower(ImagePath(it->second.process));
                if (keep.count(path) || cfg.whitelist.count(FileName(path))) { Restore(it->second); it = limited_.erase(it); }
                else ++it;
            }

            const ULONGLONG now = GetTickCount64();
            std::vector<Candidate> list;
            std::map<DWORD, Sample> fresh;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE) return;
            PROCESSENTRY32W e{ sizeof(e) };
            for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
                const DWORD pid = e.th32ProcessID;
                if (pid <= 4 || NeverTouch().count(Lower(e.szExeFile))) continue;
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (!h) continue;
                const ULONGLONG created = CreatedAt(h), cpuTime = CpuTime(h);
                PROCESS_MEMORY_COUNTERS pmc{ sizeof(pmc) };
                const SIZE_T ws = GetProcessMemoryInfo(h, &pmc, sizeof(pmc)) ? pmc.WorkingSetSize : 0;
                const std::wstring path = Lower(ImagePath(h));
                CloseHandle(h);
                fresh[pid] = { created, cpuTime, now };
                float load = 0;
                if (const auto it = samples_.find(pid); it != samples_.end() && it->second.created == created && now > it->second.at && cpuTime >= it->second.cpu)
                    load = static_cast<float>(cpuTime - it->second.cpu) / 10000.0f / static_cast<float>(now - it->second.at) / static_cast<float>(cores_) * 100.0f;
                if (Allowed(pid, path, cfg, keep)) list.push_back({ pid, path, load, ws });
            }
            CloseHandle(snap);
            samples_ = std::move(fresh);
            if (level == 0) return;

            int changed = 0;
            { // самые прожорливые по процессору: от 3% всей машины, не больше 8 за раз
                std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) { return a.cpu > b.cpu; });
                for (size_t i = 0; i < list.size() && i < 8 && list[i].cpu >= 3.0f; ++i) {
                    Limited* l = Soften(list[i]);
                    if (l && level >= 2 && list[i].cpu >= 8.0f && !l->job) Cap(*l);
                    changed += l != nullptr;
                }
            }
            if (ramOver) { // память: тяжёлые фоновые (от 100 МБ) — лишнее на диск, их страницы Windows отдаёт первыми
                std::sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) { return a.memory > b.memory; });
                for (size_t i = 0; i < list.size() && i < 5 && list[i].memory >= (100u << 20); ++i) {
                    Limited* l = Soften(list[i]);
                    if (!l || now - l->trimmedAt < 30000) continue;
                    if (EmptyWorkingSet(l->process)) l->trimmedAt = now;
                    ++changed;
                }
            }
            if (changed) { SaveState(); SetLevel(level); }
        }

        // Шаг 1: приоритет ниже среднего, экономный режим, диск и память — в последнюю очередь
        Limited* Soften(const Candidate& c) {
            if (const auto it = limited_.find(c.pid); it != limited_.end()) return &it->second;
            HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, c.pid);
            if (!h) return nullptr;
            BOOL critical = FALSE;
            const DWORD priority = GetPriorityClass(h);
            if (Lower(ImagePath(h)) != c.path || !IsProcessCritical(h, &critical) || critical || priority == REALTIME_PRIORITY_CLASS || priority == 0) {
                CloseHandle(h);
                return nullptr;
            }
            Limited l;
            l.process = h;
            l.pid = c.pid;
            l.created = CreatedAt(h);
            l.priority = priority;
            l.io = IoPriority(h);
            l.memory = MemoryPriority(h);
            l.name = FileName(c.path);
            if (priority != IDLE_PRIORITY_CLASS && priority != BELOW_NORMAL_PRIORITY_CLASS) SetPriorityClass(h, BELOW_NORMAL_PRIORITY_CLASS);
            SetEco(h, true);
            if (l.io > kIoLow) SetIoPriority(h, kIoLow);
            if (l.memory > MEMORY_PRIORITY_LOW) SetMemoryPriority(h, MEMORY_PRIORITY_LOW);
            return &limited_.emplace(c.pid, std::move(l)).first->second;
        }

        // Шаг 2: жёсткий потолок процессора — одно ядро, но не меньше 15% и не больше 50% всей машины
        void Cap(Limited& l) {
            HANDLE job = CreateJobObjectW(nullptr, JobName(l.pid, l.created).c_str());
            if (!job) return;
            JOBOBJECT_CPU_RATE_CONTROL_INFORMATION info{};
            info.ControlFlags = JOB_OBJECT_CPU_RATE_CONTROL_ENABLE | JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP;
            info.CpuRate = std::clamp<DWORD>(10000 / cores_, 1500, 5000); // в сотых долях процента
            if (!SetInformationJobObject(job, JobObjectCpuRateControlInformation, &info, sizeof(info)) || !AssignProcessToJobObject(job, l.process)) {
                CloseHandle(job);
                return;
            }
            l.job = job;
        }

        void Restore(Limited& l) {
            if (l.job) { UncapJob(l.job); CloseHandle(l.job); l.job = nullptr; }
            if (WaitForSingleObject(l.process, 0) == WAIT_TIMEOUT) {
                if (GetPriorityClass(l.process) == BELOW_NORMAL_PRIORITY_CLASS) SetPriorityClass(l.process, l.priority); // программа сама не меняла
                SetEco(l.process, false);
                SetIoPriority(l.process, l.io);
                SetMemoryPriority(l.process, l.memory);
            }
            CloseHandle(l.process);
            l.process = nullptr;
        }

        void RestoreAll() {
            for (auto& [pid, l] : limited_) Restore(l);
            limited_.clear();
            SaveState();
            SetLevel(level_);
        }

        void UncapAll() {
            for (auto& [pid, l] : limited_) if (l.job) { UncapJob(l.job); CloseHandle(l.job); l.job = nullptr; }
            SaveState();
        }

        void DropExited() {
            bool changed = false;
            for (auto it = limited_.begin(); it != limited_.end();) {
                if (WaitForSingleObject(it->second.process, 0) != WAIT_TIMEOUT) {
                    if (it->second.job) CloseHandle(it->second.job);
                    CloseHandle(it->second.process);
                    it = limited_.erase(it);
                    changed = true;
                } else ++it;
            }
            if (changed) { SaveState(); SetLevel(level_); }
        }

        // ---------------- состояние на диске: если страж упадёт, при следующем запуске всё вернётся
        void SaveState() {
            if (limited_.empty()) { DeleteFileW(statePath_.c_str()); return; }
            std::string text;
            for (const auto& [pid, l] : limited_)
                text += std::to_string(pid) + " " + std::to_string(l.created) + " " + std::to_string(l.priority) + " " + std::to_string(l.io) + " " +
                        std::to_string(l.memory) + " " + (l.job ? "1" : "0") + "\n";
            WriteText(statePath_, text);
        }

        void Recover() {
            std::string text;
            if (!ReadText(statePath_, text)) return;
            for (const auto& line : Lines(text)) {
                unsigned long pid = 0, priority = 0, io = 0, memory = 0;
                unsigned long long created = 0;
                int job = 0;
                if (sscanf_s(line.c_str(), "%lu %llu %lu %lu %lu %d", &pid, &created, &priority, &io, &memory, &job) != 6) continue;
                if (job) if (HANDLE j = OpenJobObjectW(JOB_OBJECT_SET_ATTRIBUTES, FALSE, JobName(pid, created).c_str())) { UncapJob(j); CloseHandle(j); }
                HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
                if (!h) continue;
                if (CreatedAt(h) == created) { // тот же самый процесс, а не новый с тем же номером
                    if (GetPriorityClass(h) == BELOW_NORMAL_PRIORITY_CLASS) SetPriorityClass(h, priority);
                    SetEco(h, false);
                    SetIoPriority(h, std::min<ULONG>(io, kIoNormal));
                    SetMemoryPriority(h, std::min<ULONG>(memory, MEMORY_PRIORITY_NORMAL));
                }
                CloseHandle(h);
            }
            DeleteFileW(statePath_.c_str());
        }

        // ---------------- канал для ZAVIRIA: доступ только у этой учётной записи, слушаемся только ZAVIRIA.exe из запомненной папки
        void PipeLoop() {
            const std::wstring name = kPipePrefix + std::to_wstring(session_);
            // System и администраторы — всё, пользователь — чтение и запись; метка «средний уровень», чтобы обычная ZAVIRIA могла писать
            const std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;" + userSid_ + L")S:(ML;;NW;;;ME)";
            for (;;) {
                PSECURITY_DESCRIPTOR sd = nullptr;
                if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return;
                SECURITY_ATTRIBUTES sa{ sizeof(sa), sd, FALSE };
                HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                               PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                               kMaxMessage, kMaxMessage, 0, &sa);
                LocalFree(sd);
                if (pipe == INVALID_HANDLE_VALUE) { Sleep(3000); continue; } // имя кто-то занял — подождать
                if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) Serve(pipe);
                {
                    std::lock_guard lock(mutex_);
                    client_ = 0;
                }
                DisconnectNamedPipe(pipe);
                CloseHandle(pipe);
            }
        }

        bool TrustedClient(HANDLE pipe, DWORD& pid) {
            ULONG id = 0;
            if (!GetNamedPipeClientProcessId(pipe, &id)) return false;
            DWORD session = 0;
            if (!ProcessIdToSessionId(id, &session) || session != session_) return false;
            pid = id;
            return Lower(ImagePathOf(id)) == clientPath_;
        }

        void Serve(HANDLE pipe) {
            DWORD pid = 0;
            if (!TrustedClient(pipe, pid)) return;
            {
                std::lock_guard lock(mutex_);
                client_ = pid;
            }
            char buffer[kMaxMessage + 1];
            for (;;) {
                DWORD read = 0;
                if (!ReadFile(pipe, buffer, kMaxMessage, &read, nullptr)) return; // отключилась или прислала слишком длинное
                const std::string message(buffer, read);
                if (!Handle(message)) return;
                const std::string reply = Status();
                DWORD written = 0;
                if (!WriteFile(pipe, reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr)) return;
            }
        }

        bool Handle(const std::string& message) {
            if (message == "RELEASE") {
                std::lock_guard lock(mutex_);
                release_ = true;
                return true;
            }
            if (message.rfind("CFG ", 0) != 0) return false;
            int cpu = 0, ram = 0, used = 0;
            if (sscanf_s(message.c_str() + 4, "%d %d%n", &cpu, &ram, &used) < 2) return false;
            Config cfg;
            cfg.cpu = std::clamp(cpu, 50, 99);
            cfg.ram = std::clamp(ram, 50, 99);
            const std::wstring list = Wide(message.substr(4 + used));
            size_t start = 0;
            while (start <= list.size()) {
                size_t end = list.find(L',', start);
                if (end == std::wstring::npos) end = list.size();
                std::wstring item = list.substr(start, end - start);
                item.erase(0, std::min(item.size(), item.find_first_not_of(L' ')));
                item.erase(item.find_last_not_of(L' ') + 1);
                if (!item.empty() && item.size() < MAX_PATH && item.find_first_of(L"\\/:") == std::wstring::npos) cfg.whitelist.insert(Lower(item));
                start = end + 1;
            }
            std::lock_guard lock(mutex_);
            config_ = std::move(cfg);
            return true;
        }

        std::string Status() {
            std::lock_guard lock(mutex_);
            std::string reply = "ST " + std::string(elevated_ ? "1" : "0") + " " + std::to_string(level_) + " " + std::to_string(cpu_) + " " + std::to_string(ram_) + " ";
            bool first = true;
            for (const auto& name : limitedNames_) {
                const std::string item = Utf8(name);
                if (reply.size() + item.size() + 1 >= kMaxMessage) break;
                reply += (first ? "" : "|") + item;
                first = false;
            }
            return reply;
        }
    };

    int RunGuard() {
        SetLastError(0);
        HANDLE running = CreateMutexW(nullptr, TRUE, kRunningMutex);
        if (!running || GetLastError() == ERROR_ALREADY_EXISTS) return Ok; // уже работает
        // Событие «выйти» — открыть его могут только System и администраторы (это делает --uninstall)
        PSECURITY_DESCRIPTOR sd = nullptr;
        ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)", SDDL_REVISION_1, &sd, nullptr);
        SECURITY_ATTRIBUTES sa{ sizeof(sa), sd, FALSE };
        HANDLE quit = CreateEventW(sd ? &sa : nullptr, TRUE, FALSE, kQuitEvent);
        LocalFree(sd);
        if (!quit) return Failed;
        Guard guard;
        if (!guard.Init()) return BadArgs;
        guard.Run(quit);
        CloseHandle(quit);
        ReleaseMutex(running);
        CloseHandle(running);
        return Ok;
    }
}

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32); // запущен с правами — библиотеки только из System32
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 2) return BadArgs;
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return Failed;
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
    const std::wstring mode = argv[1];
    int code = BadArgs;
    if (mode == L"--install") code = Install(argc, argv);
    else if (mode == L"--uninstall") code = Uninstall();
    else if (mode == L"--run") code = RunGuard();
    LocalFree(argv);
    CoUninitialize();
    return code;
}
