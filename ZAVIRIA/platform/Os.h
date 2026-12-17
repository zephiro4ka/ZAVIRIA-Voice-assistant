#pragma once
// Слой платформы: всё, что по-разному устроено в Windows и Linux. Реализации — platform/win и platform/linux.

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace Os {
#ifdef _WIN32
    inline constexpr wchar_t kSep = L'\\';
    inline constexpr const wchar_t* kSepStr = L"\\";
#else
    inline constexpr wchar_t kSep = L'/';
    inline constexpr const wchar_t* kSepStr = L"/";
#endif

    std::wstring FromUtf8(const std::string& utf8); // битые байты → U+FFFD
    std::string ToUtf8(const std::wstring& wide);
    std::wstring FromCp1251(const std::string& text); // старые русские сайты и файлы из Windows

    std::wstring ExecutablePath();
    uint64_t TickMs();          // монотонные миллисекунды
    void SleepMs(unsigned ms);

    // широкая строка → путь; в Linux через UTF-8 (std::filesystem в локали «C» ломает кириллицу)
    std::filesystem::path FsPath(const std::wstring& path);
    std::wstring FromFsPath(const std::filesystem::path& path);

    // регистр и буквы для любых языков, «ё» не трогаем
    std::wstring Lower(std::wstring text);
    std::wstring Upper(std::wstring text);
    bool IsLetter(wchar_t ch);
    bool IsLetterOrDigit(wchar_t ch);
    std::wstring DecomposeKD(const std::wstring& text); // Unicode NFKD: «é» → «e» + знак ударения; при ошибке — как было

    // ini: в Windows — системный разбор (кодировка файла как раньше), в Linux — свой, UTF-8
    std::wstring IniGet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& fallback);
    int IniGetInt(const std::wstring& file, const std::wstring& section, const std::wstring& key, int fallback);
    bool IniSet(const std::wstring& file, const std::wstring& section, const std::wstring& key, const std::wstring& value);
    std::vector<std::pair<std::wstring, std::wstring>> IniSection(const std::wstring& file, const std::wstring& section);

    bool UiIsRussian();                          // язык интерфейса системы — русский
    std::wstring Env(const wchar_t* name);       // пусто — нет такой
    std::wstring ConfigBackupDirectory();        // Windows: %APPDATA%\ZAVIRIA\backup; Linux: $XDG_CONFIG_HOME/zaviria/backup
}
