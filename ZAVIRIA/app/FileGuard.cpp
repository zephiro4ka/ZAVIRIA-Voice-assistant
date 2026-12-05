#include "FileGuard.h"
#include "Log.h"
#include "Platform.h"
#include "TextUtils.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <condition_variable>
#include <cwctype>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace {
    struct Entry {
        FileGuard::Verdict verdict = FileGuard::Verdict::Checking;
        uint64_t size = 0, written = 0; // каким файл был на проверке: поменялся — проверяем заново
    };

    std::mutex g_mutex;
    std::condition_variable g_wake;
    std::map<std::wstring, Entry> g_files; // ключ — путь в нижнем регистре
    std::deque<std::wstring> g_queue;
    std::thread g_thread;
    bool g_stop = false;
    HANDLE g_child = nullptr; // идущая проверка — чтобы прервать её при выходе

    constexpr DWORD kScanTimeoutMs = 10 * 60 * 1000;
    constexpr size_t kMaxRemembered = 200;

    std::wstring Key(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c)); return s; }

    bool Stamp(const std::wstring& path, uint64_t& size, uint64_t& written) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
        size = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        written = (static_cast<uint64_t>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
        return true;
    }

    bool Absolute(const std::wstring& p) {
        return p.size() > 3 && ((std::iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) || (p[0] == L'\\' && p[1] == L'\\'));
    }

    std::wstring KnownFolder(REFKNOWNFOLDERID id) {
        PWSTR p = nullptr;
        std::wstring s;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) s = p;
        CoTaskMemFree(p);
        return s;
    }

    bool Exists(const std::wstring& path) {
        const DWORD a = GetFileAttributesW(path.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }

    // «4.18.24090.11-0» → {4, 18, 24090, 11, 0}
    std::vector<unsigned long> Version(const std::wstring& s) {
        std::vector<unsigned long> v;
        const wchar_t* c = s.c_str();
        while (*c) {
            if (std::iswdigit(*c)) { wchar_t* end = nullptr; v.push_back(std::wcstoul(c, &end, 10)); c = end; }
            else ++c;
        }
        return v;
    }

    // Свежий MpCmdRun лежит в папке платформы (обновляется сам), старый — в Program Files.
    // Обе папки пишет только система, так что подменить exe обычной программе нельзя.
    std::wstring DefenderExe() {
        std::wstring best;
        std::vector<unsigned long> bestVer;
        const std::wstring platform = KnownFolder(FOLDERID_ProgramData) + L"\\Microsoft\\Windows Defender\\Platform\\";
        WIN32_FIND_DATAW f{};
        const HANDLE h = FindFirstFileW((platform + L"*").c_str(), &f);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || f.cFileName[0] == L'.') continue;
                const std::wstring exe = platform + f.cFileName + L"\\MpCmdRun.exe";
                const auto ver = Version(f.cFileName);
                if (ver > bestVer && Exists(exe)) { best = exe; bestVer = ver; }
            } while (FindNextFileW(h, &f));
            FindClose(h);
        }
        if (best.empty()) {
            const std::wstring old = KnownFolder(FOLDERID_ProgramFiles) + L"\\Windows Defender\\MpCmdRun.exe";
            if (Exists(old)) best = old;
        }
        return best;
    }

    // Коды MpCmdRun: 0 — угроз нет, 2 — нашёл угрозу (и сам убрал её в карантин). Остальное — проверить не смог.
    FileGuard::Verdict Scan(const std::wstring& path) {
        static const std::wstring exe = DefenderExe();
        if (exe.empty()) return FileGuard::Verdict::Unknown;
        // в имени файла Windows не допускает кавычек, так что путь в кавычках разобрать по-другому нельзя
        std::wstring cmd = L"\"" + exe + L"\" -Scan -ScanType 3 -File \"" + path + L"\"";
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) {
            Log::Write("FileGuard: MpCmdRun не запустился, код " + std::to_string(GetLastError()));
            return FileGuard::Verdict::Unknown;
        }
        CloseHandle(pi.hThread);
        {
            std::lock_guard lock(g_mutex);
            if (g_stop) { TerminateProcess(pi.hProcess, 1); CloseHandle(pi.hProcess); return FileGuard::Verdict::Unknown; }
            g_child = pi.hProcess;
        }
        const DWORD wait = WaitForSingleObject(pi.hProcess, kScanTimeoutMs);
        DWORD code = 1;
        if (wait == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
        else TerminateProcess(pi.hProcess, 1);
        {
            std::lock_guard lock(g_mutex);
            g_child = nullptr;
        }
        CloseHandle(pi.hProcess);
        if (wait != WAIT_OBJECT_0) { Log::Write("FileGuard: проверка не уложилась в 10 минут"); return FileGuard::Verdict::Unknown; }
        if (code == 0) return FileGuard::Verdict::Clean;
        if (code == 2) { Log::Write("FileGuard: Защитник нашёл угрозу в " + Text::ToUtf8(path)); return FileGuard::Verdict::Threat; }
        Log::Write("FileGuard: MpCmdRun вернул " + std::to_string(code));
        return FileGuard::Verdict::Unknown;
    }

    void Loop() {
        for (;;) {
            std::wstring path;
            {
                std::unique_lock lock(g_mutex);
                g_wake.wait(lock, [] { return g_stop || !g_queue.empty(); });
                if (g_stop) return;
                path = g_queue.front();
                g_queue.pop_front();
            }
            uint64_t size = 0, written = 0;
            const bool there = Stamp(path, size, written);
            const FileGuard::Verdict v = there ? Scan(path) : FileGuard::Verdict::Unknown;
            std::lock_guard lock(g_mutex);
            if (g_stop) return;
            auto it = g_files.find(Key(path));
            if (it != g_files.end()) it->second = { v, size, written };
        }
    }
}

void FileGuard::Check(const std::wstring& path) {
    if (!Absolute(path)) return;
    uint64_t size = 0, written = 0;
    if (!Stamp(path, size, written)) return;
    std::lock_guard lock(g_mutex);
    if (g_stop) return;
    const std::wstring key = Key(path);
    auto it = g_files.find(key);
    if (it != g_files.end() && (it->second.verdict == Verdict::Checking || (it->second.size == size && it->second.written == written))) return;
    if (it == g_files.end() && g_files.size() >= kMaxRemembered) {
        for (auto j = g_files.begin(); j != g_files.end();) j = j->second.verdict == Verdict::Checking ? std::next(j) : g_files.erase(j);
    }
    g_files[key] = { Verdict::Checking, size, written };
    g_queue.push_back(path);
    if (!g_thread.joinable()) g_thread = std::thread(Loop);
    g_wake.notify_one();
}

FileGuard::Verdict FileGuard::State(const std::wstring& path) {
    std::lock_guard lock(g_mutex);
    const auto it = g_files.find(Key(path));
    return it == g_files.end() ? Verdict::None : it->second.verdict;
}

bool FileGuard::Recycle(const std::wstring& path) {
    if (!Absolute(path) || !Exists(path)) return false;
    std::wstring from = path;
    from.push_back(L'\0'); // список файлов кончается двумя нулями
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    // без корзины (сетевой диск, флешка) Windows сама спросит, удалить ли насовсем
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_WANTNUKEWARNING;
    const int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted) {
        Log::Write("FileGuard: в корзину не ушёл, код " + std::to_string(rc));
        return false;
    }
    std::lock_guard lock(g_mutex);
    g_files.erase(Key(path));
    return true;
}

void FileGuard::Stop() {
    {
        std::lock_guard lock(g_mutex);
        g_stop = true;
        g_queue.clear();
        if (g_child) TerminateProcess(g_child, 1);
    }
    g_wake.notify_all();
    if (g_thread.joinable()) g_thread.join();
}
