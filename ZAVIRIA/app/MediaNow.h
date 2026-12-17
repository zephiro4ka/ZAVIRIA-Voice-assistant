#pragma once
// «Сейчас играет»: трек из любого плеера, который показывает себя в Windows (Яндекс Музыка, Spotify, браузер с YouTube…),
// и кнопки «назад / пауза / вперёд». Опрос раз в секунду в фоне; Snapshot() мгновенный.

#include <string>
#include <vector>

namespace MediaNow {
    struct Track {
        bool present = false;   // что-то открыто в плеере
        bool playing = false;
        std::string title, artist, album, app;
        std::string artUrl;                 // адрес обложки в интернете (https), если плеер его даёт — для статуса в Discord
        double position = 0, duration = 0; // секунды (0 — плеер не сообщает)
        double rate = 1.0;                  // скорость воспроизведения (1 — обычная)
        unsigned long long sampledAt = 0;   // GetTickCount64, когда посчитана position — дальше её досчитывают по часам
        std::string nextTitle, nextArtist, nextAlbum; // следующий в очереди плеера (если плеер её даёт) — заготовить текст
        double nextDuration = 0;
    };

    void Start();
    Track Snapshot();
    // Что играет на телефоне (его присылает приложение ZAVIRIA) — для статуса в Discord, когда на ПК тихо
    void SetPhone(const Track& track);
    Track PhoneSnapshot(); // present = false, если телефон давно ничего не присылал

    enum class Action { PlayPause, Next, Previous };
    void Control(Action action); // в фоне, не блокирует
    void SeekTo(double seconds); // перемотать (по щелчку по волне трека); в фоне
    // Обложка текущего трека (BGRA, квадрат size×size, premultiplied). Поколение меняется при смене трека.
    unsigned CoverGeneration();
    // Главный цвет обложки (насыщенный, средней яркости), 0…255; false — обложки нет
    bool CoverTint(float rgb[3]);
    bool Cover(std::vector<unsigned char>& bgra, int& size, unsigned& generation); // false — у трека обложки нет
}
