// «Сейчас играет» в Linux: плееры сообщают трек по MPRIS (D-Bus, org.mpris.MediaPlayer2.*) —
// Spotify, Firefox, Chrome, VLC, Яндекс Музыка в браузере. Опрос раз в секунду в своём потоке.
#include "MediaNow.h"

#include "Http.h"
#include "Platform.h"
#include "TextUtils.h"

#include <systemd/sd-bus.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>

namespace {
    std::mutex g_mutex;
    MediaNow::Track g_track;
    std::atomic<int> g_pending{ -1 };
    std::atomic<double> g_seek{ -1.0 };

    constexpr int kCover = 128;
    std::vector<unsigned char> g_cover;
    unsigned g_coverGen = 0;
    std::string g_coverKey;
    float g_tint[3] = { 0, 0, 0 };
    bool g_hasTint = false;

    constexpr const char* kPath = "/org/mpris/MediaPlayer2";
    constexpr const char* kPlayer = "org.mpris.MediaPlayer2.Player";
    constexpr const char* kNoTrack = "/org/mpris/MediaPlayer2/TrackList/NoTrack";

    // то же правило цвета, что в Windows: вес по насыщенности, ярчайший канал — 0,78
    bool Dominant(const std::vector<unsigned char>& px, float out[3]) {
        double sum[3] = { 0, 0, 0 }, total = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 16) {
            const float b = px[i] / 255.0f, g = px[i + 1] / 255.0f, r = px[i + 2] / 255.0f;
            const float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
            const float sat = mx > 0 ? (mx - mn) / mx : 0;
            const float w = 0.05f + sat * sat * mx;
            sum[0] += r * w; sum[1] += g * w; sum[2] += b * w; total += w;
        }
        if (total <= 0) return false;
        float c[3] = { static_cast<float>(sum[0] / total), static_cast<float>(sum[1] / total), static_cast<float>(sum[2] / total) };
        const float mx = std::max({ c[0], c[1], c[2], 1e-4f });
        for (float& v : c) v = v / mx * 0.78f;
        for (int k = 0; k < 3; ++k) out[k] = c[k] * 255.0f;
        return true;
    }

    // JPEG/PNG/WebP → квадрат kCover×kCover из середины, BGRA premultiplied
    std::vector<unsigned char> DecodeCover(const std::string& data) {
        std::vector<unsigned char> out;
        auto has = [&](const char* sig, size_t n, size_t at = 0) { return data.size() >= at + n && std::memcmp(data.data() + at, sig, n) == 0; };
        AVCodecID id = AV_CODEC_ID_NONE;
        if (has("\xFF\xD8\xFF", 3)) id = AV_CODEC_ID_MJPEG;
        else if (has("\x89PNG", 4)) id = AV_CODEC_ID_PNG;
        else if (has("RIFF", 4) && has("WEBP", 4, 8)) id = AV_CODEC_ID_WEBP;
        if (id == AV_CODEC_ID_NONE || data.size() > 16 * 1024 * 1024) return out;
        const AVCodec* codec = avcodec_find_decoder(id);
        if (!codec) return out;
        std::unique_ptr<AVCodecContext, void (*)(AVCodecContext*)> ctx(avcodec_alloc_context3(codec), [](AVCodecContext* c) { avcodec_free_context(&c); });
        std::unique_ptr<AVPacket, void (*)(AVPacket*)> pkt(av_packet_alloc(), [](AVPacket* p) { av_packet_free(&p); });
        std::unique_ptr<AVFrame, void (*)(AVFrame*)> frame(av_frame_alloc(), [](AVFrame* f) { av_frame_free(&f); });
        if (!ctx || !pkt || !frame || avcodec_open2(ctx.get(), codec, nullptr) < 0) return out;
        if (av_new_packet(pkt.get(), static_cast<int>(data.size())) < 0) return out;
        std::memcpy(pkt->data, data.data(), data.size());
        if (avcodec_send_packet(ctx.get(), pkt.get()) < 0) return out;
        avcodec_send_packet(ctx.get(), nullptr);
        if (avcodec_receive_frame(ctx.get(), frame.get()) < 0) return out;
        const int w = frame->width, h = frame->height;
        if (w <= 0 || h <= 0 || static_cast<long long>(w) * h > 64LL * 1024 * 1024) return out;
        const double k = static_cast<double>(kCover) / std::min(w, h);
        const int sw = std::max(kCover, static_cast<int>(std::lround(w * k)));
        const int sh = std::max(kCover, static_cast<int>(std::lround(h * k)));
        // JPEG отдаёт устаревшие yuvj*: берём обычный yuv* с полным диапазоном — без предупреждений swscale в журнале
        AVPixelFormat format = static_cast<AVPixelFormat>(frame->format);
        bool fullRange = frame->color_range == AVCOL_RANGE_JPEG;
        switch (format) {
            case AV_PIX_FMT_YUVJ420P: format = AV_PIX_FMT_YUV420P; fullRange = true; break;
            case AV_PIX_FMT_YUVJ422P: format = AV_PIX_FMT_YUV422P; fullRange = true; break;
            case AV_PIX_FMT_YUVJ444P: format = AV_PIX_FMT_YUV444P; fullRange = true; break;
            case AV_PIX_FMT_YUVJ440P: format = AV_PIX_FMT_YUV440P; fullRange = true; break;
            default: break;
        }
        SwsContext* sws = sws_getContext(w, h, format, sw, sh, AV_PIX_FMT_BGRA, SWS_BICUBIC, nullptr, nullptr, nullptr);
        if (!sws) return out;
        if (fullRange) {
            const int* coefs = sws_getCoefficients(SWS_CS_DEFAULT);
            sws_setColorspaceDetails(sws, coefs, 1, coefs, 1, 0, 1 << 16, 1 << 16);
        }
        std::vector<unsigned char> full(static_cast<size_t>(sw) * sh * 4);
        uint8_t* dst[4] = { full.data(), nullptr, nullptr, nullptr };
        int lines[4] = { sw * 4, 0, 0, 0 };
        sws_scale(sws, frame->data, frame->linesize, 0, h, dst, lines);
        sws_freeContext(sws);
        // у YouTube и браузеров превью 16:9 — берём квадрат из середины
        const int x0 = (sw - kCover) / 2, y0 = (sh - kCover) / 2;
        out.resize(static_cast<size_t>(kCover) * kCover * 4);
        for (int y = 0; y < kCover; ++y)
            std::memcpy(&out[static_cast<size_t>(y) * kCover * 4], &full[(static_cast<size_t>(y + y0) * sw + x0) * 4], kCover * 4);
        for (size_t i = 0; i < out.size(); i += 4) {
            const unsigned a = out[i + 3];
            if (a == 255) continue;
            for (int c = 0; c < 3; ++c) out[i + c] = static_cast<unsigned char>(out[i + c] * a / 255);
        }
        return out;
    }

    std::string ReadArt(const std::string& url) {
        if (url.rfind("file://", 0) == 0) {
            std::string path;
            for (size_t i = 7; i < url.size(); ++i) { // %20 и русские буквы в пути закодированы
                if (url[i] == '%' && i + 2 < url.size() && std::isxdigit(static_cast<unsigned char>(url[i + 1])) && std::isxdigit(static_cast<unsigned char>(url[i + 2]))) {
                    path += static_cast<char>(std::stoi(url.substr(i + 1, 2), nullptr, 16));
                    i += 2;
                } else path += url[i];
            }
            std::ifstream file(path, std::ios::binary);
            if (!file) return {};
            std::string data;
            data.resize(16 * 1024 * 1024 + 1);
            file.read(data.data(), static_cast<std::streamsize>(data.size()));
            data.resize(static_cast<size_t>(file.gcount()));
            return data;
        }
        if (url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0) return Http::Get(url, 8000);
        return {};
    }

    struct Value {
        std::string text;
        std::vector<std::string> list;
        double number = 0;
    };

    // значение внутри variant: строки, числа и массив строк; остальное пропускаем
    void ReadVariant(sd_bus_message* m, Value& v) {
        char type = 0;
        const char* contents = nullptr;
        if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || type != 'v' || !contents) { sd_bus_message_skip(m, nullptr); return; }
        if (sd_bus_message_enter_container(m, 'v', contents) <= 0) return;
        const std::string sig = contents;
        if (sig == "s" || sig == "o") {
            const char* s = nullptr;
            if (sd_bus_message_read_basic(m, sig[0], &s) > 0 && s) v.text = s;
        } else if (sig == "x") { int64_t n = 0; sd_bus_message_read_basic(m, 'x', &n); v.number = static_cast<double>(n); }
        else if (sig == "t") { uint64_t n = 0; sd_bus_message_read_basic(m, 't', &n); v.number = static_cast<double>(n); }
        else if (sig == "i") { int32_t n = 0; sd_bus_message_read_basic(m, 'i', &n); v.number = n; }
        else if (sig == "u") { uint32_t n = 0; sd_bus_message_read_basic(m, 'u', &n); v.number = n; }
        else if (sig == "b") { int n = 1; sd_bus_message_read_basic(m, 'b', &n); v.number = n ? 1 : 0; }
        else if (sig == "d") { double n = 0; sd_bus_message_read_basic(m, 'd', &n); v.number = n; }
        else if (sig == "as") {
            char** strv = nullptr;
            if (sd_bus_message_read_strv(m, &strv) > 0 && strv) {
                for (char** p = strv; *p; ++p) { v.list.emplace_back(*p); free(*p); }
                free(strv);
            }
        } else sd_bus_message_skip(m, contents);
        sd_bus_message_exit_container(m);
    }

    struct Player {
        std::string name, status, title, album, artUrl, trackId, url;
        std::vector<std::string> artists;
        double length = 0, position = 0, rate = 1.0; // секунды
        bool canNext = true, canPrev = true;
        bool ok = false;
    };

    void ReadMetadata(sd_bus_message* m, Player& p) {
        if (sd_bus_message_enter_container(m, 'v', "a{sv}") <= 0) { sd_bus_message_skip(m, "v"); return; }
        if (sd_bus_message_enter_container(m, 'a', "{sv}") > 0) {
            while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
                const char* key = nullptr;
                sd_bus_message_read_basic(m, 's', &key);
                Value v;
                ReadVariant(m, v);
                const std::string k = key ? key : "";
                if (k == "xesam:title") p.title = v.text;
                else if (k == "xesam:album") p.album = v.text;
                else if (k == "xesam:artist") p.artists = v.list.empty() && !v.text.empty() ? std::vector<std::string>{ v.text } : v.list;
                else if (k == "mpris:artUrl") p.artUrl = v.text;
                else if (k == "mpris:trackid") p.trackId = v.text;
                else if (k == "mpris:length") p.length = v.number / 1e6;
                else if (k == "xesam:url") p.url = v.text;
                sd_bus_message_exit_container(m);
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }

    Player Query(sd_bus* bus, const std::string& name) {
        Player p;
        p.name = name;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        if (sd_bus_call_method(bus, name.c_str(), kPath, "org.freedesktop.DBus.Properties", "GetAll", &err, &reply, "s", kPlayer) < 0) {
            sd_bus_error_free(&err);
            return p;
        }
        if (sd_bus_message_enter_container(reply, 'a', "{sv}") > 0) {
            while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
                const char* key = nullptr;
                sd_bus_message_read_basic(reply, 's', &key);
                const std::string k = key ? key : "";
                if (k == "Metadata") ReadMetadata(reply, p);
                else {
                    Value v;
                    ReadVariant(reply, v);
                    if (k == "PlaybackStatus") p.status = v.text;
                    else if (k == "Position") p.position = v.number / 1e6;
                    else if (k == "Rate" && v.number > 0) p.rate = v.number;
                    else if (k == "CanGoNext" && true) p.canNext = v.number != 0;
                    else if (k == "CanGoPrevious" && true) p.canPrev = v.number != 0;
                }
                sd_bus_message_exit_container(reply);
            }
            sd_bus_message_exit_container(reply);
            p.ok = true;
        }
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        return p;
    }

    std::vector<std::string> PlayerNames(sd_bus* bus) {
        std::vector<std::string> names;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        if (sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames", &err, &reply, "") >= 0) {
            char** strv = nullptr;
            if (sd_bus_message_read_strv(reply, &strv) > 0 && strv) {
                for (char** p = strv; *p; ++p) {
                    const std::string n = *p;
                    // playerctld только пересказывает другие плееры — иначе один трек считался бы дважды
                    if (n.rfind("org.mpris.MediaPlayer2.", 0) == 0 && n != "org.mpris.MediaPlayer2.playerctld") names.push_back(n);
                    free(*p);
                }
                free(strv);
            }
            sd_bus_message_unref(reply);
        }
        sd_bus_error_free(&err);
        std::sort(names.begin(), names.end());
        return names;
    }

    std::string Identity(sd_bus* bus, const std::string& name) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        char* id = nullptr;
        std::string out;
        if (sd_bus_get_property_string(bus, name.c_str(), kPath, "org.mpris.MediaPlayer2", "Identity", &err, &id) >= 0 && id) out = id;
        free(id);
        sd_bus_error_free(&err);
        return out;
    }

    std::string AppName(const std::string& identity, const std::string& busName, const std::string& url) {
        const std::wstring lower = Text::LowerRu(Text::ToWide(identity + " " + busName + " " + url));
        auto has = [&](const wchar_t* s) { return lower.find(s) != std::wstring::npos; };
        if (has(L"music.yandex") || has(L"yandex") || has(L"яндекс")) return "Яндекс Музыка";
        if (has(L"spotify")) return "Spotify";
        if (has(L"soundcloud")) return "SoundCloud";
        if (has(L"edge")) return "Edge";
        if (has(L"firefox")) return "Firefox";
        if (has(L"chrom")) return "Chrome";
        if (!identity.empty()) return identity;
        const std::string tail = busName.substr(std::strlen("org.mpris.MediaPlayer2."));
        return tail.substr(0, tail.find('.'));
    }

    void Call(sd_bus* bus, const std::string& name, const char* method) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_call_method(bus, name.c_str(), kPath, kPlayer, method, &err, nullptr, "");
        sd_bus_error_free(&err);
    }

    void Seek(sd_bus* bus, const Player& p, double seconds) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int64_t to = static_cast<int64_t>(seconds * 1e6);
        int r = -1;
        if (!p.trackId.empty() && p.trackId != kNoTrack && p.trackId[0] == '/')
            r = sd_bus_call_method(bus, p.name.c_str(), kPath, kPlayer, "SetPosition", &err, nullptr, "ox", p.trackId.c_str(), to);
        if (r < 0) { // без trackid — сдвиг от текущего места
            sd_bus_error_free(&err);
            sd_bus_call_method(bus, p.name.c_str(), kPath, kPlayer, "Seek", &err, nullptr, "x", to - static_cast<int64_t>(p.position * 1e6));
        }
        sd_bus_error_free(&err);
    }

    // Следующий трек из очереди (MPRIS TrackList — есть не у всех плееров): после текущего trackid
    void QueueNext(sd_bus* bus, const Player& p, MediaNow::Track& track) {
        if (p.trackId.empty() || p.trackId == kNoTrack || p.trackId[0] != '/') return;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        std::vector<std::string> ids;
        if (sd_bus_get_property(bus, p.name.c_str(), kPath, "org.mpris.MediaPlayer2.TrackList", "Tracks", &err, &reply, "ao") >= 0) {
            if (sd_bus_message_enter_container(reply, 'a', "o") > 0) {
                const char* id = nullptr;
                while (sd_bus_message_read_basic(reply, 'o', &id) > 0 && id) ids.emplace_back(id);
                sd_bus_message_exit_container(reply);
            }
        }
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        const auto it = std::find(ids.begin(), ids.end(), p.trackId);
        if (it == ids.end() || it + 1 == ids.end()) return;
        reply = nullptr;
        sd_bus_message* call = nullptr;
        if (sd_bus_message_new_method_call(bus, &call, p.name.c_str(), kPath, "org.mpris.MediaPlayer2.TrackList", "GetTracksMetadata") < 0) return;
        const char* one[] = { (it + 1)->c_str(), nullptr };
        if (sd_bus_message_append_strv(call, const_cast<char**>(one)) >= 0 && sd_bus_call(bus, call, 300000, &err, &reply) >= 0) {
            if (sd_bus_message_enter_container(reply, 'a', "a{sv}") > 0) {
                Player n;
                // ReadMetadata ждёт вариант — здесь словарь лежит прямо в массиве
                if (sd_bus_message_enter_container(reply, 'a', "{sv}") > 0) {
                    while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
                        const char* key = nullptr;
                        sd_bus_message_read_basic(reply, 's', &key);
                        Value v;
                        ReadVariant(reply, v);
                        const std::string k = key ? key : "";
                        if (k == "xesam:title") n.title = v.text;
                        else if (k == "xesam:album") n.album = v.text;
                        else if (k == "xesam:artist") n.artists = v.list.empty() && !v.text.empty() ? std::vector<std::string>{ v.text } : v.list;
                        else if (k == "mpris:length") n.length = v.number / 1e6;
                        sd_bus_message_exit_container(reply);
                    }
                    sd_bus_message_exit_container(reply);
                }
                track.nextTitle = n.title;
                for (const std::string& a : n.artists) track.nextArtist += (track.nextArtist.empty() ? "" : ", ") + a;
                track.nextAlbum = n.album;
                track.nextDuration = std::max(0.0, n.length);
            }
        }
        sd_bus_message_unref(call);
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
    }

    // Часы позиции. Многие плееры (браузеры, Яндекс Музыка) обновляют Position редко или отдают старое значение:
    // свежий отсчёт принимаем, далёкий от ожидаемого — это перемотка; застывший — досчитываем сами,
    // а на паузе замираем там, где песня реально встала, а не прыгаем к устаревшей цифре
    struct Clock {
        std::string key;
        double raw = -1, base = 0;
        unsigned long long baseAt = 0;
        bool playing = false;
        void Feed(const std::string& song, double pos, bool play, double rate, unsigned long long now) {
            const double est = playing ? base + (now - baseAt) / 1000.0 * rate : base;
            const bool fresh = std::fabs(pos - raw) > 0.02;
            if (song != key) { key = song; base = pos; baseAt = now; }
            else if (fresh && (play != playing || std::fabs(pos - est) > 1.0)) { base = pos; baseAt = now; } // перемотка или пауза — верим плееру
            else if (fresh) { base = est + (pos - est) * 0.35; baseAt = now; }                                // мелкое расхождение — мягко
            else if (play != playing) { base = est; baseAt = now; }                                          // встал/пошёл без нового отсчёта
            raw = pos;
            playing = play;
        }
    } g_clock;

    void Loop() {
        sd_bus* bus = nullptr;
        std::string current; // плеер, который показываем: играющий, а если тихо — последний игравший
        for (;;) {
            if (!bus && sd_bus_open_user(&bus) < 0) {
                bus = nullptr;
                Sleep(5000);
                continue;
            }
            MediaNow::Track track;
            std::vector<Player> players;
            for (const std::string& name : PlayerNames(bus))
                if (Player p = Query(bus, name); p.ok) players.push_back(std::move(p));
            const Player* chosen = nullptr;
            for (const Player& p : players)
                if (p.status == "Playing" && (!chosen || p.name == current)) chosen = &p;
            if (!chosen)
                for (const Player& p : players)
                    if (p.name == current) chosen = &p;
            if (!chosen)
                for (const Player& p : players)
                    if (!p.title.empty()) { chosen = &p; break; }
            if (chosen) {
                if (chosen->name != current) current = chosen->name;
                Player p = *chosen;
                if (const int action = g_pending.exchange(-1); action >= 0) {
                    // плеер без очереди (вкладка браузера): «назад» — в начало песни, «вперёд» — в самый конец, дальше сайт включит следующее сам
                    if (action == 2 && !p.canPrev) Seek(bus, p, 0);
                    else if (action == 1 && !p.canNext && p.length > 3) Seek(bus, p, p.length - 0.3);
                    else Call(bus, p.name, action == 0 ? "PlayPause" : action == 1 ? "Next" : "Previous");
                    p = Query(bus, p.name);
                }
                if (const double to = g_seek.exchange(-1.0); to >= 0.0) {
                    Seek(bus, p, to);
                    p = Query(bus, p.name);
                }
                track.present = true;
                track.playing = p.status == "Playing";
                track.title = p.title;
                for (const std::string& a : p.artists) track.artist += (track.artist.empty() ? "" : ", ") + a;
                track.album = p.album;
                if (p.artUrl.rfind("https://", 0) == 0) track.artUrl = p.artUrl;
                track.app = AppName(Identity(bus, p.name), p.name, p.url);
                track.duration = std::max(0.0, p.length);
                track.rate = std::clamp(p.rate, 0.25, 4.0);
                g_clock.Feed(p.name + "|" + p.title + "|" + track.artist, std::max(0.0, p.position), track.playing, track.rate, GetTickCount64());
                track.position = track.duration > 0 ? std::clamp(g_clock.base, 0.0, track.duration) : g_clock.base;
                track.sampledAt = g_clock.baseAt;
                {
                    static std::string s_qKey;
                    static MediaNow::Track s_q;
                    static unsigned long long s_qAt = 0;
                    if (const std::string qk = p.name + "|" + p.trackId; qk != s_qKey || GetTickCount64() - s_qAt > 15000) { // очередь спрашиваем редко
                        s_qKey = qk;
                        s_qAt = GetTickCount64();
                        s_q = {};
                        QueueNext(bus, p, s_q);
                    }
                    track.nextTitle = s_q.nextTitle; track.nextArtist = s_q.nextArtist; track.nextAlbum = s_q.nextAlbum; track.nextDuration = s_q.nextDuration;
                }
                // обложка часто приходит позже названия — поэтому её адрес тоже в ключе
                if (const std::string key = p.title + "|" + track.artist + "|" + p.artUrl; key != g_coverKey) {
                    std::vector<unsigned char> cover;
                    if (!p.artUrl.empty()) cover = DecodeCover(ReadArt(p.artUrl));
                    std::lock_guard lock(g_mutex);
                    g_coverKey = key;
                    g_hasTint = !cover.empty() && Dominant(cover, g_tint);
                    g_cover = std::move(cover);
                    ++g_coverGen;
                }
            } else {
                g_pending = -1;
                g_seek = -1.0;
            }
            {
                std::lock_guard lock(g_mutex);
                g_track = track;
            }
            for (int i = 0; i < 10 && g_pending.load() < 0 && g_seek.load() < 0; ++i) Sleep(100);
        }
    }

    MediaNow::Track g_phone;
    unsigned long long g_phoneAt = 0;
}

void MediaNow::Start() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(Loop).detach(); });
}

void MediaNow::SetPhone(const Track& track) {
    std::lock_guard lock(g_mutex);
    g_phone = track;
    g_phoneAt = GetTickCount64();
}

MediaNow::Track MediaNow::PhoneSnapshot() {
    std::lock_guard lock(g_mutex);
    if (GetTickCount64() - g_phoneAt > 90000) return {};
    Track t = g_phone;
    if (t.playing) t.position += (GetTickCount64() - g_phoneAt) / 1000.0;
    return t;
}

MediaNow::Track MediaNow::Snapshot() {
    std::lock_guard lock(g_mutex);
    return g_track;
}

bool MediaNow::CoverTint(float rgb[3]) {
    std::lock_guard lock(g_mutex);
    if (!g_hasTint) return false;
    for (int k = 0; k < 3; ++k) rgb[k] = g_tint[k];
    return true;
}

unsigned MediaNow::CoverGeneration() {
    std::lock_guard lock(g_mutex);
    return g_coverGen;
}

bool MediaNow::Cover(std::vector<unsigned char>& bgra, int& size, unsigned& generation) {
    std::lock_guard lock(g_mutex);
    generation = g_coverGen;
    size = kCover;
    bgra = g_cover;
    return !bgra.empty();
}

void MediaNow::Control(Action action) { g_pending = static_cast<int>(action); }
void MediaNow::SeekTo(double seconds) { g_seek = std::max(0.0, seconds); }
