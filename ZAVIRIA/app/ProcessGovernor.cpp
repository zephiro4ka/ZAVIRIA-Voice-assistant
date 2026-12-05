#include "ProcessGovernor.h"

#include "EcoMode.h"
#include "GuardProtocol.h"
#include "Log.h"
#include "Platform.h"
#include "Settings.h"
#include "TextUtils.h"

#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

namespace {
    using namespace GuardProtocol;

    std::mutex g_mutex;
    ProcessGovernor::Status g_status;
    std::atomic<bool> g_busy{ false }, g_release{ false };

    std::wstring InstalledGuard() {
        PWSTR known = nullptr;
        std::wstring path;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &known))) path = std::wstring(known) + L"\\" + kFolder + L"\\" + kExe;
        CoTaskMemFree(known);
        return path;
    }

    bool Installed() {
        const std::wstring path = InstalledGuard();
        return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    std::wstring SelfPath() {
        wchar_t buffer[MAX_PATH * 2] = {};
        const DWORD n = GetModuleFileNameW(nullptr, buffer, ARRAYSIZE(buffer));
        return std::wstring(buffer, n);
    }

    std::wstring UserSid() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
        std::wstring result;
        DWORD size = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &size);
        std::vector<BYTE> data(size);
        LPWSTR text = nullptr;
        if (size && GetTokenInformation(token, TokenUser, data.data(), size, &size) &&
            ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &text)) {
            result = text;
            LocalFree(text);
        }
        CloseHandle(token);
        return result;
    }

    bool DeepChosen() { return Config::Value("processes", "mode", "simple") == "deep"; }

    void SetError(const std::string& key) {
        std::lock_guard lock(g_mutex);
        g_status.error = key;
    }

    // Запустить стража через окно UAC и дождаться. Код выхода, ERROR_CANCELLED — нажали «Нет»
    DWORD RunElevated(const std::wstring& exe, const std::wstring& args) {
        SHELLEXECUTEINFOW sei{ sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NO_CONSOLE | SEE_MASK_FLAG_NO_UI;
        sei.lpVerb = L"runas";
        sei.lpFile = exe.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_HIDE;
        if (!ShellExecuteExW(&sei) || !sei.hProcess) return GetLastError() == ERROR_CANCELLED ? ERROR_CANCELLED : Failed;
        DWORD code = Failed;
        if (WaitForSingleObject(sei.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        return code;
    }

    // Страж для установки и удаления берём из папки ZAVIRIA; если его там нет — тот, что уже в Program Files
    std::wstring GuardForSetup() {
        const std::wstring local = Text::RuntimeDirectory() + L"\\" + kExe;
        if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) return local;
        return Installed() ? InstalledGuard() : std::wstring();
    }

    bool Install() {
        const std::wstring guard = Text::RuntimeDirectory() + L"\\" + kExe;
        if (GetFileAttributesW(guard.c_str()) == INVALID_FILE_ATTRIBUTES) {
            SetError("Не нашла помощника для глубокого режима. Переустанови ZAVIRIA — он придёт вместе с ней.");
            return false;
        }
        const std::wstring sid = UserSid();
        if (sid.empty()) { SetError("Не получилось включить глубокое управление."); return false; }
        const DWORD code = RunElevated(guard, L"--install " + sid + L" \"" + SelfPath() + L"\"");
        Log::Write("глубокое управление процессами: установка стража, код " + std::to_string(code));
        if (code == Ok) return true;
        SetError(code == ERROR_CANCELLED ? "Windows не дала разрешение — оставила простое управление." : "Не получилось включить глубокое управление.");
        return false;
    }

    bool Uninstall() {
        if (!Installed()) return true;
        const std::wstring guard = GuardForSetup();
        const DWORD code = guard.empty() ? Failed : RunElevated(guard, L"--uninstall");
        Log::Write("глубокое управление процессами: удаление стража, код " + std::to_string(code));
        if (code == Ok) return true;
        SetError(code == ERROR_CANCELLED ? "Чтобы выключить глубокое управление, Windows тоже должна разрешить." : "Не получилось выключить глубокое управление.");
        return false;
    }

    void RunBusy(void (*job)()) {
        if (g_busy.exchange(true)) return;
        std::thread([job] { job(); g_busy = false; }).detach();
    }

    // ---------------------------------------------------------------- связь со стражем
    // Отвечает точно наш страж из Program Files, а не кто-то, кто занял имя канала раньше
    bool TrustedServer(HANDLE pipe) {
        ULONG pid = 0;
        if (!GetNamedPipeServerProcessId(pipe, &pid)) return false;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return false;
        wchar_t path[MAX_PATH * 2] = {};
        DWORD size = ARRAYSIZE(path);
        const bool ok = QueryFullProcessImageNameW(process, 0, path, &size) && _wcsicmp(path, InstalledGuard().c_str()) == 0;
        CloseHandle(process);
        return ok;
    }

    HANDLE Connect() {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        const std::wstring name = kPipePrefix + std::to_wstring(session);
        // SECURITY_IDENTIFICATION: страж узнаёт, кто мы, но не может действовать от нашего имени
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) return nullptr;
        DWORD mode = PIPE_READMODE_MESSAGE;
        if (!SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr) || !TrustedServer(pipe)) {
            CloseHandle(pipe);
            return nullptr;
        }
        return pipe;
    }

    std::string ConfigMessage() {
        const int cpu = std::clamp(std::atoi(Config::Value("processes", "cpu", "85").c_str()), 50, 99);
        const int ram = std::clamp(std::atoi(Config::Value("processes", "ram", "85").c_str()), 50, 99);
        std::string message = "CFG " + std::to_string(cpu) + " " + std::to_string(ram) + " ";
        bool first = true;
        for (const auto& exe : EcoMode::List("whitelist")) { // общий белый список с режимом экономии: «не трогать»
            if (exe.empty() || exe.find_first_of(",\\/:") != std::string::npos || message.size() + exe.size() + 1 >= kMaxMessage) continue;
            message += (first ? "" : ",") + exe;
            first = false;
        }
        return message;
    }

    void ParseStatus(const std::string& reply) {
        int admin = 0, level = 0, cpu = 0, ram = 0, used = 0;
        if (reply.rfind("ST ", 0) != 0 || sscanf_s(reply.c_str() + 3, "%d %d %d %d %n", &admin, &level, &cpu, &ram, &used) < 4) return;
        std::vector<std::string> names;
        const std::string list = reply.substr(std::min(reply.size(), static_cast<size_t>(3 + used)));
        for (size_t start = 0; start < list.size();) {
            size_t end = list.find('|', start);
            if (end == std::string::npos) end = list.size();
            if (end > start) names.push_back(list.substr(start, end - start));
            start = end + 1;
        }
        std::lock_guard lock(g_mutex);
        g_status.connected = true;
        g_status.admin = admin == 1;
        g_status.level = std::clamp(level, 0, 2);
        g_status.cpu = cpu;
        g_status.ram = ram;
        g_status.limited = std::move(names);
    }

    bool Exchange(HANDLE pipe, const std::string& message) {
        DWORD written = 0, read = 0;
        char buffer[kMaxMessage + 1];
        if (!WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()), &written, nullptr) ||
            !ReadFile(pipe, buffer, kMaxMessage, &read, nullptr))
            return false;
        ParseStatus(std::string(buffer, read));
        return true;
    }

    void Disconnected() {
        std::lock_guard lock(g_mutex);
        g_status.connected = false;
        g_status.level = 0;
        g_status.limited.clear();
    }

    void Loop() {
        HANDLE pipe = nullptr;
        for (;;) {
            const bool deep = DeepChosen() && !g_busy;
            if (!deep || !Installed()) {
                if (pipe) { CloseHandle(pipe); pipe = nullptr; Disconnected(); }
                // в настройках «глубокое», а стража нет (удалили вручную) — честно вернуться к простому
                if (DeepChosen() && !g_busy && !Installed()) Config::SetValue("processes", "mode", "simple");
                Sleep(1000);
                continue;
            }
            if (!pipe && !(pipe = Connect())) { Disconnected(); Sleep(2000); continue; }
            if (!Exchange(pipe, ConfigMessage()) || (g_release.exchange(false) && !Exchange(pipe, "RELEASE"))) {
                CloseHandle(pipe);
                pipe = nullptr;
                Disconnected();
            }
            Sleep(2000);
        }
    }
}

void ProcessGovernor::Start() {
    static bool s_started = false;
    if (s_started) return;
    s_started = true;
    std::thread(Loop).detach();
}

ProcessGovernor::Status ProcessGovernor::Get() {
    std::lock_guard lock(g_mutex);
    Status status = g_status;
    status.deep = DeepChosen();
    status.busy = g_busy;
    return status;
}

void ProcessGovernor::SetDeep(bool deep) {
    SetError("");
    if (deep) RunBusy([] { if (Install()) Config::SetValue("processes", "mode", "deep"); });
    else RunBusy([] { if (Uninstall()) Config::SetValue("processes", "mode", "simple"); });
}

void ProcessGovernor::Repair() {
    SetError("");
    RunBusy([] { if (Install()) Config::SetValue("processes", "mode", "deep"); });
}

void ProcessGovernor::ReleaseAll() { g_release = true; }

void ProcessGovernor::RemoveForUninstall() {
    if (!Installed()) return;
    const std::wstring guard = GuardForSetup();
    if (!guard.empty()) RunElevated(guard, L"--uninstall");
}
