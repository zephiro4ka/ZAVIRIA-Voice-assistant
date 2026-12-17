#include "DiscordRpc.h"

#include "Http.h"
#include "Log.h"
#include "MediaNow.h"
#include "Platform.h"
#include "Settings.h"
#include "State.h"
#include "TextUtils.h"

#include "../third_party/nlohmann/json.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <thread>

#ifndef _WIN32
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>
#endif

using nlohmann::json;

namespace {
    std::mutex g_mutex;
    std::string g_status = "выключен";
    std::atomic<bool> g_reload{ true };
    const long long g_startedAt = static_cast<long long>(std::time(nullptr));

    struct Options { bool enabled = false, music = true, video = true, cover = true; std::string appId, image = "zaviria"; };

    // Какая картинка есть у приложения: «zaviria», если загружена под этим именем, иначе первая загруженная
    std::string PickImage(const std::string& appId) {
        const std::string body = Http::HttpsGet(L"discord.com", L"/api/v10/oauth2/applications/" + Text::ToWide(appId) + L"/assets", 8000);
        const json assets = json::parse(body, nullptr, false);
        if (!assets.is_array() || assets.empty()) {
            // картинок в Rich Presence нет — берём значок приложения с портала по прямой ссылке: всегда тот, что там стоит сейчас
            const json app = json::parse(Http::HttpsGet(L"discord.com", L"/api/v10/applications/" + Text::ToWide(appId) + L"/rpc", 8000), nullptr, false);
            if (app.is_object() && app.contains("icon") && app["icon"].is_string()) {
                const std::string url = "https://cdn.discordapp.com/app-icons/" + appId + "/" + app["icon"].get<std::string>() + ".png?size=512";
                Log::Write("discord: значок приложения");
                return url;
            }
            return "zaviria";
        }
        for (const auto& a : assets)
            if (a.value("name", "") == "zaviria") return "zaviria";
        const std::string first = assets.front().value("name", "zaviria");
        Log::Write("discord: картинка «" + first + "»");
        return first;
    }

    Options Load() {
        Options o;
        o.enabled = Config::Value("discord", "enabled", "1") == "1"; // запустил — статус показывается сразу
        o.appId = Text::Trim(Config::Value("discord", "app_id", ""));
        if (o.appId.empty()) o.appId = "1573651758234992783"; // встроенное приложение «ZAVIRIA»: ничего вводить не нужно
        o.music = Config::Value("discord", "show_music", "1") == "1";
        o.video = Config::Value("discord", "show_video", "1") == "1";
        o.cover = Config::Value("discord", "show_cover", "1") == "1";
        return o;
    }

    void SetStatus(const std::string& s) {
        std::lock_guard lock(g_mutex);
        g_status = s;
    }

#ifdef _WIN32
    // ------------------------------------------------------------ канал Discord: \\.\pipe\discord-ipc-N, кадр = код + длина + JSON
    struct Pipe {
        HANDLE h = INVALID_HANDLE_VALUE;
        ~Pipe() { Close(); }
        bool IsOpen() const { return h != INVALID_HANDLE_VALUE; }
        void Close() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); h = INVALID_HANDLE_VALUE; }
        bool Open() {
            for (int i = 0; i < 10 && h == INVALID_HANDLE_VALUE; ++i)
                h = CreateFileW((L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i)).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            return h != INVALID_HANDLE_VALUE;
        }
        bool Write(uint32_t op, const json& payload) {
            const std::string body = payload.dump();
            std::string frame(8, '\0');
            const uint32_t length = static_cast<uint32_t>(body.size());
            memcpy(frame.data(), &op, 4);
            memcpy(frame.data() + 4, &length, 4);
            frame += body;
            DWORD written = 0;
            return WriteFile(h, frame.data(), static_cast<DWORD>(frame.size()), &written, nullptr) && written == frame.size();
        }
        // Ответы Discord читаем, чтобы канал не забился; true — ответ без ошибки
        bool Drain(bool wait) {
            for (int tries = 0; tries < (wait ? 20 : 1); ++tries) {
                DWORD available = 0;
                if (!PeekNamedPipe(h, nullptr, 0, nullptr, &available, nullptr)) return false;
                if (available >= 8) {
                    uint32_t header[2] = {};
                    DWORD read = 0;
                    if (!ReadFile(h, header, 8, &read, nullptr)) return false;
                    std::string body(header[1], '\0');
                    if (header[1] && !ReadFile(h, body.data(), header[1], &read, nullptr)) return false;
                    if (body.find("\"evt\":\"ERROR\"") != std::string::npos) {
                        Log::Write("discord: " + body.substr(0, 200));
                        return false;
                    }
                    return true;
                }
                if (wait) Sleep(100);
            }
            return !wait;
        }
    };

#else
    // Linux: Unix-сокет discord-ipc-N в $XDG_RUNTIME_DIR (у Flatpak и Snap — в своей подпапке), кадр тот же
    struct Pipe {
        int fd = -1;
        ~Pipe() { Close(); }
        bool IsOpen() const { return fd >= 0; }
        void Close() { if (fd >= 0) ::close(fd); fd = -1; }
        bool Open() {
            std::vector<std::string> roots;
            for (const char* env : { "XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP" })
                if (const char* v = std::getenv(env); v && *v) roots.emplace_back(v);
            roots.emplace_back("/tmp");
            static const char* const kSub[] = { "", "app/com.discordapp.Discord/", "app/com.discordapp.DiscordCanary/", "snap.discord/",
                                                "app/dev.vencord.Vesktop/", ".flatpak/dev.vencord.Vesktop/xdg-run/" };
            for (const std::string& root : roots)
                for (const char* sub : kSub)
                    for (int i = 0; i < 10; ++i) {
                        const std::string path = root + "/" + sub + "discord-ipc-" + std::to_string(i);
                        sockaddr_un addr{};
                        if (path.size() >= sizeof(addr.sun_path)) continue;
                        addr.sun_family = AF_UNIX;
                        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                        const int s = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
                        if (s < 0) return false;
                        if (::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) { fd = s; return true; }
                        ::close(s);
                    }
            return false;
        }
        bool Write(uint32_t op, const json& payload) {
            const std::string body = payload.dump();
            std::string frame(8, '\0');
            const uint32_t length = static_cast<uint32_t>(body.size());
            std::memcpy(frame.data(), &op, 4);
            std::memcpy(frame.data() + 4, &length, 4);
            frame += body;
            for (size_t done = 0; done < frame.size();) {
                const ssize_t n = ::send(fd, frame.data() + done, frame.size() - done, MSG_NOSIGNAL);
                if (n <= 0) return false;
                done += static_cast<size_t>(n);
            }
            return true;
        }
        bool ReadExact(void* to, size_t size) {
            for (size_t done = 0; done < size;) {
                pollfd p{ fd, POLLIN, 0 };
                if (::poll(&p, 1, 2000) <= 0) return false;
                const ssize_t n = ::recv(fd, static_cast<char*>(to) + done, size - done, 0);
                if (n <= 0) return false;
                done += static_cast<size_t>(n);
            }
            return true;
        }
        bool Drain(bool wait) {
            pollfd p{ fd, POLLIN, 0 };
            const int ready = ::poll(&p, 1, wait ? 2000 : 0);
            if (ready < 0 || (ready > 0 && (p.revents & (POLLERR | POLLHUP)) && !(p.revents & POLLIN))) return false;
            if (ready == 0) return !wait;
            uint32_t header[2] = {};
            if (!ReadExact(header, 8) || header[1] > 1024 * 1024) return false;
            std::string body(header[1], '\0');
            if (header[1] && !ReadExact(body.data(), header[1])) return false;
            if (header[0] == 2) return false; // CLOSE: Discord закрыл соединение
            if (body.find("\"evt\":\"ERROR\"") != std::string::npos) {
                Log::Write("discord: " + body.substr(0, 200));
                return false;
            }
            return true;
        }
    };
#endif

    bool IsBrowser(const std::string& app) { return app == "Edge" || app == "Chrome" || app == "Firefox"; }

    // Обложка для Discord: адрес от плеера, иначе — поиск в iTunes (без ключа). Один запрос на трек, ответ запоминаем
    // исполнитель из каталога совпадает с играющим (без регистра; хотя бы один из соавторов) — иначе чужая обложка
    bool SameArtist(const std::string& playing, const std::string& found) {
        const std::wstring a = Text::LowerRu(Text::ToWide(playing)), b = Text::LowerRu(Text::ToWide(found));
        if (a.empty() || b.empty()) return false;
        if (a.find(b) != std::wstring::npos || b.find(a) != std::wstring::npos) return true;
        size_t from = 0;
        while (from < a.size()) { // «cartney!, dragnways» → по одному
            size_t to = a.find_first_of(L",&", from);
            std::wstring part = a.substr(from, to == std::wstring::npos ? std::wstring::npos : to - from);
            while (!part.empty() && (part.front() == L' ')) part.erase(part.begin());
            while (!part.empty() && (part.back() == L' ')) part.pop_back();
            if (part.size() >= 2 && b.find(part) != std::wstring::npos) return true;
            if (to == std::wstring::npos) break;
            from = to + 1;
        }
        return false;
    }

    std::string CoverUrl(const MediaNow::Track& track) {
        static std::string key, url;
        const std::string k = track.title + "|" + track.artist;
        if (k == key) return url;
        key = k;
        url.clear();
        if (track.artUrl.rfind("https://", 0) == 0 && track.artUrl.size() < 256) return url = track.artUrl;
        if (track.title.empty() || track.artist.empty()) return url;
        const auto usable = [](const std::string& u) { return u.rfind("https://", 0) == 0 && u.size() < 256; };
        // 1) iTunes
        const json found = json::parse(Http::HttpsGet(L"itunes.apple.com",
            L"/search?media=music&entity=song&limit=5&term=" + Text::ToWide(Text::UrlEncode(track.artist + " " + track.title)), 6000), nullptr, false);
        if (found.is_object() && found.contains("results") && found["results"].is_array())
            for (const json& r : found["results"]) {
                if (!r.is_object() || !r.contains("artworkUrl100") || !r["artworkUrl100"].is_string()) continue;
                if (!SameArtist(track.artist, r.value("artistName", ""))) continue;
                std::string u = r["artworkUrl100"].get<std::string>();
                if (const size_t at = u.rfind("100x100"); at != std::string::npos) u.replace(at, 7, "512x512"); // покрупнее
                if (usable(u)) return url = u;
            }
        // 2) Deezer — у него много того, чего нет в iTunes
        const json dz = json::parse(Http::HttpsGet(L"api.deezer.com",
            L"/search?limit=5&q=" + Text::ToWide(Text::UrlEncode(track.artist + " " + track.title)), 6000), nullptr, false);
        if (dz.is_object() && dz.contains("data") && dz["data"].is_array())
            for (const json& r : dz["data"]) {
                if (!r.is_object() || !r.contains("artist") || !r["artist"].is_object() || !r.contains("album") || !r["album"].is_object()) continue;
                if (!SameArtist(track.artist, r["artist"].value("name", ""))) continue;
                const std::string u = r["album"].value("cover_xl", r["album"].value("cover_big", ""));
                if (usable(u)) return url = u;
            }
        return url; // нет в открытых каталогах — крупно останется значок ZAVIRIA
    }

    // кнопка под статусом — на сайт (Discord: до 2 кнопок, подпись до 32 символов, ссылка https)
    json SiteButton() { return json::array({ { { "label", "site ZAVIRIA" }, { "url", "https://zaviria.org" } } }); }

    // Что показать сейчас; пустой объект — ничего
    json Activity(const Options& o) {
        // своя картинка из настроек ([discord] image) — главнее
        auto track = MediaNow::Snapshot();
        bool fromPhone = false;
        if (!(track.present && track.playing)) { // на ПК тихо — показываем музыку с телефона
            const auto phone = MediaNow::PhoneSnapshot();
            if (phone.present && phone.playing && !phone.title.empty()) { track = phone; fromPhone = true; }
        }
        json assets = { { "large_image", o.image }, { "large_text", "ZAVIRIA - Voice assistant" } };
        auto cut = [](const std::string& s) { return Text::ToUtf8(Text::ToWide(s).substr(0, 120)); }; // предел Discord — 128
        if (track.present && track.playing && !track.title.empty()) {
            const bool video = !fromPhone && IsBrowser(track.app);
            if ((video && o.video) || (!video && o.music)) {
                // крупно — обложка трека (подсказка — альбом), в уголке — значок ZAVIRIA
                if (o.cover && !video && !o.image.empty()) {
                    if (const std::string cover = CoverUrl(track); !cover.empty()) {
                        assets = { { "large_image", cover }, { "large_text", cut(track.album.empty() ? track.title : track.album) },
                                   { "small_image", o.image }, { "small_text", "ZAVIRIA" } };
                    }
                }
                json a = { { "type", video ? 3 : 2 }, { "details", cut(track.title) }, { "assets", assets }, { "status_display_type", 2 }, { "buttons", SiteButton() } }; // в списке участников — название трека, а не имя приложения
                const std::string by = track.artist.empty() ? track.app : track.artist;
                if (!by.empty()) a["state"] = cut(video ? by : "— " + by + (fromPhone ? " · с телефона" : ""));
                else if (fromPhone) a["state"] = "с телефона";
                if (track.duration > 1) {
                    const long long now = static_cast<long long>(std::time(nullptr));
                    a["timestamps"] = { { "start", (now - static_cast<long long>(track.position)) * 1000 },
                                        { "end", (now - static_cast<long long>(track.position) + static_cast<long long>(track.duration)) * 1000 } };
                }
                return a;
            }
        }
        return { { "type", 0 }, { "timestamps", { { "start", g_startedAt * 1000 } } }, { "assets", assets }, { "buttons", SiteButton() } }; // без подписи: только «Играет в ZAVIRIA» и время
    }

    void Loop() {
        Pipe pipe;
        Options options;
        std::string sent; // последний отправленный статус — повторно не шлём
        for (int nonce = 0;; ++nonce) {
            if (g_reload.exchange(false)) {
                options = Load();
                if (options.enabled && !options.appId.empty()) {
                    const std::string own = Text::Trim(Config::Value("discord", "image", ""));
                    options.image = own.empty() ? PickImage(options.appId) : own; // значок с портала Discord (раньше — файл с GitHub, там был старый)
                }
                if (pipe.IsOpen() && !options.enabled) { // выключили — убрать статус
                    pipe.Write(1, { { "cmd", "SET_ACTIVITY" }, { "args", { { "pid", GetCurrentProcessId() } } }, { "nonce", std::to_string(nonce) } });
                    pipe.Drain(false);
                }
                pipe.Close();
                sent.clear();
            }
            if (!options.enabled) { SetStatus("выключен"); Sleep(1000); continue; }
            if (options.appId.empty()) { SetStatus("нужен ID приложения Discord"); Sleep(1000); continue; }

            if (!pipe.IsOpen()) {
                if (!pipe.Open()) { SetStatus("Discord не запущен"); Sleep(5000); continue; }
                pipe.Write(0, { { "v", 1 }, { "client_id", options.appId } });
                if (!pipe.Drain(true)) { pipe.Close(); SetStatus("Discord не принял ID приложения"); Sleep(10000); continue; }
                sent.clear();
            }

            const json activity = Activity(options);
            json keyed = activity;
            keyed.erase("timestamps"); // время сдвигается каждую секунду — повторно шлём только при смене трека или состояния
            const std::string key = keyed.dump();
            if (key != sent) {
                const json command = { { "cmd", "SET_ACTIVITY" }, { "args", { { "pid", GetCurrentProcessId() }, { "activity", activity } } },
                                       { "nonce", std::to_string(nonce) } };
                if (!pipe.Write(1, command) || !pipe.Drain(true)) { pipe.Close(); SetStatus("связь с Discord потеряна"); Sleep(3000); continue; }
                sent = key;
                SetStatus("показываю статус в Discord");
            } else if (!pipe.Drain(false)) { // Discord закрылся — подключимся заново
                pipe.Close();
                SetStatus("связь с Discord потеряна");
                Sleep(3000);
                continue;
            }
            for (int i = 0; i < 30 && !g_reload.load(); ++i) Sleep(100);
        }
    }
}

void DiscordRpc::Start() { std::thread(Loop).detach(); }
void DiscordRpc::Reload() { g_reload = true; }

std::string DiscordRpc::Status() {
    std::lock_guard lock(g_mutex);
    return g_status;
}
