#include "MediaNow.h"

#include "Platform.h"
#include "TextUtils.h"

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Graphics.Imaging.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

#pragma comment(lib, "windowsapp.lib")

namespace {
    using namespace winrt::Windows::Media::Control;

    std::mutex g_mutex;
    MediaNow::Track g_track;
    std::atomic<int> g_pending{ -1 }; // команда, которую надо выполнить в потоке опроса
    std::atomic<double> g_seek{ -1.0 }; // куда перемотать, секунды (-1 — не надо)

    // обложка текущего трека: BGRA kCover×kCover, номер поколения растёт при каждой смене
    constexpr int kCover = 128;
    std::vector<unsigned char> g_cover;
    unsigned g_coverGen = 0;
    std::string g_coverKey;
    float g_tint[3] = { 0, 0, 0 };
    bool g_hasTint = false;

    // Главный цвет: среднее по пикселям с весом насыщенности (серые и чёрные края не тянут в грязь), потом ровная яркость
    bool Dominant(const std::vector<unsigned char>& px, float out[3]) {
        double sum[3] = { 0, 0, 0 }, total = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 16) { // каждый четвёртый пиксель — хватает
            const float b = px[i] / 255.0f, g = px[i + 1] / 255.0f, r = px[i + 2] / 255.0f;
            const float mx = std::max({ r, g, b }), mn = std::min({ r, g, b });
            const float sat = mx > 0 ? (mx - mn) / mx : 0;
            const float w = 0.05f + sat * sat * mx;
            sum[0] += r * w; sum[1] += g * w; sum[2] += b * w; total += w;
        }
        if (total <= 0) return false;
        float c[3] = { static_cast<float>(sum[0] / total), static_cast<float>(sum[1] / total), static_cast<float>(sum[2] / total) };
        const float mx = std::max({ c[0], c[1], c[2], 1e-4f });
        for (float& v : c) v = v / mx * 0.78f; // ярче всего канал — 0,78: цвет читается и на тёмном, и не кричит
        for (int k = 0; k < 3; ++k) out[k] = c[k] * 255.0f;
        return true;
    }

    std::vector<unsigned char> ReadCover(const winrt::Windows::Storage::Streams::IRandomAccessStreamReference& ref) {
        using namespace winrt::Windows::Graphics::Imaging;
        std::vector<unsigned char> out;
        if (!ref) return out;
        const auto stream = ref.OpenReadAsync().get();
        if (!stream || stream.Size() == 0 || stream.Size() > 16 * 1024 * 1024) return out; // битая или огромная — без обложки
        const auto decoder = BitmapDecoder::CreateAsync(stream).get();
        BitmapTransform transform;
        // квадрат из середины: у YouTube и браузеров превью 16:9
        const uint32_t w = decoder.PixelWidth(), h = decoder.PixelHeight();
        if (!w || !h) return out;
        const uint32_t side = std::min(w, h);
        const double k = static_cast<double>(kCover) / side;
        transform.ScaledWidth(static_cast<uint32_t>(std::lround(w * k)));
        transform.ScaledHeight(static_cast<uint32_t>(std::lround(h * k)));
        transform.Bounds({ (transform.ScaledWidth() - kCover) / 2, (transform.ScaledHeight() - kCover) / 2, kCover, kCover });
        transform.InterpolationMode(BitmapInterpolationMode::Fant);
        const auto data = decoder.GetPixelDataAsync(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Premultiplied, transform,
                                                    ExifOrientationMode::RespectExifOrientation, ColorManagementMode::DoNotColorManage).get();
        const auto px = data.DetachPixelData();
        if (px.size() != static_cast<size_t>(kCover) * kCover * 4) return out;
        out.assign(px.begin(), px.end());
        return out;
    }

    std::string AppName(const std::wstring& id) {
        // «Spotify.exe», «Yandex.Music_…!App», «MSEdge» → понятное имя
        std::wstring lower = Text::LowerRu(id);
        if (lower.find(L"yandex") != std::wstring::npos || lower.find(L"яндекс") != std::wstring::npos) return "Яндекс Музыка";
        if (lower.find(L"spotify") != std::wstring::npos) return "Spotify";
        if (lower.find(L"edge") != std::wstring::npos) return "Edge";
        if (lower.find(L"chrome") != std::wstring::npos) return "Chrome";
        if (lower.find(L"firefox") != std::wstring::npos) return "Firefox";
        if (lower.find(L"soundcloud") != std::wstring::npos) return "SoundCloud";
        const size_t cut = id.find_first_of(L"_!.");
        return Text::ToUtf8(id.substr(0, cut));
    }

    void Loop() {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        GlobalSystemMediaTransportControlsSessionManager manager{ nullptr };
        for (;;) {
            try {
                if (!manager) manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                MediaNow::Track track;
                if (auto session = manager.GetCurrentSession()) {
                    if (const int action = g_pending.exchange(-1); action >= 0) {
                        if (action == 0) session.TryTogglePlayPauseAsync().get();
                        if (action == 1) session.TrySkipNextAsync().get();
                        if (action == 2) session.TrySkipPreviousAsync().get();
                    }
                    if (const double to = g_seek.exchange(-1.0); to >= 0.0) // 100-нс единицы, как у Windows
                        session.TryChangePlaybackPositionAsync(static_cast<int64_t>(to * 10000000.0)).get();
                    const auto props = session.TryGetMediaPropertiesAsync().get();
                    const auto playback = session.GetPlaybackInfo();
                    const auto timeline = session.GetTimelineProperties();
                    track.present = true;
                    track.playing = playback.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                    track.title = Text::ToUtf8(std::wstring(props.Title()));
                    track.artist = Text::ToUtf8(std::wstring(props.Artist()));
                    track.album = Text::ToUtf8(std::wstring(props.AlbumTitle())); // помогает найти текст точной версии песни
                    track.app = AppName(std::wstring(session.SourceAppUserModelId()));
                    using seconds = std::chrono::duration<double>;
                    track.duration = std::chrono::duration_cast<seconds>(timeline.EndTime() - timeline.StartTime()).count();
                    track.position = std::chrono::duration_cast<seconds>(timeline.Position()).count();
                    if (const auto r = playback.PlaybackRate()) track.rate = std::clamp(r.Value(), 0.25, 4.0);
                    if (track.playing && track.duration > 0) { // позиция обновляется редко — досчитываем сами
                        const auto since = winrt::clock::now() - timeline.LastUpdatedTime();
                        track.position = std::min(track.duration, track.position + std::chrono::duration_cast<seconds>(since).count() * track.rate);
                    }
                    track.sampledAt = GetTickCount64();
                    if (const std::string key = track.title + "|" + track.artist; key != g_coverKey) { // новый трек — новая обложка
                        std::vector<unsigned char> cover;
                        try { cover = ReadCover(props.Thumbnail()); } catch (...) { cover.clear(); }
                        std::lock_guard lock(g_mutex);
                        g_coverKey = key;
                        g_hasTint = !cover.empty() && Dominant(cover, g_tint);
                        g_cover = std::move(cover);
                        ++g_coverGen;
                    }
                } else {
                    g_pending = -1;
                }
                std::lock_guard lock(g_mutex);
                g_track = track;
            } catch (...) {
                manager = nullptr; // служба перезапустилась — подключимся заново
            }
            for (int i = 0; i < 10 && g_pending.load() < 0 && g_seek.load() < 0; ++i) Sleep(100); // кнопка или перемотка — реагируем сразу
        }
    }
}

void MediaNow::Start() { std::thread(Loop).detach(); }

namespace {
    MediaNow::Track g_phone;
    ULONGLONG g_phoneAt = 0;
}
void MediaNow::SetPhone(const Track& track) {
    std::lock_guard lock(g_mutex);
    g_phone = track;
    g_phoneAt = GetTickCount64();
}
MediaNow::Track MediaNow::PhoneSnapshot() {
    std::lock_guard lock(g_mutex);
    if (GetTickCount64() - g_phoneAt > 90000) return {}; // телефон молчит полторы минуты — считаем, что ничего не играет
    Track t = g_phone;
    if (t.playing) t.position += (GetTickCount64() - g_phoneAt) / 1000.0; // позиция идёт, пока телефон не прислал новую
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
