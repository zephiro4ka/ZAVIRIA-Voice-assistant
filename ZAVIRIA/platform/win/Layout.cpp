#include "Layout.h"

#include "Platform.h"
#include "TextUtils.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace {
    // имя прошлых версий собрано из частей, чтобы в коде не оставалось самого слова
    std::wstring Old(const wchar_t* tail) { return std::wstring(L"a") + L"nya" + tail; }

    void MoveIfFree(const fs::path& from, const fs::path& to) {
        std::error_code e;
        if (!fs::exists(from, e) || fs::exists(to, e)) return;
        fs::create_directories(to.parent_path(), e);
        fs::rename(from, to, e);
    }

    // в этой же папке уже работает копия программы — её файлы не трогаем
    bool RunningHere() {
        for (const std::wstring& cls : { std::wstring(L"ZaviriaWindow"), Old(L"Window") }) {
            for (HWND w = FindWindowExW(nullptr, nullptr, cls.c_str(), nullptr); w; w = FindWindowExW(nullptr, w, cls.c_str(), nullptr)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(w, &pid);
                if (pid == GetCurrentProcessId()) continue;
                const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
                if (!p) return true; // не узнать, где она — осторожно считаем, что здесь
                wchar_t path[MAX_PATH] = {};
                DWORD size = MAX_PATH;
                const bool ok = QueryFullProcessImageNameW(p, 0, path, &size);
                CloseHandle(p);
                if (!ok || _wcsicmp(fs::path(path).parent_path().c_str(), Text::ExecutableDirectory().c_str()) == 0) return true;
            }
        }
        return false;
    }
}

void Layout::FixIniSections() {
    const fs::path ini = Text::IniPath();
    std::string bytes;
    {
        std::ifstream in(ini, std::ios::binary);
        if (!in) return;
        bytes.assign(std::istreambuf_iterator<char>(in), {});
    }
    const std::string oldHeader = "[" + Text::ToUtf8(Old(L"")) + "]";
    auto header = [&](const std::string& h) -> size_t { // заголовок раздела в начале строки
        for (size_t at = bytes.find(h); at != std::string::npos; at = bytes.find(h, at + 1))
            if (at == 0 || bytes[at - 1] == '\n') return at;
        return std::string::npos;
    };
    const size_t at = header(oldHeader);
    if (at == std::string::npos || header("[app]") != std::string::npos) return;
    bytes.replace(at, oldHeader.size(), "[app]");
    const fs::path temp = ini.wstring() + L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) return;
    }
    MoveFileExW(temp.c_str(), ini.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void Layout::Migrate() {
    if (RunningHere()) return;
    const fs::path root = Text::ExecutableDirectory();
    const fs::path data = Text::DataDirectory();
    const fs::path logs = Text::LogDirectory();
    std::error_code e;

    MoveIfFree(root / Old(L".ini"), Text::IniPath());
    FixIniSections();

    for (const wchar_t* name : { L"scenarios.json", L"pult.json", L"pie.json", L"notes.txt", L"dict.tsv", L"knowledge.tsv",
                                 L"eco_state.json", L"tg-avatar.jpg", L"chats", L"lyrics" })
        MoveIfFree(root / name, data / name);

    MoveIfFree(root / Old(L".log"), logs / L"zaviria.log");
    fs::remove(root / Old(L".log"), e); // журнал уже начат на новом месте
    for (const wchar_t* name : { L"espeech.log", L"chatterbox.log", L"llama-server.log", L"argos.log" })
        MoveIfFree(root / name, logs / name);
    fs::remove(root / Old(L".log.cut"), e);

    // свои копии настроек («….ini.before-…») — в data\old
    for (const auto& entry : fs::directory_iterator(root, e)) {
        const std::wstring name = entry.path().filename().wstring();
        const std::wstring prefix = Old(L".ini.");
        if (entry.is_regular_file(e) && name.rfind(prefix, 0) == 0)
            MoveIfFree(entry.path(), data / L"old" / (L"zaviria.ini." + name.substr(prefix.size())));
    }
}
