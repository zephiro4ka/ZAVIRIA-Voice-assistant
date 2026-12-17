#include "Notch.h"

#include "AudioDevices.h"

#include "Lyrics.h"

#include "AudioBands.h"
#include "Brain.h"
#include "Downloads.h"
#include "FileGuard.h"
#include "EcoMode.h"
#include "Http.h"
#include "Input.h"
#include "Json.h"
#include "Glyphs.h"
#include "Lang.h"
#include "Log.h"
#include "MediaNow.h"
#include "TrackWave.h"
#include "ModelStore.h"
#include "Platform.h"
#include "../platform/Os.h"
#include "Pc.h"
#include "Settings.h"
#include "Skills.h"
#include "State.h"
#include "TextUtils.h"
#include "ThemeCore.h"
#include "UiHooks.h"
#include "Weather.h"
#include "Watchdog.h"

#ifdef _WIN32
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#else // Linux: GDI+ поверх QPainter, окно — layer-shell (см. qt/linux)
#include "../platform/Desktop.h"
#include "../qt/linux/GdiPlus.h"
#include "../qt/linux/WinShim.h"
#include <QDBusInterface>
#include <QDBusReply>
#include <QImageReader>
#include <filesystem>
#endif

#include <algorithm>
#include <map>
#include <set>
#include <fstream>
#include <cwctype>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

using namespace Gdiplus;

namespace {
    // Окно постоянного размера (запас под «отскок» пружины, «ушки» и свечение), рисуем внутри.
    constexpr float kWinW = 900, kWinH = 270;
    constexpr float kSideIdleW = 50, kSideIdleH = 122; // маленький островок у бокового края: вглубь и вдоль края
    constexpr float kDevW = 30; // значок устройства с зарядом справа в маленьком островке
    constexpr float kIdleW = 172, kIdleH = 36, kWaveW = 26, kPanelW = 440, kPanelH = 134, kLyricsW = 250, kEar = 14, kTabH = 46, kLyricsNarrow = 110, kDlW = 372, kDlDownW = 330, kDlH = 52; // со словами плеер уже на столько — островок меньше
    constexpr int kShelfMax = 8;
    enum class Mode { Hidden, Idle, Toast, Download, Panel, Listening, Thinking, Speaking };
    enum Page { kMusic, kShelf, kWeather, kTimers, kStopwatch, kPomodoro, kWater, kDownloads, kPageCount, kConfig = kPageCount };
    enum HitId {
        kNone = 0, kPrev = 1, kPlay, kNext, kArrowL = 10, kArrowR, kClear = 20, kSwStart = 30, kSwLap, kSwReset,
        kPomoStart = 40, kPomoReset, kDrink = 45, kPomoMin = 50, kPomoMinus = 54, kPomoPlus, kUndo, kBell, kTimerX = 60, kTimerAdd = 70, kTimerPause, kItem = 100, kRemove = 200, kTab = 300, kGear = 400, kLyrics, kTabStrip = 410,
        kChip = 500, kSeek = 700, kDlOpen = 600, kDlFolder, kDlDelete, kDlRow = 610, kDlRowFolder = 620, kDlRowDelete = 630, kVoice = 1000, kVolume = 1100, kLyrPaste = 1200, kLyrFull = 1210, kLike = 1220, kDislike = 1221, kLyrLine0 = 5000, kLyrLineEnd = 9000
    };

    float g_scale = 1.1f; // размер островка: обычный 1.1 (03.12 — крупнее, его просьба), [overlay] notch_scale в %
    float S(float v) { return v * Theme::dpi * g_scale; }
    float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
    float Ease(float t) { t = Clamp01(t); return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); } // мягкий старт и мягкая остановка
    std::wstring Tw(const char* ru) { return Text::ToWide(Lang::IsEnglish() ? Lang::Tr(ru) : ru); }
    bool Opt(const char* key, const char* def = "1") { return Config::Value("overlay", key, def) == "1"; }

    // К какому краю прилип островок (0 верх, 1 низ, 2 лево, 3 право) и где вдоль края (0…1, 0.5 — середина).
    // Всё содержимое рисуется как у верхнего края; форма и место окна подстраиваются под край
    int g_edge = 0;
    float g_along = 0.5f;
    float g_offY = 0;      // сдвиг островка вниз внутри окна (низ и бока) — для попаданий мышью
    bool Side() { return g_edge >= 2; }
    bool g_float = false;  // островок отделён от края: парит с зазором, все углы круглые
    int g_autoHide = 0, g_hideSec = 5; // автоскрытие: 0 нет, 1 когда перекрыт другим окном, 2 через g_hideSec без дела
    float Gap() { return g_float ? S(10) : 0.0f; }
    // раскладка — прямо в маленьком островке (03.12 его просьба: без всплывашки, островок не меняется)
    constexpr float kLayW = 26;
    std::wstring g_layIso;          // «RU», «EN»; пусто — не показываем
    ULONGLONG g_layChangedAt = 0;   // когда сменилась — короткая вспышка значка
    int g_eyeShape = 0;    // форма глазок: 0 овалы, 1 сердечки, 2 звёздочки, 3 стрелочки, 4 плюсики, 5 искры, 6 «><»
    // «настроение» глазок (её просьба — живее): в особые моменты форма меняется сама на пару секунд —
    // новая песня → сердечки, готова загрузка → звёздочки, всплывашка → плюсики, Ави думает → искры
    int g_moodShape = -1;
    ULONGLONG g_moodUntil = 0;
    void Mood(int shape, ULONGLONG ms) { g_moodShape = shape; g_moodUntil = GetTickCount64() + ms; }

    std::mutex g_dumpMutex;
    std::string g_dumpFolder;

    // Пружина: k — жёсткость, zeta < 1 даёт лёгкий отскок, как у Dynamic Island.
    // Жёсткость и затухание запоминаются в момент новой цели (Aim) и не меняются на ходу — иначе на перелёте
    // ускорение скачет и островок дёргается.
    struct Spring {
        float x = 0, v = 0, to = 0, k = 120.0f, zeta = 1.0f, aimed = -1e9f;
        void Aim(float target, float kk, float z) {
            if (std::fabs(target - aimed) > 0.5f) { aimed = target; k = kk; zeta = z; }
            to = target;
        }
        void Step(float dt) {
            const float c = 2.0f * std::sqrt(k) * zeta;
            v += (k * (to - x) - c * v) * dt;
            x += v * dt;
        }
        bool Settled() const { return std::fabs(to - x) < 0.25f && std::fabs(v) < 0.25f; }
    };

#ifdef _WIN32
    struct Surface {
        HWND hwnd = nullptr;
        int width = 0, height = 0;
        HDC dc = nullptr;
        HBITMAP bitmap = nullptr;
        void* bits = nullptr;
        void Resize(int w, int h) {
            if (w == width && h == height && bits) return;
            if (bitmap) DeleteObject(bitmap);
            if (!dc) dc = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
            bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            SelectObject(dc, bitmap);
            width = w;
            height = h;
        }
        ~Surface() {
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
        }
        void Present(int x, int y) const { // попиксельная альфа: прозрачные места мышь проходит насквозь
            POINT source{ 0, 0 }, target{ x, y };
            SIZE size{ width, height };
            BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hwnd, nullptr, &target, &size, dc, &source, 0, &blend, ULW_ALPHA);
        }
    };
#else
    struct Surface {
        HWND hwnd = nullptr;
        int width = 0, height = 0;
        std::vector<uint32_t> buffer;
        void* bits = nullptr;
        void Resize(int w, int h) {
            if (w == width && h == height && bits) return;
            buffer.assign(static_cast<size_t>(w) * h, 0);
            bits = buffer.data();
            width = w;
            height = h;
        }
        void Present(int x, int y) const { ShimPresent(hwnd, bits, width, height, x, y); }
    };
#endif

    // Перо с круглыми концами
    struct RPen : Pen {
        RPen(const Color& c, REAL w) : Pen(c, w) { SetStartCap(LineCapRound); SetEndCap(LineCapRound); SetLineJoin(LineJoinRound); }
        RPen(const Brush* b, REAL w) : Pen(b, w) { SetStartCap(LineCapRound); SetEndCap(LineCapRound); SetLineJoin(LineJoinRound); }
    };

    // ---------------------------------------------------------------- всплывашки (раскладка, помодоро, вода, зарядка)
    enum ToastIcon { kIconLayout, kIconTomato, kIconDrop, kIconPower, kIconShelf, kIconSpeaker, kIconHeadphones, kIconHeadset, kIconDisplay, kIconUsb };
    struct Toast { std::wstring text, badge; int icon = 0; ULONGLONG until = 0; std::wstring sub; bool bluetooth = false; } g_toast; // sub — вторая строка
    std::wstring g_flash;          // то же, но когда панель открыта — строкой в шапке
    ULONGLONG g_flashUntil = 0;
    bool g_panelOpen = false;
    std::atomic<bool> g_mouseMode{ false }, g_mouseModeDirty{ false };

    void ShowToast(const std::wstring& text, int icon, const std::wstring& badge = L"", ULONGLONG ms = 1800) {
        Mood(4, ms + 600); // всплывашка — глазки-плюсики
        if (g_panelOpen) { g_flash = text; g_flashUntil = GetTickCount64() + ms; return; }
        g_toast = { text, badge, icon, GetTickCount64() + ms };
    }
    void Flash(const char* ru) { g_flash = Tw(ru); g_flashUntil = GetTickCount64() + 1400; }

    // Подключили наушники / сменился выход звука: «AirPods Pro» + «по Bluetooth · звук здесь · Spotify»
    void DeviceToast(const AudioDevices::Event& e) {
        using K = AudioDevices::Kind;
        const int icon = e.kind == K::Headphones ? kIconHeadphones : e.kind == K::Headset ? kIconHeadset : e.kind == K::Display ? kIconDisplay
                       : e.kind == K::Usb ? kIconUsb : kIconSpeaker;
        std::wstring sub;
        if (e.connected) sub = Tw(e.bluetooth ? "подключено по Bluetooth" : "подключено");
        if (e.isDefault) {
            if (!sub.empty()) sub += L"  \u00B7  ";
            sub += Tw(e.connected ? "звук здесь" : "звук теперь здесь");
            const MediaNow::Track t = MediaNow::Snapshot();
            if (t.present && t.playing && !t.app.empty()) sub += L"  \u00B7  " + Text::ToWide(t.app);
        }
        Mood(4, 3600);
        if (g_panelOpen) { g_flash = e.name + L" \u2014 " + sub; g_flashUntil = GetTickCount64() + 3000; return; }
        g_toast = { e.name, L"", icon, GetTickCount64() + 3000, sub, e.bluetooth };
    }

    // ---------------------------------------------------------------- загрузки (папка «Загрузки» + модели самой ZAVIRIA)
    struct DlState {
        Downloads::Item item;              // что показывает всплывашка
        bool any = false;
        int more = 0;                      // сколько ещё качается кроме показанной
        std::vector<Downloads::Item> active;
        std::vector<Downloads::Recent> latest;
        FileGuard::Verdict verdict = FileGuard::Verdict::None; // что сказал Защитник о файле во всплывашке
        bool gone = false;                 // опасный файл Защитник уже убрал
        uint64_t verdictId = 0;
        ULONGLONG verdictAt = 0;           // когда пришёл ответ — всплывашку держим ещё немного
        std::wstring confirm;              // «Удалить» нажали один раз: второе нажатие в течение 3 с удаляет
        ULONGLONG confirmUntil = 0;
        bool Confirming(const std::wstring& p) const { return !p.empty() && GetTickCount64() < confirmUntil && _wcsicmp(confirm.c_str(), p.c_str()) == 0; }
        // первое нажатие — переспрашиваем прямо на кнопке, второе — можно удалять
        bool ArmDelete(const std::wstring& p) {
            if (Confirming(p)) { confirm.clear(); return true; }
            confirm = p;
            confirmUntil = GetTickCount64() + 3000;
            return false;
        }
    } g_dl;

    std::wstring SizeText(uint64_t b) {
        wchar_t t[48];
        const bool en = Lang::IsEnglish();
        auto num = [&](double v, const char* unit, int digits) {
            swprintf(t, 48, L"%.*f %ls", digits, v, Tw(unit).c_str());
            if (!en) for (wchar_t* c = t; *c; ++c) if (*c == L'.') *c = L',';
            return std::wstring(t);
        };
        if (b < 1024) return num(static_cast<double>(b), "Б", 0);
        if (b < 1024 * 1024) return num(b / 1024.0, "КБ", 0);
        if (b < 1024ull * 1024 * 1024) { const double m = b / 1048576.0; return num(m, "МБ", m < 100 ? 1 : 0); }
        return num(b / 1073741824.0, "ГБ", 2);
    }
    std::wstring DlName(const Downloads::Item& i) { return i.name.empty() ? Tw("Загрузка…") : i.name; }
    std::wstring DlLine(const Downloads::Item& i) { // «12,4 МБ из 48,0 МБ · 3,2 МБ/с» или «12,4 МБ · …»
        std::wstring s = i.total ? SizeText(i.bytes) + L" " + Tw("из") + L" " + SizeText(i.total) : SizeText(i.bytes);
        if (i.speed > 1) s += L" · " + SizeText(static_cast<uint64_t>(i.speed)) + Tw("/с");
        if (i.speed > 1 && i.total > i.bytes) { // сколько ещё ждать
            const long long left = static_cast<long long>(std::ceil(static_cast<double>(i.total - i.bytes) / i.speed));
            const std::wstring n = left < 60 ? std::to_wstring(left) : std::to_wstring((left + 59) / 60);
            if (Lang::IsEnglish()) s += L" · " + n + (left < 60 ? L" s left" : L" min left");
            else s += L" · ещё " + n + (left < 60 ? L" с" : L" мин");
        }
        return s;
    }
    void ShowInFolder(const std::wstring& path) {
#ifdef _WIN32
        if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(path.c_str())) { SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0); ILFree(pidl); }
        else ShellExecuteW(nullptr, L"open", Downloads::Folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else // файловый менеджер с выделенным файлом (Dolphin понимает FileManager1), иначе — просто папка
        QDBusInterface fm(QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"), QStringLiteral("org.freedesktop.FileManager1"));
        const QDBusMessage r = fm.call(QStringLiteral("ShowItems"), QStringList{ QUrl::fromLocalFile(QString::fromStdWString(path)).toString() }, QString());
        if (r.type() == QDBusMessage::ErrorMessage) Desktop::Open(Downloads::Folder());
#endif
    }
    void DeleteDownload(const std::wstring& path) {
        if (FileGuard::Recycle(path)) {
            g_dl.latest.erase(std::remove_if(g_dl.latest.begin(), g_dl.latest.end(),
                [&](const Downloads::Recent& r) { return _wcsicmp(r.path.c_str(), path.c_str()) == 0; }), g_dl.latest.end());
            ShowToast(Tw("Файл в корзине"), kIconShelf);
        } else ShowToast(Tw("Не получилось удалить: файл занят"), kIconShelf, L"", 2400);
    }

    // ---------------------------------------------------------------- полка
    struct Thumb { std::vector<uint32_t> px; std::unique_ptr<Bitmap> bmp; };
    struct ShelfItem {
        std::wstring path, name;
        std::unique_ptr<Thumb> thumb;
        bool tried = false;
    };
    std::vector<ShelfItem> g_shelf;

    void SaveShelf() {
        std::wstring all;
        for (const auto& it : g_shelf) { if (!all.empty()) all += L'|'; all += it.path; }
        Config::SetValue("overlay", "shelf", Text::ToUtf8(all));
    }

    void AddToShelf(const std::wstring& path) {
        if (path.empty()) return;
        for (const auto& it : g_shelf) if (_wcsicmp(it.path.c_str(), path.c_str()) == 0) return;
        if (static_cast<int>(g_shelf.size()) >= kShelfMax) { g_shelf.erase(g_shelf.begin()); Flash("Полка полна — убрала самый старый файл"); }
        ShelfItem item;
        item.path = path;
        const size_t slash = path.find_last_of(L"\\/");
        item.name = slash == std::wstring::npos ? path : path.substr(slash + 1);
        g_shelf.push_back(std::move(item));
    }

    // «Удаление»: брошенное в островок удаляется насовсем, мимо корзины. Корень диска, папки Windows и профиля не трогаем
#ifdef _WIN32
    void DeleteForever(std::vector<std::wstring> paths) {
        wchar_t windows[MAX_PATH] = {}, profile[MAX_PATH] = {};
        GetWindowsDirectoryW(windows, MAX_PATH);
        GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
        int done = 0, refused = 0;
        for (const auto& p : paths) {
            std::wstring lower = Text::LowerRu(p);
            while (!lower.empty() && (lower.back() == L'\\' || lower.back() == L'/')) lower.pop_back();
            const bool root = lower.size() <= 2, system = lower == Text::LowerRu(windows) || lower == Text::LowerRu(profile) || lower.find(Text::LowerRu(windows) + L"\\") == 0;
            if (root || system) { ++refused; continue; }
            std::wstring from = p;
            from.push_back(L'\0'); // двойной ноль в конце — так хочет SHFileOperation
            SHFILEOPSTRUCTW op{};
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            op.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI; // без FOF_ALLOWUNDO — не в корзину
            if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) ++done;
        }
        if (done) Flash(("Удалено навсегда: " + std::to_string(done)).c_str());
        else if (refused) Flash("Это удалять нельзя — системная папка");
        else Flash("Не получилось удалить — файл занят?");
    }
#else
    void DeleteForever(std::vector<std::wstring> paths) {
        namespace fs = std::filesystem;
        const char* home = std::getenv("HOME");
        const std::wstring profile = home ? Os::FromUtf8(home) : L"";
        int done = 0, refused = 0;
        for (const auto& p : paths) {
            std::wstring clean = p;
            while (clean.size() > 1 && clean.back() == L'/') clean.pop_back();
            // корень, домашнюю папку и системные папки не трогаем
            const bool system = clean.size() <= 1 || clean == profile || (clean.find(L'/', 1) == std::wstring::npos && clean.rfind(L"/home", 0) != 0)
                             || clean.rfind(L"/usr", 0) == 0 || clean.rfind(L"/etc", 0) == 0 || clean.rfind(L"/boot", 0) == 0;
            if (system) { ++refused; continue; }
            std::error_code ec;
            if (fs::remove_all(Os::FsPath(clean), ec) > 0 && !ec) ++done;
        }
        if (done) Flash(("Удалено навсегда: " + std::to_string(done)).c_str());
        else if (refused) Flash("Это удалять нельзя — системная папка");
        else Flash("Не получилось удалить — файл занят?");
    }
#endif

    void LoadShelf() {
        const std::wstring all = Text::ToWide(Config::Value("overlay", "shelf", ""));
        size_t from = 0;
        while (from <= all.size()) {
            const size_t bar = all.find(L'|', from);
            const std::wstring p = all.substr(from, bar == std::wstring::npos ? std::wstring::npos : bar - from);
            if (!p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) AddToShelf(p);
            if (bar == std::wstring::npos) break;
            from = bar + 1;
        }
    }

#ifdef _WIN32
    // Значок или миниатюра файла — как в проводнике
    std::unique_ptr<Thumb> LoadThumb(const std::wstring& path, int size) {
        IShellItemImageFactory* factory = nullptr;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&factory)))) return nullptr;
        HBITMAP hb = nullptr;
        const HRESULT hr = factory->GetImage(SIZE{ size, size }, SIIGBF_BIGGERSIZEOK, &hb);
        factory->Release();
        if (FAILED(hr) || !hb) return nullptr;
        BITMAP bm{};
        GetObjectW(hb, sizeof(bm), &bm);
        const int w = bm.bmWidth, h = std::abs(bm.bmHeight);
        if (w <= 0 || h <= 0) { DeleteObject(hb); return nullptr; }
        auto t = std::make_unique<Thumb>();
        t->px.resize(static_cast<size_t>(w) * h);
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB };
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, hb, 0, h, t->px.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        DeleteObject(hb);
        if (std::none_of(t->px.begin(), t->px.end(), [](uint32_t p) { return (p >> 24) != 0; }))
            for (auto& p : t->px) p |= 0xFF000000; // у фото альфы нет — считаем непрозрачным
        t->bmp = std::make_unique<Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(t->px.data()));
        return t;
    }

    IDataObject* FileData(const std::wstring& path) {
        IShellItem* item = nullptr;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) return nullptr;
        IDataObject* data = nullptr;
        item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
        item->Release();
        return data;
    }
#else
    // Миниатюра картинки; у остальных файлов — значок по умолчанию (рисует сама полка)
    std::unique_ptr<Thumb> LoadThumb(const std::wstring& path, int size) {
        QImageReader reader(QString::fromStdWString(path));
        reader.setAutoTransform(true);
        if (!reader.canRead()) return nullptr;
        const QSize full = reader.size();
        if (full.isValid() && (full.width() > 20000 || full.height() > 20000)) return nullptr;
        if (full.isValid()) reader.setScaledSize(full.scaled(size, size, Qt::KeepAspectRatio));
        const QImage img = reader.read().convertToFormat(QImage::Format_ARGB32_Premultiplied);
        if (img.isNull()) return nullptr;
        auto t = std::make_unique<Thumb>();
        const int w = img.width(), h = img.height();
        t->px.resize(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; ++y) std::memcpy(&t->px[static_cast<size_t>(y) * w], img.constScanLine(y), static_cast<size_t>(w) * 4);
        t->bmp = std::make_unique<Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE*>(t->px.data()));
        return t;
    }
#endif

    // ---------------------------------------------------------------- страницы
    std::array<bool, kPageCount> g_pageOn = [] { std::array<bool, kPageCount> a{}; a.fill(true); return a; }(); // какие модули включены
    std::atomic<bool> g_dragOver{ false };
    int g_page = kMusic, g_pageDir = 1;
    float g_pageT = 1;
    bool g_lyricsOpen = false, g_optLyrics = false;
    bool g_lyrFull = false;                        // весь текст песни списком (щелчок по строке слов)
    float g_lyrFullT = 0, g_lyrFullShown = 0;      // раскрытие списка; какая строка списка по центру (плавно)
    float g_lyrFullOff = 0;                        // куда докрутили колесом; через 4 с список сам возвращается к звучащей
    unsigned long long g_lyrFullTouch = 0;
    float g_lyrT = 0; // 0…1: слова открываются — медиа плавно сжимается, колонка слов растёт

    // Раскрытый островок (его рисунок): три блока в одну строку — текст песни, медиа, док (громкость и вкладки).
    // Порядок блоков — [overlay] notch_blocks («lyrics,media,dock»), меняется в настройках. Не музыка — вместо медиа страница вкладки.
    // 03.12 (его макет): громкость СЛЕВА, медиа В ЦЕНТРЕ, слова рядом с медиа, вкладки узкой колонкой СПРАВА
    enum Block { kBlkLyrics, kBlkMedia, kBlkDock, kBlkVolume };
    constexpr std::array<int, 4> kDefaultOrder = { kBlkVolume, kBlkMedia, kBlkLyrics, kBlkDock };
    std::array<int, 4> g_order = kDefaultOrder;
    // его просьба 28.11: компактнее и без скачков — у всех вкладок одна ширина (kPageW = kMediaW), высота постоянная, док — столбиком
    constexpr float kPad2 = 14, kSepW = 17, kGapW = 12, kLyrW = 236, kMediaSmallW = 172, kMediaW = 268, kPageW = kMediaW, kDockW = 26, kVolW = 22, kPanel2H = 100;
    constexpr float kCutW = 480, kCutH = 138, kCutLyrH = 40, kCutLyrFullH = 196; // «вырез» (его выбор 12.12): все вкладки дока; у музыки со строкой песни — выше на kCutLyrH
    bool CutPage(int page) { return page == kMusic || page == kDownloads || page == kShelf || page == kStopwatch || page == kTimers; }
    bool Soft(int b) { return b == kBlkVolume || b == kBlkDock; } // у громкости и вкладок нет черты-разделителя — просто воздух
    void ParseOrder(const std::string& v) {
        std::array<int, 4> o{};
        int n = 0;
        size_t p = 0;
        while (p <= v.size() && n < 4) {
            const size_t e = std::min(v.find(',', p), v.size());
            const std::string t = v.substr(p, e - p);
            const int b = t == "lyrics" ? kBlkLyrics : t == "media" ? kBlkMedia : t == "dock" ? kBlkDock : t == "volume" ? kBlkVolume : -1;
            if (b >= 0 && std::find(o.begin(), o.begin() + n, b) == o.begin() + n) o[n++] = b;
            p = e + 1;
        }
        if (n == 4) g_order = o; else g_order = kDefaultOrder; // испорчено — по умолчанию
    }
    float BlockW(int b, int page) {
        const bool music = page == kMusic;
        const float e = music ? g_lyrT * g_lyrT * (3 - 2 * g_lyrT) : 0.0f;
        return b == kBlkLyrics ? kLyrW * e : b == kBlkMedia ? (music ? kMediaW + (kMediaSmallW - kMediaW) * e : kPageW) : b == kBlkVolume ? kVolW : kDockW;
    }
    float JoinW(int a, int b) { return Soft(a) || Soft(b) ? kGapW : kSepW; }
    float PanelWFor(int page) {
        if (CutPage(page)) return kCutW; // вкладки дока — общая рамка «выреза», порядок блоков на них не влияет
        float w = kPad2 * 2;
        int prev = -1;
        for (int b : g_order) { const float bw = BlockW(b, page); if (bw <= 0) continue; if (prev >= 0) w += JoinW(prev, b); prev = b; w += bw; }
        return w;
    }

    // обложка и её цвет (для подкраски островка); энергия трека — насколько он плотный и громкий (0 — тихий, грустный)
    struct Cover { std::vector<unsigned char> px; std::unique_ptr<Bitmap> bmp; unsigned gen = ~0u; float tint[3] = { 0, 0, 0 }; bool hasTint = false; } g_cover;
    float g_energy = 0.5f, g_tintShown = 0;
    void UpdateCover() {
        if (MediaNow::CoverGeneration() == g_cover.gen) return;
        int size = 0;
        g_cover.bmp.reset();
        if (MediaNow::Cover(g_cover.px, size, g_cover.gen) && size > 0)
            g_cover.bmp = std::make_unique<Bitmap>(size, size, size * 4, PixelFormat32bppPARGB, g_cover.px.data());
        g_cover.hasTint = MediaNow::CoverTint(g_cover.tint);
    }
    // громкость: системная, опрашиваем не чаще 3 раз в секунду; пока тянут ползунок — не перебиваем
    float g_volume = -1;
    ULONGLONG g_volumeAt = 0;
    REAL g_volY0 = 0, g_volY1 = 0;
    void PollVolume(bool dragging) {
        if (dragging || GetTickCount64() - g_volumeAt < 300) return;
        g_volumeAt = GetTickCount64();
        if (const auto v = Pc::Volume()) g_volume = *v / 100.0f;
    }
    void SetVolumeAt(REAL y) {
        if (g_volY1 <= g_volY0) return;
        g_volume = Clamp01((g_volY1 - y) / (g_volY1 - g_volY0));
        static ULONGLONG s_at = 0;
        if (GetTickCount64() - s_at < 30) return; // не чаще 30 раз в секунду — звук меняется плавно, без нагрузки
        s_at = GetTickCount64();
        Pc::SetVolume(static_cast<int>(std::lround(g_volume * 100)));
        g_volumeAt = GetTickCount64();
    }

    bool AnyPage() { return std::any_of(g_pageOn.begin(), g_pageOn.end(), [](bool b) { return b; }); }
    // вкладки сверху вниз — как в доке: музыка, загрузки, удаление, секундомер (его просьба 28.11); по краям не зацикливаемся
    constexpr int kDockOrder[] = { kMusic, kDownloads, kShelf, kStopwatch, kTimers }; // таймер — только пока он идёт
    constexpr int kDockCount = 5;
    int DockIndex(int page) { for (int i = 0; i < kDockCount; ++i) if (kDockOrder[i] == page) return i; return -1; }
    int StepPage(int from, int dir) {
        int i = DockIndex(from);
        if (i < 0) return kMusic;
        for (i += dir; i >= 0 && i < kDockCount; i += dir) if (g_pageOn[kDockOrder[i]]) return kDockOrder[i];
        return from;
    }
    void Go(int page, int dir) { if (page == g_page) return; g_pageDir = dir; g_page = page; g_pageT = 0; }
    void Turn(int dir) { Go(StepPage(g_page, dir), dir); }
    void SetPage(int page) {
        if (page < 0 || page > kConfig || (page < kPageCount && !g_pageOn[page])) return;
        Go(page, DockIndex(page) > DockIndex(g_page) ? 1 : -1);
    }

#ifdef _WIN32
    struct DropTarget : IDropTarget {
        bool ok = false;
        HRESULT __stdcall QueryInterface(REFIID id, void** out) override {
            if (id == IID_IUnknown || id == IID_IDropTarget) { *out = static_cast<IDropTarget*>(this); return S_OK; }
            *out = nullptr;
            return E_NOINTERFACE;
        }
        ULONG __stdcall AddRef() override { return 1; }  // живёт всё время работы программы
        ULONG __stdcall Release() override { return 1; }
        static FORMATETC Format() { return { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL }; }
        HRESULT __stdcall DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
            FORMATETC f = Format();
            ok = g_pageOn[kShelf] && data && data->QueryGetData(&f) == S_OK;
            g_dragOver = ok;
            if (ok) SetPage(kShelf);
            *effect = ok ? DROPEFFECT_COPY : DROPEFFECT_NONE;
            return S_OK;
        }
        HRESULT __stdcall DragOver(DWORD, POINTL, DWORD* effect) override { *effect = ok ? DROPEFFECT_COPY : DROPEFFECT_NONE; return S_OK; }
        HRESULT __stdcall DragLeave() override { g_dragOver = false; return S_OK; }
        HRESULT __stdcall Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
            g_dragOver = false;
            *effect = DROPEFFECT_NONE;
            FORMATETC f = Format();
            STGMEDIUM m{};
            if (!ok || FAILED(data->GetData(&f, &m))) return S_OK;
            std::vector<std::wstring> dropped;
            if (auto drop = static_cast<HDROP>(GlobalLock(m.hGlobal))) {
                const UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
                for (UINT i = 0; i < n; ++i) {
                    const UINT len = DragQueryFileW(drop, i, nullptr, 0);
                    std::wstring p(len, L'\0');
                    DragQueryFileW(drop, i, p.data(), len + 1);
                    if (!p.empty() && p.back() == L'\0') p.pop_back();
                    dropped.push_back(p);
                }
                GlobalUnlock(m.hGlobal);
            }
            ReleaseStgMedium(&m);
            if (!dropped.empty()) std::thread(DeleteForever, dropped).detach();
            *effect = DROPEFFECT_MOVE; // файл уходит насовсем
            return S_OK;
        }
    } g_drop;
#endif

    // ---------------------------------------------------------------- секундомер, помодоро, вода
    struct Stopwatch {
        bool running = false;
        ULONGLONG since = 0, total = 0;
        std::vector<ULONGLONG> laps;
        ULONGLONG Elapsed() const { return total + (running ? GetTickCount64() - since : 0); }
    } g_sw;

    struct Pomodoro {
        int phase = 0, session = 1; // 0 фокус, 1 короткий перерыв, 2 длинный
        bool running = false;
        ULONGLONG end = 0, left = 25 * 60000ull;
        bool synced = false; // длину из настроек берём при первом показе (не при запуске программы — настройки ещё не прочитаны)
        // длина фокуса — на выбор (её просьба): 15 / 30 / 60 или своя, шагом 5 минут; [overlay] pomo_min
        static int FocusMinutes() { return std::clamp(std::atoi(Config::Value("overlay", "pomo_min", "25").c_str()), 5, 180); }
        static ULONGLONG Len(int phase) { return static_cast<ULONGLONG>(phase == 0 ? FocusMinutes() : phase == 1 ? 5 : 15) * 60000ull; }
        ULONGLONG Left() const { const ULONGLONG now = GetTickCount64(); return running ? (end > now ? end - now : 0) : left; }
        void Toggle() {
            if (running) { left = Left(); running = false; }
            else { end = GetTickCount64() + left; running = true; }
        }
        void Reset() { *this = {}; left = Len(0); synced = true; }
        void Tick() { // фаза кончилась — следующая начинается сама
            if (!running || Left() > 0) return;
            if (phase == 0) phase = session < 4 ? 1 : 2;
            else { session = phase == 2 ? 1 : session + 1; phase = 0; }
            left = Len(phase);
            end = GetTickCount64() + left;
            if (phase == 0) {
                wchar_t b[96];
                swprintf(b, 96, L"%ls · %d %ls 4", Tw("Снова фокус").c_str(), session, Tw("из").c_str());
                ShowToast(b, kIconTomato, L"", 3000);
            } else ShowToast(Tw(phase == 1 ? "Перерыв 5 минут — отдохни" : "Длинный перерыв 15 минут"), kIconTomato, L"", 3000);
        }
    } g_pomo;

    struct Water {
        int day = 0, ml = 0, goal = 1500, cups = 0;
        bool bell = true;
        ULONGLONG next = 0; // когда напомнить
        static int Today() { SYSTEMTIME t{}; GetLocalTime(&t); return t.wYear * 10000 + t.wMonth * 100 + t.wDay; }
        void Load() {
            day = std::atoi(Config::Value("overlay", "water_day", "0").c_str());
            ml = std::atoi(Config::Value("overlay", "water_ml", "0").c_str());
            goal = std::clamp(std::atoi(Config::Value("overlay", "water_goal", "1500").c_str()), 500, 5000);
            bell = Opt("water_bell");
            if (day != Today()) { day = Today(); ml = 0; }
            cups = ml / 250;
            next = GetTickCount64() + 60 * 60000ull;
        }
        void Save() const {
            Config::SetValue("overlay", "water_day", std::to_string(day));
            Config::SetValue("overlay", "water_ml", std::to_string(ml));
        }
        void Drink(int delta) {
            if (day != Today()) { day = Today(); ml = 0; }
            ml = std::max(0, ml + delta);
            cups = ml / 250;
            next = GetTickCount64() + 60 * 60000ull;
            Save();
        }
        void Tick() {
            if (!bell || !g_pageOn[kWater] || GetTickCount64() < next) return;
            next = GetTickCount64() + 60 * 60000ull;
            SYSTEMTIME t{};
            GetLocalTime(&t);
            if (t.wHour >= 9 && t.wHour < 22 && ml < goal) ShowToast(Tw("Пора выпить воды"), kIconDrop, L"", 3500); // ночью не будим
        }
    } g_water;

    // ---------------------------------------------------------------- текст песни (только если включено)
    // Поиск — Lyrics.cpp: песня сверяется с каталогами (Deezer, iTunes, MusicBrainz), текст — LRCLIB, NetEase, lyrics.ovh; кэш на диске
    using LyricLine = Lyrics::Line;
    struct LyricsState {
        std::mutex mutex;
        std::string key;            // «название|исполнитель» как пришло от плеера
        int state = 0;              // 0 нет, 1 ищу, 2 есть синхронный, 3 только простой текст, 4 не нашлось
        bool offline = false;       // не нашли, потому что нет сети
        bool approx = false;        // время строк прикинуто по простому тексту (у источника его не было)
        std::vector<LyricLine> lines;
        std::string preTitle, preArtist; // заготовка следующей песни из очереди плеера
    } g_lyrics;

    // Оценки песен: ♥ — нравится, ✕ — не нравится (сразу дальше, и в следующий раз пропускается сама).
    // Плееры не дают общего способа лайкнуть, поэтому список свой: music_votes.txt в папке данных, строка «L|D<TAB>ключ песни»
    struct Votes {
        std::mutex mutex;
        bool loaded = false;
        std::map<std::string, char> map;
        std::filesystem::path File() { return Os::FsPath(Text::DataDirectory()) / "music_votes.txt"; }
        void Load() {
            if (loaded) return;
            loaded = true;
            std::ifstream in(File(), std::ios::binary);
            std::string line;
            while (std::getline(in, line))
                if (line.size() > 2 && (line[0] == 'L' || line[0] == 'D') && line[1] == '\t') map[line.substr(2)] = line[0];
        }
        void Save() {
            std::error_code ec;
            std::filesystem::create_directories(File().parent_path(), ec);
            const std::filesystem::path tmp = File().wstring() + L".tmp";
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                for (const auto& [k, v] : map) out << v << '\t' << k << '\n';
                if (!out) return;
            }
            std::filesystem::rename(tmp, File(), ec);
        }
        char Get(const std::string& key) { std::lock_guard l(mutex); Load(); const auto it = map.find(key); return it == map.end() ? 0 : it->second; }
        char Toggle(const std::string& key, char v) { // повторное нажатие снимает оценку
            std::lock_guard l(mutex);
            Load();
            char& cur = map[key];
            cur = cur == v ? 0 : v;
            const char now = cur;
            if (!now) map.erase(key);
            Save();
            return now;
        }
    } g_votes;
    std::string SongKey(const MediaNow::Track& t) { return t.title.empty() ? std::string() : Lyrics::Key(t.title, t.artist); }

    // Простой текст без времени: строки раскладываются по песне — по слогам, пустая строка — пауза между куплетами,
    // вступление и концовка без слов. Так текст идёт и в свёрнутом островке, и с подсветкой, пусть и примерно
    void EstimateTimes(std::vector<LyricLine>& L, double length) {
        if (L.empty() || length < 20) return;
        const double intro = std::min(12.0, length * 0.07), outro = std::min(10.0, length * 0.06), span = length - intro - outro;
        std::vector<double> w(L.size());
        double total = 0;
        for (size_t i = 0; i < L.size(); ++i) {
            int syl = 0;
            for (const wchar_t c : L[i].text) syl += std::wstring(L"аеёиоуыэюяaeiouyАЕЁИОУЫЭЮЯAEIOUY").find(c) != std::wstring::npos;
            w[i] = L[i].text.empty() ? 2.5 : 1.2 + std::max(2, syl) * 0.3;
            total += w[i];
        }
        double t = intro;
        for (size_t i = 0; i < L.size(); ++i) { L[i].at = t; L[i].words.clear(); t += span * w[i] / total; }
    }

    // Принять найденный текст (под замком g_lyrics.mutex)
    void TakeLyrics(Lyrics::Result&& r, double length) {
        g_lyrics.lines = std::move(r.lines);
        g_lyrics.approx = r.state == Lyrics::State::Plain && length >= 20 && !g_lyrics.lines.empty();
        if (g_lyrics.approx) EstimateTimes(g_lyrics.lines, length);
        g_lyrics.state = r.state == Lyrics::State::Synced || g_lyrics.approx ? 2 : r.state == Lyrics::State::Plain ? 3 : 4;
        g_lyrics.offline = r.offline;
    }

    void FetchLyrics(const MediaNow::Track& t) {
        const std::string key = t.title + "|" + t.artist;
        {
            std::lock_guard lock(g_lyrics.mutex);
            if (g_lyrics.key == key) return;
            g_lyrics.key = key;
            g_lyrics.state = 1;
            g_lyrics.offline = false;
            g_lyrics.lines.clear();
            g_lyrics.approx = false;
            if (!g_lyrics.preTitle.empty()) { // заготовка не пригодилась (перескочили на другую песню) — стираем, место не занимаем
                if (g_lyrics.preTitle + "|" + g_lyrics.preArtist != key) {
                    std::thread([t = g_lyrics.preTitle, a = g_lyrics.preArtist] { Lyrics::Forget(t, a); }).detach();
                }
                g_lyrics.preTitle.clear();
                g_lyrics.preArtist.clear();
            }
        }
        std::thread([key, title = t.title, artist = t.artist, album = t.album, length = t.duration,
                     nTitle = t.nextTitle, nArtist = t.nextArtist, nAlbum = t.nextAlbum, nLength = t.nextDuration]() mutable {
            // плеер шлёт название раньше длины: сразу после смены трека длина бывает ещё от прошлого — и сверка песню отвергает
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            if (const MediaNow::Track now = MediaNow::Snapshot(); now.title + "|" + now.artist == key) { length = now.duration; album = now.album; }
            else { std::lock_guard lock(g_lyrics.mutex); if (g_lyrics.key != key) return; } // трек уже сменился — искать незачем
            Lyrics::Result r = Lyrics::Find(title, artist, album, length);
            {
                std::lock_guard lock(g_lyrics.mutex);
                if (g_lyrics.key != key) return; // пока искали, трек сменился
                TakeLyrics(std::move(r), length);
            }
            // пока звучит эта — тихо готовим следующую из очереди (если плеер её показывает и её ещё нет в кэше)
            if (nTitle.empty() || nTitle + "|" + nArtist == key || Lyrics::HasCache(nTitle, nArtist)) return;
            std::this_thread::sleep_for(std::chrono::seconds(8)); // не в момент смены трека — сеть и так занята
            {
                std::lock_guard lock(g_lyrics.mutex);
                if (g_lyrics.key != key) return;
                g_lyrics.preTitle = nTitle;
                g_lyrics.preArtist = nArtist;
            }
            const Lyrics::Result pre = Lyrics::Find(nTitle, nArtist, nAlbum, nLength);
            bool stale = false;
            {
                std::lock_guard lock(g_lyrics.mutex);
                if (pre.offline && g_lyrics.preTitle == nTitle) { g_lyrics.preTitle.clear(); g_lyrics.preArtist.clear(); }
                // пока готовили, перескочили мимо неё — заготовку уже «стёрли» раньше, чем она записалась: стираем сейчас
                stale = g_lyrics.preTitle != nTitle && g_lyrics.key != nTitle + "|" + nArtist;
            }
            if (stale) Lyrics::Forget(nTitle, nArtist);
        }).detach();
    }

    // ---------------------------------------------------------------- рисование
    struct Hit { RectF r; int id; };
    std::vector<Hit> g_hits;
    int g_hover = kNone, g_pressed = kNone;
    POINT g_pressAt{};

    int HitAt(float x, float y) {
        y -= g_offY;
        for (auto it = g_hits.rbegin(); it != g_hits.rend(); ++it) if (it->r.Contains(x, y)) return it->id;
        return kNone;
    }

    struct View {
        Mode mode = Mode::Idle;
        float w = 0, h = 0, t = 0, mouth = 0;
        std::array<float, 40> levels{}; // последние значения микрофона, новые справа
        std::wstring text;
        MediaNow::Track track;
        double position = 0;            // позиция трека с поправкой на время между опросами
        bool wave = false;              // в маленькой чёлке — волна музыки
        bool eyes = false;              // глазки в маленькой чёлке
        float lookX = 0, lookY = 0;     // куда смотрят глазки: -1…1, следом за мышкой
        float blink = 0;                // 0 открыты … 1 закрыты (моргание по своему, неровному ритму)
        float sleepy = 0;               // мышку давно не трогали — глазки сонно прикрываются
        float bands[4] = {};            // волна: уровни звука по частотам (бас … высокие)
        bool bandsLive = false;         // звук из колонок слушается
        float nearK = 0;                 // мышка близко (0…1) — глазки радуются ^ ^
        AudioDevices::Output dev;        // где играет звук и заряд наушников
        bool devShown = false;           // в маленьком островке: значок устройства с полоской заряда
        bool cover = false;              // в маленьком островке при музыке — обложка слева вместо глазок
        Weather::Today weather;
        std::vector<Skills::Countdown> timers;
        SYSTEMTIME local{};
        bool closing = false;            // островок сворачивается: содержимое уходит раньше плашки
    };

    // системная «меньше анимации» (Windows; KDE — скорость анимации на нуле): без сдвигов, пружины почти мгновенные
    bool CalmMotion() {
        static bool s_calm = false;
        static ULONGLONG s_at = 0;
        const ULONGLONG now = GetTickCount64();
        if (s_at && now - s_at < 3000) return s_calm;
        s_at = now;
#ifdef _WIN32
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        s_calm = !animations;
#else
        std::wstring config = Os::Env(L"XDG_CONFIG_HOME");
        if (config.empty()) config = Os::Env(L"HOME") + L"/.config";
        s_calm = Os::IniGet(config + L"/kdeglobals", L"KDE", L"AnimationDurationFactor", L"1") == L"0";
#endif
        return s_calm;
    }

    // Фиолетовый → розовый, как логотип
    // Палитра островка — как у самого приложения (тема и атмосфера): фон, текст, любимый цвет.
    // Gray(v): 0 — фон островка, 255 — цвет текста; всё между — смесь, поэтому серые оттенки подстраиваются под тему
    struct NotchColors { float bg[3] = { 0, 0, 0 }, ink[3] = { 255, 255, 255 }, acc0[3] = { 139, 92, 246 }, acc1[3] = { 236, 72, 153 }; } g_col;
    void RefreshColors() {
        const Theme::Color top = Theme::Background(0), bottom = Theme::Background(1), acc = Theme::Accent();
        (void)bottom;
        (void)top;
        // его просьба: островок не выделяется — нейтральный тёмный в тёмной теме, светлый в светлой (системная — как Windows),
        // без фиолетового оттенка атмосферы
        const bool light = Theme::Light() || Theme::Paper();
        const Theme::Color bg = light ? Theme::Color{ 243, 243, 243 } : Theme::Color{ 32, 32, 35 }; // акрил Windows 11
        const Theme::Color ink = light ? Theme::Color{ 26, 26, 28 } : Theme::Color{ 240, 240, 242 };
        g_col.bg[0] = bg.r; g_col.bg[1] = bg.g; g_col.bg[2] = bg.b;
        g_col.ink[0] = ink.r; g_col.ink[1] = ink.g; g_col.ink[2] = ink.b;
        const Theme::Color a1 = acc.Mix(Theme::Light() ? Theme::Color{ 0, 0, 0 } : Theme::Color{ 255, 255, 255 }, 0.18f); // как в приложении: акцент без розового
        g_col.acc0[0] = acc.r; g_col.acc0[1] = acc.g; g_col.acc0[2] = acc.b;
        g_col.acc1[0] = a1.r; g_col.acc1[1] = a1.g; g_col.acc1[2] = a1.b;
        if (Theme::Aurora()) { // «Аврора»: фон — верх окна приложения (её решение), текст — чернила темы, цвет — градиент G
            const Theme::Color ib = Theme::Background(0), ii = ((Theme::kInk & 0xFF) > 127) ? Theme::Color{ 242, 239, 249 } : Theme::Color{ 28, 23, 41 };
            const Theme::Color g0 = Theme::Accent(), g2 = Theme::Accent(); // минимализм: ровный акцент, без перехода
            (void)ib; (void)ii; // фон и текст — как у Windows (его выбор), от темы — только акцент
            g_col.acc0[0] = g0.r; g_col.acc0[1] = g0.g; g_col.acc0[2] = g0.b;
            g_col.acc1[0] = g2.r; g_col.acc1[1] = g2.g; g_col.acc1[2] = g2.b;
        }
    }
    void Rounded(GraphicsPath& p, REAL x, REAL y, REAL w, REAL h, REAL r); // ниже
    bool AuroraIsland() { return Theme::Aurora(); }
    // размытое пятно внутри островка (статичное свечение «Авроры»): эллипс, цвет тает к краю
    void GlowBlob(Graphics& g, REAL cx, REAL cy, REAL rx, REAL ry, int r, int gr, int b, float a) {
        if (a <= 0.003f || rx < 2 || ry < 2) return;
        GraphicsPath e;
        e.AddEllipse(cx - rx, cy - ry, rx * 2, ry * 2);
        PathGradientBrush pb(&e);
        pb.SetCenterColor(Color(static_cast<BYTE>(255 * std::clamp(a, 0.0f, 1.0f)), static_cast<BYTE>(r), static_cast<BYTE>(gr), static_cast<BYTE>(b)));
        Color edge(0, static_cast<BYTE>(r), static_cast<BYTE>(gr), static_cast<BYTE>(b));
        int count = 1;
        pb.SetSurroundColors(&edge, &count);
        const REAL f[] = { 0.0f, 0.55f, 1.0f }, p[] = { 0.0f, 0.5f, 1.0f }; // мягкий спад
        pb.SetBlend(f, p, 3);
        g.FillPath(&pb, &e);
    }
    // плитка с градиентом G (140°) и бликом сверху — микрофон, обложка
    void GTile(Graphics& g, REAL x, REAL y, REAL size, REAL radius, float a) { // минимализм: плитка залита акцентом, без градиента и бликов
        GraphicsPath p;
        Rounded(p, x, y, size, size, radius);
        const Theme::Color c = Theme::Accent();
        SolidBrush b(Color(static_cast<BYTE>(255 * Clamp01(a)), static_cast<BYTE>(c.r), static_cast<BYTE>(c.g), static_cast<BYTE>(c.b)));
        g.FillPath(&b, &p);
    }
    // линейный микрофон (белый) — для плитки «Слушаю»
    void MicGlyph(Graphics& g, REAL cx, REAL cy, REAL s, const Color& c) {
        Pen pen(c, std::max(S(1.6f), s * 0.11f));
        pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
        GraphicsPath cap;
        Rounded(cap, cx - s * 0.18f, cy - s * 0.48f, s * 0.36f, s * 0.6f, s * 0.18f);
        g.DrawPath(&pen, &cap);
        g.DrawArc(&pen, cx - s * 0.34f, cy - s * 0.3f, s * 0.68f, s * 0.6f, 0.0f, 180.0f);
        g.DrawLine(&pen, cx, cy + s * 0.3f, cx, cy + s * 0.48f);
    }
    Color Grad(float t, float a) {
        t = Clamp01(t);
        const auto mix = [t](float p, float q) { return static_cast<BYTE>(p + (q - p) * t); };
        return Color(static_cast<BYTE>(255 * Clamp01(a)), mix(g_col.acc0[0], g_col.acc1[0]), mix(g_col.acc0[1], g_col.acc1[1]), mix(g_col.acc0[2], g_col.acc1[2]));
    }
    Color Gray(int v, float a) {
        const float k = std::clamp(v, 0, 255) / 255.0f;
        const auto mix = [k](float p, float q) { return static_cast<BYTE>(p + (q - p) * k); };
        return Color(static_cast<BYTE>(255 * Clamp01(a)), mix(g_col.bg[0], g_col.ink[0]), mix(g_col.bg[1], g_col.ink[1]), mix(g_col.bg[2], g_col.ink[2]));
    }
    Color Rgb(int r, int g, int b, float a) { return Color(static_cast<BYTE>(255 * Clamp01(a)), static_cast<BYTE>(r), static_cast<BYTE>(g), static_cast<BYTE>(b)); }
    Color GlowColor(float a);
    Color WithA(const Color& c, float a);
    void GlowPlay(Graphics& g, REAL cx, REAL cy, REAL r, bool playing, bool hot, float a);

    struct Fonts {
        float dpi = 0;
        std::string files;                                  // какой шрифт загружен (меняется вместе со шрифтом приложения)
        std::unique_ptr<PrivateFontCollection> collection;  // шрифт приложения из файла — островок «под приложение»
        std::unique_ptr<FontFamily> family;
        std::unique_ptr<Font> text, label, title, tiny, note, big, lyric, idle, idleLyric, head, mTitle, mArtist, mTime, bigNum, rowName, rowMeta, btn;
        void Ensure() {
            std::string regular, bold;
            Theme::FontFiles(regular, bold);
            const std::string want = regular + "|" + bold;
            if (dpi == Theme::dpi * g_scale && text && want == files) return;
            dpi = Theme::dpi * g_scale;
            files = want;
            family.reset();
            collection = std::make_unique<PrivateFontCollection>();
            collection->AddFontFile(Text::ToWide(regular).c_str());
            if (bold != regular) collection->AddFontFile(Text::ToWide(bold).c_str());
            if (collection->GetFamilyCount() > 0) {
                FontFamily found[4];
                INT got = 0;
                collection->GetFamilies(std::min(collection->GetFamilyCount(), 4), found, &got);
                if (got > 0) family.reset(found[0].Clone());
            }
            { // его выбор: островок «как у Windows» — системный шрифт, а не шрифт приложения
                auto win = std::make_unique<FontFamily>(L"Segoe UI Variable Text");
                family = win->IsAvailable() ? std::move(win) : std::make_unique<FontFamily>(L"Segoe UI");
            }
            const auto make = [&](REAL px, INT style) {
                if (!family->IsStyleAvailable(style)) style = FontStyleRegular; // у шрифта нет жирного — обычный
                return std::make_unique<Font>(family.get(), px, style, UnitPixel);
            };
            text = make(S(15), FontStyleRegular);
            label = make(S(14), FontStyleBold);
            title = make(S(15), FontStyleBold);
            tiny = make(S(12), FontStyleRegular);
            { // нота ♫ — из Segoe UI Symbol: в шрифте приложения её может не быть
                static FontFamily s_symbols(L"Segoe UI Symbol");
                note = std::make_unique<Font>(s_symbols.IsAvailable() ? &s_symbols : family.get(), S(21), FontStyleRegular, UnitPixel);
            }
            big = make(S(30), FontStyleBold);
            lyric = make(S(17), FontStyleBold);
            idle = make(S(20.5f), FontStyleBold);
            idleLyric = make(S(14.5f), FontStyleBold);
            head = make(S(12), FontStyleBold);      // «вырез»: шапка панели
            mTitle = make(S(18), FontStyleBold);    // название песни
            mArtist = make(S(12.5f), FontStyleRegular);
            mTime = make(S(11), FontStyleBold);
            bigNum = make(S(34), FontStyleBold);    // время секундомера и таймера
            rowName = make(S(13), FontStyleBold);   // строки вкладок
            rowMeta = make(S(11.5f), FontStyleRegular);
            btn = make(S(13), FontStyleBold);
        }
    } g_fonts;

    void Rounded(GraphicsPath& p, REAL x, REAL y, REAL w, REAL h, REAL r) {
        r = std::min({ r, w * 0.5f, h * 0.5f });
        const REAL d = r * 2;
        p.AddArc(x, y, d, d, 180, 90);
        p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure();
    }

    // Форма: верх ровно по краю экрана, по бокам у рамки — вогнутые «ушки» (островок плавно
    // перетекает в рамку монитора, а не висит под ней), снизу скругление.
    void Shape(GraphicsPath& p, REAL cx, REAL w, REAL h) {
        const REAL r = std::min({ S(26) + S(10) * Clamp01((h - S(100)) / S(38)), h * 0.5f, w * 0.5f }); // «вырез»: у большой панели низ r36
        const REAL f = std::min(S(kEar), h - r);
        const REAL x0 = cx - w * 0.5f, x1 = cx + w * 0.5f;
        if (f > 0.5f) p.AddArc(x0 - 2 * f, 0.0f, 2 * f, 2 * f, 270.0f, 90.0f); else p.AddLine(x0, 0.0f, x0, 0.0f);
        if (r > 0.5f) p.AddArc(x0, h - 2 * r, 2 * r, 2 * r, 180.0f, -90.0f); else p.AddLine(x0, h, x0, h);
        if (r > 0.5f) p.AddArc(x1 - 2 * r, h - 2 * r, 2 * r, 2 * r, 90.0f, -90.0f); else p.AddLine(x1, h, x1, h);
        if (f > 0.5f) p.AddArc(x1, 0.0f, 2 * f, 2 * f, 180.0f, 90.0f); else p.AddLine(x1, 0.0f, x1, 0.0f);
        p.CloseFigure();
    }

    // Та же форма, но прижатая к выбранному краю: ровная сторона — к краю, «ушки» — вдоль края
    void EdgeShape(GraphicsPath& p, REAL cx, REAL w, REAL h) {
        if (g_float) { // парящий: скруглённый со всех сторон
            const REAL x0 = cx - w * 0.5f, r = std::min({ S(22), h * 0.5f, w * 0.5f });
            if (r < 0.5f) { p.AddRectangle(RectF(x0, 0, w, h)); return; }
            p.AddArc(x0, 0.0f, 2 * r, 2 * r, 180.0f, 90.0f);
            p.AddArc(x0 + w - 2 * r, 0.0f, 2 * r, 2 * r, 270.0f, 90.0f);
            p.AddArc(x0 + w - 2 * r, h - 2 * r, 2 * r, 2 * r, 0.0f, 90.0f);
            p.AddArc(x0, h - 2 * r, 2 * r, 2 * r, 90.0f, 90.0f);
            p.CloseFigure();
            return;
        }
        if (g_edge == 0) { Shape(p, cx, w, h); return; }
        if (g_edge == 1) { Shape(p, cx, w, h); Matrix m(1, 0, 0, -1, 0, h); p.Transform(&m); return; }
        Shape(p, 0, h, w); // вдоль края — высота островка, вглубь — ширина
        const REAL x0 = cx - w * 0.5f, x1 = cx + w * 0.5f;
        Matrix m = g_edge == 2 ? Matrix(0, 1, 1, 0, x0, h * 0.5f) : Matrix(0, 1, -1, 0, x1, h * 0.5f);
        p.Transform(&m);
    }

    void Text1(Graphics& g, const std::wstring& s, const Font* font, RectF r, const Color& c, StringAlignment align = StringAlignmentNear, bool wrap = false) {
        if (s.empty() || c.GetA() == 0) return;
        StringFormat fmt;
        fmt.SetAlignment(align);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetTrimming(wrap ? StringTrimmingEllipsisWord : StringTrimmingEllipsisCharacter);
        if (!wrap) fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        SolidBrush b(c);
        g.DrawString(s.c_str(), -1, font, r, &fmt, &b);
    }

    REAL TextWidth(Graphics& g, const std::wstring& s, const Font* font) {
        RectF box;
        g.MeasureString(s.c_str(), -1, font, PointF(0, 0), &box);
        return box.Width;
    }

    void Chevron(Graphics& g, REAL cx, REAL cy, int dir, const Color& c) {
        RPen pen(c, S(1.8f));
        const REAL d = S(3.2f) * dir;
        PointF pts[] = { { cx - d * 0.5f, cy - S(4.5f) }, { cx + d * 0.5f, cy }, { cx - d * 0.5f, cy + S(4.5f) } };
        g.DrawLines(&pen, pts, 3);
    }

    void PlayIcon(Graphics& g, int kind, REAL cx, REAL cy, REAL r, const Color& c) { // 0 назад, 1 пауза, 2 играть, 3 вперёд
        SolidBrush b(c);
        if (kind == 1) {
            g.FillRectangle(&b, cx - r * 0.75f, cy - r, r * 0.5f, r * 2);
            g.FillRectangle(&b, cx + r * 0.25f, cy - r, r * 0.5f, r * 2);
        } else if (kind == 2) {
            PointF tri[] = { { cx - r * 0.6f, cy - r }, { cx + r, cy }, { cx - r * 0.6f, cy + r } };
            g.FillPolygon(&b, tri, 3);
        } else {
            const REAL s = kind == 3 ? 1.0f : -1.0f;
            for (int i = 0; i < 2; ++i) {
                const REAL o = (i == 0 ? -r * 0.9f : 0.0f) * s;
                PointF tri[] = { { cx + o, cy - r * 0.8f }, { cx + o + r * 0.9f * s, cy }, { cx + o, cy + r * 0.8f } };
                g.FillPolygon(&b, tri, 3);
            }
        }
    }

    void DropShape(Graphics& g, REAL cx, REAL cy, REAL r, const Color& c, bool fill) {
        GraphicsPath p;
        p.AddBezier(cx, cy - r, cx + r * 0.2f, cy - r * 0.5f, cx + r * 0.8f, cy, cx + r * 0.8f, cy + r * 0.35f);
        p.AddArc(cx - r * 0.8f, cy - r * 0.45f, r * 1.6f, r * 1.6f, 0, 180);
        p.AddBezier(cx - r * 0.8f, cy + r * 0.35f, cx - r * 0.8f, cy, cx - r * 0.2f, cy - r * 0.5f, cx, cy - r);
        p.CloseFigure();
        if (fill) { SolidBrush b(c); g.FillPath(&b, &p); }
        else { RPen pen(c, S(1.6f)); g.DrawPath(&pen, &p); }
    }

    // Значки модулей в нижней панели
    // Мордочка-эмодзи без контура головы: глазки с бликом, ротик и румянец. Моргает, смотрит за мышкой,
    // под музыку поёт «о», рядом с мышкой — радостная ^ ^ с улыбкой
    void EyesBody(Graphics& g, const View& v, REAL cx, REAL cy, float a);
    void Eyes(Graphics& g, const View& v, REAL cx, REAL cy, float a) { // мордочка чуть крупнее — масштаб вокруг её центра
        const GraphicsState state = g.Save();
        g.TranslateTransform(cx, cy);
        g.ScaleTransform(1.0f, 1.0f);
        g.TranslateTransform(-cx, -cy);
        EyesBody(g, v, cx, cy, a);
        g.Restore(state);
    }
    // Глазки как у котика-маскота Nusa: два белых вертикальных овала без зрачков, с мягким свечением.
    // Сами глазки плавно смотрят за мышкой и моргают
    void EyesBody(Graphics& g, const View& v, REAL cx, REAL cy, float a) {
        const float t = v.t;
        const float blinkK = std::max(v.blink, v.sleepy * 0.6f);
        const float breath = std::sin(t * 1.7f);   // еле заметно «дышат»
        const REAL bob = (v.track.playing ? std::sin(t * 6.2f) * S(0.8f) : 0.0f) + std::sin(t * 1.1f) * S(0.45f) + v.sleepy * S(1.2f);
        const REAL dx = v.lookX * S(3.2f), dy = v.lookY * S(2.2f) + bob;
        const REAL rx = S(3.4f), ry0 = S(5.4f), ry = ry0 * (1.0f - 0.9f * blinkK), gap = S(g_eyeShape == 0 ? 14.0f : g_eyeShape == 6 ? 18.0f : 16.0f);
        const int shape = g_app.thinking ? 5 : GetTickCount64() < g_moodUntil && g_moodShape >= 0 ? g_moodShape : g_eyeShape;
        for (int i = 0; i < 2; ++i) {
            const REAL ex = cx + (i == 0 ? -gap * 0.5f : gap * 0.5f) + dx, ey = cy + dy, h = std::max(ry, S(0.9f));
            for (int k = 3; k >= 1; --k) { // мягкий ореол любимого цвета
                SolidBrush glow(Grad(0.4f, a * 0.10f));
                const REAL e = S(1.6f) * k;
                g.FillEllipse(&glow, ex - rx - e, ey - h - e, (rx + e) * 2, (h + e) * 2);
            }
            SolidBrush white(Rgb(255, 255, 255, a));
            const REAL r = S(5.6f), sq = h / std::max(ry0, S(0.1f)); // sq < 1 — глаз моргает: форма сплющивается
            const GraphicsState st = g.Save();
            g.TranslateTransform(ex, ey);
            g.ScaleTransform(1.0f + 0.03f * breath + 0.06f * blinkK, std::max(0.12f, static_cast<float>(sq)) * (1.0f - 0.025f * breath)); // при моргании чуть шире — как будто веки
            switch (shape) {
            case 1: { // сердечко
                GraphicsPath p;
                p.AddBezier(PointF(0, r * 0.95f), PointF(-r * 1.3f, r * 0.1f), PointF(-r * 0.9f, -r * 1.0f), PointF(0, -r * 0.35f));
                p.AddBezier(PointF(0, -r * 0.35f), PointF(r * 0.9f, -r * 1.0f), PointF(r * 1.3f, r * 0.1f), PointF(0, r * 0.95f));
                g.FillPath(&white, &p);
                break;
            }
            case 2: { // звёздочка
                PointF pts[10];
                for (int k = 0; k < 10; ++k) { const float ang = -1.5708f + k * 3.14159f / 5.0f; const REAL rr = k % 2 ? r * 0.45f : r; pts[k] = PointF(std::cos(ang) * rr, std::sin(ang) * rr); }
                g.FillPolygon(&white, pts, 10);
                break;
            }
            case 3: { // стрелочка ^
                RPen pen(Rgb(255, 255, 255, a), S(2.4f));
                PointF p[] = { { -r * 0.8f, r * 0.35f }, { 0, -r * 0.5f }, { r * 0.8f, r * 0.35f } };
                g.DrawLines(&pen, p, 3);
                break;
            }
            case 4: { // плюсик
                RPen pen(Rgb(255, 255, 255, a), S(2.4f));
                g.DrawLine(&pen, -r * 0.7f, 0.0f, r * 0.7f, 0.0f);
                g.DrawLine(&pen, 0.0f, -r * 0.7f, 0.0f, r * 0.7f);
                break;
            }
            case 6: { // «><» — милые зажмуренные глазки
                RPen pen(Rgb(255, 255, 255, a), S(2.3f));
                pen.SetLineJoin(LineJoinRound);
                const REAL m = i == 0 ? 1.0f : -1.0f;
                PointF p[] = { { -r * 0.55f * m, -r * 0.62f }, { r * 0.55f * m, 0 }, { -r * 0.55f * m, r * 0.62f } };
                g.DrawLines(&pen, p, 3);
                break;
            }
            case 5: { // искра
                PointF p[] = { { 0, -r }, { r * 0.22f, -r * 0.22f }, { r, 0 }, { r * 0.22f, r * 0.22f }, { 0, r }, { -r * 0.22f, r * 0.22f }, { -r, 0 }, { -r * 0.22f, -r * 0.22f } };
                g.FillPolygon(&white, p, 8);
                break;
            }
            default: g.FillEllipse(&white, -rx, -ry0, rx * 2, ry0 * 2); break;
            }
            g.Restore(st);
        }
    }

    void TabIcon(Graphics& g, int page, REAL cx, REAL cy, REAL r, const Color& c) {
        RPen pen(c, S(1.6f));
        SolidBrush b(c);
        switch (page) {
        case kMusic:
            g.FillEllipse(&b, cx - r * 0.75f, cy + r * 0.2f, r * 0.7f, r * 0.55f);
            g.DrawLine(&pen, cx - r * 0.08f, cy + r * 0.45f, cx - r * 0.08f, cy - r * 0.8f);
            g.DrawLine(&pen, cx - r * 0.08f, cy - r * 0.8f, cx + r * 0.6f, cy - r * 0.45f);
            break;
        case kShelf: {
            PointF tray[] = { { cx - r * 0.8f, cy }, { cx - r * 0.8f, cy + r * 0.65f }, { cx + r * 0.8f, cy + r * 0.65f }, { cx + r * 0.8f, cy } };
            g.DrawLines(&pen, tray, 4);
            g.DrawLine(&pen, cx, cy - r * 0.8f, cx, cy + r * 0.15f);
            PointF head[] = { { cx - r * 0.35f, cy - r * 0.2f }, { cx, cy + r * 0.15f }, { cx + r * 0.35f, cy - r * 0.2f } };
            g.DrawLines(&pen, head, 3);
            break;
        }
        case kWeather:
            g.DrawEllipse(&pen, cx - r * 0.75f, cy - r * 0.15f, r * 0.8f, r * 0.7f);
            g.DrawEllipse(&pen, cx - r * 0.3f, cy - r * 0.6f, r * 1.0f, r * 1.0f);
            break;
        case kTimers: { // колокольчик
            GraphicsPath p;
            p.AddArc(cx - r * 0.55f, cy - r * 0.75f, r * 1.1f, r * 1.1f, 180, 180);
            p.AddLine(cx + r * 0.55f, cy - r * 0.2f, cx + r * 0.75f, cy + r * 0.45f);
            p.AddLine(cx - r * 0.75f, cy + r * 0.45f, cx - r * 0.55f, cy - r * 0.2f);
            p.CloseFigure();
            g.DrawPath(&pen, &p);
            g.FillEllipse(&b, cx - r * 0.18f, cy + r * 0.55f, r * 0.36f, r * 0.36f);
            break;
        }
        case kStopwatch:
            g.DrawEllipse(&pen, cx - r * 0.7f, cy - r * 0.5f, r * 1.4f, r * 1.4f);
            g.DrawLine(&pen, cx, cy - r * 0.95f, cx, cy - r * 0.6f);
            g.DrawLine(&pen, cx - r * 0.25f, cy - r * 0.95f, cx + r * 0.25f, cy - r * 0.95f);
            g.DrawLine(&pen, cx, cy + r * 0.2f, cx + r * 0.3f, cy - r * 0.1f);
            break;
        case kPomodoro:
            g.DrawEllipse(&pen, cx - r * 0.75f, cy - r * 0.45f, r * 1.5f, r * 1.3f);
            g.DrawLine(&pen, cx, cy - r * 0.45f, cx - r * 0.1f, cy - r * 0.9f);
            g.DrawLine(&pen, cx, cy - r * 0.45f, cx + r * 0.4f, cy - r * 0.7f);
            break;
        case kWater: DropShape(g, cx, cy - r * 0.05f, r * 0.9f, c, false); break;
        case kDownloads: { // кружок со стрелкой вниз
            g.DrawEllipse(&pen, cx - r * 0.85f, cy - r * 0.85f, r * 1.7f, r * 1.7f);
            g.DrawLine(&pen, cx, cy - r * 0.42f, cx, cy + r * 0.38f);
            PointF head[] = { { cx - r * 0.36f, cy + r * 0.04f }, { cx, cy + r * 0.4f }, { cx + r * 0.36f, cy + r * 0.04f } };
            g.DrawLines(&pen, head, 3);
            break;
        }
        default: { // шестерёнка
            g.DrawEllipse(&pen, cx - r * 0.45f, cy - r * 0.45f, r * 0.9f, r * 0.9f);
            for (int i = 0; i < 8; ++i) {
                const REAL a = i * 3.14159265f / 4;
                g.DrawLine(&pen, cx + std::cos(a) * r * 0.62f, cy + std::sin(a) * r * 0.62f, cx + std::cos(a) * r * 0.85f, cy + std::sin(a) * r * 0.85f);
            }
            break;
        }
        }
    }

    void DrawFaded(Graphics& g, Image* img, const RectF& r, float a) {
        ColorMatrix m = { { { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, Clamp01(a), 0 }, { 0, 0, 0, 0, 1 } } };
        ImageAttributes at;
        at.SetColorMatrix(&m);
        g.DrawImage(img, r, 0, 0, static_cast<REAL>(img->GetWidth()), static_cast<REAL>(img->GetHeight()), UnitPixel, &at);
    }

    std::wstring Clock2(double sec) {
        const int s = static_cast<int>(std::max(0.0, sec));
        wchar_t b[16];
        swprintf(b, 16, L"%d:%02d", s / 60, s % 60);
        return b;
    }

    std::wstring SwText(ULONGLONG ms, bool tenths) {
        const ULONGLONG s = ms / 1000;
        wchar_t b[32];
        if (s >= 3600) swprintf(b, 32, L"%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
        else if (tenths) swprintf(b, 32, L"%02llu:%02llu.%llu", s / 60, s % 60, ms / 100 % 10);
        else swprintf(b, 32, L"%02llu:%02llu", s / 60, s % 60);
        return b;
    }

    std::wstring Temp(float t) {
        wchar_t b[16];
        const int v = static_cast<int>(std::lround(t));
        swprintf(b, 16, v > 0 ? L"+%d°" : L"%d°", v);
        return b;
    }

    void AddHit(std::vector<Hit>* hits, RectF r, int id) { if (hits) hits->push_back({ r, id }); }

    void Bar(Graphics& g, REAL x0, REAL x1, REAL y, float k, float a, REAL thick) {
        const REAL th = std::max(S(1.5f), thick * 0.7f);
        RPen rail(Rgb(255, 255, 255, a * 0.09f), th);
        g.DrawLine(&rail, x0, y, x1, y);
        if (k > 0.005f) {
            const REAL xe = x0 + (x1 - x0) * Clamp01(k);
            const Color gc = GlowColor(1.0f);
            RPen halo(WithA(gc, a * 0.16f), th + S(4));
            g.DrawLine(&halo, x0, y, xe, y);
            LinearGradientBrush b(PointF(x0 - 1, 0), PointF(xe + 1, 0), WithA(gc, a * 0.55f), WithA(gc, a));
            RPen fill(&b, th);
            g.DrawLine(&fill, x0, y, xe, y);
        }
    }

    // Волна трека: закрашенная часть — сколько прошло, высота столбика — громкость этого места.
    // Высоту знаем только у уже сыгранных мест (TrackWave); остальные — ровные низкие столбики.
    REAL g_seekX0 = 0, g_seekX1 = 0;
    double g_seekDur = 0;
    void Wave(Graphics& g, const MediaNow::Track& t, REAL x0, REAL x1, REAL y, float k, float a) {
        float lv[TrackWave::kSlots];
        TrackWave::Levels(t, lv);
        const REAL step = S(4.2f), bw = S(2.4f);
        const int n = std::max(8, static_cast<int>((x1 - x0) / step));
        const REAL gap = (x1 - x0 - n * bw) / std::max(1, n - 1);
        LinearGradientBrush played(PointF(x0 - 1, 0), PointF(x1 + 1, 0), Grad(0, a), Grad(1, a));
        SolidBrush rest(Gray(70, a));
        for (int i = 0; i < n; ++i) {
            const float u = (i + 0.5f) / n;
            const float l = lv[std::min(TrackWave::kSlots - 1, static_cast<int>(u * TrackWave::kSlots))];
            const REAL h = S(3) + (l >= 0 ? S(11) * std::clamp(l, 0.0f, 1.0f) : 0.0f);
            const REAL x = x0 + i * (bw + gap);
            GraphicsPath p;
            Rounded(p, x, y - h * 0.5f, bw, h, bw * 0.5f);
            g.FillPath(u <= k ? static_cast<Brush*>(&played) : static_cast<Brush*>(&rest), &p);
        }
    }

    // цвета кнопок: тональная подложка (акцент 16–24 %), «чернила» акцента (акцент, высветленный к белому), текст на заливке акцента
    Color AccTone(float a, bool hot) { return Grad(0.3f, a * (hot ? 0.30f : 0.18f)); }
    Color AccInk(float a) {
        const bool lt = Theme::Light() || Theme::Paper(); // в светлой — акцент темнее, в тёмной — светлее: значок читается на тональной подложке
        const auto mix = [lt](float c) { return static_cast<BYTE>(lt ? c * 0.62f : c + (255 - c) * 0.55f); };
        return Color(static_cast<BYTE>(255 * Clamp01(a)), mix(g_col.acc0[0]), mix(g_col.acc0[1]), mix(g_col.acc0[2]));
    }
    Color OnAcc(float a) { return Theme::Light() || Theme::Paper() ? Rgb(255, 255, 255, a) : Rgb(22, 18, 36, a); }
    void Pill(Graphics& g, RectF r, const std::wstring& text, bool accent, bool hot, float a) {
        GraphicsPath p;
        Rounded(p, r.X, r.Y, r.Width, r.Height, r.Height * 0.5f);
        if (accent) {
            SolidBrush b(Gray(hot ? 255 : 240, a));
            g.FillPath(&b, &p);
            Text1(g, text, g_fonts.tiny.get(), r, Gray(20, a), StringAlignmentCenter);
            return;
        }
        if (hot) { SolidBrush b(Rgb(255, 255, 255, a * 0.09f)); g.FillPath(&b, &p); }
        Pen edge(Rgb(255, 255, 255, a * (hot ? 0.22f : 0.13f)), S(1));
        g.DrawPath(&edge, &p);
        Text1(g, text, g_fonts.tiny.get(), r, Gray(hot ? 250 : 215, a), StringAlignmentCenter);
    }

    // ---- «вырез»: общие кнопки вкладок — значок без подложки, текстовая таблетка и главная белая кнопка
    void CutIcon(Graphics& g, int kind, REAL cx, REAL cy, REAL size, const Color& c) { // 0 назад, 1 пауза, 2 играть, 3 вперёд — контуры образца (поле 24)
        const REAL k = size / 24, ox = cx - 12 * k, oy = cy - 12 * k;
        SolidBrush b(c);
        const auto rect = [&](REAL x, REAL y, REAL w, REAL h) { GraphicsPath p; Rounded(p, ox + x * k, oy + y * k, w * k, h * k, k * 0.8f); g.FillPath(&b, &p); };
        const auto tri = [&](REAL ax, REAL ay, REAL bx, REAL by, REAL qx, REAL qy) {
            PointF t[] = { { ox + ax * k, oy + ay * k }, { ox + bx * k, oy + by * k }, { ox + qx * k, oy + qy * k } };
            g.FillPolygon(&b, t, 3);
        };
        if (kind == 0) { rect(6, 5, 2, 14); tri(20, 5, 20, 19, 9, 12); }
        else if (kind == 3) { rect(16, 5, 2, 14); tri(4, 5, 4, 19, 15, 12); }
        else if (kind == 1) { rect(7, 5, 3.5f, 14); rect(13.5f, 5, 3.5f, 14); }
        else tri(8, 5, 8, 19, 19, 12);
    }
    REAL CutBtnW(Graphics& g, const std::wstring& text) { return TextWidth(g, text, g_fonts.btn.get()) + S(18); }
    void CutTextBtn(Graphics& g, RectF r, const std::wstring& text, bool hot, float a) {
        GraphicsPath p;
        Rounded(p, r.X, r.Y, r.Width, r.Height, r.Height * 0.5f);
        SolidBrush b(Gray(255, a * (hot ? 0.15f : 0.07f)));
        g.FillPath(&b, &p);
        Text1(g, text, g_fonts.btn.get(), r, Gray(255, a * (hot ? 1.0f : 0.85f)), StringAlignmentCenter);
    }
    void CutMainBtn(Graphics& g, REAL cx, REAL cy, REAL r, bool playing, bool hot, bool down, float a) {
        const REAL rr = down ? r * 0.92f : r;
        SolidBrush b(Gray(255, a * (hot ? 1.0f : 0.92f)));
        g.FillEllipse(&b, cx - rr, cy - rr, 2 * rr, 2 * rr);
        CutIcon(g, playing ? 1 : 2, cx + (playing ? 0 : rr * 0.08f), cy, rr * 0.95f, Gray(0, a));
    }
    // ряд текстовых кнопок справа налево от x; возвращает, где ряд кончился слева
    REAL CutBtnRow(Graphics& g, REAL x, REAL cy, std::initializer_list<std::pair<std::wstring, int>> btns, int hover, std::vector<Hit>* hits, float a) {
        const REAL bh = S(30);
        for (const auto& [text, id] : btns) {
            const REAL w = CutBtnW(g, text);
            x -= w;
            const RectF r(x, cy - bh * 0.5f, w, bh);
            CutTextBtn(g, r, text, hover == id, a);
            AddHit(hits, r, id);
            x -= S(8);
        }
        return x;
    }

    // выбор из нескольких (15 / 30 / 60): слово, у выбранного — яркое и с полоской цвета снизу
    void ChoiceWord(Graphics& g, RectF r, const std::wstring& text, bool on, bool hot, float a) {
        Text1(g, text, g_fonts.tiny.get(), r, on ? Gray(250, a) : Gray(hot ? 220 : 140, a), StringAlignmentCenter);
        if (on) {
            const REAL tw = TextWidth(g, text, g_fonts.tiny.get()), cx = r.X + r.Width * 0.5f;
            SolidBrush line(Grad(0.4f, a));
            g.FillRectangle(&line, cx - tw * 0.5f, r.GetBottom() - S(2), tw, S(2));
        }
    }

    // круглая белая кнопка «играть/пауза» (как в плеере)
    void RoundPlay(Graphics& g, REAL cx, REAL cy, REAL r, bool playing, bool hot, float a) { // главная кнопка — светлый круг, тёмный значок
        // 03.12 его просьба «красивее, не системно»: перламутровый круг с мягкой тенью и бликом, при наведении — ореол акцента
        if (hot) { SolidBrush halo(Grad(0.3f, a * 0.22f)); g.FillEllipse(&halo, cx - r - S(4), cy - r - S(4), 2 * r + S(8), 2 * r + S(8)); }
        { SolidBrush shadow(Rgb(0, 0, 0, a * 0.28f)); g.FillEllipse(&shadow, cx - r + S(0.5f), cy - r + S(2), 2 * r, 2 * r); }
        LinearGradientBrush b(PointF(cx, cy - r), PointF(cx, cy + r), Gray(hot ? 255 : 250, a), Gray(hot ? 232 : 218, a));
        g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
        LinearGradientBrush gloss(PointF(cx, cy - r), PointF(cx, cy), Rgb(255, 255, 255, a * 0.7f), Rgb(255, 255, 255, 0));
        g.FillEllipse(&gloss, cx - r * 0.72f, cy - r * 0.92f, r * 1.44f, r * 0.9f);
        PlayIcon(g, playing ? 1 : 2, cx + (playing ? 0 : S(1)), cy, r * 0.42f, Gray(26, a));
    }
    // круглая тональная кнопка: значок из Glyphs или (glyph < 0) значок плеера kind
    void RoundTonal(Graphics& g, REAL cx, REAL cy, REAL r, bool on, bool hot, float a) { // без заливки; выбранная — мягкий светлый круг
        // стеклянная таблетка: в покое — едва заметна, под мышкой — светлее, выбранная — с кромкой акцента
        const float fill = on ? 0.15f : hot ? 0.11f : 0.045f;
        LinearGradientBrush b(PointF(cx, cy - r), PointF(cx, cy + r), Rgb(255, 255, 255, a * (fill + 0.04f)), Rgb(255, 255, 255, a * fill * 0.6f));
        g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
        Pen edge(on ? Grad(0.3f, a * 0.55f) : Rgb(255, 255, 255, a * (hot ? 0.18f : 0.07f)), S(1));
        g.DrawEllipse(&edge, cx - r + S(0.5f), cy - r + S(0.5f), 2 * r - S(1), 2 * r - S(1));
    }

    // ---- «Музыка»
    // значок из Glyphs (те же контуры, что в интерфейсе) средствами GDI+: слой 42 % — прозрачностью
    void GlyphGdi(Graphics& g, Glyphs::Id id, REAL cx, REAL cy, REAL size, const Color& color) {
        const REAL k = size / 24.0f, ox = cx - 12 * k, oy = cy - 12 * k;
        for (int layer = 0; layer < 2; ++layer) {
            float alpha = 1.0f;
            const Glyphs::Shape& sh = Glyphs::Layer(id, layer, &alpha);
            if (sh.cutout) continue; // вырез цветом поверхности — в островке не нужен
            const Color c(static_cast<BYTE>(color.GetA() * alpha), color.GetR(), color.GetG(), color.GetB());
            SolidBrush brush(c);
            for (const auto& poly : sh.polys) {
                std::vector<PointF> pts;
                for (size_t j = 0; j + 1 < poly.size(); j += 2) pts.push_back(PointF(ox + poly[j] * k, oy + poly[j + 1] * k));
                if (pts.size() > 2) g.FillPolygon(&brush, pts.data(), static_cast<INT>(pts.size()));
            }
            for (size_t j = 0; j < sh.strokes.size(); ++j) {
                std::vector<PointF> pts;
                for (size_t q = 0; q + 1 < sh.strokes[j].size(); q += 2) pts.push_back(PointF(ox + sh.strokes[j][q] * k, oy + sh.strokes[j][q + 1] * k));
                Pen pen(c, sh.widths[j] * k);
                pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
                if (pts.size() > 1) g.DrawLines(&pen, pts.data(), static_cast<INT>(pts.size()));
            }
        }
    }

    void MusicPage(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const auto& t = v.track;
        const REAL art = AuroraIsland() ? S(60) : S(56), ax = area.X, ay = area.Y + S(2); // плеер крупнее (вариант 1); «Аврора» — обложка 66 в мокапе
        for (int i = 3; i >= 1; --i) { // мягкий отсвет обложки, ярче, когда играет
            GraphicsPath gp;
            const REAL e = S(3.0f) * i;
            Rounded(gp, ax - e, ay - e + S(3), art + e * 2, art + e * 2, S(14) + e);
            SolidBrush gb(Rgb(0, 0, 0, a * (AuroraIsland() ? 0.02f : 0.05f) * (4 - i))); // мягкая тень, без цветного отсвета
            g.FillPath(&gb, &gp);
        }
        { // обложка: градиент логотипа, нота или живой эквалайзер
            GraphicsPath p;
            Rounded(p, ax, ay, art, art, AuroraIsland() ? S(17) : S(14));
            LinearGradientBrush b(PointF(ax, ay), PointF(ax + art, ay + art), Gray(34, a), Gray(18, a)); // нейтральная плитка, как в Windows
            if (AuroraIsland()) GTile(g, ax, ay, art, S(17), a); // «Аврора»: обложка с градиентом G
            else g.FillPath(&b, &p);
            if (t.playing) {
                for (int i = 0; i < 4; ++i) {
                    const float lv = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(v.t * (5.0f + i) + i * 1.3f));
                    const REAL hh = S(18) * lv, x = ax + S(13) + i * S(8);
                    RPen pen(Gray(230, a * 0.92f), S(3.2f));
                    g.DrawLine(&pen, x, ay + art * 0.5f - hh * 0.5f, x, ay + art * 0.5f + hh * 0.5f);
                }
            } else GlyphGdi(g, Glyphs::Id::Music, ax + art * 0.5f, ay + art * 0.5f, art * 0.5f, AuroraIsland() ? Rgb(255, 255, 255, a * 0.9f) : Gray(150, a)); // свой значок вместо символа шрифта
        }
        // кнопки — справа, на уровне середины обложки; «играть» — круг цвета логотипа
        const REAL cy = ay + art * 0.5f, right = area.GetRight();
        const REAL bx[3] = { right - S(78), right - S(44), right - S(10) };
        for (int i = 0; i < 3; ++i) {
            const int id = kPrev + i;
            const REAL r = i == 1 ? S(15) : S(11);
            const RectF hit(bx[i] - r, cy - r, 2 * r, 2 * r);
            if (i == 1) {
                RoundPlay(g, bx[i], cy, r, t.playing, hover == id, a);
                AddHit(hits, hit, id);
                continue;
            } else if (hover == id) {
                SolidBrush c(Gray(44, a));
                g.FillEllipse(&c, hit);
            }
            PlayIcon(g, i == 0 ? 0 : i == 2 ? 3 : (t.playing ? 1 : 2), bx[i] + (i == 1 && !t.playing ? S(1) : 0), cy, i == 1 ? S(6) : S(5), i == 1 ? Rgb(255, 255, 255, a) : Gray(225, a * (t.present ? 1.0f : 0.45f)));
            AddHit(hits, hit, id);
        }
        // название и исполнитель — по левому краю, до кнопок
        const REAL tx = ax + art + S(14), tw = bx[0] - S(18) - tx;
        const std::wstring title = t.present && !t.title.empty() ? Text::ToWide(t.title) : Tw("Ничего не играет");
        std::wstring who = t.present ? Text::ToWide(t.artist.empty() ? t.app : t.artist) : Tw("включи музыку в любом плеере");
        if (t.present && !t.artist.empty() && !t.app.empty()) who += L"  ·  " + Text::ToWide(t.app); // откуда играет
        Text1(g, title, g_fonts.title.get(), RectF(tx, ay + S(2), tw, S(20)), Gray(245, a));
        Text1(g, who, g_fonts.tiny.get(), RectF(tx, ay + S(21), tw, S(16)), Gray(150, a));
        // тонкая полоса времени — под текстом, время мелко по краям
        const bool known = t.present && t.duration > 1;
        const REAL py = ay + art - S(5);
        if (known) {
            const std::wstring a0 = Clock2(v.position), a1 = Clock2(t.duration);
            const REAL w0 = TextWidth(g, a0, g_fonts.tiny.get()), w1 = TextWidth(g, a1, g_fonts.tiny.get());
            Text1(g, a0, g_fonts.tiny.get(), RectF(tx, py - S(8), w0, S(16)), Gray(140, a));
            Text1(g, a1, g_fonts.tiny.get(), RectF(right - w1, py - S(8), w1, S(16)), Gray(140, a), StringAlignmentFar);
            const REAL x0 = tx + w0 + S(8), x1 = right - w1 - S(8);
            Wave(g, t, x0, x1, py, static_cast<float>(v.position / t.duration), a);
            g_seekX0 = x0; g_seekX1 = x1; g_seekDur = t.duration;
            AddHit(hits, RectF(x0 - S(2), py - S(8), x1 - x0 + S(4), S(16)), kSeek); // перематывать — только по самой волне
        } else Bar(g, tx, right, py, 0.0f, a * 0.6f, S(3));
    }

    float g_lyricScroll = 0; // плавная прокрутка строк: дробный номер строки по центру
    float g_idleLyrT = 0;     // свёрнутый островок: 0 — часы, 1 — строка песни
    std::wstring g_idleMeasured; // строка, ширину которой уже измерили при рисовании
    float g_idleNeedW = 0;       // сколько островку нужно под неё целиком (без масштаба экрана)

    double g_lyrOffset = 0; // [overlay] lyric_offset, мс → с: плюс — слова позже (если текст спешит)
    #define kLyricLead (0.12 - g_lyrOffset) // строка загорается чуть раньше голоса — глаз успевает
    int LyricIndex(double pos) { // вызывать под замком g_lyrics.mutex
        int cur = 0;
        if (g_lyrics.state == 2)
            for (int i = 0; i < static_cast<int>(g_lyrics.lines.size()); ++i) if (g_lyrics.lines[i].at <= pos + kLyricLead) cur = i;
        return cur;
    }

    #define kLetterLead (-0.08 - g_lyrOffset) // буквы — чуть позади голоса: лучше догнать, чем убежать вперёд

    // Сколько длится пение строки без меток слов. До следующей строки близко к прикидке — поют весь промежуток;
    // промежуток длинный (проигрыш) — поют чуть медленнее прикидки, а остаток — музыка без слов
    bool IsVowel(wchar_t c) {
        static const std::wstring v = L"аеёиоуыэюяaeiouyАЕЁИОУЫЭЮЯAEIOUY";
        return v.find(c) != std::wstring::npos;
    }
    int Syllables(const std::wstring& s) { int n = 0; for (const wchar_t c : s) n += IsVowel(c); return std::max(1, n); }

    // Сколько длится пение строки без меток слов. Поют слогами (~3–4 в секунду), а не буквами.
    // До следующей строки близко к прикидке — поют весь промежуток; промежуток длинный (проигрыш) — остаток музыка без слов
    double LineSpan(const std::vector<LyricLine>& L, int i) {
        const double gap = i + 1 < static_cast<int>(L.size()) ? L[i + 1].at - L[i].at : 8.0;
        const double est = std::max(1.0, Syllables(L[i].text) * 0.27 + 0.35);
        return gap <= est * 1.9 ? gap * 0.92 : std::min(gap * 0.92, est * 1.35);
    }

    // Строка без меток слов: доля времени 0…1 → сколько букв спето. Время делится по слогам: гласная — слог,
    // согласные и пробелы — коротко, запятая — вдох, последний слог тянется (так поют концы строк)
    double SyllableChars(const std::wstring& s, double frac) {
        const size_t n = s.size();
        if (n == 0 || frac <= 0) return 0;
        if (frac >= 1) return static_cast<double>(n);
        std::vector<double> w(n);
        size_t lastVowel = n;
        for (size_t k = 0; k < n; ++k) {
            const wchar_t c = s[k];
            w[k] = IsVowel(c) ? 1.0 : std::iswspace(c) ? 0.25 : (c == L',' || c == L';' || c == L':' || c == L'—' || c == L'-') ? 0.6 : (std::iswalpha(c) || (c >= 0x400 && c <= 0x4FF)) ? 0.2 : 0.05;
            if (IsVowel(c)) lastVowel = k;
        }
        if (lastVowel < n) w[lastVowel] += 1.0;
        double total = 0;
        for (const double x : w) total += x;
        double left = frac * total;
        for (size_t k = 0; k < n; ++k) {
            if (left <= w[k]) return static_cast<double>(k) + left / w[k];
            left -= w[k];
        }
        return static_cast<double>(n);
    }

    // Когда кончается пение строки (по метке последнего слова или по прикидке)
    double LineEnd(const std::vector<LyricLine>& L, int i) {
        const auto& w = L[i].words;
        const double nextAt = i + 1 < static_cast<int>(L.size()) ? L[i + 1].at : L[i].at + 8.0;
        if (w.size() > 1) {
            const size_t c0 = std::min(w.back().second, L[i].text.size());
            return c0 >= L[i].text.size() ? w.back().first : std::min(nextAt, w.back().first + 0.5 + 0.09 * static_cast<double>(L[i].text.size() - c0));
        }
        return L[i].at + LineSpan(L, i);
    }

    // Проигрыш: слов сейчас нет (вступление, пустая строка или строка допета, а до следующей ещё долго) — показываем ноту
    bool LyricBreak(const std::vector<LyricLine>& L, int i, double pos) {
        if (L.empty() || g_lyrics.state != 2) return false;
        if (pos + kLyricLead < L[0].at) return L[0].at - pos > 1.5;
        const double nextAt = i + 1 < static_cast<int>(L.size()) ? L[i + 1].at : 1e9;
        if (nextAt - pos < 1.0) return false; // следующая строка вот-вот — нота не мелькает
        if (L[i].text.empty()) return true;
        // допетая строка держится до следующей; нота — только в настоящем проигрыше (до следующей строки ещё долго)
        return pos > LineEnd(L, i) + 4.0 && nextAt - pos > 3.0;
    }
    float g_breakT = 0; // 0 — слова, 1 — нота (плавно)

    // Нота проигрыша: покачивается и «дышит»
    void BreakNote(Graphics& g, const Font* font, RectF r, float a) {
        if (a <= 0.01f) return;
        const float t = static_cast<float>(GetTickCount64() % 100000) / 1000.0f;
        const float bob = std::sin(t * 3.1f) * S(2.2f), pulse = 0.82f + 0.18f * (0.5f + 0.5f * std::sin(t * 3.1f + 1.2f));
        const GraphicsState st = g.Save();
        g.TranslateTransform(r.X + r.Width * 0.5f, r.Y + r.Height * 0.5f + bob);
        g.RotateTransform(std::sin(t * 1.55f) * 7.0f);
        Text1(g, L"♪", font, RectF(-r.Width * 0.5f, -r.Height * 0.5f, r.Width, r.Height), Gray(245, a * pulse), StringAlignmentCenter);
        g.Restore(st);
    }

    // Сколько букв строки уже спето (дробно). Есть время слов — внутри слова буквы идут равномерно по его длительности;
    // нет — оценка по длине строки (тогда это прикидка, а не точное попадание)
    double SungChars(const std::vector<LyricLine>& L, int i, double pos) {
        const auto& line = L[i];
        const size_t n = line.text.size();
        if (n == 0 || pos < line.at) return 0;
        const double nextAt = i + 1 < static_cast<int>(L.size()) ? L[i + 1].at : line.at + 8.0;
        const auto letters = [&](size_t from, size_t to) { // конец слова без хвостовых пробелов
            while (to > from && std::iswspace(line.text[to - 1])) --to;
            return to;
        };
        const auto& w = line.words;
        if (w.size() > 1) {
            if (pos < w[0].first) return static_cast<double>(std::min(w[0].second, n));
            for (size_t k = 0; k < w.size(); ++k) {
                const size_t c0 = std::min(w[k].second, n), c1 = k + 1 < w.size() ? std::min(w[k + 1].second, n) : n;
                if (c0 >= n) return static_cast<double>(n); // метка конца строки
                const double t0 = w[k].first;
                const double t1 = k + 1 < w.size() ? w[k + 1].first : std::min(nextAt, t0 + 0.5 + 0.09 * (c1 - c0)); // у последнего слова без метки конца — прикидка
                if (k + 1 < w.size() && pos >= t1) continue;
                const size_t e = letters(c0, c1);
                const double f = t1 > t0 ? std::clamp((pos - t0) / (t1 - t0), 0.0, 1.0) : 1.0;
                return f >= 1.0 ? static_cast<double>(c1) : c0 + f * static_cast<double>(e - c0);
            }
            return static_cast<double>(n);
        }
        // меток слов нет — заполняем по слогам за время, пока строку поют (а не вспышкой всей строки)
        const double span = LineSpan(L, i);
        if (span <= 0) return static_cast<double>(n);
        return SyllableChars(line.text, std::clamp((pos - line.at) / span, 0.0, 1.0));
    }

    // Насколько строка пропета по времени (0…1) — для сдвига длинной строки: по словам, а без них по прикидке длины
    float LineFrac(const std::vector<LyricLine>& L, int i, double pos) {
        const size_t n = L[i].text.size();
        if (L[i].words.size() > 1) return static_cast<float>(SungChars(L, i, pos) / std::max<size_t>(1, n));
        const double span = LineSpan(L, i);
        return span > 0 ? static_cast<float>(SyllableChars(L[i].text, std::clamp((pos - L[i].at) / span, 0.0, 1.0)) / std::max<size_t>(1, n)) : 1.0f;
    }

    // Ширина без полей GDI+ и с пробелами в конце — чтобы край подсветки стоял ровно на букве
    REAL TypoWidth(Graphics& g, const std::wstring& s, const Font* font) {
        if (s.empty()) return 0;
        StringFormat fmt(StringFormat::GenericTypographic());
        fmt.SetFormatFlags(fmt.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);
        RectF box;
        g.MeasureString(s.c_str(), -1, font, PointF(0, 0), &fmt, &box);
        return box.Width;
    }

    // Строка-караоке (текст по центру r): спетое — ярко, ещё не спетое — серое, на границе — мягкий
    // фиолетовый край шириной в букву, который ползёт по буквам плавно, а не прыгает словами
    void KaraokeLine(Graphics& g, const std::wstring& s, const Font* font, RectF r, double sung, float fade, int dim, float dimA) {
        Text1(g, s, font, r, Gray(dim, fade * dimA), StringAlignmentCenter);
        if (sung <= 0.001 || s.empty()) return;
        const size_t whole = std::min(static_cast<size_t>(sung), s.size());
        const REAL full = TypoWidth(g, s, font), start = r.X + (r.Width - full) * 0.5f;
        const REAL w0 = TypoWidth(g, s.substr(0, whole), font);
        const REAL w1 = whole < s.size() ? TypoWidth(g, s.substr(0, whole + 1), font) : w0;
        const REAL edge = start + w0 + (w1 - w0) * static_cast<REAL>(sung - static_cast<double>(whole));
        const bool done = sung >= static_cast<double>(s.size()) - 0.001;
        const REAL feather = done ? 0 : std::max(S(6), (w1 - w0) * 1.2f);
        const GraphicsState gs = g.Save();
        const REAL top = r.Y - r.Height, hh = r.Height * 3;
        if (edge - feather > start - S(4)) {
            g.SetClip(RectF(start - S(4), top, edge - feather - start + S(4) + (done ? S(8) : 0), hh), CombineModeIntersect);
            Text1(g, s, font, r, Gray(252, fade), StringAlignmentCenter);
        }
        g.Restore(gs);
        constexpr int kSlices = 7;
        for (int k = 0; k < kSlices && feather > 0; ++k) {
            const float t = (k + 0.5f) / kSlices; // 0 — у спетого, 1 — у серого
            const REAL x = edge - feather + feather * k / kSlices;
            const GraphicsState cs = g.Save();
            g.SetClip(RectF(x, top, feather / kSlices + 0.5f, hh), CombineModeIntersect);
            const auto mix = [t](int p, int q) { return static_cast<BYTE>(p + (q - p) * t); };
            const float al = fade * (1.0f - t * t);
            Text1(g, s, font, r, Color(static_cast<BYTE>(255 * Clamp01(al)), mix(255, 165), mix(255, 139), 255), StringAlignmentCenter);
            g.Restore(cs);
        }
    }

    // Колонка со словами справа от плеера: текущая строка крупно по центру, соседние мельче и тусклее,
    // строки плавно уезжают вверх
    void LyricsBlock(Graphics& g, const View& v, RectF area, float a) {
        std::lock_guard lock(g_lyrics.mutex);
        const auto& L = g_lyrics.lines;
        const auto status = [&](const char* ru) { Text1(g, Tw(ru), g_fonts.tiny.get(), area, Gray(150, a), StringAlignmentCenter, true); };
        if (!v.track.present) return status("Включи музыку — здесь появятся слова");
        if (g_lyrics.state <= 1) return status("Ищу текст песни…");
        if (g_lyrics.state == 4 || L.empty()) return status(g_lyrics.offline ? "Нет интернета — текст не найти" : "Текст этой песни не нашёлся");
        const GraphicsState saved = g.Save();
        g.SetClip(area);
        const REAL lineH = S(22), cy = area.Y + area.Height * 0.5f, cx = area.X + area.Width * 0.5f;
        const float scroll = g_lyrics.state == 2 ? g_lyricScroll : 1.0f;
        const int first = std::max(0, static_cast<int>(std::floor(scroll)) - 3), last = std::min(static_cast<int>(L.size()) - 1, static_cast<int>(std::ceil(scroll)) + 3);
        for (int i = first; i <= last; ++i) {
            const float d = std::fabs(i - scroll);
            const float focus = g_lyrics.state == 2 ? Clamp01(1.0f - d) : 0.0f;  // 1 — строка, которая звучит
            const float fade = a * Clamp01(1.0f - (d - 1.0f) * 0.8f);              // дальше соседних — тает к краям
            if (fade <= 0.01f) continue;
            const std::wstring line = L[i].text.empty() ? L"\u266A" : L[i].text;
            const REAL fit = std::min(1.0f, (area.Width - S(4)) / std::max(S(1), TextWidth(g, line, g_fonts.lyric.get()))); // \u0434\u043B\u0438\u043D\u043D\u0430\u044F \u0441\u0442\u0440\u043E\u043A\u0430 \u0443\u043C\u0435\u043D\u044C\u0448\u0430\u0435\u0442\u0441\u044F, \u0430 \u043D\u0435 \u043E\u0431\u0440\u0435\u0437\u0430\u0435\u0442\u0441\u044F
            const REAL scale = (0.76f + 0.24f * focus) * std::max(0.62f, fit);
            const GraphicsState st = g.Save();
            g.TranslateTransform(cx, cy + (i - scroll) * lineH);
            g.ScaleTransform(scale, scale);
            const REAL w = area.Width / scale, h = lineH * 1.3f / scale;
            const int nowLine = g_lyrics.state == 2 && g_breakT < 0.5f ? LyricIndex(v.position) : -1;
            if (i == nowLine && !L[i].text.empty()) // звучащая строка — по буквам
                KaraokeLine(g, line, g_fonts.lyric.get(), RectF(-w * 0.5f, -h * 0.5f, w, h), SungChars(L, i, v.position + kLetterLead), fade, 150, 0.75f);
            else
            Text1(g, line, g_fonts.lyric.get(), RectF(-w * 0.5f, -h * 0.5f, w, h), Gray(130 + static_cast<int>(122 * focus), fade * (0.5f + 0.5f * focus)), StringAlignmentCenter);
            g.Restore(st);
        }
        if (g_lyrics.state == 2 && g_breakT > 0.01f) { // нота — между допетой строкой и следующей
            const int now = LyricIndex(v.position);
            const REAL ny = cy + (static_cast<float>(now) + (v.position + kLyricLead < L[0].at ? -0.5f : 0.5f) - scroll) * lineH;
            BreakNote(g, g_fonts.lyric.get(), RectF(cx - S(20), ny - S(13), S(40), S(26)), a * g_breakT);
        }
        g.Restore(saved);
    }

    // ---- «Полка»
    void TrayIcon(Graphics& g, REAL cx, REAL cy, const Color& c) {
        RPen pen(c, S(2.2f));
        g.DrawLine(&pen, cx, cy - S(10), cx, cy + S(1));
        PointF head[] = { { cx - S(5), cy - S(4) }, { cx, cy + S(1) }, { cx + S(5), cy - S(4) } };
        g.DrawLines(&pen, head, 3);
        PointF tray[] = { { cx - S(11), cy }, { cx - S(11), cy + S(8) }, { cx + S(11), cy + S(8) }, { cx + S(11), cy } };
        g.DrawLines(&pen, tray, 4);
    }

    void ShelfPage(Graphics& g, RectF area, float a, int hover, bool dragOver, std::vector<Hit>* hits) {
        const bool empty = true; // полки больше нет: это зона удаления
        if (empty) { // «вырез»: тихая зона, с файлом над ней — краснеет
            static float s_drag = 0; // наведение с файлом — плавно, а не рывком
            s_drag += ((dragOver ? 1.0f : 0.0f) - s_drag) * 0.22f;
            const float d = s_drag;
            const auto red = [&](float al) { return Rgb(255, 92, 110, al); };
            GraphicsPath p;
            Rounded(p, area.X, area.Y, area.Width, area.Height, S(18));
            SolidBrush base(Gray(255, a * 0.045f * (1.0f - d)));
            g.FillPath(&base, &p);
            if (d > 0.01f) { SolidBrush hotFill(red(a * 0.12f * d)); g.FillPath(&hotFill, &p); }
            Pen edge(d > 0.01f ? red(a * (0.08f + 0.5f * d)) : Gray(255, a * 0.08f), S(1));
            g.DrawPath(&edge, &p);
            const REAL r = S(22) + S(2) * d, cx = area.X + S(18) + S(22), cy = area.Y + area.Height * 0.5f;
            SolidBrush disc(d > 0.01f ? red(a * (0.08f + 0.2f * d)) : Gray(255, a * 0.08f));
            g.FillEllipse(&disc, cx - r, cy - r, 2 * r, 2 * r);
            GlyphGdi(g, Glyphs::Id::Trash, cx, cy, S(20), d > 0.5f ? Rgb(255, 140, 150, a) : Gray(255, a * 0.9f));
            (void)&TrayIcon;
            const REAL tx = cx + S(22) + S(16), tw = area.GetRight() - tx - S(14);
            Text1(g, Tw(dragOver ? "Отпусти — удалю навсегда" : "Перетащи сюда — удалю навсегда"), g_fonts.label.get(), RectF(tx, cy - S(20), tw, S(20)), d > 0.5f ? Rgb(255, 160, 170, a) : Gray(255, a));
            Text1(g, Tw("Файлы и папки удаляются насовсем, мимо корзины"), g_fonts.rowMeta.get(), RectF(tx, cy + S(2), tw, S(17)), Gray(255, a * 0.45f));
            return;
        }
        const int n = static_cast<int>(g_shelf.size());
        const REAL gap = S(8), tileW = std::min(S(78), (area.Width - gap * (n - 1)) / n), tileH = area.Height;
        const REAL startX = area.X + (area.Width - (tileW * n + gap * (n - 1))) * 0.5f;
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        for (int i = 0; i < n; ++i) {
            const auto& it = g_shelf[i];
            const RectF tile(startX + i * (tileW + gap), area.Y, tileW, tileH);
            const bool hot = hover == kItem + i || hover == kRemove + i;
            if (hot) {
                GraphicsPath p;
                Rounded(p, tile.X, tile.Y, tile.Width, tile.Height, S(12));
                SolidBrush b(Gray(34, a));
                g.FillPath(&b, &p);
            }
            const REAL icon = std::min(S(38), tileW - S(10));
            RectF box(tile.X + (tileW - icon) * 0.5f, tile.Y + S(5), icon, icon);
            if (it.thumb && it.thumb->bmp) {
                const REAL iw = static_cast<REAL>(it.thumb->bmp->GetWidth()), ih = static_cast<REAL>(it.thumb->bmp->GetHeight());
                const REAL k = std::min(icon / iw, icon / ih);
                DrawFaded(g, it.thumb->bmp.get(), RectF(box.X + (icon - iw * k) * 0.5f, box.Y + (icon - ih * k) * 0.5f, iw * k, ih * k), a);
            } else {
                GraphicsPath p;
                Rounded(p, box.X + icon * 0.15f, box.Y, icon * 0.7f, icon, S(6));
                SolidBrush b(Gray(70, a));
                g.FillPath(&b, &p);
            }
            Text1(g, it.name, g_fonts.tiny.get(), RectF(tile.X + S(3), box.GetBottom() + S(3), tileW - S(6), S(15)), Gray(225, a), StringAlignmentCenter);
            AddHit(hits, tile, kItem + i);
            if (hot) { // видимая кнопка «убрать с полки»
                const REAL r = S(8), cx = tile.GetRight() - S(9), cy = tile.Y + S(9);
                SolidBrush b(Gray(hover == kRemove + i ? 90 : 60, a));
                g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
                RPen pen(Gray(240, a), S(1.5f));
                g.DrawLine(&pen, cx - S(3), cy - S(3), cx + S(3), cy + S(3));
                g.DrawLine(&pen, cx + S(3), cy - S(3), cx - S(3), cy + S(3));
                AddHit(hits, RectF(cx - r, cy - r, 2 * r, 2 * r), kRemove + i);
            }
        }
    }

    // ---- «Погода»
    void SkyIcon(Graphics& g, Weather::Sky sky, bool night, REAL cx, REAL cy, REAL r, float a) {
        using Weather::Sky;
        if (sky == Sky::Clear || sky == Sky::PartlyCloudy) {
            const REAL sr = sky == Sky::Clear ? r * 0.62f : r * 0.46f;
            const REAL sx = sky == Sky::Clear ? cx : cx - r * 0.32f, sy = sky == Sky::Clear ? cy : cy - r * 0.3f;
            if (night) {
                SolidBrush moon(Rgb(226, 222, 255, a));
                g.FillEllipse(&moon, sx - sr, sy - sr, 2 * sr, 2 * sr);
                SolidBrush cut(Color(255, 0, 0, 0)); // фон чёрный — вырезаем серп
                g.FillEllipse(&cut, sx - sr * 0.45f, sy - sr * 1.25f, 2 * sr, 2 * sr);
            } else {
                LinearGradientBrush b(PointF(sx - sr, sy - sr), PointF(sx + sr, sy + sr), Rgb(255, 214, 90, a), Rgb(255, 146, 64, a));
                g.FillEllipse(&b, sx - sr, sy - sr, 2 * sr, 2 * sr);
            }
        }
        if (sky != Sky::Clear) {
            const bool dark = sky == Sky::Rain || sky == Sky::Thunder;
            SolidBrush c(Gray(dark ? 165 : 222, a));
            const REAL by = cy + r * 0.05f;
            g.FillEllipse(&c, cx - r * 0.85f, by - r * 0.15f, r * 0.9f, r * 0.62f);
            g.FillEllipse(&c, cx - r * 0.42f, by - r * 0.55f, r * 0.92f, r * 0.92f);
            g.FillEllipse(&c, cx + r * 0.05f, by - r * 0.28f, r * 0.8f, r * 0.75f);
            g.FillRectangle(&c, cx - r * 0.55f, by + r * 0.05f, r * 1.1f, r * 0.42f);
            const REAL ly = by + r * 0.62f;
            if (sky == Sky::Rain || sky == Sky::Drizzle || sky == Sky::Thunder) {
                RPen drop(Rgb(120, 170, 255, a), S(1.6f));
                for (int i = 0; i < 3; ++i) g.DrawLine(&drop, cx - r * 0.4f + i * r * 0.4f, ly, cx - r * 0.5f + i * r * 0.4f, ly + r * 0.3f);
            } else if (sky == Sky::Snow) {
                SolidBrush flake(Gray(250, a));
                for (int i = 0; i < 3; ++i) g.FillEllipse(&flake, cx - r * 0.45f + i * r * 0.4f, ly, r * 0.16f, r * 0.16f);
            } else if (sky == Sky::Fog) {
                RPen fog(Gray(200, a), S(1.6f));
                g.DrawLine(&fog, cx - r * 0.6f, ly + r * 0.05f, cx + r * 0.6f, ly + r * 0.05f);
                g.DrawLine(&fog, cx - r * 0.4f, ly + r * 0.25f, cx + r * 0.5f, ly + r * 0.25f);
            }
            if (sky == Sky::Thunder) {
                SolidBrush bolt(Rgb(255, 210, 80, a));
                PointF z[] = { { cx + r * 0.05f, ly - r * 0.05f }, { cx - r * 0.15f, ly + r * 0.3f }, { cx + r * 0.02f, ly + r * 0.3f }, { cx - r * 0.1f, ly + r * 0.6f }, { cx + r * 0.22f, ly + r * 0.18f }, { cx + r * 0.05f, ly + r * 0.18f } };
                g.FillPolygon(&bolt, z, 6);
            }
        }
    }

    void WeatherPage(Graphics& g, const Weather::Today& w, RectF area, float a) {
        if (!w.ready) { Text1(g, Tw("Погода ещё загружается"), g_fonts.label.get(), area, Gray(200, a), StringAlignmentCenter); return; }
        const REAL mid = area.Y + area.Height * 0.5f;
        SkyIcon(g, w.sky, w.night, area.X + S(20), mid - S(2), S(20), a);
        const std::wstring t = Temp(w.temperature);
        const REAL tx = area.X + S(48), tw = TextWidth(g, t, g_fonts.big.get());
        Text1(g, t, g_fonts.big.get(), RectF(tx, mid - S(22), tw + S(4), S(40)), Gray(250, a));
        const int n = std::max(0, std::min<int>(4, static_cast<int>(w.next.size()) - 1));
        const REAL colW = S(32), right = area.GetRight();
        const REAL ix = tx + tw + S(10), iw = std::max(S(40), right - n * colW - S(8) - ix); // не наезжать на часы справа
        Text1(g, Text::ToWide(w.description), g_fonts.label.get(), RectF(ix, mid - S(22), iw, S(18)), Gray(235, a));
        wchar_t line[96];
        swprintf(line, 96, L"%ls %ls · %ls %ls", Tw("днём").c_str(), Temp(w.high).c_str(), Tw("ночью").c_str(), Temp(w.low).c_str());
        Text1(g, line, g_fonts.tiny.get(), RectF(ix, mid - S(4), iw, S(15)), Gray(165, a));
        Text1(g, Text::ToWide(Lang::IsEnglish() ? Lang::Latin(w.city) : w.city), g_fonts.tiny.get(), RectF(ix, mid + S(10), iw, S(15)), Gray(130, a));
        for (int i = 0; i < n; ++i) {
            const auto& hv = w.next[i + 1];
            const REAL x = right - (n - i) * colW;
            wchar_t hh[8];
            swprintf(hh, 8, L"%02d", hv.hour);
            Text1(g, hh, g_fonts.tiny.get(), RectF(x, mid - S(28), colW, S(14)), Gray(140, a), StringAlignmentCenter);
            SkyIcon(g, hv.sky, hv.night, x + colW * 0.5f, mid - S(2), S(8.5f), a);
            Text1(g, Temp(hv.temperature), g_fonts.tiny.get(), RectF(x, mid + S(12), colW, S(14)), Gray(225, a), StringAlignmentCenter);
        }
    }

    // ---- «Напоминания»
    // «Таймер» по его образцу: кольцо прогресса с процентом, крупно «осталось», имя и когда будет готово, «+ 1 мин» / «Пауза» / «Стоп»
    void TimersPage(Graphics& g, const std::vector<Skills::Countdown>& timers, RectF area, float a, int hover, std::vector<Hit>* hits) {
        if (timers.empty()) {
            Text1(g, Tw("Нет таймеров"), g_fonts.rowName.get(), area, Gray(255, a * 0.5f), StringAlignmentCenter);
            return;
        }
        const auto& t = timers[0];
        const Clock now = NowMs();
        const ULONGLONG left = t.paused ? t.pausedLeft : (t.end > now ? t.end - now : 0);
        const float done = t.length ? Clamp01(1.0f - static_cast<float>(left) / static_cast<float>(t.length)) : 0.0f;
        // кольцо: сколько прошло — цветом обложки, в середине проценты
        const REAL dial = std::min(area.Height - S(4), S(76)), dr = dial * 0.5f, dcx = area.X + dr, dcy = area.Y + area.Height * 0.5f, rr = dr - S(4);
        RPen track(Gray(255, a * 0.08f), S(5));
        g.DrawEllipse(&track, dcx - rr, dcy - rr, rr * 2, rr * 2);
        if (done > 0.003f) {
            if (!t.paused) { RPen glow(GlowColor(a * 0.18f), S(10)); g.DrawArc(&glow, dcx - rr, dcy - rr, rr * 2, rr * 2, -90.0f, 360.0f * done); }
            RPen arc(t.paused ? Gray(255, a * 0.35f) : GlowColor(a), S(5));
            g.DrawArc(&arc, dcx - rr, dcy - rr, rr * 2, rr * 2, -90.0f, 360.0f * done);
        }
        Text1(g, std::to_wstring(static_cast<int>(done * 100 + 0.5f)) + L"%", g_fonts.rowMeta.get(), RectF(dcx - dr, dcy - S(9), dial, S(18)), Gray(255, a * 0.7f), StringAlignmentCenter);
        // справа: «+1 мин», «Стоп» и главная кнопка пауза/дальше
        const REAL mr = S(20), mcx = area.GetRight() - mr;
        CutMainBtn(g, mcx, dcy, mr, !t.paused, hover == kTimerPause, hover == kTimerPause && g_pressed == kTimerPause, a);
        AddHit(hits, RectF(mcx - mr, dcy - mr, mr * 2, mr * 2), kTimerPause);
        const REAL bx = CutBtnRow(g, mcx - mr - S(10), dcy, { { Tw("Стоп"), kTimerX }, { L"+ " + Tw("1 мин"), kTimerAdd } }, hover, hits, a);
        // посередине: сколько осталось крупно, под ним — что за таймер и когда будет готово
        const REAL tx = dcx + dr + S(18), tw = std::max(S(20), bx - tx);
        Text1(g, SwText(left, false), g_fonts.bigNum.get(), RectF(tx, area.Y + S(9), tw, S(44)), Gray(255, a * (t.paused ? 0.75f : 1.0f)));
        std::wstring sub = Tw(t.paused ? "на паузе" : "осталось");
        if (!t.about.empty()) sub += L" · «" + Text::ToWide(t.about) + L"»";
        if (!t.paused) {
            SYSTEMTIME lt{}; GetLocalTime(&lt);
            FILETIME ft{}; SystemTimeToFileTime(&lt, &ft);
            ULARGE_INTEGER u{ { ft.dwLowDateTime, ft.dwHighDateTime } };
            u.QuadPart += static_cast<ULONGLONG>(left) * 10000ULL;
            ft = { u.LowPart, u.HighPart };
            FileTimeToSystemTime(&ft, &lt);
            wchar_t at[16]; swprintf(at, 16, L"%02d:%02d", lt.wHour, lt.wMinute);
            sub += L" · " + Tw("готово в") + L" " + at;
        }
        if (timers.size() > 1) sub += L" · " + Tw("ещё") + L" " + std::to_wstring(timers.size() - 1);
        Text1(g, sub, g_fonts.rowMeta.get(), RectF(tx + S(2), area.Y + S(55), tw, S(18)), Gray(255, a * 0.45f));
    }

    // ---- «Секундомер»
    void StopwatchPage(Graphics& g, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const ULONGLONG ms = g_sw.Elapsed();
        const int count = static_cast<int>(g_sw.laps.size());
        // кольцо: тихая дорожка, дуга текущей минуты градиентом со светящимся концом, 12 точек-часов; в середине — номер круга
        const REAL dial = std::min(area.Height - S(4), S(76)), dr = dial * 0.5f, dcx = area.X + dr, dcy = area.Y + area.Height * 0.5f;
        {
            const Color gc = GlowColor(1.0f);
            for (int k = 3; k >= 1; --k) {
                const REAL e = S(2.4f) * k;
                SolidBrush halo(WithA(gc, a * (g_sw.running ? 0.08f : 0.045f) / k));
                g.FillEllipse(&halo, dcx - dr - e, dcy - dr - e, dial + 2 * e, dial + 2 * e);
            }
            LinearGradientBrush face(PointF(dcx, dcy - dr), PointF(dcx, dcy + dr), Rgb(36, 36, 42, a), Rgb(14, 14, 18, a));
            g.FillEllipse(&face, dcx - dr, dcy - dr, dial, dial);
            { Pen rim(Rgb(255, 255, 255, a * 0.08f), S(1)); g.DrawEllipse(&rim, dcx - dr + S(0.5f), dcy - dr + S(0.5f), dial - S(1), dial - S(1)); }
            const REAL ar = dr - S(4.5f);
            RPen track(Rgb(255, 255, 255, a * 0.06f), S(2));
            g.DrawEllipse(&track, dcx - ar, dcy - ar, ar * 2, ar * 2);
            for (int i = 0; i < 12; ++i) {
                const float ang = i * 30.0f * 3.14159265f / 180.0f;
                const REAL r = dr - S(12), d = i % 3 == 0 ? S(2.2f) : S(1.4f);
                SolidBrush dot(Gray(i % 3 == 0 ? 150 : 80, a));
                g.FillEllipse(&dot, dcx + std::sin(ang) * r - d * 0.5f, dcy - std::cos(ang) * r - d * 0.5f, d, d);
            }
            // показанная доля минуты догоняет настоящую: на сбросе дуга плавно сворачивается, а не прыгает
            static float s_shown = 0;
            static ULONGLONG s_last = GetTickCount64();
            const ULONGLONG nowTick = GetTickCount64();
            const float fdt = std::min(0.05f, (nowTick - s_last) / 1000.0f);
            s_last = nowTick;
            const float target = static_cast<float>(ms % 60000) / 60000.0f;
            if (g_sw.running && target >= s_shown - 0.5f) s_shown = target;
            else s_shown += (target - s_shown) * (1.0f - std::exp(-fdt * 7.0f));
            const float pulse = g_sw.running ? 1.0f : 0.7f + 0.3f * std::sin(static_cast<float>(nowTick % 100000) / 1000.0f * 2.2f); // на паузе — «дышит»
            const float sweep = s_shown * 360.0f;
            const float hand = s_shown * 2.0f * 3.14159265f;
            const REAL tx = dcx + std::sin(hand) * ar, ty = dcy - std::cos(hand) * ar;
            if (sweep > 0.5f) {
                RPen arcGlow(WithA(gc, a * 0.18f * pulse), S(7));
                arcGlow.SetStartCap(LineCapRound);
                arcGlow.SetEndCap(LineCapRound);
                g.DrawArc(&arcGlow, dcx - ar, dcy - ar, ar * 2, ar * 2, -90.0f, sweep);
                RPen arc(WithA(gc, a * pulse), S(2.4f));
                arc.SetStartCap(LineCapRound);
                arc.SetEndCap(LineCapRound);
                g.DrawArc(&arc, dcx - ar, dcy - ar, ar * 2, ar * 2, -90.0f, sweep);
            }
            if (g_sw.running || ms > 0) { // светящийся конец дуги
                for (int k = 3; k >= 1; --k) {
                    SolidBrush glow(WithA(gc, a * 0.16f * pulse));
                    const REAL gr = S(1.8f) * k + S(2);
                    g.FillEllipse(&glow, tx - gr, ty - gr, gr * 2, gr * 2);
                }
                SolidBrush tip(Gray(250, a));
                g.FillEllipse(&tip, tx - S(2.6f), ty - S(2.6f), S(5.2f), S(5.2f));
            }
            if (count > 0) {
                Text1(g, std::to_wstring(count + 1), g_fonts.title.get(), RectF(dcx - dr, dcy - S(11), dial, S(18)), Gray(235, a), StringAlignmentCenter);
                Text1(g, Tw("круг"), g_fonts.tiny.get(), RectF(dcx - dr, dcy + S(4), dial, S(13)), Gray(130, a), StringAlignmentCenter);
            }
        }
        // справа: «Круг», «Сброс» и главная кнопка; посередине минуты и секунды крупно, десятые тише, под ними — круг или подсказка
        area.X += dial + S(18);
        area.Width -= dial + S(18);
        const REAL mr = S(20), mcx = area.GetRight() - mr;
        CutMainBtn(g, mcx, dcy, mr, g_sw.running, hover == kSwStart, hover == kSwStart && g_pressed == kSwStart, a);
        AddHit(hits, RectF(mcx - mr, dcy - mr, mr * 2, mr * 2), kSwStart);
        const REAL bx = CutBtnRow(g, mcx - mr - S(10), dcy, { { Tw("Сброс"), kSwReset }, { Tw("Круг"), kSwLap } }, hover, hits, a);
        const REAL tw = std::max(S(20), bx - area.X);
        const std::wstring full = SwText(ms, true);
        const size_t dot = full.rfind(L'.');
        const std::wstring head = dot == std::wstring::npos ? full : full.substr(0, dot), tail = dot == std::wstring::npos ? L"" : full.substr(dot);
        const RectF timeBox(area.X, area.Y + S(9), tw, S(44));
        Text1(g, head, g_fonts.bigNum.get(), timeBox, Gray(255, a * (g_sw.running ? 1.0f : 0.8f)));
        const REAL hw = TextWidth(g, head, g_fonts.bigNum.get());
        Text1(g, tail, g_fonts.mTitle.get(), RectF(area.X + hw - S(8), timeBox.Y + S(5), S(50), timeBox.Height), Gray(255, a * 0.45f));
        const std::wstring sub = count > 0 ? Tw("круг") + L" " + std::to_wstring(count) + L"  " + SwText(g_sw.laps[count - 1], true)
            : Tw(g_sw.running ? "идёт" : ms > 0 ? "на паузе" : "нажми, чтобы начать");
        Text1(g, sub, g_fonts.rowMeta.get(), RectF(area.X + S(2), area.Y + S(55), tw, S(18)), Gray(255, a * 0.45f));
    }

    // ---- «Помодоро»
    void PomodoroPage(Graphics& g, RectF area, float a, int hover, std::vector<Hit>* hits) {
        if (!g_pomo.synced) { g_pomo.synced = true; if (!g_pomo.running && g_pomo.phase == 0 && g_pomo.session == 1) g_pomo.left = Pomodoro::Len(0); }
        const REAL split = area.X + area.Width * 0.5f;
        wchar_t head[96];
        if (g_pomo.phase == 0) swprintf(head, 96, L"%ls · %d %ls 4", Tw("Фокус").c_str(), g_pomo.session, Tw("из").c_str());
        else swprintf(head, 96, L"%ls", Tw(g_pomo.phase == 1 ? "Короткий перерыв" : "Длинный перерыв").c_str());
        Text1(g, head, g_fonts.tiny.get(), RectF(area.X, area.Y - S(2), split - area.X, S(15)), Gray(150, a));
        const ULONGLONG left = g_pomo.Left(), len = Pomodoro::Len(g_pomo.phase);
        const std::wstring big = SwText(left, false);
        const REAL bigW = TextWidth(g, big, g_fonts.big.get());
        Text1(g, big, g_fonts.big.get(), RectF(area.X - S(2), area.Y + S(10), bigW + S(4), S(36)), Gray(250, a));
        const char* status = g_pomo.running ? "идёт" : left == len ? "готов" : "пауза";
        Text1(g, Tw(status), g_fonts.tiny.get(), RectF(area.X + bigW + S(8), area.Y + S(24), split - area.X - bigW - S(12), S(16)), g_pomo.running ? Grad(0.4f, a) : Gray(150, a)); // мелко, у нижнего края цифр
        Bar(g, area.X, split - S(14), area.GetBottom() - S(4), 1.0f - static_cast<float>(left) / static_cast<float>(len), a, S(3));
        // правая половина
        Pen sep(Gray(40, a), S(1));
        g.DrawLine(&sep, split, area.Y, split, area.GetBottom());
        const REAL rx = split + S(14), rw = area.GetRight() - rx;
        const REAL pr = S(13);
        const RectF start(area.GetRight() - S(30) - pr * 2, area.Y - S(2), pr * 2, pr * 2);
        RoundPlay(g, start.X + pr, start.Y + pr, pr, g_pomo.running, hover == kPomoStart, a);
        AddHit(hits, start, kPomoStart);
        const RectF reset(area.GetRight() - S(22), area.Y + S(1), S(21), S(21));
        if (hover == kPomoReset) { SolidBrush rb(Gray(36, a)); g.FillEllipse(&rb, reset); }
        { // стрелка «сначала»
            RPen pen(Gray(235, a), S(1.5f));
            const REAL c = reset.X + reset.Width * 0.5f, m = reset.Y + reset.Height * 0.5f, r = S(5);
            g.DrawArc(&pen, c - r, m - r, 2 * r, 2 * r, -60, 290);
            g.DrawLine(&pen, c + r * 0.5f, m - r * 0.87f, c + r * 0.5f + S(3), m - r * 0.87f - S(1));
        }
        AddHit(hits, reset, kPomoReset);
        // пока не начали — выбор длины фокуса: 15 · 30 · 60 и «−5 / +5» для своего времени
        if (!g_pomo.running && g_pomo.phase == 0 && g_pomo.session == 1 && left == len) {
            const int cur = Pomodoro::FocusMinutes();
            const int presets[] = { 15, 30, 60 };
            // ряд целиком в правой половине: ширины считаем от свободного места, а не заранее (раньше вылезал за край)
            const REAL cy = area.Y + S(30), ch = S(19), gap = S(4), pm = S(20);
            const REAL labelW = S(46);
            const REAL presetW = std::max(S(22), (rw - labelW - pm * 2 - gap * 5) / 3);
            REAL x = rx;
            for (int i = 0; i < 3; ++i) {
                const RectF r(x, cy, presetW, ch);
                ChoiceWord(g, r, std::to_wstring(presets[i]), presets[i] == cur, hover == kPomoMin + i, a);
                AddHit(hits, r, kPomoMin + i);
                x += presetW + gap;
            }
            const RectF minus(x + gap, cy, pm, ch), plus(area.GetRight() - pm, cy, pm, ch);
            Pill(g, minus, L"−", false, hover == kPomoMinus, a);
            AddHit(hits, minus, kPomoMinus);
            Text1(g, std::to_wstring(cur) + L" " + Tw("мин"), g_fonts.tiny.get(), RectF(minus.GetRight(), cy + S(2), plus.X - minus.GetRight(), ch), Gray(200, a), StringAlignmentCenter);
            Pill(g, plus, L"+", false, hover == kPomoPlus, a);
            AddHit(hits, plus, kPomoPlus);
            return;
        }
        // 4 фокуса и длинный перерыв
        const REAL dy = area.Y + S(38), segW = (rw - S(4) * 4) / 5;
        for (int i = 0; i < 5; ++i) {
            const REAL x = rx + i * (segW + S(4));
            const bool done = i < g_pomo.session - 1 || (i == 4 && g_pomo.phase == 2);
            const bool cur = (i == g_pomo.session - 1 && g_pomo.phase != 2) || (i == 4 && g_pomo.phase == 2);
            RPen pen(done ? Grad(i / 4.0f, a) : cur ? Gray(150, a) : Gray(55, a), S(5));
            g.DrawLine(&pen, x + S(3), dy, x + segW - S(3), dy);
            Text1(g, i < 4 ? std::to_wstring(i + 1) : Tw("отдых"), g_fonts.tiny.get(), RectF(x - S(6), dy + S(6), segW + S(12), S(15)), Gray(cur ? 230 : 130, a), StringAlignmentCenter); // «длинный» не влезал — обрезался в «длин…»
        }
    }

    // ---- «Вода»
    void WaterPage(Graphics& g, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const float k = static_cast<float>(g_water.ml) / g_water.goal;
        wchar_t big[32], goal[32], line[96];
        swprintf(big, 32, L"%.2f", g_water.ml / 1000.0);
        swprintf(goal, 32, L"/ %.1f %ls", g_water.goal / 1000.0, Tw("л").c_str());
        const REAL bigW = TextWidth(g, big, g_fonts.big.get());
        Text1(g, big, g_fonts.big.get(), RectF(area.X - S(2), area.Y - S(4), bigW + S(4), S(36)), Gray(250, a));
        Text1(g, goal, g_fonts.tiny.get(), RectF(area.X + bigW + S(2), area.Y + S(8), S(80), S(18)), Gray(150, a));
        const REAL leftW = area.Width - S(80);
        swprintf(line, 96, L"%ls · %d%%", Tw("Сегодня").c_str(), static_cast<int>(std::lround(k * 100)));
        Text1(g, line, g_fonts.tiny.get(), RectF(area.X, area.Y + S(28), leftW, S(14)), Gray(150, a));
        Bar(g, area.X, area.X + leftW - S(10), area.Y + S(44), k, a, S(3.5f));
        const RectF drink(area.X, area.GetBottom() - S(19), S(86), S(19));
        Pill(g, drink, Tw("+ стакан"), true, hover == kDrink, a);
        AddHit(hits, drink, kDrink);
        const RectF undo(drink.GetRight() + S(6), drink.Y, S(70), S(19));
        Pill(g, undo, Tw("отменить"), false, hover == kUndo, a);
        AddHit(hits, undo, kUndo);
        const RectF bell(undo.GetRight() + S(6), drink.Y, S(104), S(19));
        Pill(g, bell, Tw(g_water.bell ? "напоминать: да" : "напоминать: нет"), false, hover == kBell, a);
        AddHit(hits, bell, kBell);
        // кольцо справа
        const REAL r = std::min(area.Height * 0.5f - S(4), S(28)), cx = area.GetRight() - r - S(4), cy = area.Y + area.Height * 0.5f;
        Pen rail(Gray(45, a), S(5));
        g.DrawEllipse(&rail, cx - r, cy - r, 2 * r, 2 * r);
        if (k > 0.005f) {
            LinearGradientBrush b(PointF(cx - r, cy - r), PointF(cx + r, cy + r), Rgb(96, 165, 250, a), Grad(0, a));
            RPen arc(&b, S(5));
            g.DrawArc(&arc, cx - r, cy - r, 2 * r, 2 * r, -90, 360 * Clamp01(k));
        }
        Text1(g, std::to_wstring(g_water.cups), g_fonts.title.get(), RectF(cx - r, cy - r * 0.6f, 2 * r, r), Gray(250, a), StringAlignmentCenter);
        DropShape(g, cx, cy + r * 0.42f, S(4.5f), Rgb(96, 165, 250, a), true);
    }

    // ---- настройки островка прямо в нём
    struct Chip { const char* ru; const char* key; const char* def; };
    const Chip kChips[] = {
        { "Музыка", "notch_music", "1" }, { "Удаление", "notch_shelf", "1" }, { "Погода", "notch_weather", "1" }, { "Напоминания", "notch_timers", "1" },
        { "Секундомер", "notch_stopwatch", "1" }, { "Фокусировка", "notch_pomodoro", "1" }, { "Загрузки", "notch_downloads", "1" },
        { "Текст песен", "notch_lyrics", "0" }, { "Раскладка", "notch_layout", "1" }, { "Зарядка", "notch_power", "1" },
        { "Крупнее", "notch_size", "0" },
    };

    void ConfigPage(Graphics& g, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const int n = static_cast<int>(std::size(kChips)), cols = 3, rows = (n + cols - 1) / cols;
        const REAL cellW = area.Width / cols, rowH = std::min(S(18), area.Height / rows);
        for (int i = 0; i < n; ++i) {
            const REAL x = area.X + (i % cols) * cellW, y = area.Y + (i / cols) * rowH;
            const RectF cell(x, y, cellW - S(8), rowH);
            const bool on = Opt(kChips[i].key, kChips[i].def), hot = hover == kChip + i;
            if (hot) { GraphicsPath hp; Rounded(hp, cell.X - S(4), cell.Y, cell.Width + S(6), cell.Height, S(6)); SolidBrush hb(Gray(26, a)); g.FillPath(&hb, &hp); }
            // переключатель: дорожка и шарик
            const REAL tw = S(20), th = S(11), tx = cell.X, ty = y + (rowH - th) * 0.5f;
            GraphicsPath track;
            Rounded(track, tx, ty, tw, th, th * 0.5f);
            if (on) { LinearGradientBrush b(PointF(tx, 0), PointF(tx + tw, 0), Grad(0, a), Grad(1, a)); g.FillPath(&b, &track); }
            else { Pen p(Gray(110, a), S(1)); g.DrawPath(&p, &track); }
            const REAL kr = th * 0.32f, kx = on ? tx + tw - th * 0.5f : tx + th * 0.5f;
            SolidBrush knob(on ? Rgb(255, 255, 255, a) : Gray(150, a));
            g.FillEllipse(&knob, kx - kr, ty + th * 0.5f - kr, kr * 2, kr * 2);
            Text1(g, Tw(kChips[i].ru), g_fonts.tiny.get(), RectF(tx + tw + S(7), y, cell.Width - tw - S(7), rowH), Gray(on ? 235 : 150, a));
            AddHit(hits, cell, kChip + i);
        }
    }

    // ---- вкладки сверху (её выбор, вариант C): «Музыка · Таймер · Загрузки…», справа время.
    // Слова не влезают все — у текущей значок и слово, у остальных только значки. Последняя — шестерёнка.
    void TabChips(Graphics& g, const View& v, REAL x0, REAL x1, REAL y, float a, int hover, std::vector<Hit>* hits) {
        static const char* kShort[kPageCount] = { "Музыка", "Удаление", "Погода", "Напоминания", "Секундомер", "Фокус", "Вода", "Загрузки" };
        std::vector<int> pages;
        for (int p = 0; p < kPageCount; ++p) if (g_pageOn[p]) pages.push_back(p);
        // справа — время
        wchar_t clock[16];
        swprintf(clock, 16, L"%02d:%02d", v.local.wHour, v.local.wMinute);
        const REAL cw = TextWidth(g, clock, g_fonts.label.get());
        Text1(g, clock, g_fonts.label.get(), RectF(x1 - cw, y, cw + S(2), S(22)), Gray(235, a), StringAlignmentFar);
        const REAL right = x1 - cw - S(12), h = S(22), padX = S(10);
        REAL gap = S(4), iconW = S(26);
        const bool lyr = g_page == kMusic && g_optLyrics;
        const REAL extra = iconW + gap + (lyr ? iconW + gap : 0); // шестерёнка (и «слова песни»)
        REAL words = 0;
        for (int p : pages) words += TextWidth(g, Tw(kShort[p]), g_fonts.tiny.get()) + padX * 2 + gap;
        const bool allWords = x0 + words + extra <= right;
        if (!allWords) { // значки — ровным шагом на всё место до часов, не налезая на них
            REAL curW = 0;
            for (int p : pages) if (g_page == p) curW = S(18) + TextWidth(g, Tw(kShort[p]), g_fonts.tiny.get()) + padX * 2;
            const int icons = static_cast<int>(pages.size()) - (curW > 0 ? 1 : 0) + 1 + (lyr ? 1 : 0);
            const REAL step = std::clamp((right - x0 - curW - (curW > 0 ? S(4) : 0)) / std::max(icons, 1), S(18), S(30));
            iconW = std::min(S(26), step - S(2));
            gap = step - iconW;
        }
        REAL x = x0;
        auto chip = [&](int id, int icon, const std::wstring& label, bool cur, bool withIcon) {
            const REAL tw = label.empty() ? 0 : TextWidth(g, label, g_fonts.tiny.get());
            const REAL cwid = label.empty() ? iconW : (withIcon ? S(18) : 0) + tw + padX * 2;
            GraphicsPath p;
            Rounded(p, x, y, cwid, h, h * 0.5f);
            if (cur && AuroraIsland()) { // «Аврора»: выбранная вкладка — мягкая подложка акцента
                const Theme::Color ac = Theme::Accent();
                SolidBrush on(Color(static_cast<BYTE>(255 * Clamp01(a * (Theme::Light() ? 0.12f : 0.18f))), static_cast<BYTE>(ac.r), static_cast<BYTE>(ac.g), static_cast<BYTE>(ac.b)));
                g.FillPath(&on, &p);
            } else if (cur) { SolidBrush on(Gray(46, a)); g.FillPath(&on, &p); }
            else if (hover == id) { SolidBrush hb(Gray(32, a)); g.FillPath(&hb, &p); }
            const Color ink = cur ? Gray(250, a) : Gray(hover == id ? 220 : 145, a);
            REAL tx = x + padX;
            if (label.empty() || withIcon) {
                const REAL icx = label.empty() ? x + cwid * 0.5f : x + padX + S(6);
                if (icon == -2) Text1(g, L"”", g_fonts.label.get(), RectF(icx - S(8), y + S(1), S(16), h), ink, StringAlignmentCenter);
                else TabIcon(g, icon, icx, y + h * 0.5f, S(5.5f), cur && icon >= 0 ? Grad(0.3f, a) : ink);
                tx += S(18);
            }
            if (!label.empty()) Text1(g, label, g_fonts.tiny.get(), RectF(tx - (withIcon ? S(4) : 0), y + S(1), tw + S(4), h), ink);
            AddHit(hits, RectF(x, y, cwid, h), id);
            x += cwid + (label.empty() ? gap : S(4));
        };
        for (int p : pages) {
            const bool cur = g_page == p;
            if (allWords) chip(kTab + p, p, Tw(kShort[p]), cur, false);
            else chip(kTab + p, p, cur ? Tw(kShort[p]) : std::wstring(), cur, true);
        }
        if (lyr) chip(kLyrics, -2, L"", g_lyricsOpen, true);
        chip(kGear, -1, L"", g_page == kConfig, true);
    }

    // ---- нижняя панель модулей (больше не рисуется — вкладки сверху)
    void TabBar(Graphics& g, REAL cx, REAL x0, REAL h, float a, int hover, std::vector<Hit>* hits, bool lyricsButton) {
        (void)x0;
        std::vector<int> pages;
        for (int p = 0; p < kPageCount; ++p) if (g_pageOn[p]) pages.push_back(p);
        const bool lyr = lyricsButton && g_page == kMusic && g_optLyrics;
        const REAL step = S(28), cy = h - S(kTabH) * 0.5f - S(1), pad = S(6), sepW = S(10);
        const int count = static_cast<int>(pages.size()) + 1 + (lyr ? 1 : 0);
        const REAL barW = pad * 2 + step * count + sepW * (lyr ? 2 : 1), bx = cx - barW * 0.5f;
        GraphicsPath p;
        Rounded(p, bx, cy - S(14), barW, S(28), S(14));
        SolidBrush bg(Gray(22, a));
        g.FillPath(&bg, &p);
        auto item = [&](int id, int icon, bool cur, REAL x) {
            if (cur) { // текущая — кружок любимого цвета с переходом
                LinearGradientBrush on(PointF(x - S(11), cy - S(11)), PointF(x + S(11), cy + S(11)), Grad(0, a), Grad(1, a));
                g.FillEllipse(&on, x - S(11), cy - S(11), S(22), S(22));
            } else if (hover == id) { SolidBrush hb(Gray(38, a)); g.FillEllipse(&hb, x - S(11), cy - S(11), S(22), S(22)); }
            TabIcon(g, icon, x, cy, S(6.5f), cur ? Gray(255, a) : Gray(hover == id ? 225 : 150, a));
            AddHit(hits, RectF(x - step * 0.5f, cy - S(14), step, S(28)), id);
        };
        auto separator = [&](REAL x) { Pen sep(Gray(56, a), S(1)); g.DrawLine(&sep, x, cy - S(7), x, cy + S(7)); };
        REAL x = bx + pad + step * 0.5f;
        if (lyr) { // «слова песни» — первым в ряду, кавычка
            if (g_lyricsOpen) { SolidBrush on(Gray(52, a)); g.FillEllipse(&on, x - S(11), cy - S(11), S(22), S(22)); }
            else if (hover == kLyrics) { SolidBrush hb(Gray(38, a)); g.FillEllipse(&hb, x - S(11), cy - S(11), S(22), S(22)); }
            Text1(g, L"”", g_fonts.label.get(), RectF(x - S(10), cy - S(9), S(20), S(20)), g_lyricsOpen ? Gray(255, a) : Gray(hover == kLyrics ? 225 : 150, a), StringAlignmentCenter);
            AddHit(hits, RectF(x - step * 0.5f, cy - S(14), step, S(28)), kLyrics);
            separator(x + step * 0.5f + sepW * 0.5f);
            x += step + sepW;
        }
        for (int page : pages) { item(kTab + page, page, g_page == page, x); x += step; }
        separator(x - step * 0.5f + sepW * 0.5f);
        x += sepW;
        item(kGear, -1, g_page == kConfig, x);
    }

    // Плитка со стрелкой (качается) или галочкой (готово)
    void DlTile(Graphics& g, REAL x, REAL y, REAL size, bool done, float t, float a) {
        GraphicsPath p;
        Rounded(p, x, y, size, size, size * 0.32f);
        const Color gc = GlowColor(1.0f);
        for (int k = 2; k >= 1; --k) { SolidBrush halo(WithA(gc, a * 0.07f / k)); const REAL e = S(2.5f) * k; g.FillEllipse(&halo, x - e, y - e, size + 2 * e, size + 2 * e); }
        LinearGradientBrush b(PointF(0, y), PointF(0, y + size), Rgb(40, 40, 46, a), Rgb(16, 16, 20, a));
        g.FillPath(&b, &p);
        Pen edge(WithA(gc, a * 0.7f), S(1.1f));
        g.DrawPath(&edge, &p);
        const REAL cx = x + size * 0.5f, cy = y + size * 0.5f, r = size * 0.5f;
        RPen pen(done ? WithA(gc, a) : Gray(240, a), std::max(S(1.6f), size * 0.075f));
        if (done) {
            PointF tick[] = { { cx - r * 0.38f, cy + r * 0.02f }, { cx - r * 0.1f, cy + r * 0.3f }, { cx + r * 0.4f, cy - r * 0.26f } };
            g.DrawLines(&pen, tick, 3);
            return;
        }
        const REAL bob = std::sin(t * 4.0f) * r * 0.07f; // стрелка чуть «дышит», пока качается
        g.DrawLine(&pen, cx, cy - r * 0.42f + bob, cx, cy + r * 0.2f + bob);
        PointF head[] = { { cx - r * 0.28f, cy - r * 0.06f + bob }, { cx, cy + r * 0.22f + bob }, { cx + r * 0.28f, cy - r * 0.06f + bob } };
        g.DrawLines(&pen, head, 3);
        g.DrawLine(&pen, cx - r * 0.38f, cy + r * 0.46f, cx + r * 0.38f, cy + r * 0.46f);
    }

    // Щит Защитника: пустой — проверяет, с галочкой — чисто, с восклицанием — опасно
    void ShieldIcon(Graphics& g, REAL cx, REAL cy, REAL r, const Color& c, FileGuard::Verdict v) {
        GraphicsPath p;
        p.AddLine(PointF(cx, cy - r), PointF(cx + r * 0.82f, cy - r * 0.6f));
        p.AddLine(PointF(cx + r * 0.82f, cy - r * 0.6f), PointF(cx + r * 0.82f, cy - r * 0.05f));
        p.AddBezier(PointF(cx + r * 0.82f, cy - r * 0.05f), PointF(cx + r * 0.82f, cy + r * 0.5f), PointF(cx + r * 0.35f, cy + r * 0.85f), PointF(cx, cy + r));
        p.AddBezier(PointF(cx, cy + r), PointF(cx - r * 0.35f, cy + r * 0.85f), PointF(cx - r * 0.82f, cy + r * 0.5f), PointF(cx - r * 0.82f, cy - r * 0.05f));
        p.AddLine(PointF(cx - r * 0.82f, cy - r * 0.05f), PointF(cx - r * 0.82f, cy - r * 0.6f));
        p.CloseFigure();
        RPen pen(c, S(1.4f));
        g.DrawPath(&pen, &p);
        if (v == FileGuard::Verdict::Clean) {
            PointF tick[] = { { cx - r * 0.36f, cy }, { cx - r * 0.08f, cy + r * 0.3f }, { cx + r * 0.4f, cy - r * 0.28f } };
            g.DrawLines(&pen, tick, 3);
        } else if (v == FileGuard::Verdict::Threat) {
            g.DrawLine(&pen, cx, cy - r * 0.42f, cx, cy + r * 0.1f);
            SolidBrush dot(c);
            g.FillEllipse(&dot, cx - S(1), cy + r * 0.42f - S(1), S(2), S(2));
        }
    }

    // Полоска прогресса; размер неизвестен — бегущий отрезок
    void DlBar(Graphics& g, REAL x0, REAL x1, REAL y, const Downloads::Item& i, float t, float a, REAL thick) {
        if (i.total) { Bar(g, x0, x1, y, static_cast<float>(static_cast<double>(i.bytes) / i.total), a, thick); return; }
        RPen rail(Rgb(255, 255, 255, a * 0.09f), std::max(S(1.5f), thick * 0.7f));
        g.DrawLine(&rail, x0, y, x1, y);
        const REAL len = (x1 - x0) * 0.3f, pos = std::fmod(t * 0.55f, 1.0f) * (x1 - x0 + len) - len;
        const REAL a0 = std::max(x0, x0 + pos), a1 = std::min(x1, x0 + pos + len);
        if (a1 - a0 < S(1)) return;
        const Color gc = GlowColor(1.0f);
        RPen halo(WithA(gc, a * 0.16f), std::max(S(1.5f), thick * 0.7f) + S(4));
        g.DrawLine(&halo, a0, y, a1, y);
        LinearGradientBrush b(PointF(a0 - 1, 0), PointF(a1 + 1, 0), WithA(gc, 0), WithA(gc, a));
        RPen fill(&b, std::max(S(1.5f), thick * 0.7f));
        g.DrawLine(&fill, a0, y, a1, y);
    }

    Color AccLight(float a) { // акцент, высветленный к белому — кольцо загрузки (в образце #c79bf0)
        float c[3];
        for (int i = 0; i < 3; ++i) c[i] = g_col.acc0[i] + (255 - g_col.acc0[i]) * 0.45f;
        return Rgb(static_cast<int>(c[0]), static_cast<int>(c[1]), static_cast<int>(c[2]), a);
    }
    // «вырез»: всплывашка загрузки 52 px — кольцо прогресса 30 px, имя и строка под ним; готово — кнопки справа
    void DownloadPopup(Graphics& g, REAL x0, REAL w, REAL h, float t, int hover, std::vector<Hit>* hits) {
        const auto& i = g_dl.item;
        const float a = Clamp01((h - S(34)) / S(14));
        if (a <= 0) return;
        (void)&ShieldIcon;
        const REAL mid = h * 0.5f, rr = S(15), rcx = x0 + S(14) + rr, right = x0 + w - S(18);
        const FileGuard::Verdict v = g_dl.verdict;
        const bool threat = i.done && v == FileGuard::Verdict::Threat;
        const Color red = Rgb(255, 92, 110, a);
        // кольцо: сколько скачано; размер неизвестен — бегущая дуга; готово — полное
        const REAL th = S(3.5f), r0 = rr - th * 0.5f;
        RPen track(Gray(255, a * 0.12f), th);
        g.DrawEllipse(&track, rcx - r0, mid - r0, r0 * 2, r0 * 2);
        const float k = i.done ? 1.0f : i.total ? Clamp01(static_cast<float>(static_cast<double>(i.bytes) / i.total)) : -1.0f;
        RPen arc(threat ? red : AccLight(a), th);
        if (k < 0) g.DrawArc(&arc, rcx - r0, mid - r0, r0 * 2, r0 * 2, std::fmod(t * 300.0f, 360.0f) - 90.0f, 90.0f);
        else if (k > 0.003f) g.DrawArc(&arc, rcx - r0, mid - r0, r0 * 2, r0 * 2, -90.0f, 360.0f * k);
        { // внутри кольца: стрелка качается, готово — галочка, опасно — восклицание
            RPen pen(threat ? red : Gray(255, a * (i.done && v == FileGuard::Verdict::Checking ? 0.5f : 1.0f)), S(1.7f));
            if (!i.done) {
                const REAL bob = std::sin(t * 4.0f) * S(0.8f);
                g.DrawLine(&pen, rcx, mid - S(4.5f) + bob, rcx, mid + S(3.5f) + bob);
                PointF head[] = { { rcx - S(3), mid + S(0.5f) + bob }, { rcx, mid + S(3.5f) + bob }, { rcx + S(3), mid + S(0.5f) + bob } };
                g.DrawLines(&pen, head, 3);
            } else if (threat) {
                g.DrawLine(&pen, rcx, mid - S(4.5f), rcx, mid + S(0.5f));
                SolidBrush dot(red);
                g.FillEllipse(&dot, rcx - S(1.2f), mid + S(3), S(2.4f), S(2.4f));
            } else {
                PointF tick[] = { { rcx - S(4), mid }, { rcx - S(1.2f), mid + S(3) }, { rcx + S(4.2f), mid - S(3) } };
                g.DrawLines(&pen, tick, 3);
            }
        }
        const REAL tx = rcx + rr + S(12);
        std::wstring name = DlName(i);
        if (g_dl.more > 0 && !i.done) name += L"  +" + std::to_wstring(g_dl.more);
        if (!i.done) {
            Text1(g, name, g_fonts.rowName.get(), RectF(tx, mid - S(18), right - tx, S(18)), Gray(255, a));
            Text1(g, DlLine(i), g_fonts.rowMeta.get(), RectF(tx, mid + S(1), right - tx, S(16)), Gray(255, a * 0.5f));
            if (k > 0.003f) { // по низу — свет, сколько скачано
                const REAL sx0 = x0 + S(24), sx1 = sx0 + (w - S(48)) * k;
                SolidBrush halo(AccLight(a * 0.15f)), line(AccLight(a * 0.9f));
                g.FillRectangle(&halo, sx0, h - S(5), sx1 - sx0, S(5));
                g.FillRectangle(&line, sx0, h - S(2), sx1 - sx0, S(2));
            }
            return;
        }
        // готово: справа «Открыть» (белая), «в папке» и «удалить» значками; «точно?» и опасный файл — красная таблетка
        REAL bx = right;
        const REAL bh = S(28), by = mid - bh * 0.5f;
        const bool gone = threat && g_dl.gone;
        if (!gone) {
            const bool sure = g_dl.Confirming(i.path);
            if (sure || threat) {
                const std::wstring del = Tw(sure ? "Точно удалить?" : "Удалить");
                const REAL bw = TextWidth(g, del, g_fonts.btn.get()) + S(18);
                const RectF r(bx - bw, by, bw, bh);
                GraphicsPath p;
                Rounded(p, r.X, r.Y, r.Width, r.Height, bh * 0.5f);
                SolidBrush b(Rgb(255, 92, 110, a * (hover == kDlDelete ? 0.42f : 0.28f)));
                g.FillPath(&b, &p);
                Text1(g, del, g_fonts.btn.get(), r, Gray(255, a), StringAlignmentCenter);
                AddHit(hits, r, kDlDelete);
                bx -= bw + S(6);
            }
            const auto iconBtn = [&](Glyphs::Id gid, int id) {
                const RectF r(bx - bh, by, bh, bh);
                const bool on = hover == id;
                if (on) { SolidBrush b(Gray(255, a * 0.1f)); g.FillEllipse(&b, r); }
                GlyphGdi(g, gid, r.X + bh * 0.5f, mid, S(15), Gray(255, a * (on ? 1.0f : 0.6f)));
                AddHit(hits, r, id);
                bx -= bh + S(4);
            };
            if (!sure && !threat) iconBtn(Glyphs::Id::Trash, kDlDelete);
            if (!threat) {
                iconBtn(Glyphs::Id::Folder, kDlFolder);
                const std::wstring open = Tw("Открыть");
                const REAL bw = TextWidth(g, open, g_fonts.btn.get()) + S(18);
                const RectF r(bx - bw, by, bw, bh);
                GraphicsPath p;
                Rounded(p, r.X, r.Y, r.Width, r.Height, bh * 0.5f);
                SolidBrush b(Gray(255, a * (hover == kDlOpen ? 1.0f : 0.92f)));
                g.FillPath(&b, &p);
                Text1(g, open, g_fonts.btn.get(), r, Gray(0, a), StringAlignmentCenter);
                AddHit(hits, r, kDlOpen);
                bx -= bw + S(6);
            }
        }
        // под именем — что сказал Защитник и размер
        std::wstring sub = SizeText(i.bytes);
        Color sc = Gray(255, a * 0.5f);
        if (gone) { sub = Tw("Защитник Windows уже убрал его"); sc = red; }
        else if (threat) { sub = Tw("Опасный файл") + L" · " + Tw("Лучше не открывать"); sc = red; }
        else if (v == FileGuard::Verdict::Checking) { sub = Tw("Проверяю…") + L" · " + sub; sc = Gray(255, a * (0.35f + 0.2f * (0.5f + 0.5f * std::sin(t * 4.0f)))); }
        else if (v == FileGuard::Verdict::Clean) { sub = Tw("Вирусов нет") + L" · " + sub; sc = Rgb(76, 207, 122, a); }
        const REAL tw = std::max(S(20), bx - S(4) - tx);
        Text1(g, name, g_fonts.rowName.get(), RectF(tx, mid - S(18), tw, S(18)), Gray(255, a));
        Text1(g, sub, g_fonts.rowMeta.get(), RectF(tx, mid + S(1), tw, S(16)), sc);
    }

    // ---- «Загрузки»: сначала то, что качается, потом последние готовые файлы
    // сколько строк в «Загрузках» (не больше 5) — по ним высота панели
    int DlRowCount() {
        size_t n = g_dl.latest.size();
        for (const auto& i : g_dl.active) if (!i.done) ++n;
        return static_cast<int>(std::min<size_t>(n, 5));
    }

    void DownloadsPage(Graphics& g, RectF area, float t, float a0, int hover, std::vector<Hit>* hits) {
        float a = a0;
        struct Row { std::wstring name, path, meta; const Downloads::Item* live; };
        std::vector<Row> rows;
        for (const auto& i : g_dl.active) if (!i.done && rows.size() < 5) rows.push_back({ DlName(i), i.path, DlLine(i), &i });
        for (const auto& r : g_dl.latest) {
            if (rows.size() >= 5) break;
            FILETIME ft{ static_cast<DWORD>(r.time), static_cast<DWORD>(r.time >> 32) }, lt{};
            SYSTEMTIME st{}, today{};
            FileTimeToLocalFileTime(&ft, &lt);
            FileTimeToSystemTime(&lt, &st);
            GetLocalTime(&today);
            wchar_t when[48] = {};
            const wchar_t* locale = Lang::IsEnglish() ? L"en-US" : L"ru-RU";
            if (st.wYear == today.wYear && st.wMonth == today.wMonth && st.wDay == today.wDay) swprintf(when, 48, L"%02d:%02d", st.wHour, st.wMinute);
            else GetDateFormatEx(locale, 0, &st, L"d MMM", when, 48, nullptr);
            rows.push_back({ r.name, r.path, SizeText(r.size) + L" · " + when, nullptr });
        }
        if (rows.empty()) {
            Text1(g, Tw("Здесь появятся скачанные файлы"), g_fonts.rowName.get(), area, Gray(255, a * 0.45f), StringAlignmentCenter);
            return;
        }
        const REAL rowH = S(41);
        rows.resize(std::min(rows.size(), static_cast<size_t>(std::max(1.0f, std::floor(area.Height / rowH))))); // высота постоянная — лишние строки не показываем
        for (size_t n = 0; n < rows.size(); ++n) {
            const Row& r = rows[n];
            const float in = Ease(Clamp01(g_pageT * 2.2f - n * 0.18f)); // строки появляются по очереди, снизу вверх
            a = a0 * in;
            const RectF cell(area.X - S(8), area.Y + n * rowH + (1.0f - in) * S(8), area.Width + S(16), rowH);
            const int id = kDlRow + static_cast<int>(n), fid = kDlRowFolder + static_cast<int>(n), did = kDlRowDelete + static_cast<int>(n);
            const bool hot = hover == id || hover == fid || hover == did;
            if (hot) { GraphicsPath hp; Rounded(hp, cell.X, cell.Y + S(1), cell.Width, cell.Height - S(2), S(12)); SolidBrush hb(Gray(255, a * 0.06f)); g.FillPath(&hb, &hp); }
            // плитка с расширением файла; у живой загрузки — своя, со стрелкой
            const REAL ic = S(30), ix = cell.X + S(8), iy = cell.Y + (rowH - ic) * 0.5f;
            if (r.live) DlTile(g, ix, iy, ic, false, t, a);
            else {
                GraphicsPath ip;
                Rounded(ip, ix, iy, ic, ic, S(9));
                SolidBrush ib(Gray(255, a * 0.08f));
                g.FillPath(&ib, &ip);
                std::wstring ext;
                if (const size_t dot = r.name.find_last_of(L'.'); dot != std::wstring::npos && r.name.size() - dot <= 5) ext = r.name.substr(dot + 1);
                CharUpperBuffW(ext.data(), static_cast<DWORD>(ext.size()));
                if (ext.size() > 3) ext.resize(3);
                static std::unique_ptr<Font> micro;
                static float microFor = 0;
                if (!micro || microFor != S(1)) { micro = std::make_unique<Font>(g_fonts.family.get(), S(8.5f), FontStyleBold, UnitPixel); microFor = S(1); }
                Text1(g, ext.empty() ? L"•" : ext, micro.get(), RectF(ix - S(2), iy, ic + S(4), ic), Gray(255, a * 0.75f), StringAlignmentCenter);
            }
            // справа значки без кругов: у идущей — «в папке», у готовой — галочка, под мышкой «в папке» и «удалить»
            const REAL bd = S(28), by = cell.Y + (rowH - bd) * 0.5f;
            REAL right = cell.GetRight() - S(6);
            auto iconBtn = [&](Glyphs::Id gid, int hid, bool danger) {
                const RectF br(right - bd, by, bd, bd);
                const bool on = hover == hid;
                if (on || danger) { SolidBrush bb(danger ? Rgb(255, 92, 110, a * (on ? 0.32f : 0.2f)) : Gray(255, a * 0.1f)); g.FillEllipse(&bb, br); }
                GlyphGdi(g, gid, br.X + bd * 0.5f, br.Y + bd * 0.5f, S(15), danger ? Rgb(255, 160, 170, a) : Gray(255, a * (on ? 1.0f : 0.6f)));
                AddHit(hits, br, hid);
                right -= bd + S(4);
            };
            if (r.live) iconBtn(Glyphs::Id::Folder, fid, false);
            else if (hot) { iconBtn(Glyphs::Id::Trash, did, g_dl.Confirming(r.path)); iconBtn(Glyphs::Id::Folder, fid, false); }
            else { GlyphGdi(g, Glyphs::Id::Check, right - bd * 0.5f, by + bd * 0.5f, S(15), Rgb(76, 207, 122, a)); right -= bd + S(4); }
            const REAL tx = ix + ic + S(12), tw = std::max(S(20), right - tx - S(4));
            const std::wstring meta = !r.live && hot && g_dl.Confirming(r.path) ? Tw("Точно? Нажми ещё раз") : r.meta;
            Text1(g, r.name, g_fonts.rowName.get(), RectF(tx, cell.Y + S(3), tw, S(19)), Gray(255, a));
            Text1(g, meta, g_fonts.rowMeta.get(), RectF(tx, cell.Y + S(21), tw, S(16)), Gray(255, a * 0.45f));
            if (r.live) DlBar(g, tx, tx + tw, cell.Y + rowH - S(4), *r.live, t, a, S(3));
            const REAL metaW = cell.GetRight() - right;
            AddHit(hits, RectF(cell.X, cell.Y, cell.Width - metaW, rowH), id);
        }
    }

    // Значки устройств — тонкие линии (как в макетах), кружок-подложка со свечением; у Bluetooth — фиолетовая метка
    void DeviceGlyph(Graphics& g, const Toast& t, REAL cx, REAL cy, float a) {
        RPen pen(Gray(250, a), S(1.6f));
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        pen.SetLineJoin(LineJoinRound);
        switch (t.icon) {
        case kIconHeadphones: case kIconHeadset: {
            g.DrawArc(&pen, cx - S(7), cy - S(7), S(14), S(14), 180.0f, 180.0f);
            GraphicsPath l, r;
            Rounded(l, cx - S(8), cy - S(1), S(4), S(7), S(2));
            Rounded(r, cx + S(4), cy - S(1), S(4), S(7), S(2));
            g.DrawPath(&pen, &l);
            g.DrawPath(&pen, &r);
            if (t.icon == kIconHeadset) { g.DrawArc(&pen, cx - S(6), cy - S(2), S(12), S(10), 60.0f, 70.0f); }
            break;
        }
        case kIconDisplay: {
            GraphicsPath p;
            Rounded(p, cx - S(8), cy - S(6), S(16), S(10), S(2));
            g.DrawPath(&pen, &p);
            g.DrawLine(&pen, cx - S(3), cy + S(7), cx + S(3), cy + S(7));
            g.DrawLine(&pen, cx, cy + S(4), cx, cy + S(7));
            break;
        }
        case kIconUsb: {
            g.DrawLine(&pen, cx, cy - S(7), cx, cy + S(6));
            g.DrawLine(&pen, cx, cy + S(2), cx - S(4), cy - S(1));
            g.DrawLine(&pen, cx, cy, cx + S(4), cy - S(3));
            PointF tip[] = { { cx - S(2), cy - S(5) }, { cx, cy - S(8) }, { cx + S(2), cy - S(5) } };
            g.DrawLines(&pen, tip, 3);
            SolidBrush dot(Gray(250, a));
            g.FillEllipse(&dot, cx - S(1.8f), cy + S(5), S(3.6f), S(3.6f));
            break;
        }
        default: { // колонка
            GraphicsPath p;
            Rounded(p, cx - S(6), cy - S(8), S(12), S(16), S(3));
            g.DrawPath(&pen, &p);
            g.DrawEllipse(&pen, cx - S(3), cy - S(1), S(6), S(6));
            SolidBrush dot(Gray(250, a));
            g.FillEllipse(&dot, cx - S(1.2f), cy - S(5.5f), S(2.4f), S(2.4f));
            break;
        }
        }
        if (t.bluetooth) { // ᛒ в маленьком кружке
            const REAL bx = cx + S(10), by = cy + S(10);
            SolidBrush b(Rgb(140, 108, 255, a));
            g.FillEllipse(&b, bx - S(6), by - S(6), S(12), S(12));
            RPen w(Gray(255, a), S(1.1f));
            w.SetLineJoin(LineJoinRound);
            PointF rune[] = { { bx - S(2.4f), by - S(1.8f) }, { bx + S(2.2f), by + S(1.8f) }, { bx, by + S(3.6f) }, { bx, by - S(3.6f) }, { bx + S(2.2f), by - S(1.8f) }, { bx - S(2.4f), by + S(1.8f) } };
            g.DrawLines(&w, rune, 6);
        }
    }

    void ToastIconDraw(Graphics& g, const Toast& t, REAL cx, REAL cy, float a) {
        if (t.icon != kIconLayout) { SolidBrush disc(Gray(255, a * 0.08f)); g.FillEllipse(&disc, cx - S(15), cy - S(15), S(30), S(30)); } // «вырез»: значок в тихом круге 30
        switch (t.icon) {
        case kIconLayout: {
            GraphicsPath p;
            Rounded(p, cx - S(14), cy - S(9), S(28), S(18), S(6));
            SolidBrush b(Gray(255, a * 0.14f));
            g.FillPath(&b, &p);
            Text1(g, t.badge, g_fonts.mTime.get(), RectF(cx - S(14), cy - S(9), S(28), S(18)), Gray(255, a), StringAlignmentCenter);
            break;
        }
        case kIconTomato: {
            SolidBrush red(Rgb(244, 88, 88, a));
            g.FillEllipse(&red, cx - S(7), cy - S(5), S(14), S(13));
            RPen leaf(Rgb(110, 210, 120, a), S(2));
            g.DrawLine(&leaf, cx, cy - S(5), cx + S(4), cy - S(8));
            break;
        }
        case kIconDrop: DropShape(g, cx, cy, S(8), Rgb(96, 165, 250, a), true); break;
        case kIconPower: {
            SolidBrush y(Rgb(255, 210, 80, a));
            PointF z[] = { { cx + S(2), cy - S(9) }, { cx - S(5), cy + S(1) }, { cx, cy + S(1) }, { cx - S(2), cy + S(9) }, { cx + S(5), cy - S(1) }, { cx, cy - S(1) } };
            g.FillPolygon(&y, z, 6);
            break;
        }
        case kIconSpeaker: case kIconHeadphones: case kIconHeadset: case kIconDisplay: case kIconUsb: DeviceGlyph(g, t, cx, cy, a); break;
        default: TabIcon(g, kShelf, cx, cy, S(8), Gray(255, a * 0.9f)); break;
        }
    }

    REAL ToastWidth(const Toast& t) {
        g_fonts.Ensure();
        static Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Graphics g(&probe);
        const REAL text = std::max(TextWidth(g, t.text, g_fonts.rowName.get()), t.sub.empty() ? 0 : TextWidth(g, t.sub, g_fonts.rowMeta.get()));
        return std::clamp(text + S(78), S(170), S(420)); // «вырез»: значок 30 и поля 14/18
    }

    // вкладки спрятаны (её выбор): сверху тонкая полоска, наведёшь на неё — вкладки выезжают, островок чуть вырастает

    // ---------------------------------------------------------------- блоки раскрытого островка (его рисунок)
    Color TintColor(float a, float light) { // цвет обложки; нет обложки — акцент. light — подмешать белого (для столбиков)
        float c[3];
        if (g_cover.hasTint) for (int i = 0; i < 3; ++i) c[i] = g_cover.tint[i];
        else for (int i = 0; i < 3; ++i) c[i] = g_col.acc0[i];
        for (float& v : c) v += (255 - v) * light;
        return Rgb(static_cast<int>(c[0]), static_cast<int>(c[1]), static_cast<int>(c[2]), a);
    }

    // цвет свечения: оттенок обложки, высветленный до яркого (тёмная обложка не даёт грязного свечения)
    Color GlowColor(float a) {
        float c[3];
        if (g_cover.hasTint) for (int i = 0; i < 3; ++i) c[i] = g_cover.tint[i];
        else for (int i = 0; i < 3; ++i) c[i] = g_col.acc0[i];
        const float mx = std::max({ c[0], c[1], c[2], 1.0f }), k = std::max(1.0f, 235.0f / mx);
        for (float& v : c) v = std::min(255.0f, v * k);
        return Rgb(static_cast<int>(c[0]), static_cast<int>(c[1]), static_cast<int>(c[2]), a);
    }
    Color WithA(const Color& c, float a) { return Color(static_cast<BYTE>(255 * Clamp01(a)), c.GetR(), c.GetG(), c.GetB()); }

    // «играть/пауза» как в его примере: тёмное стекло, тонкое кольцо цвета обложки и мягкий ореол вокруг
    void GlowPlay(Graphics& g, REAL cx, REAL cy, REAL r, bool playing, bool hot, float a) {
        const Color gc = GlowColor(1.0f);
        for (int k = 3; k >= 1; --k) { // ореол — несколько колец, тают наружу
            const REAL e = S(2.2f) * k;
            SolidBrush halo(WithA(gc, a * (hot ? 0.13f : 0.08f) / k));
            g.FillEllipse(&halo, cx - r - e, cy - r - e, 2 * (r + e), 2 * (r + e));
        }
        LinearGradientBrush b(PointF(cx, cy - r), PointF(cx, cy + r), Rgb(40, 40, 46, a), Rgb(16, 16, 20, a));
        g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r);
        Pen ring(WithA(gc, a * (hot ? 0.95f : 0.7f)), S(1.2f));
        g.DrawEllipse(&ring, cx - r + S(0.6f), cy - r + S(0.6f), 2 * r - S(1.2f), 2 * r - S(1.2f));
        PlayIcon(g, playing ? 1 : 2, cx + (playing ? 0 : S(1)), cy, r * 0.36f, Gray(hot ? 255 : 236, a));
    }
    // маленький значок без подложки: под мышкой — светлее и с тихим кружком
    void BareIcon(Graphics& g, REAL cx, REAL cy, REAL r, bool hot, float a) {
        if (hot) { SolidBrush b(Rgb(255, 255, 255, a * 0.08f)); g.FillEllipse(&b, cx - r, cy - r, 2 * r, 2 * r); }
    }

    // кнопка в стиле Windows: квадрат со скруглением 6, подложка под мышью; главная — светлее и всегда с подложкой
    void WinButton(Graphics& g, REAL cx, REAL cy, REAL r, bool main, bool hot, float a) {
        if (!main && !hot) return;
        GraphicsPath p;
        Rounded(p, cx - r, cy - r, r * 2, r * 2, S(6));
        SolidBrush b(Gray(255, a * (main ? (hot ? 0.20f : 0.13f) : 0.08f)));
        g.FillPath(&b, &p);
        if (main) { Pen edge(Gray(255, a * 0.08f), S(1)); g.DrawPath(&edge, &p); }
    }

    float g_islBars[40] = {};
    // обложка: настоящая из Windows; нет — тихая плитка с нотой
    void CoverTile(Graphics& g, REAL ax, REAL ay, REAL art, float a, REAL radius = 0) {
        if (radius <= 0) radius = S(8);
        if (g_cover.bmp) for (int k = 3; k >= 1; --k) { // свет от обложки
            const REAL e = S(3) * k;
            GraphicsPath hp;
            Rounded(hp, ax - e, ay - e + S(1), art + 2 * e, art + 2 * e, radius + e);
            SolidBrush hb(GlowColor(a * 0.09f / k));
            g.FillPath(&hb, &hp);
        }
        GraphicsPath p;
        Rounded(p, ax, ay, art, art, radius);
        if (g_cover.bmp) {
            const GraphicsState st = g.Save();
            g.SetClip(&p, CombineModeIntersect);
            ImageAttributes ia;
            ColorMatrix cm = { { { 1, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0 }, { 0, 0, 1, 0, 0 }, { 0, 0, 0, a, 0 }, { 0, 0, 0, 0, 1 } } };
            ia.SetColorMatrix(&cm);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.DrawImage(g_cover.bmp.get(), RectF(ax, ay, art, art), 0, 0, static_cast<REAL>(g_cover.bmp->GetWidth()), static_cast<REAL>(g_cover.bmp->GetHeight()), UnitPixel, &ia);
            g.Restore(st);
        } else {
            SolidBrush b(Gray(255, a * 0.08f));
            g.FillPath(&b, &p);
            GlyphGdi(g, Glyphs::Id::Music, ax + art * 0.5f, ay + art * 0.5f, art * 0.42f, Gray(170, a));
        }
    }

    // медиа рядом со словами (как в его примере): обложка и название сверху, тонкая полоска трека, кнопки под ней
    void MediaSmall(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const auto& t = v.track;
        const REAL art = S(36), ax = area.X, ay = area.Y, right = area.GetRight();
        CoverTile(g, ax, ay, art, a);
        const REAL tx = ax + art + S(10), tw = right - tx;
        Text1(g, t.present && !t.title.empty() ? Text::ToWide(t.title) : Tw("Ничего не играет"), g_fonts.title.get(), RectF(tx, ay, tw, S(19)), Gray(250, a));
        Text1(g, t.present ? Text::ToWide(t.artist.empty() ? t.app : t.artist) : L"", g_fonts.tiny.get(), RectF(tx, ay + S(19), tw, S(16)), Gray(185, a));
        const REAL ly = ay + art + S(6);
        if (t.present && t.duration > 1) {
            const REAL pk = static_cast<REAL>(std::clamp(v.position / t.duration, 0.0, 1.0));
            RPen rail(Gray(255, a * 0.14f), S(2));
            g.DrawLine(&rail, ax + S(1), ly, right - S(1), ly);
            RPen done(Gray(240, a), S(2));
            if (pk > 0.005f) g.DrawLine(&done, ax + S(1), ly, ax + S(1) + (right - ax - S(2)) * pk, ly);
            g_seekX0 = ax + S(1); g_seekX1 = right - S(1); g_seekDur = t.duration;
            AddHit(hits, RectF(ax, ly - S(5), right - ax, S(10)), kSeek);
        }
        const REAL cy = ly + S(17), mx = ax + (right - ax - S(30)) * 0.5f;
        const REAL bx[3] = { mx - S(36), mx, mx + S(36) };
        for (int i = 0; i < 3; ++i) {
            const int id = kPrev + i;
            const REAL r = i == 1 ? S(15) : S(12);
            if (i == 1) GlowPlay(g, bx[i], cy, r, t.playing, hover == id, a * (t.present ? 1.0f : 0.5f));
            else {
                BareIcon(g, bx[i], cy, r, hover == id, a);
                PlayIcon(g, i == 0 ? 0 : 3, bx[i], cy, S(4), Gray(hover == id ? 250 : 200, a * (t.present ? 1.0f : 0.5f)));
            }
            AddHit(hits, RectF(bx[i] - r, cy - r, 2 * r, 2 * r), id);
        }
        const REAL lr = S(12), lcx = right - lr;
        BareIcon(g, lcx, cy, lr, hover == kLyrics, a);
        GlyphGdi(g, Glyphs::Id::Lyrics, lcx, cy, S(13), GlowColor(a));
        AddHit(hits, RectF(lcx - lr, cy - lr, lr * 2, lr * 2), kLyrics);
    }

    void MediaBlock(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        { // слова открываются — плеер плавно меняется на маленький (переход по ширине блока)
            const REAL mid = S((kMediaW + kMediaSmallW) * 0.5f), band = S(22);
            if (area.Width < mid) { MediaSmall(g, v, area, a * Clamp01((mid - area.Width) / band), hover, hits); return; }
            a *= Clamp01((area.Width - mid) / band);
        }
        const auto& t = v.track;
        const REAL art = S(40), ax = area.X, ay = area.Y, right = area.GetRight();
        CoverTile(g, ax, ay, art, a);
        // кнопки по центру справа от названия: назад · играть · вперёд, у правого края — слова песни
        const REAL cy = ay + art * 0.5f;
        const REAL lr = S(11), lcx = right - lr;
        const REAL bx[3] = { lcx - S(80), lcx - S(54), lcx - S(28) };
        for (int i = 0; i < 3; ++i) {
            const int id = kPrev + i;
            const REAL r = i == 1 ? S(15) : S(11);
            if (i == 1) GlowPlay(g, bx[i], cy, r, t.playing, hover == id, a * (t.present ? 1.0f : 0.5f));
            else {
                BareIcon(g, bx[i], cy, r, hover == id, a);
                PlayIcon(g, i == 0 ? 0 : 3, bx[i], cy, S(4.2f), Gray(hover == id ? 250 : 195, a * (t.present ? 1.0f : 0.5f)));
            }
            AddHit(hits, RectF(bx[i] - r, cy - r, 2 * r, 2 * r), id);
        }
        {
            const bool on = g_lyricsOpen && g_optLyrics;
            BareIcon(g, lcx, cy, lr, hover == kLyrics, a);
            GlyphGdi(g, Glyphs::Id::Lyrics, lcx, cy, S(13), on ? GlowColor(a) : Gray(hover == kLyrics ? 245 : 170, a));
            AddHit(hits, RectF(lcx - lr, cy - lr, lr * 2, lr * 2), kLyrics);
        }
        (void)&WinButton;
        const REAL tx = ax + art + S(11), tw = bx[0] - S(16) - tx;
        std::wstring title = t.present && !t.title.empty() ? Text::ToWide(t.title) : Tw("Ничего не играет");
        if (!title.empty()) CharUpperBuffW(title.data(), static_cast<DWORD>(title.size())); // как в примере — заглавными
        const std::wstring who = t.present ? Text::ToWide(t.artist.empty() ? t.app : t.artist) : Tw("включи музыку в любом плеере");
        Text1(g, title, g_fonts.title.get(), RectF(tx, ay + S(3), tw, S(20)), Gray(248, a));
        Text1(g, who, g_fonts.tiny.get(), RectF(tx, ay + S(23), tw, S(16)), Gray(150, a));

        // волна на всю ширину: сыгранное — светится цветом обложки, остальное — серое; время по краям
        static float s_last = 0;
        const float dt = std::clamp(v.t - s_last, 0.0f, 0.05f);
        s_last = v.t;
        const bool timed = t.present && t.duration > 1;
        const REAL rowY = ay + art + S(9), bh = S(18), mid = rowY + bh * 0.5f;
        const REAL timeW = timed ? S(34) : 0, wx0 = ax + timeW, wx1 = right - timeW;
        const REAL step = S(4), bw = S(2);
        const int n = std::clamp(static_cast<int>((wx1 - wx0 + step - bw) / step), 8, 40);
        float live[40] = {};
        if (hits) AudioBands::Want(t.playing); // снимки для настроек звук не будят
        const bool heard = hits && t.playing && AudioBands::Spectrum(live, n, dt, 1);
        float mean = 0;
        for (int i = 0; i < n; ++i) {
            const float target = heard ? 0.1f + 0.9f * live[i] : t.playing ? 0.14f + 0.1f * (0.5f + 0.5f * std::sin(v.t * 2.2f + i * 0.55f)) : 0.1f;
            if (!hits) { g_islBars[i] = target; continue; }
            const float kk = target > g_islBars[i] ? 1.0f - std::exp(-dt * 24.0f) : 1.0f - std::exp(-dt * 7.0f);
            g_islBars[i] += (target - g_islBars[i]) * kk;
            mean += heard ? live[i] : 0.0f;
        }
        if (heard) g_energy += (std::clamp(mean / n * 1.8f, 0.0f, 1.0f) - g_energy) * (1.0f - std::exp(-dt / 6.0f)); // энергия — медленно, за ~6 с
        const float pk = timed ? static_cast<float>(std::clamp(v.position / t.duration, 0.0, 1.0)) : 0.0f;
        const REAL used = (n - 1) * step + bw, x0 = std::round(wx0 + (wx1 - wx0 - used) * 0.5f);
        const Color gc = GlowColor(1.0f);
        for (int i = 0; i < n; ++i) {
            const float lv = Clamp01(g_islBars[i]);
            const REAL hh = std::max(S(3), bh * lv), x = x0 + i * step;
            const bool played = timed && (i + 0.5f) / n <= pk;
            if (played) { // свечение под сыгранным столбиком
                GraphicsPath gp;
                Rounded(gp, x - S(1.5f), mid - hh * 0.5f - S(1.5f), bw + S(3), hh + S(3), (bw + S(3)) * 0.5f);
                SolidBrush glow(WithA(gc, a * 0.22f));
                g.FillPath(&glow, &gp);
            }
            GraphicsPath bp;
            Rounded(bp, x, mid - hh * 0.5f, bw, hh, bw * 0.5f); // симметрично от середины, как звуковая дорожка
            SolidBrush bb(played ? WithA(gc, a * (0.75f + 0.25f * lv)) : Gray(255, a * (0.16f + 0.14f * lv)));
            g.FillPath(&bb, &bp);
        }
        if (timed) {
            Text1(g, Clock2(v.position), g_fonts.tiny.get(), RectF(ax, mid - S(8), timeW, S(16)), Gray(165, a));
            Text1(g, Clock2(t.duration), g_fonts.tiny.get(), RectF(wx1, mid - S(8), timeW, S(16)), Gray(165, a), StringAlignmentFar);
            g_seekX0 = x0; g_seekX1 = x0 + used; g_seekDur = t.duration;
            AddHit(hits, RectF(x0 - S(2), rowY - S(2), used + S(4), bh + S(4)), kSeek); // перемотка — щелчком по волне
        }
    }

    // док: слева тонкий ползунок громкости, справа вкладки столбиком (у выбранной — полоска акцента, как в Windows)
    void DockBlock(Graphics& g, RectF area, float a, int hover, std::vector<Hit>* hits, bool tabs, bool volume) {
        static const int kDock[] = { kMusic, kDownloads, kShelf, kStopwatch, kTimers };
        static const Glyphs::Id kIcons[] = { Glyphs::Id::Music, Glyphs::Id::Download, Glyphs::Id::Trash, Glyphs::Id::Timer, Glyphs::Id::Bell };
        int shown = 0;
        for (int p : kDock) if (g_pageOn[p]) ++shown;
        const REAL gap = S(2), tabS = std::min(S(22), (area.Height - gap * std::max(0, shown - 1)) / std::max(1, shown)); // вкладки — столбиком
        if (!tabs) shown = 0;
        const REAL gx = area.GetRight() - tabS;
        const REAL gy = area.Y + std::max(0.0f, (area.Height - shown * (tabS + gap) + gap) * 0.5f);
        int slot = 0;
        for (int i = 0; i < kDockCount && tabs; ++i) {
            const int page = kDock[i];
            if (!g_pageOn[page]) continue;
            const REAL tx = gx, y = gy + slot * (tabS + gap);
            ++slot;
            const bool on = g_page == page, hot = hover == kTab + page;
            const REAL ccx = tx + tabS * 0.5f, ccy = y + tabS * 0.5f;
            BareIcon(g, ccx, ccy, tabS * 0.5f, hot, a);
            if (on) { // где ты сейчас — светящаяся капля у правого края
                GraphicsPath bp; Rounded(bp, tx + tabS + S(2), ccy - S(5), S(2.5f), S(10), S(1.25f));
                SolidBrush bar(GlowColor(a)); g.FillPath(&bar, &bp);
            }
            GlyphGdi(g, kIcons[i], ccx, ccy, tabS * 0.58f, on ? Gray(250, a) : hot ? Gray(220, a) : Gray(130, a));
            AddHit(hits, RectF(tx, y, tabS, tabS), kTab + page);
        }
        if (!volume) return;
        // громкость
        const REAL vx = area.X + area.Width * 0.5f, vy0 = area.Y + S(6), vy1 = area.GetBottom() - S(22);
        g_volY0 = vy0; g_volY1 = vy1;
        const float vol = g_volume < 0 ? 0.5f : g_volume;
        RPen rail(Rgb(255, 255, 255, a * 0.10f), S(2));
        g.DrawLine(&rail, vx, vy0, vx, vy1);
        const REAL ky = vy1 - (vy1 - vy0) * vol;
        if (vol > 0.01f) {
            RPen glowLine(GlowColor(a * 0.22f), S(6));
            g.DrawLine(&glowLine, vx, ky, vx, vy1);
            LinearGradientBrush fb(PointF(vx, ky), PointF(vx, vy1), GlowColor(a), GlowColor(a * 0.55f));
            Pen fill(&fb, S(2));
            fill.SetStartCap(LineCapRound); fill.SetEndCap(LineCapRound);
            g.DrawLine(&fill, vx, ky, vx, vy1);
        }
        const bool hot = hover == kVolume || g_pressed == kVolume;
        const REAL kr = hot ? S(5.5f) : S(4.5f);
        if (hot) { SolidBrush halo(GlowColor(a * 0.3f)); g.FillEllipse(&halo, vx - kr - S(4), ky - kr - S(4), kr * 2 + S(8), kr * 2 + S(8)); }
        SolidBrush shadow(Rgb(0, 0, 0, a * 0.3f)), knob(Gray(248, a));
        g.FillEllipse(&shadow, vx - kr, ky - kr + S(1.5f), kr * 2, kr * 2);
        g.FillEllipse(&knob, vx - kr, ky - kr, kr * 2, kr * 2);
        GlyphGdi(g, Glyphs::Id::Sound, vx, area.GetBottom() - S(8), S(13), Gray(150, a));
        AddHit(hits, RectF(vx - S(12), vy0 - S(8), S(24), vy1 - vy0 + S(16)), kVolume);
    }

    // ---------------------------------------------------------------- «вырез»: панель с музыкой (его выбор 12.12, образец
    // journal/samples/ostrovok-2026-12-12): шапка «● Сейчас играет» и время, обложка 84, название, волна песни,
    // белые кнопки без кругов справа, по кнопке слов — строка песни снизу через тонкую линию
    // строка песни внизу панели: звучащая — по буквам (неспетое белое .3), прошлая уезжает вверх, длинная — уменьшается и едет
    void CutLyricRow(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        std::lock_guard lock(g_lyrics.mutex);
        const auto& L = g_lyrics.lines;
        const auto status = [&](const char* ru) { Text1(g, Tw(ru), g_fonts.tiny.get(), area, Gray(255, a * 0.4f), StringAlignmentCenter); };
        if (!v.track.present) return status("Включи музыку — здесь появятся слова");
        if (g_lyrics.state <= 1) return status("Ищу текст песни…");
        if (g_lyrics.offline && (g_lyrics.state == 4 || L.empty())) return status("Нет интернета — текст не найти");
        if (g_lyrics.state == 4 || L.empty()) { // нигде нет — можно вставить слова, скопированные с любого сайта (простые или LRC)
            const std::wstring msg = Tw("Текст не нашёлся"), btn = Tw("Вставить из буфера");
            const REAL mw = TextWidth(g, msg, g_fonts.tiny.get()), bw = CutBtnW(g, btn), gap = S(10);
            const REAL x = area.X + (area.Width - mw - gap - bw) * 0.5f, cy = area.Y + area.Height * 0.5f;
            Text1(g, msg, g_fonts.tiny.get(), RectF(x, area.Y, mw + S(4), area.Height), Gray(255, a * 0.4f));
            const RectF r(x + mw + gap, cy - S(13), bw, S(26));
            CutTextBtn(g, r, btn, hover == kLyrPaste, a);
            AddHit(hits, r, kLyrPaste);
            return;
        }
        const Font* font = g_fonts.lyric.get();
        const GraphicsState saved = g.Save();
        g.SetClip(area, CombineModeIntersect);
        const REAL cx = area.X + area.Width * 0.5f, cy = area.Y + area.Height * 0.5f, aw = area.Width;
        if (g_lyrics.state != 2) { // текст без времени — строка примерно по месту в песне
            const double k = v.track.duration > 1 ? std::clamp(v.position / v.track.duration, 0.0, 0.999) : 0.0;
            size_t i = std::min(L.size() - 1, static_cast<size_t>(k * L.size()));
            while (i + 1 < L.size() && L[i].text.empty()) ++i;
            Text1(g, L[i].text, font, area, Gray(255, a * 0.85f), StringAlignmentCenter);
            g.Restore(saved);
            return;
        }
        const float scroll = g_lyricScroll;
        const int nowLine = LyricIndex(v.position), last = static_cast<int>(L.size()) - 1;
        for (int i = std::max(0, static_cast<int>(std::floor(scroll)) - 1); i <= std::min(last, static_cast<int>(std::ceil(scroll)) + 1); ++i) {
            const float d = i - scroll, q = Clamp01(1.0f - std::fabs(d)), fade = a * (1.0f - g_breakT) * q * q * (3 - 2 * q); // уход и приход — мягкой кривой
            if (fade <= 0.01f || L[i].text.empty()) continue;
            const REAL tw = TextWidth(g, L[i].text, font), fit = std::clamp(aw / std::max(S(1), tw), 0.8f, 1.0f);
            const double sung = i == nowLine ? SungChars(L, i, v.position + kLetterLead) : 0.0;
            const REAL view = aw / fit, lw = std::max(view, tw + S(8));
            float pan = 0;
            if (lw > view) { // не влезла и уменьшенной — едет за подсветкой
                const float f = Clamp01((LineFrac(L, i, v.position + kLetterLead) - 0.15f) / 0.7f);
                pan = (lw - view) * (0.5f - f * f * (3 - 2 * f));
            }
            const GraphicsState ls = g.Save();
            const float sink = 1.0f - 0.1f * std::min(1.0f, std::fabs(d)); // уходящая и приходящая чуть меньше — глубина
            g.TranslateTransform(cx, cy + d * S(26));
            g.ScaleTransform(fit * sink, fit * sink);
            const RectF lr(-lw * 0.5f + pan, -S(13), lw, S(26));
            if (i == nowLine) KaraokeLine(g, L[i].text, font, lr, sung, fade, 255, 0.3f);
            else Text1(g, L[i].text, font, lr, Gray(255, fade * 0.3f), StringAlignmentCenter);
            g.Restore(ls);
        }
        BreakNote(g, font, area, a * g_breakT);
        g.Restore(saved);
    }

    // весь текст песни: звучащая строка по центру и подсвечена, спетые тише, края списка тают; колесо — листать
    void CutLyricFull(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        std::lock_guard lock(g_lyrics.mutex);
        const auto& L = g_lyrics.lines;
        if (L.empty() || g_lyrics.state < 2) return;
        const Font* font = g_fonts.lyric.get();
        const GraphicsState saved = g.Save();
        g.SetClip(area, CombineModeIntersect);
        const REAL cx = area.X + area.Width * 0.5f, cy = area.Y + area.Height * 0.5f, step = S(27), half = area.Height * 0.5f;
        const int now = g_lyrics.state == 2 ? LyricIndex(v.position) : -1, last = static_cast<int>(L.size()) - 1;
        const float c = g_lyrFullShown;
        const int from = std::max(0, static_cast<int>(std::floor(c - half / step)) - 1), to = std::min(last, static_cast<int>(std::ceil(c + half / step)) + 1);
        for (int i = from; i <= to; ++i) {
            if (L[i].text.empty()) continue;
            const REAL y = cy + (i - c) * step;
            const float edge = Clamp01((half - std::fabs(y - cy)) / S(34)); // у краёв строки растворяются
            const float fade = a * edge * edge * (3 - 2 * edge);
            if (fade <= 0.01f) continue;
            const REAL tw = TextWidth(g, L[i].text, font), fit = std::clamp((area.Width - S(16)) / std::max(S(1), tw), 0.72f, 1.0f);
            const GraphicsState ls = g.Save();
            g.TranslateTransform(cx, y);
            g.ScaleTransform(fit, fit);
            const REAL lw = std::max(area.Width / fit, tw + S(8));
            const RectF lr(-lw * 0.5f, -S(13), lw, S(26));
            const bool hot = hover == kLyrLine0 + i;
            // спетые строки остаются подсвеченными целиком, звучащая заполняется, будущие — приглушены
            if (i == now) KaraokeLine(g, L[i].text, font, lr, SungChars(L, i, v.position + kLetterLead), fade, 255, 0.3f);
            else if (now >= 0 && i < now) KaraokeLine(g, L[i].text, font, lr, static_cast<double>(L[i].text.size()), fade * (hot ? 1.0f : 0.85f), 255, 0.3f);
            else Text1(g, L[i].text, font, lr, Gray(255, fade * (hot ? 0.7f : 0.42f)), StringAlignmentCenter);
            g.Restore(ls);
            // щелчок по строке — перемотать на неё (только у текста с временем строк)
            if (g_lyrics.state == 2 && fade > 0.3f && i < kLyrLineEnd - kLyrLine0) {
                const RectF hit(area.X, std::max(area.Y, y - step * 0.5f), area.Width, step);
                if (hit.GetBottom() <= area.GetBottom() + 1) AddHit(hits, hit, kLyrLine0 + i);
            }
        }
        g.Restore(saved);
    }

    // шапка всех вкладок дока: точка (горит, когда что-то идёт) и название, справа вкладки значками и время
    void CutHeader(Graphics& g, const View& v, REAL ox, float a, int hover, std::vector<Hit>* hits) {
        const auto& t = v.track;
        const REAL xl = ox + S(18), xr = ox + S(kCutW - 18), hy = S(12), hh = S(16), hc = hy + hh * 0.5f;
        std::wstring label;
        bool live = false;
        switch (g_page) {
        case kMusic: live = t.present && t.playing; label = Tw(live ? "Сейчас играет" : t.present ? "На паузе" : "Музыка"); break;
        case kDownloads: {
            int n = 0;
            for (const auto& i : g_dl.active) if (!i.done) ++n;
            live = n > 0;
            label = Tw("Загрузки");
            if (n > 1) label += L" · " + std::to_wstring(n);
            break;
        }
        case kShelf: label = Tw("Удаление"); break;
        case kStopwatch: live = g_sw.running; label = Tw("Секундомер"); break;
        case kTimers: live = !v.timers.empty() && !v.timers[0].paused; label = Tw("Таймер"); break;
        default: break;
        }
        if (live) { SolidBrush halo(GlowColor(a * 0.25f)); g.FillEllipse(&halo, xl - S(3), hc - S(6), S(12), S(12)); }
        SolidBrush dot(live ? GlowColor(a) : Gray(255, a * 0.3f));
        g.FillEllipse(&dot, xl, hc - S(3), S(6), S(6));
        wchar_t clock[16];
        swprintf(clock, 16, L"%02d:%02d", v.local.wHour, v.local.wMinute);
        const REAL cw = TextWidth(g, clock, g_fonts.head.get());
        Text1(g, clock, g_fonts.head.get(), RectF(xr - cw - S(4), hy - S(2), cw + S(4), hh + S(4)), Gray(255, a * 0.8f), StringAlignmentFar);
        REAL tabsX = xr - cw - S(10);
        static const Glyphs::Id kIcons[] = { Glyphs::Id::Music, Glyphs::Id::Download, Glyphs::Id::Trash, Glyphs::Id::Timer, Glyphs::Id::Bell };
        int shown = 0;
        for (int p : kDockOrder) if (g_pageOn[p]) ++shown;
        REAL markTo = -1;
        if (shown > 1) { // одна вкладка — переключать некуда
            const REAL slot = S(24), gap = S(2);
            tabsX -= shown * slot + (shown - 1) * gap;
            REAL x = tabsX;
            for (int i = 0; i < kDockCount; ++i) {
                const int page = kDockOrder[i];
                if (!g_pageOn[page]) continue;
                const bool on = g_page == page, hot = hover == kTab + page;
                const REAL ccx = x + slot * 0.5f;
                BareIcon(g, ccx, hc, slot * 0.5f, hot, a);
                GlyphGdi(g, kIcons[i], ccx, hc, S(14), Gray(255, a * (on ? 0.95f : hot ? 0.8f : 0.4f)));
                if (on) markTo = ccx;
                AddHit(hits, RectF(x, hc - slot * 0.5f, slot, slot), kTab + page);
                x += slot + gap;
            }
        }
        if (markTo >= 0) { // где ты — капля цвета обложки; при смене вкладки перетекает к новой и тянется на ходу
            static float s_x = -1, s_t = 0;
            const float dt = std::clamp(v.t - s_t, 0.0f, 0.05f);
            s_t = v.t;
            if (!hits || s_x < 0 || CalmMotion() || std::fabs(markTo - s_x) > S(200)) s_x = markTo;
            else s_x += (markTo - s_x) * (1.0f - std::exp(-dt * 14.0f));
            const REAL stretch = std::min(S(12), std::fabs(markTo - s_x) * 0.4f), mw = S(3) + stretch;
            GraphicsPath mp;
            Rounded(mp, s_x - mw * 0.5f, hc + S(9), mw, S(3), S(1.5f));
            SolidBrush mark(GlowColor(a));
            g.FillPath(&mark, &mp);
        }
        Text1(g, label, g_fonts.head.get(), RectF(xl + S(14), hy - S(2), std::max(S(10), tabsX - xl - S(24)), hh + S(4)), Gray(255, a * 0.5f));
    }

    // музыка: обложка 72 r16 · название, исполнитель, волна, время · кнопки, слова, громкость; строка песни — снизу
    void MusicCut(Graphics& g, const View& v, RectF area, float a, int hover, std::vector<Hit>* hits) {
        const auto& t = v.track;
        const float dim = t.present ? 1.0f : 0.45f; // ничего не играет — кнопки тише
        const REAL rowY = area.Y, rowC = rowY + area.Height * 0.5f, art = S(72), xl = area.X, xr = area.GetRight();
        CoverTile(g, xl, rowY + (area.Height - art) * 0.5f, art, a, S(16));
        const REAL vx = xr - S(8), lx = xr - S(38), nx = xr - S(70), px = xr - S(104), bx = xr - S(138);
        const auto button = [&](int id, int kind, REAL cx, REAL size) {
            const bool hot = hover == id, down = hot && g_pressed == id;
            BareIcon(g, cx, rowC, size * 0.5f + S(6), hot, a);
            CutIcon(g, kind, cx, rowC, size * (down ? 0.88f : 1.0f), Gray(255, a * dim * (hot ? 1.0f : 0.92f)));
            AddHit(hits, RectF(cx - size * 0.5f - S(6), rowC - size * 0.5f - S(6), size + S(12), size + S(12)), id);
        };
        button(kPrev, 0, bx, S(16));
        button(kPlay, t.playing ? 1 : 2, px, S(24));
        button(kNext, 3, nx, S(16));
        {
            const bool on = g_lyricsOpen && g_optLyrics, hot = hover == kLyrics;
            BareIcon(g, lx, rowC, S(13), hot, a);
            GlyphGdi(g, Glyphs::Id::Lyrics, lx, rowC, S(16), on ? GlowColor(a) : Gray(255, a * (hot ? 0.9f : 0.55f)));
            AddHit(hits, RectF(lx - S(13), rowC - S(13), S(26), S(26)), kLyrics);
        }
        { // громкость: тонкий белый столбик, ручка крупнее под мышью
            const REAL vy0 = rowY + S(6), vy1 = rowY + area.Height - S(24);
            g_volY0 = vy0; g_volY1 = vy1;
            const float vol = g_volume < 0 ? 0.5f : g_volume;
            const bool hot = hover == kVolume || g_pressed == kVolume;
            RPen rail(Gray(255, a * 0.12f), S(3));
            g.DrawLine(&rail, vx, vy0, vx, vy1);
            const REAL ky = vy1 - (vy1 - vy0) * vol;
            if (vol > 0.01f) { RPen fill(Gray(255, a * 0.9f), S(3)); g.DrawLine(&fill, vx, ky, vx, vy1); }
            const REAL kr = hot ? S(5.5f) : S(4);
            SolidBrush shadow(Rgb(0, 0, 0, a * 0.4f)), knob(Gray(255, a));
            g.FillEllipse(&shadow, vx - kr, ky - kr + S(1), kr * 2, kr * 2);
            g.FillEllipse(&knob, vx - kr, ky - kr, kr * 2, kr * 2);
            GlyphGdi(g, Glyphs::Id::Sound, vx, vy1 + S(14), S(12), Gray(255, a * (hot ? 0.8f : 0.4f)));
            AddHit(hits, RectF(vx - S(12), vy0 - S(8), S(24), vy1 - vy0 + S(16)), kVolume);
        }

        const REAL tx = xl + art + S(16), tw = bx - S(8) - S(12) - tx - (t.present && !t.title.empty() ? S(50) : 0);
        if (t.present && !t.title.empty()) { // ♥ и ✕ — справа от названия
            const char vote = g_votes.Get(SongKey(t));
            const REAL hx = tx + tw + S(14), dx = hx + S(26), hy = rowY + S(11);
            const bool hotL = hover == kLike, hotD = hover == kDislike;
            BareIcon(g, hx, hy, S(12), hotL, a);
            GlyphGdi(g, Glyphs::Id::Heart, hx, hy, S(15), vote == 'L' ? GlowColor(a) : Gray(255, a * (hotL ? 0.9f : 0.45f)));
            AddHit(hits, RectF(hx - S(12), hy - S(12), S(24), S(24)), kLike);
            BareIcon(g, dx, hy, S(12), hotD, a);
            GlyphGdi(g, Glyphs::Id::Close, dx, hy, S(12), vote == 'D' ? Rgb(255, 120, 120, a) : Gray(255, a * (hotD ? 0.9f : 0.45f)));
            AddHit(hits, RectF(dx - S(12), hy - S(12), S(24), S(24)), kDislike);
        }
        const std::wstring title = t.present && !t.title.empty() ? Text::ToWide(t.title) : Tw("Ничего не играет");
        const std::wstring who = t.present ? Text::ToWide(t.artist.empty() ? t.app : t.artist) : Tw("включи музыку в любом плеере");
        Text1(g, title, g_fonts.mTitle.get(), RectF(tx, rowY - S(1), tw, S(24)), Gray(255, a));
        Text1(g, who, g_fonts.mArtist.get(), RectF(tx, rowY + S(21), tw, S(17)), Gray(255, a * 0.5f));

        // волна песни: сыгранное — цветом обложки, остальное белое .18; форма — громкость этих мест (ещё не звучали — своя у каждой песни)
        static float s_last = 0, s_pulse = 0;
        const float dt = std::clamp(v.t - s_last, 0.0f, 0.05f);
        s_last = v.t;
        float live[16] = {};
        if (hits) AudioBands::Want(t.playing); // снимки для настроек звук не будят
        const bool heard = hits && t.playing && AudioBands::Spectrum(live, 16, dt, 1);
        float mean = 0;
        for (float l : live) mean += l;
        mean /= 16;
        if (heard) g_energy += (std::clamp(mean * 1.8f, 0.0f, 1.0f) - g_energy) * (1.0f - std::exp(-dt / 6.0f));
        s_pulse += ((heard ? Clamp01(mean * 2.0f) : 0.0f) - s_pulse) * (1.0f - std::exp(-dt * 12.0f));
        const bool timed = t.present && t.duration > 1;
        const float pk = timed ? static_cast<float>(std::clamp(v.position / t.duration, 0.0, 1.0)) : 0.0f;
        float lv[TrackWave::kSlots];
        TrackWave::Levels(t, lv);
        unsigned seed = 0;
        for (char c : t.title) seed = seed * 31 + static_cast<unsigned char>(c);
        const float ph = (seed % 628) / 100.0f;
        const REAL wy0 = rowY + S(44), wh = S(20), wmid = wy0 + wh * 0.5f, step = S(4.5f), bw = S(2.5f);
        const int n = std::max(8, static_cast<int>((tw + step - bw) / step));
        const REAL used = (n - 1) * step + bw;
        const int head = timed ? std::min(n - 1, static_cast<int>(pk * n)) : -1;
        const Color gc = GlowColor(1.0f);
        for (int i = 0; i < n; ++i) {
            const float u = (i + 0.5f) / n, l = lv[std::min(TrackWave::kSlots - 1, static_cast<int>(u * TrackWave::kSlots))];
            const float shape = l >= 0 ? Clamp01(l) : Clamp01(std::fabs(std::sin(i * 0.7f + ph) * 14 + std::sin(i * 0.23f + ph * 1.7f) * 8) / 21.0f);
            REAL hh = S(4) + S(16) * shape;
            if (i == head) hh = std::min(wh, hh * (0.9f + 0.45f * s_pulse)); // где играет сейчас — дышит звуком
            const bool played = timed && u <= pk;
            GraphicsPath bp;
            Rounded(bp, tx + i * step, wmid - hh * 0.5f, bw, hh, bw * 0.5f);
            SolidBrush bb(played ? WithA(gc, a) : Gray(255, a * 0.18f * dim));
            g.FillPath(&bb, &bp);
        }
        if (timed) {
            Text1(g, Clock2(v.position), g_fonts.mTime.get(), RectF(tx, rowY + S(66), S(60), S(15)), Gray(255, a * 0.4f));
            Text1(g, Clock2(t.duration), g_fonts.mTime.get(), RectF(tx + used - S(60), rowY + S(66), S(60), S(15)), Gray(255, a * 0.4f), StringAlignmentFar);
            g_seekX0 = tx; g_seekX1 = tx + used; g_seekDur = t.duration;
            AddHit(hits, RectF(tx - S(2), wy0 - S(2), used + S(4), wh + S(4)), kSeek); // перемотка — щелчком по волне
        }

        // строка песни — через линию .07, появляется вместе с подрастающей панелью
        const float e = g_lyrT * g_lyrT * (3 - 2 * g_lyrT);
        if (e > 0.01f) {
            const REAL sy = area.GetBottom() + S(12);
            Pen sep(Gray(255, a * e * 0.07f), S(1));
            g.DrawLine(&sep, xl, sy, xr, sy);
            const float f = g_lyrFullT * g_lyrFullT * (3 - 2 * g_lyrFullT);
            const RectF row(xl, sy + S(5), xr - xl, S(30)), full(xl, sy + S(5), xr - xl, S(30) + S(kCutLyrFullH) * f);
            bool canFull;
            { std::lock_guard lock(g_lyrics.mutex); canFull = g_lyrics.state >= 2 && !g_lyrics.lines.empty(); }
            if (canFull) { // щелчок по словам — весь текст; ещё раз — обратно одна строка
                AddHit(hits, full, kLyrFull);
                const REAL ax = xr - S(6), ay = row.Y + row.Height * 0.5f, k = S(3.5f) * (1.0f - 2.0f * f); // стрелка вниз → вверх
                Pen chev(Gray(255, a * e * (hover == kLyrFull ? 0.7f : 0.3f)), S(1.6f));
                chev.SetStartCap(LineCapRound); chev.SetEndCap(LineCapRound);
                const PointF pts[3] = { PointF(ax - S(4), ay - k * 0.5f), PointF(ax, ay + k * 0.5f), PointF(ax + S(4), ay - k * 0.5f) };
                g.DrawLines(&chev, pts, 3);
            }
            if (f < 0.99f) CutLyricRow(g, v, RectF(xl + S(14), row.Y, xr - xl - S(28), row.Height), a * e * (1.0f - f), hover, hits);
            if (f > 0.01f) CutLyricFull(g, v, RectF(xl, full.Y, xr - xl - S(16), full.Height), a * e * f, hover, f > 0.9f ? hits : nullptr);
        }
    }

    float g_tabsT = 0.0f;
    constexpr float kTabsRoom = 17; // на столько ниже панель без вкладок
    float PanelH() { // остальные вкладки — одна высота; у музыки («вырез») своя, строка песни плавно добавляет снизу
        if (g_page == kMusic) {
            const float e = g_lyrT * g_lyrT * (3 - 2 * g_lyrT), f = g_lyrFullT * g_lyrFullT * (3 - 2 * g_lyrFullT);
            return kCutH + (kCutLyrH + kCutLyrFullH * f) * e;
        }
        if (CutPage(g_page)) return kCutH;
        return kPanel2H;
    } // одна высота на всех вкладках (его просьба: при переходах островок не растёт)

    void Draw(Surface& s, const View& v, int hover, bool dragOver, std::vector<Hit>* hits) {
        if (hits) hits->clear();
        Bitmap bitmap(s.width, s.height, s.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(s.bits));
        Graphics g(&bitmap);
        g.Clear(Color(0, 0, 0, 0));
        if (v.h < 0.5f || v.w < 2) return;
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g_fonts.Ensure();
        RefreshColors();

        const REAL w = v.w, h = v.h;
        const REAL cx = g_edge == 2 ? w * 0.5f : g_edge == 3 ? s.width - w * 0.5f : s.width * 0.5f;
        const REAL x0 = cx - w * 0.5f, x1 = cx + w * 0.5f, mid = h * 0.5f;
        g_offY = g_edge == 1 ? s.height - h : Side() ? std::round((s.height - h) * 0.5f) : 0.0f;
        // цвет того окна, что сейчас впереди: смотрим на экран рядом с островком (слева, справа и с внутренней стороны)
        // и плавно перекрашиваемся в него; впереди сама ZAVIRIA — внутри её живой фон
        static float s_win[3] = { -1, -1, -1 }, s_target[3] = { 0, 0, 0 };
        static bool s_oursFront = true;
        static ULONGLONG s_sampleAt = 0;
        constexpr bool kLiveIsland = false; // цвет окна впереди и анимация внутри — выключены по его просьбе (прежний островок в цвет приложения)
#ifdef _WIN32 // цвет под островком: в Wayland пиксели экрана чужим программам не видны
        if (kLiveIsland && GetTickCount64() > s_sampleAt) {
            s_sampleAt = GetTickCount64() + 250;
            DWORD pid = 0;
            GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            s_oursFront = pid == GetCurrentProcessId();
            RECT wr{};
            if (!s_oursFront && GetWindowRect(s.hwnd, &wr)) {
                const int oy = static_cast<int>(g_offY), pad = static_cast<int>(S(14));
                POINT pts[5];
                if (Side()) {
                    const int inner = g_edge == 2 ? static_cast<int>(x1) + pad : static_cast<int>(x0) - pad;
                    pts[0] = { wr.left + inner, wr.top + oy - pad }; pts[1] = { wr.left + inner, wr.top + oy + static_cast<int>(h) + pad };
                    pts[2] = { wr.left + inner, wr.top + oy + static_cast<int>(mid) }; pts[3] = pts[0]; pts[4] = pts[1];
                } else {
                    const int inY = g_edge == 1 ? oy - pad : oy + static_cast<int>(h) + pad;
                    pts[0] = { wr.left + static_cast<int>(x0) - pad, wr.top + oy + static_cast<int>(mid) };
                    pts[1] = { wr.left + static_cast<int>(x1) + pad, wr.top + oy + static_cast<int>(mid) };
                    pts[2] = { wr.left + static_cast<int>(cx), wr.top + inY };
                    pts[3] = { wr.left + static_cast<int>(x0 + w * 0.25f), wr.top + inY };
                    pts[4] = { wr.left + static_cast<int>(x1 - w * 0.25f), wr.top + inY };
                }
                HDC sdc = GetDC(nullptr);
                float acc[3] = { 0, 0, 0 }; int n = 0;
                for (const POINT& p : pts) {
                    const COLORREF c = GetPixel(sdc, p.x, p.y); // слоистые окна (сам островок) сюда не попадают
                    if (c == CLR_INVALID) continue;
                    acc[0] += GetRValue(c); acc[1] += GetGValue(c); acc[2] += GetBValue(c); ++n;
                }
                ReleaseDC(nullptr, sdc);
                if (n) for (int i = 0; i < 3; ++i) s_target[i] = acc[i] / n;
            }
        }
#endif
        if (kLiveIsland && !s_oursFront) {
            for (int i = 0; i < 3; ++i) s_win[i] = s_win[i] < 0 ? s_target[i] : s_win[i] + (s_target[i] - s_win[i]) * 0.12f; // плавный переход
            const float lum = (0.3f * s_win[0] + 0.55f * s_win[1] + 0.15f * s_win[2]) / 255.0f;
            for (int i = 0; i < 3; ++i) { g_col.bg[i] = s_win[i]; g_col.ink[i] = lum > 0.58f ? 28.0f : 255.0f; } // на светлом окне — тёмный текст
        } else for (float& c : s_win) c = -1;
        g.TranslateTransform(0, g_offY);
        const bool voice = v.mode == Mode::Listening || v.mode == Mode::Thinking || v.mode == Mode::Speaking;
        const bool panel = v.mode == Mode::Panel;
        // смена состояния (покой → слушаю → отвечаю…): новое содержимое проявляется за 0,25 с и чуть поднимается (6 px);
        // только в живом островке — кадры для настроек и снимков рисуются сразу целиком
        static Mode s_lastMode = Mode::Idle;
        static float s_modeAt = -10.0f;
        if (hits && v.mode != s_lastMode) { s_lastMode = v.mode; s_modeAt = v.t; }
        const float swapE0 = hits ? Ease(Clamp01((v.t - s_modeAt) / 0.25f)) : 1.0f;
        // «вырез»: сворачивается — содержимое тает за 0,12 с и уходит вверх, в край экрана, раньше плашки
        static bool s_wasClosing = false;
        static float s_closeAt = 0;
        if (hits && v.closing && !s_wasClosing) s_closeAt = v.t;
        if (hits) s_wasClosing = v.closing;
        const float closeE = hits && v.closing ? 1.0f - Ease(Clamp01((v.t - s_closeAt) / 0.12f)) : 1.0f;
        const bool calm = CalmMotion();
        const float swapE = swapE0 * closeE;
        const float panelT = hits ? v.t - s_modeAt : 10.0f; // сколько панель уже раскрыта — содержимое входит каскадом
        // содержимое проявляется, когда плашка уже выдвинулась
        // содержимое проявляется, когда панель почти раскрылась; пороги — от её размера (было 80/260 от прежних 112×425 — после уменьшения панель оставалась на 44 % видимости)
        const float k = (panel ? Clamp01((h - S(kPanel2H * 0.55f)) / S(kPanel2H * 0.4f)) * Clamp01((w - S(200)) / S(110)) : Clamp01((h - S(26)) / S(14))) * swapE;
        GraphicsPath path;
        EdgeShape(path, cx, w, h);

        if (voice && h > S(20) && !AuroraIsland()) { // свечение цветом — только когда Ави слушает/говорит; панель — спокойная, как окно приложения // у всплывашки свечение — только когда она раскрылась, иначе виден один цветной комок // мягкое свечение снизу, с переходом цвета
            const float pulse = v.mode == Mode::Listening ? 0.6f + 0.4f * v.levels.back() : v.mode == Mode::Speaking ? 0.6f + 0.4f * v.mouth
                : panel ? 0.45f : 0.55f + 0.25f * std::sin(v.t * 3.0f);
            const float base = Clamp01((h - S(20)) / S(20));
            for (int i = 7; i >= 1; --i) {
                const float a = base * pulse * 0.075f * (8 - i) / 7.0f;
                LinearGradientBrush b(PointF(x0 - 1, 0), PointF(x1 + 1, 0), Grad(0, a), Grad(1, a));
                Pen pen(&b, S(2.4f) * i);
                pen.SetLineJoin(LineJoinRound);
                g.DrawPath(&pen, &path);
            }
        }
        SolidBrush black(Gray(0, 1.0f)); // цвет островка — фон приложения
        g.FillPath(&black, &path);
        if (hits && !calm && !v.closing && g_edge == 0 && !g_float && (panel || v.mode == Mode::Toast || v.mode == Mode::Download) && panelT < 0.8f) {
            // вау при раскрытии: по низу из середины расходится свет (цвет обложки, у загрузки — акцент) и гаснет за 0,8 с
            const float f = panelT / 0.8f, al = Clamp01(f * 5.0f) * (1.0f - f) * (1.0f - f);
            const Color gc = v.mode == Mode::Download ? AccLight(1.0f) : GlowColor(1.0f);
            const REAL inset = std::min(S(40), w * 0.2f), half = (w * 0.5f - inset) * Ease(Clamp01(f * 2.2f)), y = h - S(2);
            if (half > S(2) && al > 0.01f) {
                const auto strip = [&](REAL y0, REAL hh, float a) {
                    const REAL fade = half * 0.45f;
                    LinearGradientBrush l(PointF(cx - half - 1, 0), PointF(cx - half + fade, 0), WithA(gc, 0), WithA(gc, a));
                    g.FillRectangle(&l, cx - half, y0, fade, hh);
                    SolidBrush m(WithA(gc, a));
                    g.FillRectangle(&m, cx - half + fade, y0, 2 * (half - fade), hh);
                    LinearGradientBrush r(PointF(cx + half - fade, 0), PointF(cx + half + 1, 0), WithA(gc, a), WithA(gc, 0));
                    g.FillRectangle(&r, cx + half - fade, y0, fade, hh);
                };
                for (int i = 3; i >= 1; --i) strip(y - S(2.5f) * i + S(1), S(5) * i, al * 0.12f / i);
                strip(y, S(2), al * 0.9f);
            }
        }
        if (false && AuroraIsland()) { // (выключено в минимализме) в активных состояниях (слушает, говорит, музыка) — статичное мягкое свечение внутри: фиолет слева, синий справа
            const bool music = panel && g_page == kMusic && v.track.playing;
            const float on = (voice || music) ? Clamp01((h - S(30)) / S(20)) : 0.0f;
            if (on > 0.01f) {
                const bool lt = Theme::Light();
                g.SetClip(&path);
                GlowBlob(g, x0 + w * 0.2f, h * 0.75f, w * 0.38f, h * 0.9f, 124, 86, 255, on * (lt ? 0.22f : 0.30f));
                GlowBlob(g, x1 - w * 0.2f, h * 0.85f, w * 0.32f, h * 0.8f, 70, 120, 255, on * (lt ? 0.18f : 0.24f));
                g.ResetClip();
            }
        }
        { // живая кромка: тонкая линия, цвет медленно перетекает по кругу (любимый цвет ↔ розовый); в покое — едва заметна
            const float open = Clamp01((h - S(44)) / S(40));
            const float rim = 0.22f + 0.5f * open;
            const REAL ang = v.t * 0.6f, r = std::max(w, h);
            const PointF c0(cx + std::cos(ang) * r, h * 0.5f + std::sin(ang) * r), c1(cx - std::cos(ang) * r, h * 0.5f - std::sin(ang) * r);
            LinearGradientBrush rb(c0, c1, Gray(90, rim), Gray(50, rim * 0.6f)); // нейтральная, как рамка окна Windows
            Pen edge(&rb, S(1.3f));
            edge.SetLineJoin(LineJoinRound);
            g.DrawPath(&edge, &path);
        }
        if (voice) AddHit(hits, RectF(x0, 0, w, h), kVoice);
        if (!calm && swapE < 1.0f && v.mode != Mode::Download) // новое содержимое спускается из края экрана, уходящее — уезжает в него (всплывашки загрузок рисует своя часть)
            g.TranslateTransform(0, -((1.0f - swapE0) + (1.0f - closeE)) * S(6) * (g_edge == 1 ? -1.0f : 1.0f));

        if (v.mode == Mode::Idle || (v.mode == Mode::Hidden && h > S(12))) { // маленькая чёлка: часы (или секундомер / помодоро) и волна музыки
            const float a = Clamp01((h - S(20)) / S(12)) * swapE;
            if (Side()) { // вертикальная таблетка у бока: мордочка, ниже часы «12 / 04»
                const float sa = Clamp01((w - S(20)) / S(12));
                if (v.eyes) Eyes(g, v, cx, S(30), sa);
                wchar_t hh[4], mm[4];
                swprintf(hh, 4, L"%02d", v.local.wHour);
                swprintf(mm, 4, L"%02d", v.local.wMinute);
                const REAL top = v.eyes ? S(48) : h * 0.5f - S(24);
                Text1(g, hh, g_fonts.idle.get(), RectF(x0, top, w, S(24)), Gray(240, sa), StringAlignmentCenter);
                Text1(g, mm, g_fonts.idle.get(), RectF(x0, top + S(22), w, S(24)), Gray(170, sa), StringAlignmentCenter);
                return;
            }
            // время всегда ровно по центру; точка секундомера слева от него, волна — у правого края
            wchar_t clock[16];
            swprintf(clock, 16, L"%02d:%02d", v.local.wHour, v.local.wMinute);
            const REAL eyeRoom = v.eyes || v.cover ? S(10) : 0.0f; // время чуть правее, чтобы глазки не липли к цифрам
            if (g_sw.running || g_pomo.running) {
                // вместо точки слева (мешала глазкам) — тонкая полоска под цифрами: у фокусировки — сколько прошло,
                // у секундомера — мягко бегущий отрезок
                const std::wstring t = SwText(g_sw.running ? g_sw.Elapsed() : g_pomo.Left(), false);
                const REAL tw = TextWidth(g, t, g_fonts.idle.get());
                Text1(g, t, g_fonts.idle.get(), RectF(x0 + eyeRoom * 2, -S(2), w - eyeRoom * 2, h - S(1)), Gray(240, a), StringAlignmentCenter);
                const REAL ly = h * 0.5f + S(10), lx0 = cx + eyeRoom - tw * 0.5f, lw = tw;
                SolidBrush rail(Gray(48, a));
                g.FillRectangle(&rail, lx0, ly, lw, S(2));
                SolidBrush fill(Grad(0.4f, a));
                if (g_pomo.running && !g_sw.running) {
                    const float k = 1.0f - static_cast<float>(g_pomo.Left()) / std::max<ULONGLONG>(1, Pomodoro::Len(g_pomo.phase));
                    g.FillRectangle(&fill, lx0, ly, lw * Clamp01(k), S(2));
                } else {
                    const float u = std::fmod(v.t * 0.6f, 1.0f);
                    g.FillRectangle(&fill, lx0 + (lw - lw * 0.3f) * Ease(u < 0.5f ? u * 2 : 2 - u * 2), ly, lw * 0.3f, S(2));
                }
            } else if (AuroraIsland() && !v.eyes && !v.cover && g_idleLyrT < 0.01f) { // «Аврора», покой: точка акцента с ореолом и время
                const REAL tw = TextWidth(g, clock, g_fonts.idle.get()), dotX = cx - tw * 0.5f - S(5);
                Text1(g, clock, g_fonts.idle.get(), RectF(x0 + S(10), 0, w - S(10), h - S(1)), Gray(240, a), StringAlignmentCenter);
                SolidBrush halo(Grad(0.0f, a * 0.22f)), dot(Grad(0.4f, a));
                g.FillEllipse(&halo, dotX - S(5.5f), h * 0.5f - S(5.5f), S(11), S(11));
                g.FillEllipse(&dot, dotX - S(3), h * 0.5f - S(3), S(6), S(6));
            } else {
                const float la = g_idleLyrT;
                if (la < 0.99f) Text1(g, clock, g_fonts.idle.get(), RectF(x0 + eyeRoom * 2, -S(6) * la, w - eyeRoom * 2, h - S(1)), Gray(240, a * (1 - la)), StringAlignmentCenter);
                if (la > 0.01f) { // строки песни: звучащая — по центру, прошлая уезжает вверх и тает, новая выплывает снизу
                    std::lock_guard lock(g_lyrics.mutex);
                    const auto& L = g_lyrics.lines;
                    const REAL left = x0 + (v.eyes || v.cover ? S(44) : S(14)), right = x1 - (v.devShown ? S(kDevW) : 0) - S(14) - (g_layIso.empty() ? 0 : S(kLayW)) - (v.wave ? S(kWaveW) : 0), aw = right - left;
                    const GraphicsState st = g.Save();
                    g.SetClip(RectF(left, 0, aw, h), CombineModeIntersect);
                    const float scroll = g_lyricScroll;
                    const int nowLine = L.empty() ? -1 : LyricIndex(v.position);
                    for (int i = std::max(0, static_cast<int>(std::floor(scroll)) - 1); i <= std::min(static_cast<int>(L.size()) - 1, static_cast<int>(std::ceil(scroll)) + 1); ++i) {
                        const float d = i - scroll, fade = a * la * (1.0f - g_breakT) * Clamp01(1.0f - std::fabs(d) * 1.25f);
                        if (fade <= 0.01f || L[i].text.empty()) continue;
                        const REAL tw = TextWidth(g, L[i].text, g_fonts.idleLyric.get()), fit = std::clamp(aw / std::max(S(1), tw), 0.8f, 1.0f);
                        if (i == nowLine) { g_idleMeasured = L[i].text; g_idleNeedW = (tw + (left - x0) + S(24)) / S(1); } // эквалайзер, устройство и раскладка — сверху, в ширине островка
                        const double sung = i == nowLine ? SungChars(L, i, v.position + kLetterLead) : 0.0;
                        // не влезла даже уменьшенной — строка целиком, без «…», и плавно едет за подсветкой
                        const REAL view = aw / fit, lw = std::max(view, tw + S(8));
                        float pan = 0;
                        if (lw > view) {
                            const float f = Clamp01((LineFrac(L, i, v.position + kLetterLead) - 0.15f) / 0.7f);
                            pan = (lw - view) * (0.5f - f * f * (3 - 2 * f));
                        }
                        const GraphicsState ls = g.Save();
                        g.TranslateTransform(left + aw * 0.5f, h * 0.5f + d * S(22));
                        g.ScaleTransform(fit, fit);
                        const RectF lr(-lw * 0.5f + pan, -S(12), lw, S(24));
                        if (i == nowLine) KaraokeLine(g, L[i].text, g_fonts.idleLyric.get(), lr, sung, fade, 255, 0.35f);
                        else Text1(g, L[i].text, g_fonts.idleLyric.get(), lr, Gray(245, fade), StringAlignmentCenter);
                        g.Restore(ls);
                    }
                    BreakNote(g, g_fonts.idleLyric.get(), RectF(left, 0, aw, h), a * la * g_breakT);
                    g.Restore(st);
                }
            }
            if (v.eyes && !v.cover && a > 0) Eyes(g, v, x0 + S(22), h * 0.5f, a);
            if (v.cover && a > 0) CoverTile(g, x0 + S(12), h * 0.5f - S(11), S(22), a, S(6));
            if ((v.cover || v.wave) && a > 0) { // «вырез»: музыка светится — полоса цвета обложки по низу, тает к краям, дышит громкостью
                const float e = v.bandsLive ? Clamp01((v.bands[0] + v.bands[1] + v.bands[2] + v.bands[3]) * 0.3f) : 0.35f + 0.1f * std::sin(v.t * 2.0f);
                const Color gc = GlowColor(1.0f);
                const REAL sx0 = x0 + S(18), sx1 = x1 - S(18), sy = h - S(2), fadeW = std::min(S(40), (sx1 - sx0) * 0.25f);
                const auto strip = [&](REAL y0, REAL hh, float al) {
                    if (sx1 - sx0 < fadeW * 2 + 1) return;
                    LinearGradientBrush l(PointF(sx0 - 1, 0), PointF(sx0 + fadeW, 0), WithA(gc, 0), WithA(gc, al));
                    g.FillRectangle(&l, sx0, y0, fadeW, hh);
                    SolidBrush mid(WithA(gc, al));
                    g.FillRectangle(&mid, sx0 + fadeW, y0, sx1 - sx0 - 2 * fadeW, hh);
                    LinearGradientBrush r(PointF(sx1 - fadeW, 0), PointF(sx1 + 1, 0), WithA(gc, al), WithA(gc, 0));
                    g.FillRectangle(&r, sx1 - fadeW, y0, fadeW, hh);
                };
                for (int k = 3; k >= 1; --k) strip(sy - S(2.5f) * k + S(1), S(5) * k, a * (0.05f + 0.06f * e) / k); // мягкий ореол
                strip(sy, S(2), a * (0.7f + 0.3f * e));
            }
            if (v.wave && a > 0) { // эквалайзер: 4 палочки цвета обложки — бас … высокие
                const REAL bw = S(2.5f), gap = S(2), ex = x1 - (v.devShown ? S(kDevW) : 0) - (g_layIso.empty() ? 0 : S(kLayW)) - S(14) - (4 * bw + 3 * gap);
                const Color gc = GlowColor(a);
                for (int i = 0; i < 4; ++i) {
                    const float lv = v.bandsLive ? Clamp01(v.bands[i]) : 0.25f + 0.2f * std::sin(v.t * (3.0f + i) + i * 1.7f);
                    const REAL bh = S(3) + S(11) * lv;
                    GraphicsPath bp; Rounded(bp, ex + i * (bw + gap), h * 0.5f - bh * 0.5f, bw, bh, bw * 0.5f);
                    SolidBrush b(gc); g.FillPath(&b, &bp);
                }
            }
            if (v.devShown && a > 0) { // где играет звук; под значком — заряд: красный ≤20 %, жёлтый ≤50 %, зелёный выше
                const REAL dx = x1 - S(kDevW) * 0.5f - S(8), dy = h * 0.5f - (v.dev.battery >= 0 ? S(3) : 0);
                const auto K = v.dev.kind;
                const Glyphs::Id gid = K == AudioDevices::Kind::Headphones || K == AudioDevices::Kind::Headset || v.dev.bluetooth ? Glyphs::Id::Headphones
                    : K == AudioDevices::Kind::Display ? Glyphs::Id::Screen : Glyphs::Id::Speaker;
                GlyphGdi(g, gid, dx, dy, S(15), Gray(235, a));
                if (v.dev.battery >= 0) {
                    const REAL bw = S(18), by = dy + S(10);
                    const int p = v.dev.battery;
                    const Color c = p <= 20 ? Color(static_cast<BYTE>(255 * a), 226, 85, 79) : p <= 50 ? Color(static_cast<BYTE>(255 * a), 232, 194, 74) : Color(static_cast<BYTE>(255 * a), 76, 207, 122);
                    GraphicsPath rail, fillp;
                    Rounded(rail, dx - bw * 0.5f, by, bw, S(3), S(1.5f));
                    SolidBrush rb(Gray(60, a));
                    g.FillPath(&rb, &rail);
                    Rounded(fillp, dx - bw * 0.5f, by, std::max(S(3), bw * p / 100.0f), S(3), S(1.5f));
                    SolidBrush fb(c);
                    g.FillPath(&fb, &fillp);
                }
            }
            const REAL devOff = v.devShown ? S(kDevW) : 0.0f;
            if (!g_layIso.empty() && a > 0) { // раскладка у правого края (левее волны); при смене — вспыхивает и чуть подпрыгивает
                const float since = static_cast<float>(GetTickCount64() - g_layChangedAt) / 1000.0f;
                const float flash = g_layChangedAt ? Clamp01(1.0f - since / 1.4f) : 0.0f, pop = flash * flash;
                const REAL bx = x1 - devOff - S(14) - S(kLayW) * 0.5f, by = h * 0.5f;
                const GraphicsState st = g.Save();
                g.TranslateTransform(bx, by);
                g.ScaleTransform(1.0f + 0.22f * pop, 1.0f + 0.22f * pop);
                if (flash > 0.01f) { SolidBrush halo(Grad(0.4f, a * 0.28f * flash)); g.FillEllipse(&halo, -S(14), -S(11), S(28), S(22)); }
                Text1(g, g_layIso, g_fonts.tiny.get(), RectF(-S(16), -S(9), S(32), S(18)), flash > 0.01f ? Gray(static_cast<BYTE>(170 + 85 * flash), a) : Gray(150, a), StringAlignmentCenter);
                g.Restore(st);
            }
            return;
        }
        if (v.mode == Mode::Download) { DownloadPopup(g, x0, w, h, v.t, hover, hits); return; }
        if (v.mode == Mode::Toast) { // «вырез»: значок в круге 30, жирная строка 13 px, под ней — тише
            const float a = Clamp01((h - S(30)) / S(12)) * swapE;
            const REAL icx = x0 + S(14) + S(15), tx = icx + S(15) + S(12), tw = std::max(S(20), x1 - S(18) - tx);
            ToastIconDraw(g, g_toast, icx, mid, a);
            if (!g_toast.sub.empty()) { // две строки: что подключено — ярко, где звук — тише
                Text1(g, g_toast.text, g_fonts.rowName.get(), RectF(tx, mid - S(18), tw, S(18)), Gray(255, a));
                Text1(g, g_toast.sub, g_fonts.rowMeta.get(), RectF(tx, mid + S(1), tw, S(16)), Gray(255, a * 0.5f));
            } else Text1(g, g_toast.text, g_fonts.rowName.get(), RectF(tx, 0, tw, h), Gray(255, a));
            return;
        }
        if (k <= 0) return;

        if (panel) {
            float pa = k * Ease(g_pageT);
            const ULONGLONG now = GetTickCount64();
            const bool music = g_page == kMusic;
            g.SetClip(&path);
            { // акрил: из левого верхнего угла — цвет обложки; бодрый трек ярче и теплее, тихий — темнее
                const float want = 0.0f; // «вырез»: панель — чистый чёрный (подкраска обложкой гаснет)
                g_tintShown += (want - g_tintShown) * 0.06f;
                if (g_tintShown > 0.01f) {
                    const float strength = k * g_tintShown * (0.16f + 0.22f * g_energy);
                    LinearGradientBrush tint(PointF(x0, 0), PointF(x0 + w * 0.75f, h), TintColor(strength, 0), TintColor(0, 0));
                    g.FillRectangle(&tint, x0, 0.0f, w, h);
                    if (g_energy < 0.45f) { SolidBrush dim(Rgb(8, 10, 18, k * g_tintShown * (0.45f - g_energy) * 0.5f)); g.FillRectangle(&dim, x0, 0.0f, w, h); }
                }
                LinearGradientBrush shine(PointF(0, 0), PointF(0, h * 0.4f), Rgb(255, 255, 255, k * 0.04f), Rgb(255, 255, 255, 0)); // блик сверху, как у акрила
                if (!music) g.FillRectangle(&shine, x0, 0.0f, w, h * 0.4f);
            }
            if (!g_flash.empty() && now < g_flashUntil) // короткие сообщения («текст песни не найден»)
                Text1(g, g_flash, g_fonts.tiny.get(), RectF(x0 + S(24), h - S(18), w - S(48), S(16)), Gray(200, k), StringAlignmentCenter);
            // блоки в порядке из настроек, от середины островка
            const REAL slide = (1.0f - Ease(g_pageT)) * S(16) * g_pageDir; // по вертикали: дальше по списку — снизу вверх
            if (CutPage(g_page)) { // «вырез»: общая шапка не уезжает при смене вкладки, ездит только содержимое
                const REAL ox = cx - S(kCutW) * 0.5f;
                // раскрытие каскадом: сначала шапка, следом содержимое спускается на 8 px; смена вкладки — въезд сбоку, со стороны значка
                const float eHead = Ease(Clamp01((panelT - 0.05f) / 0.22f)), eBody = Ease(Clamp01((panelT - 0.13f) / 0.3f));
                const float headA = k * eHead;
                pa *= eBody;
                const REAL dropY = calm ? 0.0f : (1.0f - eBody) * -S(8), slideX = calm ? 0.0f : (1.0f - Ease(g_pageT)) * S(28) * g_pageDir;
                CutHeader(g, v, ox, headA, hover, hits);
                g.SetClip(RectF(ox, S(34), S(kCutW), std::max(S(1), h - S(34))), CombineModeIntersect);
                const RectF content(ox + S(18) + slideX, dropY + S(40), S(kCutW - 36), S(82));
                switch (g_page) {
                case kMusic: MusicCut(g, v, content, pa, hover, hits); break;
                case kShelf: ShelfPage(g, content, pa, hover, dragOver, hits); break;
                case kStopwatch: StopwatchPage(g, content, pa, hover, hits); break;
                case kDownloads: DownloadsPage(g, content, v.t, pa, hover, hits); break;
                case kTimers: TimersPage(g, v.timers, content, pa, hover, hits); break;
                default: break;
                }
                g.ResetClip();
                return;
            }
            REAL x = cx - S(PanelWFor(g_page)) * 0.5f + S(kPad2);
            const REAL top = S(12), bottom = h - S(12);
            int prev = -1;
            for (int b : g_order) {
                const REAL bw = S(BlockW(b, g_page));
                if (bw <= S(1)) continue;
                if (prev >= 0) {
                    if (!Soft(prev) && !Soft(b)) {
                        Pen sep(Gray(255, k * 0.08f), S(1));
                        g.DrawLine(&sep, x + S(kSepW * 0.5f), top + S(4), x + S(kSepW * 0.5f), bottom - S(4));
                    }
                    x += S(JoinW(prev, b));
                }
                prev = b;
                const RectF area(x, top, bw, bottom - top);
                if (b == kBlkDock) DockBlock(g, area, k, hover, hits, true, false);
                else if (b == kBlkVolume) DockBlock(g, area, k, hover, hits, false, true);
                else if (b == kBlkLyrics) {
                    const GraphicsState st = g.Save();
                    g.SetClip(area, CombineModeIntersect);
                    LyricsBlock(g, v, area, k);
                    g.Restore(st);
                } else {
                    const RectF pageArea(area.X, area.Y + slide, area.Width, area.Height);
                    const GraphicsState st = g.Save();
                    g.SetClip(RectF(area.X - S(8), area.Y - S(6), area.Width + S(16), area.Height + S(12)), CombineModeIntersect);
                    if (music) MediaBlock(g, v, pageArea, pa, hover, hits);
                    else
                    switch (g_page) {
                    case kShelf: ShelfPage(g, pageArea, pa, hover, dragOver, hits); break;
                    case kStopwatch: StopwatchPage(g, pageArea, pa, hover, hits); break;
                    case kDownloads: DownloadsPage(g, pageArea, v.t, pa, hover, hits); break;
                    case kTimers: TimersPage(g, v.timers, pageArea, pa, hover, hits); break;
                    default: break;
                    }
                    g.Restore(st);
                }
                x += bw;
            }
            g.ResetClip();
            (void)&TabBar; (void)&TabChips; (void)&WeatherPage; (void)&PomodoroPage; (void)&WaterPage; (void)&ConfigPage; // прежние вкладки сверху и убранные модули
            return;
        }

        if (v.mode == Mode::Listening && AuroraIsland()) {
            // «Аврора»: плитка микрофона с градиентом G, «Слушаю», справа — волна из настоящей громкости, столбики с вертикальным G
            const REAL tile = std::min(S(32), h - S(12));
            GTile(g, x0 + S(14), mid - tile * 0.5f, tile, tile * 0.34f, k);
            MicGlyph(g, x0 + S(14) + tile * 0.5f, mid, tile * 0.5f, Rgb(251, 250, 255, k));
            const REAL tx = x0 + S(14) + tile + S(10);
            Text1(g, Tw("Слушаю"), g_fonts.label.get(), RectF(tx, 0, S(90), h), Gray(245, k));
            const int n = 14;
            const REAL right = x1 - S(18), step = S(5.5f), left = right - step * (n - 1);
            const int total = static_cast<int>(v.levels.size());
            LinearGradientBrush vg(PointF(0, mid - S(14)), PointF(0, mid + S(14) + 1), Grad(0, k), Grad(1, k));
            for (int i = 0; i < n; ++i) {
                const float lv = std::sqrt(Clamp01(v.levels[std::max(0, total - n + i)] * 2.5f));
                const REAL a = S(2) + (mid - S(12)) * lv;
                RPen pen(&vg, S(3));
                g.DrawLine(&pen, left + step * i, mid - a, left + step * i, mid + a);
            }
        } else if (v.mode == Mode::Listening) {
            // точка «микрофон» и волна из настоящей громкости микрофона
            const float level = v.levels.back();
            const REAL mr = S(6) * (1.0f + 0.35f * level);
            SolidBrush dot(Grad(0.2f, k));
            g.FillEllipse(&dot, x0 + S(24) - mr, mid - mr, 2 * mr, 2 * mr);
            const REAL left = x0 + S(46), right = x1 - S(22);
            const int n = static_cast<int>(v.levels.size());
            const REAL step = (right - left) / (n - 1);
            for (int i = 0; i < n; ++i) {
                const float lv = std::sqrt(Clamp01(v.levels[i] * 2.5f));
                const float wobble = 0.85f + 0.15f * std::sin(v.t * 9.0f + i * 0.6f);
                const REAL a = S(1.5f) + (mid - S(10)) * lv * wobble;
                RPen pen(Grad(static_cast<float>(i) / (n - 1), k), S(3));
                const REAL x = left + step * i;
                g.DrawLine(&pen, x, mid - a, x, mid + a);
            }
        } else if (v.mode == Mode::Thinking) {
            for (int i = 0; i < 3; ++i) { // три «дышащие» точки
                const float p = 0.5f + 0.5f * std::sin(v.t * 6.0f - i * 0.9f);
                const REAL r = S(3.5f) + S(1.5f) * p;
                SolidBrush dot(Grad(i * 0.5f, k * (0.4f + 0.6f * p)));
                const REAL dx = x0 + S(28) + i * S(15);
                g.FillEllipse(&dot, dx - r, mid - r, 2 * r, 2 * r);
            }
            Text1(g, Tw("Думаю…"), g_fonts.label.get(), RectF(x0 + S(80), 0, x1 - x0 - S(96), h), Gray(190, k * 0.85f));
        } else if (v.mode == Mode::Speaking) {
            // только эквалайзер от «рта» голоса, по центру; текст ответа в островке не показываем (его просьба)
            for (int i = 0; i < 5; ++i) {
                const float lv = Clamp01(v.mouth * (0.7f + 0.3f * std::sin(v.t * 11.0f + i * 1.7f)) + 0.12f);
                const REAL a = S(2) + S(10) * lv;
                RPen pen(Grad(i / 4.0f, k), S(3));
                const REAL x = (x0 + x1) * 0.5f + (i - 2) * S(8);
                g.DrawLine(&pen, x, mid - a, x, mid + a);
            }
        }
    }

    // Высота плашки под текст ответа: от одной до трёх строк
    float SpeakingHeight(const std::wstring& text) {
        if (text.empty()) return S(48);
        g_fonts.Ensure();
        static Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Graphics g(&probe);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        RectF box;
        g.MeasureString(text.c_str(), -1, g_fonts.text.get(), RectF(0, 0, S(460 - 78), S(1000)), nullptr, &box);
        const float line = g_fonts.text->GetHeight(&g);
        return std::clamp(box.Height + S(18), S(48), line * 3 + S(18));
    }

    void SavePng(Surface& s, const std::string& path) {
#ifdef _WIN32
        CLSID png;
        CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}", &png);
        Bitmap bitmap(s.width, s.height, s.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(s.bits));
        bitmap.Save(Text::ToWide(path).c_str(), &png);
#else
        Bitmap bitmap(s.width, s.height, s.width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(s.bits));
        bitmap.Q().save(QString::fromStdString(path));
#endif
    }

    // кадр для настроек: островок в нужном состоянии у верхнего края, обрезан по видимой части
    std::mutex g_previewMutex;
    int g_previewWant = -1, g_previewState = -1, g_previewW = 0, g_previewH = 0;
    std::vector<unsigned char> g_previewPx;
    bool g_previewNew = false;
    void RenderPreview(int state) {
        Surface s;
        s.Resize(static_cast<int>(S(kWinW)), static_cast<int>(S(kWinH)));
        View v;
        v.t = 1.3f;
        GetLocalTime(&v.local);
        for (size_t i = 0; i < v.levels.size(); ++i) v.levels[i] = 0.10f + 0.30f * (0.5f + 0.5f * std::sin(i * 0.45f));
        v.eyes = Opt("notch_eyes");
        v.track = MediaNow::Snapshot();
        if (!v.track.present) { v.track.present = true; v.track.playing = true; v.track.title = Lang::Tr("Пример песни"); v.track.artist = Lang::Tr("Исполнитель"); v.track.position = 74; v.track.duration = 203; }
        v.position = v.track.position;
        const int savedEdge = g_edge, savedPage = g_page;
        const float savedT = g_pageT;
        g_edge = 0; // в примере — всегда у верхнего края
        if (state == 1) { v.mode = Mode::Listening; v.w = S(320); v.h = S(48); }
        else if (state == 2) { g_page = kMusic; g_pageT = 1; v.mode = Mode::Panel; v.w = S(PanelWFor(kMusic)); v.h = S(PanelH()); }
        else { v.mode = Mode::Idle; v.w = S(kIdleW); v.h = S(kIdleH); }
        Draw(s, v, 0, false, nullptr);
        g_edge = savedEdge; g_page = savedPage; g_pageT = savedT;
        // обрезать по непрозрачной части и снять предумножение альфы
        const unsigned char* px = static_cast<const unsigned char*>(s.bits);
        int x0 = s.width, y0 = s.height, x1 = -1, y1 = -1;
        for (int y = 0; y < s.height; ++y)
            for (int x = 0; x < s.width; ++x)
                if (px[(y * s.width + x) * 4 + 3] > 6) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
        std::vector<unsigned char> out;
        int w = 0, h = 0;
        if (x1 >= x0 && y1 >= y0) {
            w = x1 - x0 + 1; h = y1 - y0 + 1;
            out.resize(static_cast<size_t>(w) * h * 4);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    const unsigned char* p = px + ((y + y0) * s.width + x + x0) * 4;
                    unsigned char* q = &out[(static_cast<size_t>(y) * w + x) * 4];
                    const int a = p[3];
                    for (int k = 0; k < 3; ++k) q[k] = static_cast<unsigned char>(a ? std::min(255, p[k] * 255 / a) : 0);
                    q[3] = static_cast<unsigned char>(a);
                }
        }
        std::lock_guard lock(g_previewMutex);
        g_previewPx.swap(out);
        g_previewW = w; g_previewH = h; g_previewState = state; g_previewNew = true;
    }

    void SaveDump(const std::string& folder) {
        Surface s;
        s.Resize(static_cast<int>(S(kWinW)), static_cast<int>(S(kWinH)));
        View v;
        v.t = 1.3f;
        GetLocalTime(&v.local);
        for (size_t i = 0; i < v.levels.size(); ++i) v.levels[i] = 0.08f + 0.25f * (0.5f + 0.5f * std::sin(i * 0.45f));
        v.mouth = 0.6f;
        v.text = Tw("Сейчас в Ташкенте +14 и ясно. Вечером похолодает до +6, зонт не понадобится.");
        v.track = MediaNow::Snapshot();
        if (!v.track.present) { v.track.present = true; v.track.playing = true; v.track.title = "Пример песни"; v.track.artist = "Исполнитель"; v.track.position = 74; v.track.duration = 203; }
        v.position = v.track.position;
        const auto shot = [&](Mode mode, float w, float h, int page, bool drag, int hover, const char* name) {
            const int savedPage = g_page;
            g_page = page;
            g_pageT = 1;
            v.mode = mode; v.w = S(w); v.h = h;
            if (mode == Mode::Panel) { v.w = S(PanelWFor(page)); v.h = S(PanelH()); } // новая раскладка: размер — по блокам
            Draw(s, v, hover, drag, nullptr);
            SavePng(s, folder + Text::ToUtf8(Os::kSepStr) + "notch_" + name + ".png");
            g_page = savedPage;
        };
        shot(Mode::Idle, kIdleW, S(kIdleH), 0, false, 0, "idle");
        v.eyes = true; v.lookX = 0.6f;
        shot(Mode::Idle, kIdleW, S(kIdleH), 0, false, 0, "idle_eyes");
        v.nearK = 1;
        shot(Mode::Idle, kIdleW, S(kIdleH), 0, false, 0, "idle_eyes_happy");
        v.nearK = 0; v.lookX = -0.8f; v.lookY = 0.6f;
        shot(Mode::Idle, kIdleW, S(kIdleH), 0, false, 0, "idle_eyes_look");
        g_edge = 2;
        shot(Mode::Idle, kSideIdleW, S(kSideIdleH), 0, false, 0, "idle_side");
        shot(Mode::Panel, kPanelW, S(kPanelH), kMusic, false, 0, "music_side");
        g_edge = 0;
        v.eyes = false; v.lookX = v.lookY = 0;
        v.wave = true;
        shot(Mode::Idle, kIdleW + kWaveW, S(kIdleH), 0, false, 0, "idle_wave");
        v.wave = false;
        shot(Mode::Listening, 320, S(48), 0, false, 0, "listening");
        shot(Mode::Thinking, 236, S(48), 0, false, 0, "thinking");
        shot(Mode::Speaking, 460, SpeakingHeight(v.text), 0, false, 0, "speaking");
        const Toast savedToast = g_toast;
        g_toast = { L"Русский", L"RU", kIconLayout, 0 };
        shot(Mode::Toast, ToastWidth(g_toast) / S(1), S(48), 0, false, 0, "toast_layout");
        g_toast = { L"AirPods Pro", L"", kIconHeadphones, 0, Tw("подключено по Bluetooth") + L"  \u00B7  " + Tw("звук здесь") + L"  \u00B7  Spotify", true };
        shot(Mode::Toast, ToastWidth(g_toast) / S(1), S(60), 0, false, 0, "toast_device");
        g_toast = { L"Динамики (Realtek Audio)", L"", kIconSpeaker, 0, Tw("звук теперь здесь"), false };
        shot(Mode::Toast, ToastWidth(g_toast) / S(1), S(60), 0, false, 0, "toast_speakers");
        g_toast = savedToast;
        shot(Mode::Panel, kPanelW, S(kPanelH), kMusic, false, kPlay, "music");
        { const float savedT = g_tabsT; g_tabsT = 1; shot(Mode::Panel, kPanelW, S(PanelH()), kMusic, false, 0, "music_tabs"); g_tabsT = savedT; }
        {
            std::lock_guard lock(g_lyrics.mutex);
            g_lyrics.state = 2;
            g_lyrics.lines = { { 0, L"Первая строчка песни" }, { 4, L"Вторая строчка" }, { 8, L"Сейчас звучит вот эта строчка" }, { 1e6, L"А потом будет эта" }, { 2e6, L"И ещё одна" } };
        }
        const bool savedOpen = g_lyricsOpen, savedOpt = g_optLyrics;
        g_lyricsOpen = g_optLyrics = true;
        { std::lock_guard lock(g_lyrics.mutex); g_lyricScroll = static_cast<float>(LyricIndex(v.position)) - 0.35f; } // посередине перехода
        g_lyrT = 1;
        const double savedPos = v.position;
        v.position = 9.2; // середина строки «Сейчас звучит…» — видно край подсветки по буквам
        { std::lock_guard lock(g_lyrics.mutex); g_lyricScroll = 2.0f; }
        shot(Mode::Panel, kPanelW, S(kPanelH), kMusic, false, 0, "music_lyrics_karaoke");
        v.position = savedPos;
        { std::lock_guard lock(g_lyrics.mutex); g_lyricScroll = static_cast<float>(LyricIndex(v.position)) - 0.35f; }
        shot(Mode::Panel, kPanelW, S(kPanelH), kMusic, false, 0, "music_lyrics");
        g_lyrT = 0;
        g_idleLyrT = 1;
        v.eyes = true;
        shot(Mode::Idle, 320, S(kIdleH), 0, false, 0, "idle_lyrics");
        v.eyes = false;
        v.cover = false; v.wave = true; v.bandsLive = true; v.bands[0] = 0.95f; v.bands[1] = 0.7f; v.bands[2] = 0.45f; v.bands[3] = 0.25f; v.devShown = true; v.dev = { L"Наушники", AudioDevices::Kind::Headphones, true, 72 };
        shot(Mode::Idle, 320 + kWaveW + kDevW, S(kIdleH), 0, false, 0, "idle_music_a");
        v.dev.battery = 34; shot(Mode::Idle, 320 + kWaveW + kDevW, S(kIdleH), 0, false, 0, "idle_music_a_mid");
        v.dev.battery = 12; shot(Mode::Idle, 320 + kWaveW + kDevW, S(kIdleH), 0, false, 0, "idle_music_a_low");
        v.cover = v.wave = v.devShown = v.bandsLive = false;
        g_idleLyrT = 0;
        g_lyricsOpen = savedOpen;
        g_optLyrics = savedOpt;
        {
            std::lock_guard lock(g_lyrics.mutex);
            g_lyrics.key.clear();
            g_lyrics.state = 0;
            g_lyrics.lines.clear();
        }
        std::vector<ShelfItem> saved;
        saved.swap(g_shelf);
        shot(Mode::Panel, kPanelW, S(kPanelH), kShelf, false, 0, "shelf_empty");
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        AddToShelf(exe);
        AddToShelf(Text::ToWide(folder) + Os::kSepStr + L"notch_music.png");
        AddToShelf(Text::ToWide(folder));
        for (auto& it : g_shelf) it.thumb = LoadThumb(it.path, static_cast<int>(S(48)));
        shot(Mode::Panel, kPanelW, S(kPanelH), kShelf, false, kItem + 1, "shelf_files");
        g_shelf.swap(saved);
        v.weather = Weather::Snapshot();
        shot(Mode::Panel, kPanelW, S(kPanelH), kWeather, false, 0, "weather");
        v.timers = Skills::Countdowns();
        if (v.timers.empty()) v.timers = { { "выключить чайник", NowMs() + 252000, 600000 }, { "", NowMs() + 1500000, 1800000 } };
        { const auto savedTimers = v.timers; const bool savedOn = g_pageOn[kTimers]; g_pageOn[kTimers] = true;
          v.timers = { { "паста", NowMs() + 18 * 60000 + 42000, 58 * 60000, 1, 0, false }, { "", NowMs() + 3600000, 3600000, 2, 0, false } };
          shot(Mode::Panel, kPanelW, S(kPanelH), kTimers, false, 0, "timers");
          v.timers = savedTimers; g_pageOn[kTimers] = savedOn; }
        const Stopwatch savedSw = g_sw;
        g_sw.running = false; g_sw.total = 83400; g_sw.laps = { 41300, 83400 };
        shot(Mode::Panel, kPanelW, S(kPanelH), kStopwatch, false, kSwStart, "stopwatch");
        g_sw = savedSw;
        const Pomodoro savedPomo = g_pomo;
        g_pomo.session = 2; g_pomo.left = 14 * 60000 + 12000;
        shot(Mode::Panel, kPanelW, S(kPanelH), kPomodoro, false, 0, "pomodoro");
        g_pomo = savedPomo;
        const Water savedWater = g_water;
        g_water.ml = 750; g_water.cups = 3;
        shot(Mode::Panel, kPanelW, S(kPanelH), kWater, false, 0, "water");
        g_water = savedWater;
        shot(Mode::Panel, kPanelW, S(kPanelH), kConfig, false, 0, "config");
        { // загрузки — пример для снимков (только DevProbe)
            const DlState savedDl = g_dl;
            Downloads::Item it;
            it.id = 1; it.name = L"ZAVIRIA-Setup.exe"; it.bytes = 22800000; it.total = 35600000; it.speed = 4300000;
            g_dl.item = it; g_dl.more = 0;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, 0, "download_progress");
            g_dl.item.total = 0;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, 0, "download_unknown");
            g_dl.item.done = true; g_dl.item.bytes = 35600000; g_dl.item.speed = 0;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, kDlOpen, "download_done");
            g_dl.verdict = FileGuard::Verdict::Checking;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, 0, "download_checking");
            g_dl.verdict = FileGuard::Verdict::Clean;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, kDlDelete, "download_clean");
            g_dl.confirm = g_dl.item.path = L"C:\\probe\\ZAVIRIA-Setup.exe"; g_dl.confirmUntil = GetTickCount64() + 60000;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, kDlDelete, "download_confirm");
            g_dl.verdict = FileGuard::Verdict::Threat; g_dl.confirm.clear();
            shot(Mode::Download, kDlW, S(kDlH), 0, false, 0, "download_threat");
            g_dl.gone = true;
            shot(Mode::Download, kDlW, S(kDlH), 0, false, 0, "download_threat_gone");
            g_dl.verdict = FileGuard::Verdict::None; g_dl.gone = false;
            g_dl.active = { it };
            g_dl.active[0].name = L"фото-с-моря.zip"; g_dl.active[0].bytes = 128000000; g_dl.active[0].total = 0; g_dl.active[0].id = 2;
            g_dl.latest = Downloads::Latest();
            if (g_dl.latest.empty()) {
                FILETIME ft{};
                GetSystemTimeAsFileTime(&ft);
                const uint64_t t0 = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
                g_dl.latest = { { L"ZAVIRIA-Setup.exe", L"", 35600000, t0 }, { L"отчёт.pdf", L"", 2400000, t0 - 36000000000ull }, { L"обои.png", L"", 5100000, t0 - 900000000000ull } };
            }
            g_page = kDownloads;
            shot(Mode::Panel, kPanelW, S(PanelH()), kDownloads, false, kDlRow + 1, "downloads");
            g_dl.active.clear();
            g_dl.latest.clear();
            shot(Mode::Panel, kPanelW, S(PanelH()), kDownloads, false, 0, "downloads_empty");
            g_page = kMusic;
            g_dl = savedDl;
        }
    }

    // ---------------------------------------------------------------- окно и цикл
    std::atomic<bool> g_optionsDirty{ true };
}
void Notch::MouseMode(bool on) { g_mouseMode = on; g_mouseModeDirty = true; }
void Notch::Reload() { g_optionsDirty = true; } // настройки поменялись — островок перечитает их в следующем кадре
namespace {

    void Activate(int id) {
        if (id == kVoice) { Brain::ToggleListening(); return; } // как кнопка «говорить»: перебить или слушать
        if (id >= kPrev && id <= kNext) {
            MediaNow::Control(id == kPrev ? MediaNow::Action::Previous : id == kPlay ? MediaNow::Action::PlayPause : MediaNow::Action::Next);
            return;
        }
        if (id == kArrowL || id == kArrowR) { Turn(id == kArrowL ? -1 : 1); return; }
        if (id >= kTab && id < kTab + kPageCount) { SetPage(id - kTab); return; }
        if (id == kGear) { IslandSettings::Open(); return; } // все настройки островка — в отдельном окне
        if (id == kLike || id == kDislike) {
            const MediaNow::Track t = MediaNow::Snapshot();
            if (!t.present || t.title.empty()) return;
            const char now = g_votes.Toggle(SongKey(t), id == kLike ? 'L' : 'D');
            if (now == 'L') Flash("Добавила в любимые");
            else if (now == 'D') { Flash("Больше не попадётся — пропускаю"); MediaNow::Control(MediaNow::Action::Next); }
            else Flash("Оценку сняла");
            return;
        }
        if (id == kLyrFull) { g_lyrFull = !g_lyrFull; g_lyrFullTouch = 0; return; }
        if (id >= kLyrLine0 && id < kLyrLineEnd) { // перемотка на строку из полного текста
            double at = -1;
            {
                std::lock_guard lock(g_lyrics.mutex);
                const size_t i = static_cast<size_t>(id - kLyrLine0);
                if (g_lyrics.state == 2 && i < g_lyrics.lines.size()) at = g_lyrics.lines[i].at;
            }
            if (at >= 0) { MediaNow::SeekTo(std::max(0.0, at - 0.05)); g_lyrFullTouch = 0; }
            return;
        }
        if (id == kLyrPaste) { // слова из буфера — для этой песни навсегда
            const MediaNow::Track t = MediaNow::Snapshot();
            if (!t.present || t.title.empty()) return;
            Lyrics::Result r = Lyrics::SaveManual(t.title, t.artist, Pc::Clipboard());
            if (r.lines.empty()) { Flash("Скопируй слова песни и нажми ещё раз"); return; }
            std::lock_guard lock(g_lyrics.mutex);
            if (g_lyrics.key != t.title + "|" + t.artist) return;
            TakeLyrics(std::move(r), t.duration);
            return;
        }
        if (id == kLyrics) {
            if (!g_optLyrics) { // включаем по нажатию: сама попросила
                Config::SetValue("overlay", "notch_lyrics", "1");
                g_optLyrics = true;
                g_lyricsOpen = true;
                Flash("Слова песен ищутся на lrclib.net, NetEase, Genius и lyrics.ovh, песня сверяется с Deezer, iTunes и MusicBrainz");
            } else g_lyricsOpen = !(g_lyricsOpen && g_page == kMusic);
            SetPage(kMusic);
            return;
        }
        if (id == kDlOpen || id == kDlFolder) {
            const std::wstring path = g_dl.item.path;
            if (id == kDlOpen) ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            else ShowInFolder(path);
            g_dl.item.doneAt = 1; // всплывашку закрываем: дело сделано
            return;
        }
        if (id == kDlDelete) {
            if (!g_dl.ArmDelete(g_dl.item.path)) return; // первое нажатие: кнопка спрашивает «Точно удалить?»
            DeleteDownload(g_dl.item.path);
            g_dl.item.doneAt = 1;
            return;
        }
        if (id >= kDlRowDelete && id < kDlRowDelete + 5) {
            const size_t n = id - kDlRowDelete;
            std::vector<std::wstring> paths; // тот же порядок, что в DownloadsPage
            for (const auto& i : g_dl.active) if (!i.done && paths.size() < 5) paths.push_back(i.path);
            const size_t live = paths.size();
            for (const auto& r : g_dl.latest) if (paths.size() < 5) paths.push_back(r.path);
            if (n < live || n >= paths.size()) return; // недокачанное не удаляем
            if (g_dl.ArmDelete(paths[n])) DeleteDownload(paths[n]);
            return;
        }
        if ((id >= kDlRow && id < kDlRow + 5) || (id >= kDlRowFolder && id < kDlRowFolder + 5)) {
            const bool folder = id >= kDlRowFolder;
            const size_t n = id - (folder ? kDlRowFolder : kDlRow);
            std::vector<std::wstring> paths; // тот же порядок, что в DownloadsPage
            bool live = false;
            for (const auto& i : g_dl.active) if (!i.done && paths.size() < 5) { paths.push_back(i.path); if (paths.size() == n + 1) live = true; }
            for (const auto& r : g_dl.latest) if (paths.size() < 5) paths.push_back(r.path);
            if (n >= paths.size()) return;
            if (!folder && FileGuard::State(paths[n]) == FileGuard::Verdict::Threat) { Flash("Опасный файл"); return; }
            if (folder || live) ShowInFolder(paths[n]); // недокачанный файл не открываем — показываем в папке
            else ShellExecuteW(nullptr, L"open", paths[n].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        if (id >= kChip && id < kChip + static_cast<int>(std::size(kChips))) {
            const Chip& c = kChips[id - kChip];
            Config::SetValue("overlay", c.key, Opt(c.key, c.def) ? "0" : "1");
            g_optionsDirty = true;
            return;
        }
        if (id == kSwStart) {
            if (g_sw.running) { g_sw.total = g_sw.Elapsed(); g_sw.running = false; }
            else { g_sw.since = GetTickCount64(); g_sw.running = true; }
            return;
        }
        if (id == kSwLap) { if (g_sw.Elapsed()) g_sw.laps.push_back(g_sw.Elapsed()); return; }
        if (id == kSwReset) { g_sw = {}; return; }
        if (id == kPomoStart) { g_pomo.Toggle(); return; }
        if ((id >= kPomoMin && id < kPomoMin + 3) || id == kPomoMinus || id == kPomoPlus) { // длина фокуса
            const int cur = Pomodoro::FocusMinutes();
            const int next = id == kPomoMinus ? cur - 5 : id == kPomoPlus ? cur + 5 : (id == kPomoMin ? 15 : id == kPomoMin + 1 ? 30 : 60);
            Config::SetValue("overlay", "pomo_min", std::to_string(std::clamp(next, 5, 180)));
            g_pomo.Reset();
            return;
        }
        if (id == kPomoReset) { g_pomo.Reset(); return; }
        if (id == kDrink) { g_water.Drink(250); return; }
        if (id == kUndo) { g_water.Drink(-250); return; }
        if (id == kBell) { g_water.bell = !g_water.bell; Config::SetValue("overlay", "water_bell", g_water.bell ? "1" : "0"); return; }
        if (id == kClear) { g_shelf.clear(); SaveShelf(); return; }
        if (id >= kTimerX && id < kTimerX + 3) { // «Стоп»
            const auto list = Skills::Countdowns();
            const size_t i = id - kTimerX;
            if (i < list.size()) { Skills::CancelCountdown(list[i].id); Flash("Таймер выключен"); }
            return;
        }
        if (id == kTimerAdd || id == kTimerPause) { // «+ 1 мин» и «Пауза»/«Дальше» — у первого таймера
            const auto list = Skills::Countdowns();
            if (list.empty()) return;
            if (id == kTimerAdd) Skills::ExtendCountdown(list[0].id, 60000);
            else Skills::PauseCountdown(list[0].id, !list[0].paused);
            return;
        }
        if (id >= kRemove && id < kRemove + kShelfMax) {
            const size_t i = id - kRemove;
            if (i < g_shelf.size()) { g_shelf.erase(g_shelf.begin() + i); SaveShelf(); }
            return;
        }
        if (id >= kItem && id < kItem + kShelfMax) {
            const size_t i = id - kItem;
            if (i < g_shelf.size()) ShellExecuteW(nullptr, L"open", g_shelf[i].path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    }

#ifdef _WIN32
    void CopyItem(size_t i) {
        if (i >= g_shelf.size()) return;
        if (IDataObject* data = FileData(g_shelf[i].path)) {
            if (SUCCEEDED(OleSetClipboard(data))) { OleFlushClipboard(); Flash("Скопировано — вставь куда нужно"); }
            data->Release();
        }
    }

    void DragOut(size_t i) { // тащим файл с полки в проводник, мессенджер, браузер…
        if (i >= g_shelf.size()) return;
        const std::wstring path = g_shelf[i].path;
        IDataObject* data = FileData(path);
        if (!data) return;
        DWORD effect = DROPEFFECT_NONE;
        SHDoDragDrop(nullptr, data, nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
        data->Release();
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { // файл перенесли — с полки убираем
            std::erase_if(g_shelf, [&](const ShelfItem& it) { return it.path == path; });
            SaveShelf();
        }
    }
#else
    void CopyItem(size_t i) {
        if (i >= g_shelf.size()) return;
        ShimCopyFiles({ g_shelf[i].path });
        Flash("Скопировано — вставь куда нужно");
    }

    HWND g_hwnd = nullptr;
    void DragOut(size_t i) { // тащим файл с полки в Dolphin, мессенджер, браузер…
        if (i >= g_shelf.size()) return;
        const std::wstring path = g_shelf[i].path;
        if (ShimDragFiles(g_hwnd, path)) { // файл перенесли — с полки убираем
            std::erase_if(g_shelf, [&](const ShelfItem& it) { return it.path == path; });
            SaveShelf();
        }
    }
#endif

    LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        const float x = static_cast<float>(static_cast<short>(LOWORD(lParam))), y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE; // фокус остаётся у игры или браузера
        case WM_SETCURSOR: {
            POINT at{};
            GetCursorPos(&at);
            ScreenToClient(hwnd, &at);
            SetCursor(LoadCursorW(nullptr, HitAt(static_cast<float>(at.x), static_cast<float>(at.y)) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            g_pressed = HitAt(x, y);
            if (g_pressed == kVolume) SetVolumeAt(static_cast<REAL>(y) - g_offY);
            g_pressAt = { static_cast<int>(x), static_cast<int>(y) };
            SetCapture(hwnd);
            return 0;
        case WM_MOUSEMOVE:
            if (g_pressed == kVolume && (wParam & MK_LBUTTON)) { SetVolumeAt(static_cast<REAL>(y) - g_offY); return 0; }
            if (g_pressed >= kItem && g_pressed < kItem + kShelfMax && (wParam & MK_LBUTTON)) {
                const int dx = std::abs(static_cast<int>(x) - g_pressAt.x), dy = std::abs(static_cast<int>(y) - g_pressAt.y);
                if (dx > GetSystemMetrics(SM_CXDRAG) || dy > GetSystemMetrics(SM_CYDRAG)) {
                    const size_t i = g_pressed - kItem;
                    g_pressed = kNone;
                    ReleaseCapture();
                    DragOut(i);
                }
            }
            return 0;
        case WM_LBUTTONUP: {
            ReleaseCapture();
            const int id = HitAt(x, y);
            if (g_pressed == kVolume) { SetVolumeAt(static_cast<REAL>(y) - g_offY); g_volumeAt = 0; }
            else if (id == kSeek && g_pressed == kSeek && g_seekX1 > g_seekX0 && g_seekDur > 1)
                MediaNow::SeekTo(g_seekDur * std::clamp((static_cast<REAL>(x) - g_seekX0) / (g_seekX1 - g_seekX0), 0.0f, 1.0f));
            else if (id != kNone && id == g_pressed) Activate(id);
            g_pressed = kNone;
            return 0;
        }
        case WM_RBUTTONUP: {
            const int id = HitAt(x, y);
            if (id >= kItem && id < kItem + kShelfMax) CopyItem(id - kItem);
            return 0;
        }
        case WM_MOUSEWHEEL: { // одна вкладка за щелчок колеса; тачпад шлёт много мелких — копим и не чаще раза в 0,22 с
            static int s_acc = 0;
            static ULONGLONG s_last = 0;
            const ULONGLONG now = GetTickCount64();
            if (g_lyrFull && g_lyricsOpen && g_page == kMusic) { // открыт весь текст — колесо листает строки, а не вкладки
                static int s_lyrAcc = 0;
                if (now - g_lyrFullTouch > 4000) g_lyrFullOff = g_lyrFullShown;
                s_lyrAcc += GET_WHEEL_DELTA_WPARAM(wParam);
                const int lines = s_lyrAcc / (WHEEL_DELTA / 2);
                s_lyrAcc -= lines * (WHEEL_DELTA / 2);
                int count;
                { std::lock_guard lock(g_lyrics.mutex); count = static_cast<int>(g_lyrics.lines.size()); }
                g_lyrFullOff = std::clamp(g_lyrFullOff - lines * 0.5f, 0.0f, static_cast<float>(std::max(0, count - 1)));
                g_lyrFullTouch = now;
                return 0;
            }
            s_acc += GET_WHEEL_DELTA_WPARAM(wParam);
            if (std::abs(s_acc) >= WHEEL_DELTA / 2 && now - s_last > 220) { Turn(s_acc > 0 ? -1 : 1); s_last = now; s_acc = 0; }
            if (now - s_last > 600) s_acc = std::clamp(s_acc, -WHEEL_DELTA, WHEEL_DELTA);
            return 0;
        }
#ifndef _WIN32 // перетаскивание файлов (в Windows — DropTarget)
        case WM_ZDRAGENTER: {
            const bool ok = g_pageOn[kShelf] && !ShimDroppedFiles(hwnd).empty();
            g_dragOver = ok;
            if (ok) SetPage(kShelf);
            return 0;
        }
        case WM_ZDRAGLEAVE: g_dragOver = false; return 0;
        case WM_ZDROP: {
            const bool ok = g_dragOver.exchange(false);
            const auto dropped = ShimDroppedFiles(hwnd);
            if (ok && !dropped.empty()) std::thread(DeleteForever, dropped).detach();
            return 0;
        }
        case WM_MOUSELEAVE: return 0;
#endif
        default: return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

#ifdef _WIN32
    bool FullscreenApp() { // игра или видео на весь экран — островок не мешает
        QUERY_USER_NOTIFICATION_STATE st{};
        if (FAILED(SHQueryUserNotificationState(&st))) return false;
        if (st == QUNS_RUNNING_D3D_FULL_SCREEN || st == QUNS_PRESENTATION_MODE) return true;
        if (st != QUNS_BUSY) return false;
        // QUNS_BUSY Windows отдаёт и на рабочем столе (окно рабочего стола — на весь экран, особенно с живыми обоями),
        // поэтому проверяем само окно впереди
        const HWND fg = GetForegroundWindow();
        if (!fg) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId()) return false;
        wchar_t cls[64] = {};
        GetClassNameW(fg, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd")) return false;
        RECT r{};
        MONITORINFO mi{ sizeof(mi) };
        if (!GetWindowRect(fg, &r) || !GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi)) return false;
        return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
    }

    // Раскладка активного окна: «Русский», «RU»
    LANGID CurrentLayout() {
        const HWND fg = GetForegroundWindow();
        return LOWORD(reinterpret_cast<UINT_PTR>(GetKeyboardLayout(GetWindowThreadProcessId(fg, nullptr))));
    }
    std::wstring LayoutIso(LANGID lang) {
        wchar_t loc[LOCALE_NAME_MAX_LENGTH] = {}, iso[16] = {};
        if (!LCIDToLocaleName(MAKELCID(lang, SORT_DEFAULT), loc, LOCALE_NAME_MAX_LENGTH, 0)) return {};
        GetLocaleInfoEx(loc, LOCALE_SISO639LANGNAME, iso, 16);
        CharUpperBuffW(iso, static_cast<DWORD>(wcslen(iso)));
        return iso;
    }
    // Перекрыт ли маленький островок окном впереди (своё окно, рабочий стол и панель задач — не в счёт)
    bool Covered(int winX, int winY, int winW, int winH) {
        const HWND fg = GetForegroundWindow();
        if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId()) return false;
        wchar_t cls[64] = {};
        GetClassNameW(fg, cls, 64);
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd")) return false;
        RECT r{};
        if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) && !GetWindowRect(fg, &r)) return false;
        const int along = static_cast<int>(Side() ? S(kSideIdleH) : S(kIdleW)), depth = static_cast<int>((Side() ? S(kSideIdleW) : S(kIdleH)) + Gap());
        RECT isl{};
        if (!Side()) {
            const int cx = winX + winW / 2;
            isl = { cx - along / 2, g_edge == 0 ? winY - static_cast<int>(Gap()) : winY + winH - depth + static_cast<int>(Gap()), cx + along / 2, 0 };
            isl.bottom = isl.top + depth;
        } else {
            const int cy = winY + winH / 2;
            isl = { g_edge == 2 ? winX - static_cast<int>(Gap()) : winX + winW - depth + static_cast<int>(Gap()), cy - along / 2, 0, cy + along / 2 };
            isl.right = isl.left + depth;
        }
        RECT out{};
        return IntersectRect(&out, &r, &isl) != FALSE;
    }

#else
    bool FullscreenApp() { return false; } // Wayland не показывает чужие окна
    // Раскладка KDE (org.kde.keyboard): номер текущей + 1 и короткое имя («us» → «EN», «ru» → «RU»)
    LANGID CurrentLayout() {
        const QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.kde.keyboard"), QStringLiteral("/Layouts"), QStringLiteral("org.kde.KeyboardLayouts"), QStringLiteral("getLayout"));
        const QDBusReply<uint> r = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
        return r.isValid() ? static_cast<LANGID>(r.value() + 1) : 0;
    }
    std::wstring LayoutIso(LANGID lang) {
        const QDBusMessage call = QDBusMessage::createMethodCall(QStringLiteral("org.kde.keyboard"), QStringLiteral("/Layouts"), QStringLiteral("org.kde.KeyboardLayouts"), QStringLiteral("getLayoutsList"));
        const QDBusMessage r = QDBusConnection::sessionBus().call(call, QDBus::Block, 300);
        if (r.type() != QDBusMessage::ReplyMessage || r.arguments().isEmpty()) return {};
        const QDBusArgument arg = r.arguments().at(0).value<QDBusArgument>();
        QString shortName;
        int index = 0;
        arg.beginArray();
        while (!arg.atEnd()) {
            QString code, variant, name;
            arg.beginStructure();
            arg >> code >> variant >> name;
            arg.endStructure();
            if (++index == lang) shortName = code;
        }
        arg.endArray();
        if (shortName.isEmpty()) return {};
        if (shortName == QLatin1String("us") || shortName == QLatin1String("gb")) return L"EN";
        if (shortName == QLatin1String("ua")) return L"UK";
        return shortName.toUpper().toStdWString();
    }
    bool Covered(int, int, int, int) { return false; }
#endif

    void Loop() {
#ifdef _WIN32
        OleInitialize(nullptr); // перетаскивание файлов и буфер обмена
        ULONG_PTR token = 0;
        GdiplusStartupInput input;
        GdiplusStartup(&token, &input, nullptr);
#endif
        WNDCLASSW wc{};
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"ZaviriaNotch";
        RegisterClassW(&wc);
        Surface s;
        // WS_EX_TOOLWINDOW — нет в панели задач и Alt-Tab; NOACTIVATE — не забирает фокус;
        // TRANSPARENT (в покое) — мышь проходит насквозь даже через саму полоску.
        s.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
            L"ZaviriaNotch", L"ZAVIRIA: островок Ани", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
#ifndef _WIN32
        SetWindowLongPtrW(s.hwnd, GWL_EXSTYLE, GetWindowLongPtrW(s.hwnd, GWL_EXSTYLE) & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
#endif
#ifdef _WIN32
        RegisterDragDrop(s.hwnd, &g_drop);
#else
        g_hwnd = s.hwnd;
#endif
        LoadShelf();
        g_water.Load();
        Downloads::Start();
        AudioDevices::Start();

        Spring sw, sh;
        sw.x = sw.to = S(kIdleW);
        bool shown = false, clickable = false, enabled = true, idleBar = true, fullscreen = false, panel = false;
        bool optLayout = true, optDevices = true, optPower = true, optWave = true, optEyes = true, optIdleLyrics = true;
        ULONGLONG lastBusy2 = 0, coveredAt = 0;
        bool covered = false;
        ULONGLONG lastOptions = 0, lastTopmost = 0, lastBusy = 0, lastText = 0, lastWant = 0, topSince = 0, lmbSince = 0, lastTrack = 0;
        ULONGLONG lastLayoutCheck = 0, lastPower = 0, posAt = 0, lastWeather = 0, lastDl = 0, dlHoverAt = 0, dlShownAt = 0;
        uint64_t dlShownId = 0, dlClosedId = 0;
        struct { uint64_t id = 0, prevBytes = 0; ULONGLONG prevAt = 0, doneAt = 0; double speed = 0; std::wstring name, path; } model; // скачивание модели в самой ZAVIRIA
        float pressY = 0; // где зажали кнопку мыши: файл к чёлке «тащат» только снизу
        double lastPos = -1;
        LANGID layout = 0;
        int acLine = -1;
        ULONGLONG last = GetTickCount64();
        const ULONGLONG start = last;
        // время кадра — по точному таймеру: у GetTickCount шаг ~16 мс, кадры выходили то короче, то длиннее (рывки)
        LARGE_INTEGER qpcFreq{}, qpcStart{}, qpcLast{};
        QueryPerformanceFrequency(&qpcFreq);
        QueryPerformanceCounter(&qpcStart);
        qpcLast = qpcStart;
        View v;
        Mode held = Mode::Idle, visual = Mode::Idle;
        float speakH = S(48);

        while (g_app.running) {
            Watchdog::Beat("островок");
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            {
                std::lock_guard lock(g_dumpMutex);
                if (!g_dumpFolder.empty()) { SaveDump(g_dumpFolder); g_dumpFolder.clear(); }
            }
            {
                int want = -1;
                { std::lock_guard lock(g_previewMutex); want = g_previewWant; g_previewWant = -1; }
                if (want >= 0) RenderPreview(want);
            }
            const ULONGLONG now = GetTickCount64();
            if (now - lastOptions > 1000 || g_optionsDirty.exchange(false)) {
                enabled = !EcoMode::Active() && Opt("notch") && Opt("all"); // [overlay] all — общий выключатель раздела «Оверлей»
                idleBar = Opt("notch_idle");
                { // размер ползунком: 70…150 %, 100 % — как задумано (старая «крупнее» = 115 %)
                    const int pct = std::clamp(std::atoi(Config::Value("overlay", "notch_scale", Opt("notch_size", "0") ? "115" : "100").c_str()), 70, 150);
                    g_scale = 1.1f * pct / 100.0f;
                }
                static const char* kKeys[kPageCount] = { "notch_music", "notch_shelf", "notch_weather", "notch_timers", "notch_stopwatch", "notch_pomodoro", "notch_water", "notch_downloads" };
                for (int i = 0; i < kPageCount; ++i) g_pageOn[i] = Opt(kKeys[i]);
                g_pageOn[kWater] = false; // «Вода» убрана по просьбе владелицы
                // новый островок (его выбор): в доке только музыка, загрузки, удаление и секундомер
                g_pageOn[kWeather] = g_pageOn[kTimers] = g_pageOn[kPomodoro] = false;
                if (Config::Value("overlay", "notch_blocks_v3", "").empty()) { // 03.12 его макет: громкость слева, медиа по центру, вкладки справа
                    Config::SetValue("overlay", "notch_blocks", "volume,media,lyrics,dock");
                    Config::SetValue("overlay", "notch_blocks_v3", "1");
                }
                ParseOrder(Config::Value("overlay", "notch_blocks", "volume,media,lyrics,dock"));
                if (g_page < kPageCount && !g_pageOn[g_page]) g_page = StepPage(g_page, 1);
                optLayout = Opt("notch_layout");
                optDevices = Opt("notch_devices", "1");
                optPower = Opt("notch_power");
                optWave = false; // волну в островке убрали совсем (его просьба 03.12)
                optEyes = Opt("notch_eyes");
                optIdleLyrics = Opt("notch_idle_lyrics", "1");
                g_lyrOffset = std::clamp(std::atoi(Config::Value("overlay", "lyric_offset", "0").c_str()), -3000, 3000) / 1000.0;
                g_optLyrics = Opt("notch_lyrics", "1");
                g_edge = std::clamp(std::atoi(Config::Value("overlay", "notch_edge", "0").c_str()), 0, 3);
                g_float = Opt("notch_float", "0");
                g_autoHide = std::clamp(std::atoi(Config::Value("overlay", "notch_autohide", "0").c_str()), 0, 2);
                g_hideSec = std::clamp(std::atoi(Config::Value("overlay", "notch_hide_sec", "5").c_str()), 2, 120);
                g_eyeShape = std::clamp(std::atoi(Config::Value("overlay", "notch_eye_shape", "0").c_str()), 0, 6);
                g_along = std::clamp(std::atoi(Config::Value("overlay", "notch_along", "500").c_str()) / 1000.0f, 0.0f, 1.0f);
                fullscreen = FullscreenApp() && !g_mouseMode;
                lastOptions = now;
            }
            LARGE_INTEGER qpcNow{};
            QueryPerformanceCounter(&qpcNow);
            float dt = std::min(static_cast<float>(static_cast<double>(qpcNow.QuadPart - qpcLast.QuadPart) / qpcFreq.QuadPart), 0.05f);
            qpcLast = qpcNow;
            last = now;
            g_pomo.Tick();
            UpdateCover();
            if (g_panelOpen) PollVolume(g_pressed == kVolume);
            g_water.Tick();

            // всплывашки: устройство звука, раскладка и зарядка
            for (AudioDevices::Event de; AudioDevices::Poll(de);) if (enabled && optDevices && !fullscreen) DeviceToast(de);
            if (!optLayout && !g_layIso.empty()) { g_layIso.clear(); layout = 0; }
            if (enabled && optLayout && now - lastLayoutCheck > 120) {
                const LANGID cur = CurrentLayout();
                if (cur && cur != layout) {
                    g_layIso = LayoutIso(cur);
                    if (layout) g_layChangedAt = now; // первая проверка после запуска — без вспышки
                }
                if (cur) layout = cur;
                lastLayoutCheck = now;
            }
            if (enabled && optPower && now - lastPower > 2000) {
                SYSTEM_POWER_STATUS ps{};
                if (GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128 && ps.ACLineStatus != 255) {
                    if (acLine != -1 && ps.ACLineStatus != acLine) {
                        wchar_t b[96];
                        swprintf(b, 96, L"%ls · %d%%", Tw(ps.ACLineStatus ? "Зарядка подключена" : "Зарядка отключена").c_str(), ps.BatteryLifePercent);
                        ShowToast(b, kIconPower, L"", 2200);
                    }
                    acLine = ps.ACLineStatus;
                }
                lastPower = now;
            }

            // загрузки: что качается сейчас (папка «Загрузки» и модели самой ZAVIRIA — у них размер известен)
            if (now - lastDl > 200) {
                const bool dlOn = g_pageOn[kDownloads];
                g_dl.active = dlOn ? Downloads::Active() : std::vector<Downloads::Item>{};
                if (dlOn) {
                    const ModelStore::Progress mp = ModelStore::Now();
                    if (mp.running && mp.index >= 0 && mp.total) {
                        if (!model.id) { model = {}; model.id = 0x8000000000000000ull + now; }
                        model.name = Text::ToWide(ModelStore::Get(mp.index).name);
                        model.path = Text::ToWide(ModelStore::Path(mp.index));
                        if (model.prevAt && mp.done > model.prevBytes && now > model.prevAt)
                            model.speed = model.speed * 0.6 + 0.4 * (mp.done - model.prevBytes) * 1000.0 / (now - model.prevAt);
                        model.prevBytes = mp.done;
                        model.prevAt = now;
                        Downloads::Item it;
                        it.id = model.id; it.name = model.name; it.path = model.path; it.bytes = mp.done; it.total = mp.total; it.speed = model.speed;
                        g_dl.active.insert(g_dl.active.begin(), it);
                    } else if (model.id) { // закончилась: файл на месте — «Готово», нет — отменили
                        if (!model.doneAt) model.doneAt = now;
                        WIN32_FILE_ATTRIBUTE_DATA d{};
                        if (now - model.doneAt < 10000 && GetFileAttributesExW(model.path.c_str(), GetFileExInfoStandard, &d)) {
                            Downloads::Item it;
                            it.id = model.id; it.name = model.name; it.path = model.path; it.done = true; it.doneAt = model.doneAt;
                            it.bytes = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
                            g_dl.active.insert(g_dl.active.begin(), it);
                        } else model.id = 0;
                    }
                    if (g_panelOpen || g_dl.latest.empty()) g_dl.latest = Downloads::Latest();
                }
                // всплывашка: самая новая идущая загрузка, иначе только что закончившаяся (6 с; пока мышь на ней — не закрываем)
                if (g_dl.item.doneAt == 1) dlClosedId = g_dl.item.id; // нажали «Открыть» / «В папке» / «Удалить»
                // всё, что докачалось в «Загрузки», на всякий случай проверяет Защитник (модели ZAVIRIA — свои, их не трогаем)
                for (const auto& i : g_dl.active) if (i.done && i.id < 0x8000000000000000ull) FileGuard::Check(i.path);
                const Downloads::Item* pick = nullptr;
                int running = 0;
                for (const auto& i : g_dl.active) if (!i.done) { ++running; if (!pick || i.id > pick->id) pick = &i; }
                if (!pick) for (const auto& i : g_dl.active) if (i.done && (!pick || i.doneAt > pick->doneAt)) pick = &i;
                if (pick && pick->done && now - pick->doneAt < 400) Mood(2, 2600); // загрузка только что готова — звёздочки
                // ответ Защитника: пока проверяет — всплывашка ждёт (до 30 с), ответ показываем ещё 4 с, опасный файл — 15 с
                const FileGuard::Verdict verdict = pick && pick->done ? FileGuard::State(pick->path) : FileGuard::Verdict::None;
                if (pick && (pick->id != g_dl.verdictId || verdict != g_dl.verdict)) { g_dl.verdictId = pick->id; g_dl.verdict = verdict; g_dl.verdictAt = now; }
                g_dl.gone = verdict == FileGuard::Verdict::Threat && GetFileAttributesW(pick->path.c_str()) == INVALID_FILE_ATTRIBUTES;
                ULONGLONG dlHold = 6000;
                if (pick && pick->done) {
                    if (verdict == FileGuard::Verdict::Checking) dlHold = 30000;
                    else if (verdict == FileGuard::Verdict::Threat) dlHold = std::max<ULONGLONG>(15000, (g_dl.verdictAt > pick->doneAt ? g_dl.verdictAt - pick->doneAt : 0) + 15000);
                    else if (verdict == FileGuard::Verdict::Clean) dlHold = std::max<ULONGLONG>(6000, (g_dl.verdictAt > pick->doneAt ? g_dl.verdictAt - pick->doneAt : 0) + 4000);
                }
                // идущая загрузка — 6 с при начале и потом снова «Готово»; всё время висеть не должна (прогресс есть в панели)
                const bool fresh = pick && (pick->id != dlShownId || now - dlShownAt < 6000);
                if (pick && pick->id != dlClosedId && ((!pick->done && fresh) || (pick->done && now - pick->doneAt < dlHold) || (dlHoverAt && now - dlHoverAt < 1500))) {
                    if (pick->id != dlShownId) { dlShownId = pick->id; dlShownAt = now; dlHoverAt = 0; }
                    g_dl.item = *pick;
                    g_dl.any = true;
                    g_dl.more = std::max(0, running - (pick->done ? 0 : 1));
                } else g_dl.any = false;
                lastDl = now;
            }

            MONITORINFO info{ sizeof(info) };
            GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info);
            const RECT mon = info.rcMonitor;
            s.Resize(static_cast<int>(S(kWinW)), static_cast<int>(S(kWinH)));
            int winX = 0, winY = 0;
            {
                const float mw = static_cast<float>(mon.right - mon.left), mh = static_cast<float>(mon.bottom - mon.top);
                if (!Side()) { // вдоль верха/низа: середина островка там, куда поставили, но целиком на экране
                    // отступ от угла — по ТЕКУЩЕЙ ширине (пружина): в покое островок встаёт прямо в угол (её просьба),
                    // а раскрываясь, плавно отъезжает ровно настолько, чтобы панель целиком была на экране
                    const float half = std::max(sw.x, S(kIdleW)) * 0.5f + S(kEar);
                    const float c = std::clamp(mon.left + g_along * mw, mon.left + half, mon.right - half);
                    winX = static_cast<int>(std::lround(c - s.width * 0.5f));
                    winY = g_edge == 0 ? mon.top + static_cast<int>(Gap()) : mon.bottom - s.height - static_cast<int>(Gap());
                } else {
                    const float half = std::max(sh.x, S(kSideIdleH)) * 0.5f + S(kEar) + S(8);
                    const float c = std::clamp(mon.top + g_along * mh, mon.top + half, mon.bottom - half);
                    winY = static_cast<int>(std::lround(c - s.height * 0.5f));
                    winX = g_edge == 2 ? mon.left + static_cast<int>(Gap()) : mon.right - s.width - static_cast<int>(Gap());
                }
            }

            // голос Ани — только читаем
            Mode voice = Mode::Idle;
            if (g_app.speaking) voice = Mode::Speaking;
            else if (g_app.thinking) voice = Mode::Thinking; // думает над ответом — только когда к ней обратились
            // волну «слушаю» не показываем: при «слушать всегда» она загоралась на любой звук, ещё до имени (её просьба убрать)
            if (voice != Mode::Idle) { lastBusy = now; held = voice; }
            else if (now - lastBusy < 450) voice = held; // промежутки между фазами не схлопывают островок

            // мышь: навели на маленькую чёлку — раскрываем; тащат файл к верху — сразу на «Полку»
            POINT c{};
            GetCursorPos(&c);
            const float lx = static_cast<float>(c.x - winX), ly = static_cast<float>(c.y - winY);
            // depth — как далеко от края экрана, half — насколько в сторону от середины островка вдоль края
            const float depthPos = (g_edge == 0 ? ly : g_edge == 1 ? s.height - ly : g_edge == 2 ? lx : s.width - lx) + Gap();
            const float half = std::fabs(Side() ? ly - s.height * 0.5f : lx - s.width * 0.5f);
            const float extAlong = Side() ? sh.x : sw.x, extDepth = Side() ? sw.x : sh.x; // размер островка вдоль края и вглубь
            const bool lmb = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
            if (lmb && !lmbSince) pressY = depthPos;
            lmbSince = lmb ? (lmbSince ? lmbSince : now) : 0;
            bool atTop = depthPos >= 0 && depthPos <= std::max(extDepth, S(3)) + Gap() + S(2) && half <= std::max(extAlong, Side() ? S(kSideIdleH) : S(kIdleW)) * 0.5f + S(6);
            if (visual == Mode::Download && atTop) { dlHoverAt = now; if (depthPos > S(2)) atTop = false; } // на всплывашке загрузки нажимают кнопки — панель раскрывается только от самого края
            topSince = atTop && !lmb ? (topSince ? topSince : now) : 0;
            // Под чёлкой может быть что-то нужное (верхняя панель самой ZAVIRIA, вкладки браузера).
            // Над окном ZAVIRIA раскрываемся только от самого края экрана, над остальными — после паузы.
            bool overOwn = false;
            if (topSince && !panel) {
                const HWND under = GetAncestor(WindowFromPoint(c), GA_ROOT);
                DWORD pid = 0;
                if (under && under != s.hwnd) GetWindowThreadProcessId(under, &pid);
                overOwn = pid == GetCurrentProcessId();
            }
            const bool edge = depthPos <= S(2);
            const ULONGLONG dwell = edge ? 110 : 260;
            const bool overShape = shown && half <= extAlong * 0.5f + S(kEar) && depthPos >= 0 && depthPos <= extDepth + Gap() + S(8);
            const bool dragIn = g_pageOn[kShelf] && lmb && lmbSince && pressY > S(90) && now - lmbSince > 150 && depthPos <= S(30) && half <= (Side() ? S(kPanelH) : S(kPanelW)) * 0.5f && !g_pressed;
            if (g_mouseModeDirty.exchange(false)) { // «мышь поверх игры»: островок забирает фокус — игра отпускает курсор
                if (g_mouseMode && g_page != kMusic) SetPage(kMusic);
#ifdef _WIN32
                if (g_mouseMode) { Input::Tap(VK_MENU); SetForegroundWindow(s.hwnd); }
#else
                ShimSetKeyboard(s.hwnd, g_mouseMode);
#endif
            }
            const bool want = enabled && !fullscreen && AnyPage() && (g_mouseMode || g_dragOver || (panel && (overShape || g_pressed)) || (topSince && now - topSince > dwell && (edge || !overOwn)) || dragIn);
            if (dragIn && !panel) SetPage(kShelf);
            if (want) lastWant = now;
            panel = want || (panel && now - lastWant < 380);
            g_panelOpen = panel;

            const bool toast = !g_toast.text.empty() && now < g_toast.until;
            const bool download = g_dl.any && !fullscreen;
            Mode mode = voice != Mode::Idle && !g_dragOver ? voice : panel ? Mode::Panel : download ? Mode::Download : toast ? Mode::Toast : Mode::Idle;
            if (!enabled) mode = Mode::Hidden;
            else if (mode == Mode::Idle && (!idleBar || fullscreen)) mode = Mode::Hidden;
            if (mode != Mode::Idle && mode != Mode::Hidden) lastBusy2 = now;
            if (atTop || overShape) lastBusy2 = now;
            if (mode == Mode::Idle && g_autoHide == 1) {
                if (now - coveredAt > 250) { coveredAt = now; covered = Covered(winX, winY, s.width, s.height); }
                if (covered && now - lastBusy2 > 600) mode = Mode::Hidden;
            } else if (mode == Mode::Idle && g_autoHide == 2 && now - lastBusy2 > static_cast<ULONGLONG>(g_hideSec) * 1000) mode = Mode::Hidden;
            // при сворачивании содержимое не исчезает разом, а тает вместе с плашкой
            if (mode != Mode::Idle && mode != Mode::Hidden) visual = mode;
            else if (visual != Mode::Idle && visual != Mode::Hidden && sh.x > S(kIdleH) + S(6)) {}
            else visual = mode;
            v.mode = visual;
            v.closing = visual != mode;

            if (false && mode == Mode::Speaking && now - lastText > 150) { // текст ответа больше не показываем
                std::string caption;
                bool live = false;
                Caption::Get(caption, live);
                std::wstring text = Text::ToWide(caption);
                if (text != v.text) { v.text = std::move(text); speakH = SpeakingHeight(v.text); }
                lastText = now;
            }
            const bool needMedia = true; // трек опрашиваем всегда: волна трека запоминается, пока он играет
            if (needMedia && now - lastTrack > (mode == Mode::Panel ? 250u : 700u)) {
                {
                    static std::string s_lastSong;
                    v.track = MediaNow::Snapshot();
                    const std::string song = v.track.title + "\n" + v.track.artist;
                    if (v.track.playing && !v.track.title.empty() && song != s_lastSong) {
                        const bool first = s_lastSong.empty();
                        s_lastSong = song;
                        static std::set<std::string> s_skipped; // сама пропускаем один раз: вернулся к ней руками — играет
                        if (const std::string k = SongKey(v.track); g_votes.Get(k) == 'D' && s_skipped.insert(k).second) {
                            MediaNow::Control(MediaNow::Action::Next);
                            ShowToast(Tw("Пропустила — эта песня тебе не нравится"), kIconSpeaker, L"", 2200);
                        } else if (!first) Mood(1, 2500); // новая песня — сердечки
                    }
                }
                if (v.track.position != lastPos) { lastPos = v.track.position; posAt = now; }
                if (mode == Mode::Panel) {
                    v.timers = Skills::Countdowns();
                    g_pageOn[kTimers] = !v.timers.empty(); // вкладка таймера есть, только пока он идёт
                    if (g_page == kTimers && v.timers.empty()) Go(kMusic, -1);
                    if (now - lastWeather > 5000 || !v.weather.ready) { v.weather = Weather::Snapshot(); lastWeather = now; }
                }
                if (g_optLyrics && v.track.present && !v.track.title.empty()) FetchLyrics(v.track); // заранее: кнопка слов — без ожидания
                lastTrack = now;
            }
            { // позиция трека: Windows сообщает её редко — досчитываем по часам от момента снятия, расхождение убираем плавно
                static double s_clock = 0;
                static std::string s_song;
                const double since = v.track.sampledAt ? (now - v.track.sampledAt) / 1000.0 : (now - posAt) / 1000.0;
                const double end = v.track.duration > 0 ? v.track.duration : 1e9;
                const double predicted = v.track.playing ? std::min(end, v.track.position + since * v.track.rate) : v.track.position;
                const std::string song = v.track.title + "\n" + v.track.artist;
                if (song != s_song || !v.track.playing || std::fabs(predicted - s_clock) > 0.6) s_clock = predicted; // новая песня, пауза или перемотка — сразу
                else s_clock = std::min(end, s_clock + dt * v.track.rate + (predicted - s_clock) * std::min(1.0, dt * 1.5));
                s_song = song;
                v.position = s_clock;
            }
            const bool idleWave = optWave && v.track.present && v.track.playing && mode == Mode::Idle;
            { // устройство звука спрашиваем раз в секунду — оно меняется редко
                static ULONGLONG s_devAt = 0;
                if (GetTickCount64() - s_devAt > 1000) { s_devAt = GetTickCount64(); v.dev = AudioDevices::Current(); }
            }
            const bool music = v.track.present && v.track.playing && mode == Mode::Idle && !Side();
            v.devShown = optDevices && music && !v.dev.name.empty();
            v.cover = music && g_cover.bmp != nullptr; // «вырез» (12.12): пока играет — обложка вместо глазок
            v.eyes = optEyes && mode == Mode::Idle && !v.cover;
            if (v.eyes) { // куда смотреть: на мышку, плавно; близко к островку — радуются
                const float icx = g_edge == 2 ? sw.x * 0.5f : g_edge == 3 ? s.width - sw.x * 0.5f : s.width * 0.5f;
                const float icy = (g_edge == 1 ? s.height - sh.x : Side() ? (s.height - sh.x) * 0.5f : 0.0f) + sh.x * 0.5f;
                const float ddx = lx - icx, ddy = ly - icy;
                const float k = 1.0f - std::exp(-dt * 8.0f);
                v.lookX += (std::clamp(ddx / 350.0f, -1.0f, 1.0f) - v.lookX) * k;
                v.lookY += (std::clamp(ddy / 250.0f, -1.0f, 1.0f) - v.lookY) * k;
                const float dist = std::sqrt(ddx * ddx + ddy * ddy);
                v.nearK += ((dist < S(130) ? 1.0f : 0.0f) - v.nearK) * k;
                // «живость»: моргают неровно (иногда дважды), без мышки оглядываются, долго без дела — засыпают
                static double nextBlink = 2.0, blinkAt = -1, lastMove = 0, nextGlance = 0;
                static int extraBlinks = 0;
                static float glanceX = 0, glanceY = 0, lastLx = 0, lastLy = 0;
                static unsigned seed = 0x9E3779B9u;
                auto rnd = [] { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
                const double t = v.t;
                if (std::fabs(lx - lastLx) + std::fabs(ly - lastLy) > 2) { // мышку двинули
                    if (v.sleepy > 0.5f) { nextBlink = t; extraBlinks = 1; } // проснулись — хлоп-хлоп
                    lastMove = t;
                    lastLx = lx; lastLy = ly;
                }
                const double idle = t - lastMove;
                v.sleepy += ((idle > 45.0 ? 1.0f : 0.0f) - v.sleepy) * (1.0f - std::exp(-dt * (idle > 45.0 ? 0.8f : 6.0f)));
                if (blinkAt < 0 && t >= nextBlink) blinkAt = t;
                if (blinkAt >= 0) {
                    const float p = static_cast<float>((t - blinkAt) / 0.21); // закрываются быстро, открываются мягче
                    v.blink = p < 0.36f ? std::pow(p / 0.36f, 2.0f) : 1.0f - std::pow(Clamp01((p - 0.36f) / 0.64f), 0.7f);
                    if (p >= 1.0f) {
                        v.blink = 0;
                        blinkAt = -1;
                        if (extraBlinks > 0) { --extraBlinks; nextBlink = t + 0.09; }
                        else {
                            nextBlink = t + (v.sleepy > 0.5f ? 4.0 + rnd() * 5.0 : 1.8 + rnd() * 4.2);
                            if (rnd() < 0.2f) extraBlinks = 1; // следующий раз — двойное
                        }
                    }
                }
                if (idle > 2.5 && v.sleepy < 0.5f) { // мышка стоит — сами поглядывают по сторонам
                    if (t >= nextGlance) {
                        const bool center = rnd() < 0.3f;
                        glanceX = center ? 0.0f : rnd() * 1.6f - 0.8f;
                        glanceY = center ? 0.0f : rnd() * 0.9f - 0.3f;
                        nextGlance = t + 1.4 + rnd() * 2.8;
                        if (rnd() < 0.35f && blinkAt < 0) nextBlink = t; // перевела взгляд — моргнула
                    }
                    const float kk = 1.0f - std::exp(-dt * 13.0f); // взгляд — быстрым рывком, как у живых
                    v.lookX += (glanceX - v.lookX) * kk;
                    v.lookY += (glanceY - v.lookY) * kk;
                } else nextGlance = t + 0.8;
            }
            v.wave = idleWave;
            // звук слушаем, пока трек играет: и для столбиков в маленьком островке, и чтобы запомнить волну трека
            AudioBands::Want(v.track.present && v.track.playing);
            const bool heard = v.track.present && v.track.playing && AudioBands::Get(v.bands, dt);
            v.bandsLive = idleWave && heard;
            if (heard) TrackWave::Feed(v.track, v.position, (v.bands[0] + v.bands[1] + v.bands[2] + v.bands[3]) * 0.25f);
            if (mode == Mode::Panel && g_page == kShelf) // миниатюры — по одной за кадр
                for (auto& it : g_shelf) if (!it.tried) { it.tried = true; it.thumb = LoadThumb(it.path, static_cast<int>(S(48))); break; }
            const int count = static_cast<int>(v.levels.size()), head = g_app.levelIndex.load();
            for (int i = 0; i < count; ++i) v.levels[i] = g_app.levelHistory[(head - count + i) & (AppState::kLevelHistory - 1)].load();
            v.levels.back() = std::max(v.levels.back(), g_app.micLevel.load());
            v.mouth = g_app.mouth;

            float idleLyricW = 0; // свёрнутый островок с музыкой: вместо часов — звучащая строка песни
            if (optIdleLyrics && g_optLyrics && mode == Mode::Idle && !Side() && v.track.playing && !g_sw.running && !g_pomo.running) {
                std::lock_guard lock(g_lyrics.mutex);
                if (g_lyrics.state == 2 && !g_lyrics.lines.empty()) {
                    const int li = LyricIndex(v.position);
                    const auto& line = g_lyrics.lines[li];
                    // текст есть — часы не возвращаются до конца песни: между строками и в проигрыше нота
                    if (LyricBreak(g_lyrics.lines, li, v.position) || line.text.empty() || line.at > v.position + kLyricLead) idleLyricW = kIdleW + 16.0f;
                    else { // ширина — по измеренной строке; ещё не измерена — прикидка
                        const float need = g_idleMeasured == line.text ? g_idleNeedW : static_cast<float>(line.text.size()) * 8.8f + 70.0f;
                        idleLyricW = std::clamp(need, kIdleW, 560.0f);
                    }
                }
            }
            g_idleLyrT += ((idleLyricW > 0 ? 1.0f : 0.0f) - g_idleLyrT) * (1.0f - std::exp(-dt * 7.0f));
            {
                static float s_lyrW = kIdleW; // ширина под строку меняется мягко, без рывков от строки к строке
                if (idleLyricW > 0) s_lyrW += (idleLyricW - s_lyrW) * (1.0f - std::exp(-dt * 5.0f));
                idleLyricW = kIdleW + (s_lyrW - kIdleW) * g_idleLyrT;
            }

            switch (mode) {
            case Mode::Hidden: if (Side()) { sw.to = 0; sh.to = S(kSideIdleH); } else { sw.to = S(kIdleW); sh.to = 0; } break;
            case Mode::Idle: // маленькая чёлка с часами — продолжение рамки; у бока — вертикальная, вплотную к краю
                if (Side()) { sw.to = S(kSideIdleW); sh.to = S(optEyes ? kSideIdleH : kSideIdleH - 30); }
                else { sw.to = S(std::max(kIdleW, idleLyricW) + (v.devShown ? kDevW : 0) + (g_layIso.empty() ? 0 : kLayW) + (idleWave && !Side() ? kWaveW : 0)); sh.to = S(kIdleH); }
                break;
            case Mode::Toast: sw.to = ToastWidth(g_toast); sh.to = S(52); break;
            case Mode::Download: sw.to = S(g_dl.item.done ? kDlW : kDlDownW); sh.to = S(kDlH); break; // «вырез»: 52 px; готовой — место под кнопки
            case Mode::Panel: sw.to = S(PanelWFor(g_page)); sh.to = S(PanelH()); break;
            case Mode::Listening: sw.to = S(320); sh.to = S(48); break;
            case Mode::Thinking: sw.to = S(236); sh.to = S(48); break;
            case Mode::Speaking: sw.to = S(150); sh.to = S(48); break; // без текста — маленькая капсула с эквалайзером
            }
            g_pageT = std::min(1.0f, g_pageT + dt * 2.0f); // смена вкладки чуть дольше — мягче
            g_lyrT += ((g_optLyrics && g_lyricsOpen ? 1.0f : 0.0f) - g_lyrT) * (1.0f - std::exp(-dt * 9.0f));
            if (std::fabs(g_lyrT - (g_lyricsOpen ? 1.0f : 0.0f)) < 0.002f) g_lyrT = g_optLyrics && g_lyricsOpen ? 1.0f : 0.0f;
            if (!g_lyricsOpen || !g_optLyrics || mode != Mode::Panel) g_lyrFull = false; // закрыли слова или панель — снова одна строка
            g_lyrFullT += ((g_lyrFull ? 1.0f : 0.0f) - g_lyrFullT) * (1.0f - std::exp(-dt * 8.0f));
            if (std::fabs(g_lyrFullT - (g_lyrFull ? 1.0f : 0.0f)) < 0.002f) g_lyrFullT = g_lyrFull ? 1.0f : 0.0f;
            { // список всего текста: по центру звучащая строка, а после колеса — та, куда докрутили (4 с)
                float target;
                { std::lock_guard lock(g_lyrics.mutex); target = g_lyrics.state == 2 ? std::max(0.0f, g_lyricScroll) : 0.0f; }
                if (GetTickCount64() - g_lyrFullTouch < 4000) target = g_lyrFullOff;
                if (g_lyrFullT < 0.01f) g_lyrFullShown = target;
                else g_lyrFullShown += (target - g_lyrFullShown) * (1.0f - std::exp(-dt * 9.0f));
            }
            { // слова песни: строка по центру плавно догоняет звучащую, при перемотке — прыжок
                std::lock_guard lock(g_lyrics.mutex);
                const int li = g_lyrics.lines.empty() ? 0 : LyricIndex(v.position);
                const bool brk = !g_lyrics.lines.empty() && v.track.playing && (LyricBreak(g_lyrics.lines, li, v.position)
                    || g_lyrics.lines[li].text.empty() || g_lyrics.lines[li].at > v.position + kLyricLead);
                g_breakT += ((brk ? 1.0f : 0.0f) - g_breakT) * (1.0f - std::exp(-dt * 6.0f));
                const float target = static_cast<float>(li) + (brk ? (v.position + kLyricLead < g_lyrics.lines[0].at ? -0.5f : 0.5f) : 0.0f);
                static float s_lyricV = 0;
                if (std::fabs(target - g_lyricScroll) > 4) { g_lyricScroll = target; s_lyricV = 0; }
                else for (float left = dt; left > 0; left -= 1.0f / 240.0f) { // критически затухающая пружина: без скачка скорости в начале
                    const float h = std::min(left, 1.0f / 240.0f), k = 30.0f;
                    s_lyricV += (k * (target - g_lyricScroll) - 2.0f * std::sqrt(k) * s_lyricV) * h;
                    g_lyricScroll += s_lyricV * h;
                }
            }
            { // «вырез» перетекает: при раскрытии сперва расходится вдоль края, следом опускается; при сворачивании — наоборот, втягивается в край, потом сужается
                const float base = (mode == Mode::Toast || visual == Mode::Toast || mode == Mode::Download || visual == Mode::Download ? 2.6f : 1.0f) * (CalmMotion() ? 4.0f : 1.0f);
                Spring& depthS = Side() ? sw : sh;
                Spring& alongS = Side() ? sh : sw;
                const bool growing = depthS.to > depthS.x + 0.5f;
                // отскок, как у Dynamic Island, — только когда раскрывается во что-то большое; в покое и в край — без него
                const bool lively = !CalmMotion() && mode != Mode::Idle && mode != Mode::Hidden;
                const auto aim = [&](Spring& sp, float axis) {
                    const bool up = sp.to > sp.x;
                    sp.Aim(sp.to, (up ? 120.0f : 80.0f) * base * axis, up && lively ? 0.72f : 1.0f);
                };
                aim(alongS, growing ? 1.2f : 0.85f);
                aim(depthS, growing ? 0.9f : 1.25f);
            }
            while (dt > 0) { // мелкие шаги — пружина устойчива при любой частоте кадров
                const float step = std::min(dt, 1.0f / 240.0f);
                sw.Step(step);
                sh.Step(step);
                dt -= step;
            }

            const bool active = mode == Mode::Panel || mode == Mode::Download || mode == Mode::Listening || mode == Mode::Thinking || mode == Mode::Speaking;
            const bool animating = active || mode == Mode::Toast || !sw.Settled() || !sh.Settled();
            if (active != clickable) { // ловим мышь только когда островок раскрыт
#ifdef _WIN32
                LONG_PTR ex = GetWindowLongPtrW(s.hwnd, GWL_EXSTYLE);
                ex = active ? ex & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT) : ex | WS_EX_TRANSPARENT;
                SetWindowLongPtrW(s.hwnd, GWL_EXSTYLE, ex);
#endif // в Wayland мышь видна только своим окнам: в покое ловим её полоской у края (ShimSetInput ниже), а не выключаем совсем
                clickable = active;
            }
            g_hover = active ? HitAt(lx, ly) : kNone;

            const bool gone = mode == Mode::Hidden && sh.Settled() && sw.Settled() && (Side() ? sw.x < 0.5f : sh.x < 0.5f);
            SYSTEMTIME st{};
            GetLocalTime(&st);
            const bool idleTick = st.wMinute != v.local.wMinute || ((g_sw.running || g_pomo.running) && st.wSecond != v.local.wSecond);
            if (gone) {
                if (shown) { ShowWindow(s.hwnd, SW_HIDE); shown = false; }
            } else if (animating || !shown || idleTick || idleWave || v.eyes || g_idleLyrT > 0.005f || now - g_layChangedAt < 1500) { // в покое — раз в минуту / секунду; волна и глазки — ~30 кадров
                v.w = std::max(0.0f, sw.x);
                v.h = std::clamp(sh.x, 0.0f, static_cast<float>(s.height));
                v.t = static_cast<float>(static_cast<double>(qpcNow.QuadPart - qpcStart.QuadPart) / qpcFreq.QuadPart);
                v.local = st;
                Draw(s, v, g_hover, g_dragOver, &g_hits);
#ifndef _WIN32
                { // где окно ловит мышь: раскрытый островок — весь, в покое — полоска у самого края (как «раскрываемся от края» в Windows)
                    const float along = std::max(Side() ? sh.x : sw.x, Side() ? S(kSideIdleH) : S(kIdleW)) + 2 * S(kEar);
                    const float depth = (clickable || g_dragOver ? (Side() ? sw.x : sh.x) + S(8) : S(3)) + Gap();
                    const int a0 = static_cast<int>((Side() ? s.height : s.width) * 0.5f - along * 0.5f), a1 = static_cast<int>(a0 + along);
                    const int d = static_cast<int>(depth);
                    RECT r{};
                    if (g_edge == 0) r = { a0, 0, a1, d };
                    else if (g_edge == 1) r = { a0, s.height - d, a1, s.height };
                    else if (g_edge == 2) r = { 0, a0, d, a1 };
                    else r = { s.width - d, a0, s.width, a1 };
                    ShimSetInput(s.hwnd, r);
                }
#endif
                s.Present(winX, winY); // прижат к выбранному краю экрана
                if (!shown) { ShowWindow(s.hwnd, SW_SHOWNOACTIVATE); shown = true; }
            }
            if (shown && now - lastTopmost > 2000) { // полноэкранные окна иногда перекрывают — возвращаемся наверх
                SetWindowPos(s.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                lastTopmost = now;
            }
            if (animating && shown && (mode == Mode::Idle || mode == Mode::Hidden)) Sleep(33); // в покое (строка песни меняет ширину) хватит 30 кадров — вдвое меньше нагрузки
            else if (animating && shown) { if (FAILED(DwmFlush())) Sleep(16); } // кадр в такт монитору
            else MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT); // в покое почти не грузит процессор
        }
        Watchdog::Done("островок");
        ShowWindow(s.hwnd, SW_HIDE);
        Downloads::Stop();
        FileGuard::Stop();
#ifdef _WIN32
        RevokeDragDrop(s.hwnd);
        OleUninitialize();
#endif
    }
}

void Notch::Start() { std::thread(Loop).detach(); }

void Notch::RequestPreview(int state) {
    std::lock_guard lock(g_previewMutex);
    g_previewWant = std::clamp(state, 0, 2);
}

bool Notch::TakePreview(int* state, std::vector<unsigned char>* bgra, int* width, int* height) {
    std::lock_guard lock(g_previewMutex);
    if (!g_previewNew) return false;
    g_previewNew = false;
    *state = g_previewState; *width = g_previewW; *height = g_previewH;
    bgra->swap(g_previewPx);
    return true;
}

void Notch::Dump(const std::string& folder) {
    std::lock_guard lock(g_dumpMutex);
    g_dumpFolder = folder;
}
