#pragma once
// Текст песни для плеера островка. Сначала — какая это песня: название, исполнитель и длина сверяются с каталогами
// (Deezer, iTunes Search, MusicBrainz); потом текст из LRCLIB и NetEase (со временем строк), lyrics.ovh или Genius (просто текст)
// берётся, только если его название, исполнитель и длина сходятся с этой песней. Кэш на диске.

#include <string>
#include <utility>
#include <vector>

namespace Lyrics {
    struct Line {
        double at = 0;                                // секунда начала строки (0 у простого текста)
        std::wstring text;
        std::vector<std::pair<double, size_t>> words; // время слова и где оно начинается в text (расширенный LRC)
    };

    enum class State { None, Searching, Synced, Plain, NotFound };

    struct Result {
        State state = State::NotFound;
        std::vector<Line> lines;
        std::string source;      // «lrclib», «netease», «lyrics.ovh», «cache»
        std::string original;    // текст взят у оригинала (кавер): исполнитель оригинала
        bool offline = false;    // нигде не искали: нет сети (в кэш «не нашлось» не пишем)
    };

    // Найти текст (блокирует до ~20 с — звать из своего потока). Сначала кэш.
    Result Find(const std::string& title, const std::string& artist, const std::string& album, double duration);

    // Ключ песни для кэша: одинаков для «Song (Official Video)» и «Song»
    std::string Key(const std::string& title, const std::string& artist);

    std::vector<Line> ParseLrc(const std::string& lrc);

    // Текст, вставленный руками (простой или LRC со временем): запоминается для этой песни навсегда
    Result SaveManual(const std::string& title, const std::string& artist, const std::string& text);

    // Заготовка следующей песни: есть ли она в кэше; Forget стирает заготовку, если трек так и не заиграл (вставленное руками — нет)
    bool HasCache(const std::string& title, const std::string& artist);
    void Forget(const std::string& title, const std::string& artist);

    // Проверка поиска без интерфейса: ZAVIRIA.exe --lyrics-test in.txt out.txt
    // (строки «название<TAB>исполнитель<TAB>секунды»; кэш не используется). Код возврата 0.
    constexpr const wchar_t* kTestFlag = L"--lyrics-test";
    int RunTest(const std::wstring& args);
}
