#include "AppBridge.h"

#include "ChatModel.h"
#include "CoverProvider.h"
#include "WindowFrame.h"

#include "AudioBands.h"
#include "Avi.h"
#include "Brain.h"
#include "ChatHistory.h"
#include "Lang.h"
#include "LocalAi.h"
#include "MediaNow.h"
#include "Screen.h"
#include "Notifications.h"
#include "Settings.h"
#include "State.h"
#include "SystemMonitor.h"
#include "TextUtils.h"
#include "ThemeCore.h"
#include "Weather.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QHash>
#include <QFileInfo>
#include <QJSEngine>
#include <QRegularExpression>
#include <QUrl>
#include <QTime>

#include "Platform.h"
#ifdef _WIN32
#include <shobjidl.h>
#else
#include <QFileDialog>
#include <QWindow>
#endif

#include <ctime>
#include <filesystem>
#include <system_error>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#include <algorithm>
#include <cmath>

namespace {
    AppBridge* g_instance = nullptr;

    QColor ToQColor(const Theme::Color& c) {
        auto ch = [](float v) { return std::clamp(static_cast<int>(std::lround(v)), 0, 255); };
        return QColor(ch(c.r), ch(c.g), ch(c.b));
    }
    QString Q(const std::string& s) { return QString::fromStdString(s); }

    std::tm LocalNow() {
        const std::time_t t = std::time(nullptr);
        std::tm now{};
        localtime_s(&now, &t);
        return now;
    }

    std::string IdleHint(bool wakeWord, const std::string& assistant) {
        return wakeWord ? "скажи «" + assistant + "» и вопрос — или нажми на сферу" : std::string("нажми на сферу или пробел — и говори");
    }

    std::string Greeting(const std::string& name) {
        const int h = LocalNow().tm_hour;
        const char* g = h >= 5 && h < 12 ? "доброе утро" : h >= 12 && h < 17 ? "добрый день" : h >= 17 && h < 23 ? "добрый вечер" : "доброй ночи";
        std::string s = Lang::Tr(g);
        if (!name.empty()) s += ", " + name;
        return s;
    }

    std::string LowerFirst(const std::string& text) {
        std::wstring w = Text::ToWide(text);
        if (!w.empty()) w[0] = Os::Lower(w.substr(0, 1))[0];
        return Text::ToUtf8(w);
    }

    std::string DayLine() { // короткая фраза дня (как HeroCaption в старом Ui.cpp)
        static const char* kLines[] = { "Дела или прокрастинация?", "Чем займёмся?", "Я рядом, если что", "Спроси что угодно", "Как настроение?" };
        const std::tm now = LocalNow();
        return kLines[(now.tm_mday + now.tm_hour / 6) % (sizeof(kLines) / sizeof(kLines[0]))];
    }

    std::string CleanTrackTitle(std::string t) { // хвосты вкладок браузера: «| сайт», «смотреть онлайн…»
        for (const char* sep : { " | ", " — ", " – ", " - YouTube", " — YouTube" }) {
            const size_t at = t.find(sep);
            if (at != std::string::npos && at > 0) t = t.substr(0, at);
        }
        std::wstring w = Text::ToWide(t), low = w;
        low = Os::Lower(low);
        for (const wchar_t* junk : { L" смотреть", L" watch online", L" онлайн бесплатно", L" бесплатно" }) {
            const size_t at = low.find(junk);
            if (at != std::wstring::npos && at > 0) { w = w.substr(0, at); low = low.substr(0, at); }
        }
        return Text::Trim(Text::ToUtf8(w));
    }

    const char* SkyText(Weather::Sky sky) {
        switch (sky) {
        case Weather::Sky::Clear: return "ясно";
        case Weather::Sky::PartlyCloudy: return "переменная облачность";
        case Weather::Sky::Cloudy: return "облачно";
        case Weather::Sky::Fog: return "туман";
        case Weather::Sky::Drizzle: return "морось";
        case Weather::Sky::Rain: return "дождь";
        case Weather::Sky::Snow: return "снег";
        case Weather::Sky::Thunder: return "гроза";
        }
        return "";
    }

    const char* Wear(float feels) { // что надеть — одной иконкой
        if (feels <= -10) return "🧤";
        if (feels <= 2) return "🧥";
        if (feels <= 12) return "🧣";
        if (feels <= 20) return "👕";
        return "🩳";
    }

    QString FamilyOf(const std::string& file) {
        static QHash<QString, QString> s_cache;
        const QString path = Q(file);
        if (auto it = s_cache.find(path); it != s_cache.end()) return *it;
        QString family = QStringLiteral("Segoe UI");
        const int id = QFontDatabase::addApplicationFont(path);
        if (id >= 0) {
            const QStringList families = QFontDatabase::applicationFontFamilies(id);
            if (!families.isEmpty()) family = families.first();
        }
        s_cache.insert(path, family);
        return family;
    }

    bool WindowsReduceMotion() { // системная настройка «меньше анимации»
#ifdef _WIN32
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        return !animations;
#else
        // KDE: «Скорость анимации» на нуле — AnimationDurationFactor=0 в kdeglobals
        std::wstring config = Os::Env(L"XDG_CONFIG_HOME");
        if (config.empty()) config = Os::Env(L"HOME") + L"/.config";
        return Os::IniGet(config + L"/kdeglobals", L"KDE", L"AnimationDurationFactor", L"1") == L"0";
#endif
    }

    template <class T> bool Set(T& field, const T& value) {
        if (field == value) return false;
        field = value;
        return true;
    }
}

AppBridge::AppBridge(QObject* parent) : QObject(parent) {
    g_instance = this;
    m_chat = new ChatModel(this);
    m_clockTimer.start();
    m_started.start();
    connect(&m_timer, &QTimer::timeout, this, &AppBridge::Tick);
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.start(33);
    Tick();
}

AppBridge* AppBridge::instance() { return g_instance; }

AppBridge* AppBridge::create(QQmlEngine*, QJSEngine* engine) {
    Q_ASSERT(g_instance);
    QJSEngine::setObjectOwnership(g_instance, QJSEngine::CppOwnership);
    Q_UNUSED(engine);
    return g_instance;
}

QObject* AppBridge::chat() const { return m_chat; }

// ---------------------------------------------------------------- тик (замена покадровой логики старого главного цикла)
void AppBridge::Tick() {
    const qint64 now = m_clockTimer.elapsed();
    const float dt = std::clamp((now - m_lastTick) / 1000.0f, 0.0f, 0.1f);
    m_lastTick = now;

    ChatHistory::Tick();     // разговор дописывается в «прошлые чаты»
    Config::SaveIfDirty();   // изменения настроек — в файл через ~0,8 с
    TickTheme(dt);           // и для островка: он берёт цвета из ThemeCore
    TickState();
    m_chat->Sync();
    TickMedia(dt);
    if (!m_loaded) TickLoad();

    if (++m_slow >= 15) { // ~2 раза в секунду
        m_slow = 0;
        TickWeather();
        const SystemMonitor::Stats s = SystemMonitor::Snapshot();
        if (s.ready && (Set(m_cpu, static_cast<double>(s.cpu)) | Set(m_ram, static_cast<double>(s.ram)))) emit statsChanged();
        if (Set(m_candy, Avi::CandyWanted())) emit candyChanged();
        if (Set(m_clock, QTime::currentTime().toString(QStringLiteral("HH:mm")))) emit clockChanged();
    }
}

void AppBridge::TickState() {
    const Settings s = Config::Get();
    std::string cap;
    bool live = false;
    Caption::Get(cap, live);
    if (g_app.transcribing) { cap = "секундочку…"; live = true; }
    const std::string assistant = s.assistant.empty() ? std::string("Ави") : s.assistant;
    if (!live && (cap.empty() || cap == IdleHint(s.wakeWord, assistant))) live = false;
    const QString caption = live ? Q(Lang::Tr(cap.c_str())) : Q(Greeting(s.name) + " — " + LowerFirst(Lang::Tr(DayLine().c_str())));

    bool changed = false;
    changed |= Set(m_assistant, Q(assistant));
    changed |= Set(m_caption, caption);
    changed |= Set(m_captionLive, live);
    changed |= Set(m_listening, g_app.capturing.load() || g_app.pttArmed.load());
    changed |= Set(m_thinking, g_app.thinking.load() || g_app.transcribing.load());
    changed |= Set(m_speaking, g_app.speaking.load());
    changed |= Set(m_micEnabled, g_app.micEnabled.load());
    changed |= Set(m_wakeWord, s.wakeWord);
    if (changed) emit stateChanged();

    const double level = std::round(g_app.micLevel.load() * 100.0) / 100.0;
    const double voice = std::round(std::max(g_app.micLevel.load() * (g_app.capturing ? 1.0f : 0.0f), g_app.mouth.load() * (g_app.speaking ? 1.0f : 0.0f)) * 50.0) / 50.0;
    const bool voiceMoved = Set(m_voiceLevel, voice);
    if (Set(m_micLevel, level) || voiceMoved) emit levelChanged();
}

void AppBridge::TickTheme(float dt) {
    Settings s = Config::Get();
    if (m_themeOverride >= 0) {
        static int s_applied = -1;
        if (s_applied != m_themeOverride) { s_applied = m_themeOverride; Theme::SetModeOverride(m_themeOverride); }
    }
    Theme::Apply(s, dt);
    bool changed = false;
    changed |= Set(m_light, Theme::Light());
    changed |= Set(m_accent, ToQColor(Theme::Accent()));
    changed |= Set(m_bgTop, ToQColor(Theme::Background(0)));
    changed |= Set(m_bgBottom, ToQColor(Theme::Background(1)));
    changed |= Set(m_surface, ToQColor(Theme::Surface()));
    changed |= Set(m_ink, ToQColor(Theme::Ink()));
    changed |= Set(m_backdropOn, Config::Value("look", "backdrop_on", "1") == "1");
    changed |= Set(m_backdropSpeed, s.backdropSpeed / 100.0);
    changed |= Set(m_backdropStyle, static_cast<int>(s.backdrop));
    {
        const QVariantList tones{ ToQColor(Theme::Accent()), ToQColor(Theme::Tone(Theme::ToneId::Blu)), ToQColor(Theme::Tone(Theme::ToneId::Ros)), ToQColor(Theme::Tone(Theme::ToneId::Tea)) };
        if (tones != m_backdropTones) { m_backdropTones = tones; changed = true; }
    }
    static int s_motionCheck = 0;
    if (s_motionCheck-- <= 0) { s_motionCheck = 90; changed |= Set(m_reduceMotion, WindowsReduceMotion()); }
    std::string regular, bold;
    Theme::FontFiles(regular, bold);
    changed |= Set(m_fontFamily, FamilyOf(regular));
    changed |= Set(m_uiScale, std::round(Theme::FontScale() * Theme::SystemTextScale()) / 100.0);
    if (changed) {
        if (m_frame) m_frame->SetBorderColor(m_bgTop, !m_light);
        emit themeChanged();
    }
}

void AppBridge::TickMedia(float dt) {
    const MediaNow::Track t = MediaNow::Snapshot();
    bool changed = false;
    changed |= Set(m_mediaPresent, t.present && !t.title.empty());
    changed |= Set(m_mediaPlaying, t.playing);
    changed |= Set(m_mediaTitle, Q(CleanTrackTitle(t.title)));
    changed |= Set(m_mediaArtist, Q(t.artist));
    if (m_covers && (MediaNow::CoverGeneration() != m_coverGen || (m_coverSource.isEmpty() && m_mediaPresent && m_slow == 0))) { // картинка может прийти позже номера
        unsigned gen = 0;
        const bool has = m_covers->Refresh(gen);
        m_coverGen = gen;
        changed |= Set(m_coverSource, has ? QStringLiteral("image://cover/%1").arg(gen) : QString());
    }
    float tint[3];
    changed |= Set(m_coverTint, MediaNow::CoverTint(tint) ? QColor::fromRgbF(tint[0], tint[1], tint[2]) : QColor());
    if (changed) emit mediaChanged();

    if (m_mediaPlaying) { // столбики в капсуле — по настоящему звуку
        AudioBands::Want(true);
        constexpr int kBars = 20;
        float bars[kBars] = {};
        const bool live = AudioBands::Spectrum(bars, kBars, dt, 0);
        QVariantList list;
        list.reserve(kBars);
        for (float v : bars) list.push_back(live ? std::clamp(static_cast<double>(v), 0.0, 1.0) : 0.12);
        m_spectrum = list;
        emit levelChanged();
    } else if (!m_spectrum.isEmpty()) {
        m_spectrum.clear();
        emit levelChanged();
    }
}

void AppBridge::TickWeather() {
    const Weather::Today w = Weather::Snapshot();
    QString key = QStringLiteral("%1|%2|%3|%4|%5").arg(w.ready).arg(Q(w.city)).arg(w.temperature).arg(w.currentHour).arg(static_cast<int>(w.sky));
    if (key == m_weatherKey) return;
    m_weatherKey = key;
    m_weatherReady = w.ready;
    m_weatherCity = Q(w.city);
    m_weatherTemp = static_cast<int>(std::lround(w.temperature));
    m_weatherFeels = static_cast<int>(std::lround(w.feelsLike));
    m_weatherSky = static_cast<int>(w.sky);
    m_weatherNight = w.night;
    m_weatherText = Q(Lang::Tr(w.description.empty() ? SkyText(w.sky) : w.description.c_str()));
    m_weatherWear = Q(Wear(w.feelsLike));
    m_weatherUmbrella = false;
    QVariantList hours;
    for (size_t i = 1; i < w.next.size() && hours.size() < 3; ++i) {
        const Weather::HourView& h = w.next[i];
        hours.push_back(QVariantMap{ { "hour", h.hour }, { "temp", static_cast<int>(std::lround(h.temperature)) }, { "sky", static_cast<int>(h.sky) }, { "night", h.night } });
    }
    QVariantList forecast;
    for (size_t i = 1; i < w.next.size() && forecast.size() < 12; ++i) {
        const Weather::HourView& h = w.next[i];
        forecast.push_back(QVariantMap{ { "hour", h.hour }, { "temp", static_cast<int>(std::lround(h.temperature)) }, { "sky", static_cast<int>(h.sky) },
                                        { "night", h.night }, { "rain", h.rainChance } });
    }
    for (size_t i = 0; i < w.next.size() && i < 6; ++i) if (w.next[i].rainChance >= 50) m_weatherUmbrella = true;
    m_weatherHours = hours;
    m_weatherForecast = forecast;
    m_weatherWind = static_cast<int>(std::lround(w.wind / 3.6f)); // км/ч → м/с
    m_weatherHumidity = w.humidity;
    emit weatherChanged();
}

void AppBridge::TickLoad() {
    // заставка: слух → голос → нейросеть; не дольше 6 с ждём голос (ESpeech грузится до ~35 с)
    const double t = m_started.elapsed() / 1000.0;
    const bool ears = g_app.audioReady.load(), voice = g_app.ttsReady.load(), ai = g_app.aiChecked.load();
    double target = 0.15 + (ears ? 0.35 : 0) + (voice ? 0.3 : 0) + (ai ? 0.2 : 0);
    if (t > 6.0) target = 1.0;
    target = std::min(target, t / 3.6); // не быстрее анимации
    const double progress = std::max(m_loadProgress, std::min(1.0, target));
    const char* stageRu = !ears ? "включаю слух" : !voice ? "готовлю голос" : !ai ? "бужу нейросеть" : "готово";
    const QString stage = Q(Lang::Tr(stageRu));
    bool changed = Set(m_loadProgress, std::round(progress * 100.0) / 100.0);
    changed |= Set(m_loadStage, stage);
    if (m_loadProgress >= 1.0 && t >= 3.6) { m_loaded = true; changed = true; }
    if (changed) emit loadChanged();
}

// ---------------------------------------------------------------- действия из QML
void AppBridge::setMicEnabled(bool on) {
    g_app.micEnabled = on;
    Caption::Set(on ? "микрофон снова включён" : "микрофон выключен (F8 — включить)");
    TickState();
}

void AppBridge::setWakeWord(bool on) {
    Config::Update([on](Settings& x) { x.wakeWord = on; });
    const Settings s = Config::Get();
    Caption::Set(IdleHint(on, s.assistant.empty() ? std::string("Ави") : s.assistant));
    TickState();
}

namespace {
    std::mutex g_attachMutex;
    std::vector<uint8_t> g_attachJpeg;
    std::string g_attachText, g_attachName;
    std::atomic<bool> g_attachBusy{ false };

    void SetAttachment(std::vector<uint8_t> jpeg, std::string text, std::string name) {
        {
            std::lock_guard lock(g_attachMutex);
            g_attachJpeg = std::move(jpeg);
            g_attachText = std::move(text);
            g_attachName = std::move(name);
        }
        if (AppBridge* b = AppBridge::instance()) QMetaObject::invokeMethod(b, &AppBridge::attachmentChanged, Qt::QueuedConnection);
    }

    void AttachPath(const std::wstring& path) {
        namespace fs = std::filesystem;
        const std::wstring name = path.substr(path.find_last_of(L"\\/") + 1);
        const fs::path fsPath = Os::FsPath(path);
        std::error_code error;
        const fs::file_status status = fs::status(fsPath, error);
        if (error || !fs::exists(status)) return;
        std::string text;
        std::vector<uint8_t> jpeg;
        const size_t dot = name.find_last_of(L'.');
        const std::wstring ext = dot != std::wstring::npos ? Text::LowerRu(name.substr(dot)) : L"";
        if (fs::is_directory(status)) {
            text = "Папка «" + Text::ToUtf8(name) + "», внутри:\n";
            int count = 0;
            for (fs::directory_iterator it(fsPath, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error)) {
                if (++count > 200) { text += "…и ещё файлы\n"; break; }
                std::error_code dirError;
                text += (it->is_directory(dirError) ? "[папка] " : "") + Text::ToUtf8(Os::FromFsPath(it->path().filename())) + "\n";
            }
        } else if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif" || ext == L".webp" || ext == L".tif" || ext == L".tiff") {
            jpeg = Screen::FileJpeg(path);
            if (jpeg.empty()) text = "Картинка «" + Text::ToUtf8(name) + "» — не получилось открыть";
        } else {
            const unsigned long long size = fs::file_size(fsPath, error);
            std::string content;
            if (!error && size < 200 * 1024) {
                if (FILE* fp = _wfopen(path.c_str(), L"rb")) { content.resize(static_cast<size_t>(size)); content.resize(fread(content.data(), 1, content.size(), fp)); fclose(fp); }
            }
            if (!content.empty() && content.find('\0') == std::string::npos) text = "Файл «" + Text::ToUtf8(name) + "»:\n" + content;
            else text = "Файл «" + Text::ToUtf8(name) + "», " + std::to_string((error ? 0 : size) / 1024) + " КБ (содержимое не текстовое)";
        }
        SetAttachment(std::move(jpeg), std::move(text), Text::ToUtf8(name));
    }

    // вопрос с вложением уходит нейросети напрямую, мимо разбора команд
    bool AskAboutAttachment(std::string question) {
        std::vector<uint8_t> jpeg;
        std::string text, name;
        {
            std::lock_guard lock(g_attachMutex);
            if (g_attachName.empty()) return false;
            jpeg.swap(g_attachJpeg); text.swap(g_attachText); name.swap(g_attachName);
        }
        if (AppBridge* b = AppBridge::instance()) emit b->attachmentChanged();
        if (jpeg.empty()) {
            if (question.empty()) question = "Что это? Расскажи коротко.";
            Chat::Add(Role::User, "📎 " + name + " · " + question);
            const size_t at = Chat::Add(Role::Assistant, Lang::Tr("смотрю…"));
            std::thread([at, question, text] {
                const std::string answer = Ai::Quiet(question + "\n\n" + text, "", false);
                Chat::Update(at, answer.empty() ? Lang::Tr("Не получилось — нейросеть не ответила") : answer);
            }).detach();
            return true;
        }
        if (question.empty()) question = "Что на этой картинке? Опиши коротко.";
        Chat::Add(Role::User, "🖼 " + question);
        if (!Ai::CanSee()) {
            Chat::Add(Role::Assistant, Lang::Tr("Чтобы смотреть на картинки, нужна модель с «глазами» (файл mmproj рядом с моделью) или облачный ИИ."));
            return true;
        }
        const size_t at = Chat::Add(Role::Assistant, Lang::Tr("смотрю на картинку…"));
        std::thread([at, question, jpeg = std::move(jpeg)] {
            const std::string answer = Ai::Quiet(question, Screen::Base64(jpeg), false);
            Chat::Update(at, answer.empty() ? Lang::Tr("Не получилось — нейросеть не ответила") : answer);
        }).detach();
        return true;
    }
}

QString AppBridge::attachmentName() const {
    std::lock_guard lock(g_attachMutex);
    return Q(g_attachName);
}

void AppBridge::pickAttachment(bool folder) {
    if (g_attachBusy.exchange(true)) return;
#ifdef _WIN32
    const HWND owner = GetForegroundWindow();
    std::thread([folder, owner] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
            if (folder) { DWORD o = 0; dialog->GetOptions(&o); dialog->SetOptions(o | FOS_PICKFOLDERS); }
            IShellItem* item = nullptr;
            PWSTR path = nullptr;
            if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                AttachPath(path);
                CoTaskMemFree(path);
            }
            if (item) item->Release();
            dialog->Release();
        }
        CoUninitialize();
        g_attachBusy = false;
    }).detach();
#else
    // диалог — в потоке интерфейса (в KDE — системный через портал), чтение файла — в фоне
    QMetaObject::invokeMethod(qApp, [folder] {
        const QString path = folder ? QFileDialog::getExistingDirectory(nullptr, Lang::IsEnglish() ? QStringLiteral("Choose a folder") : QStringLiteral("Выбери папку"))
                                    : QFileDialog::getOpenFileName(nullptr, Lang::IsEnglish() ? QStringLiteral("Choose a file") : QStringLiteral("Выбери файл"));
        if (path.isEmpty()) { g_attachBusy = false; return; }
        std::thread([path = path.toStdWString()] { AttachPath(path); g_attachBusy = false; }).detach();
    }, Qt::QueuedConnection);
#endif
}

void AppBridge::attachScreenshot() {
    if (g_attachBusy.exchange(true)) return;
#ifdef _WIN32
    const HWND window = GetForegroundWindow();
    std::thread([window] {
        ShowWindow(window, SW_MINIMIZE);
        Sleep(450); // окно успело уйти — снимаем то, что под ним
        auto jpeg = Screen::CaptureJpeg(1600, 85);
        ShowWindow(window, SW_RESTORE);
        SetForegroundWindow(window);
        if (!jpeg.empty()) SetAttachment(std::move(jpeg), "", Lang::Tr("снимок экрана"));
        g_attachBusy = false;
    }).detach();
#else
    QWindow* window = QGuiApplication::focusWindow();
    if (window) window->showMinimized();
    std::thread([window] {
        Os::SleepMs(450); // окно успело уйти — снимаем то, что под ним
        auto jpeg = Screen::CaptureJpeg(1600, 85);
        if (window) QMetaObject::invokeMethod(qApp, [window] { window->showNormal(); window->requestActivate(); }, Qt::QueuedConnection);
        if (!jpeg.empty()) SetAttachment(std::move(jpeg), "", Lang::Tr("снимок экрана"));
        g_attachBusy = false;
    }).detach();
#endif
}

bool AppBridge::pasteImage() {
    if (!Screen::ClipboardHasImage()) return false;
    auto jpeg = Screen::ClipboardJpeg();
    if (jpeg.empty()) return false;
    SetAttachment(std::move(jpeg), "", Lang::Tr("картинка из буфера"));
    return true;
}

void AppBridge::clearAttachment() { SetAttachment({}, "", ""); }

// Картинку из браузера или папки бросили на окно: ничего не скачиваем и не читаем, берём только название
void AppBridge::giveCandy() {
    Avi::GiveCandy();
    if (Set(m_candy, Avi::CandyWanted())) emit candyChanged();
}

void AppBridge::giveGift(const QStringList& urls, const QString& hint) {
    if (urls.isEmpty()) return;
    const QUrl url(urls.first());
    if (!url.isValid() || (!url.isLocalFile() && url.scheme() != "http" && url.scheme() != "https")) return;
    const QString suffix = QFileInfo(url.path()).suffix().toLower();
    static const QStringList images = { "png", "jpg", "jpeg", "webp", "gif", "bmp", "avif" };
    if (!suffix.isEmpty() && !images.contains(suffix)) return; // не картинка — не подарок
    auto readable = [](QString name) {
        if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char(':'))) return QString(); // ссылка, а не название
        name = QUrl::fromPercentEncoding(name.toUtf8());
        name.replace(QRegularExpression("[_\\-.+]+"), " ");
        name = name.simplified();
        int letters = 0;
        for (const QChar c : name) if (c.isLetter()) ++letters;
        // случайные имена вроде «a8f3c2» и слишком длинные подписи не годятся
        return letters >= 3 && letters * 10 >= name.size() * 7 && name.size() <= 60 ? name : QString();
    };
    QString name = readable(hint.left(200));
    if (name.isEmpty()) name = readable(QFileInfo(url.path()).completeBaseName());
    if (name.isEmpty()) name = QStringLiteral("картинку");
    submit(QStringLiteral("Дарю тебе ") + name);
}

void AppBridge::submit(const QString& text) {
    if (AskAboutAttachment(Text::Trim(text.toStdString()))) return;
    const std::string command = Text::Trim(text.toStdString());
    if (command.empty()) return;
    Brain::Interrupt();
    Brain::Submit(command);
}

void AppBridge::toggleListening() { Brain::ToggleListening(); }
void AppBridge::interrupt() { Brain::Interrupt(); }

void AppBridge::newChat() {
    ChatHistory::NewChat();
    const Settings s = Config::Get();
    Caption::Set(IdleHint(s.wakeWord, s.assistant.empty() ? std::string("Ави") : s.assistant));
    refreshPastChats();
}

void AppBridge::refreshPastChats() {
    QVariantList list;
    for (const ChatHistory::Item& it : ChatHistory::List())
        list.push_back(QVariantMap{ { "id", Q(it.id) }, { "title", Q(it.title) }, { "when", Q(it.when) }, { "messages", it.messages }, { "current", it.current } });
    m_pastChats = list;
    emit pastChatsChanged();
}

void AppBridge::openChat(const QString& id) { ChatHistory::Open(id.toStdString()); refreshPastChats(); }
void AppBridge::removeChat(const QString& id) { ChatHistory::Remove(id.toStdString()); refreshPastChats(); }

void AppBridge::mediaControl(int action) {
    MediaNow::Control(action == 1 ? MediaNow::Action::Next : action == 2 ? MediaNow::Action::Previous : MediaNow::Action::PlayPause);
}

void AppBridge::minimize() { if (m_frame) m_frame->minimize(); }
void AppBridge::toggleMaximize() { if (m_frame) m_frame->toggleMaximize(); }
void AppBridge::startMove() { if (m_frame) m_frame->startMove(); }
bool AppBridge::trayOnClose() const { return Config::Get().tray; }
void HideMainWindowToTray(); // main.cpp
void AppBridge::hideToTray() { HideMainWindowToTray(); }
void AppBridge::quit() { QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection); }

QString AppBridge::coreText(const QString& russian) const {
    const std::string s = russian.toStdString();
    return Q(Lang::Tr(s.c_str()));
}

QVariantList AppBridge::notifications(int count) const {
    QVariantList out;
    for (const auto& n : Notifications::Latest(static_cast<size_t>(std::clamp(count, 1, 100))))
        out.push_back(QVariantMap{ { "app", QString::fromStdString(n.app) }, { "title", QString::fromStdString(n.title) }, { "body", QString::fromStdString(n.body) },
                                   { "time", static_cast<double>(n.time) }, { "own", n.own } });
    return out;
}
void AppBridge::clearNotifications() { Notifications::Clear(); }
