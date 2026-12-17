#include "Prefs.h"
#include "KeyBinds.h"

#include "Autostart.h"
#include "DiscordRpc.h"
#include "Ears.h"
#include "Glyphs.h"
#include "Lang.h"
#include "LookFile.h"
#include "LocalAi.h"
#include "ModelStore.h"
#include "Notch.h"
#include "Overlay.h"
#include "ResLines.h"
#include "PieMenu.h"
#include "Rates.h"
#include "ScreenTranslate.h"
#include "Settings.h"
#include "Telegram.h"
#include "TelegramLogin.h"
#include "TextUtils.h"
#include "ThemeCore.h"
#include "Uninstall.h"
#include "Updater.h"
#include "Voice.h"
#include "Wallpapers.h"
#include "Weather.h"

#include <QColor>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QPainter>
#include <QSvgRenderer>
#include <QUrl>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <tuple>

namespace {
    QString Q(const std::string& s) { return QString::fromUtf8(s.c_str(), static_cast<qsizetype>(s.size())); }
    std::string S(const QString& s) { return s.toUtf8().toStdString(); }
    QColor C(const Theme::Color& c) { return QColor::fromRgbF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f); }

    // поля Settings: чтение и запись по имени
    struct Field {
        std::function<QVariant(const Settings&)> get;
        std::function<void(Settings&, const QVariant&)> set;
        void (*after)() = nullptr;
    };
#define STR(f) { #f, { [](const Settings& s) { return QVariant(Q(s.f)); }, [](Settings& s, const QVariant& v) { s.f = S(v.toString()); } } }
#define INT(f) { #f, { [](const Settings& s) { return QVariant(static_cast<int>(s.f)); }, [](Settings& s, const QVariant& v) { s.f = static_cast<decltype(s.f)>(v.toInt()); } } }
#define BOOL(f) { #f, { [](const Settings& s) { return QVariant(s.f); }, [](Settings& s, const QVariant& v) { s.f = v.toBool(); } } }
    const QHash<QString, Field>& Fields() {
        static const QHash<QString, Field> fields = {
            STR(assistant), STR(name), STR(spokenName), STR(customPrompt),
            INT(rate), INT(pitch), INT(neuralPitch), INT(silenceMs), INT(personality), INT(search), INT(accent),
            INT(windowEffect), INT(windowOpacity), INT(backdrop), INT(backdropSpeed), INT(wallpaperDim),
            BOOL(bodySounds), BOOL(wakeWord), BOOL(quickPhrases), BOOL(weatherWidget), BOOL(tray), BOOL(glass),
            BOOL(buttonPlates), BOOL(animateInactive),
            { "voice", { [](const Settings& s) { return QVariant(QString::fromStdWString(s.voice)); },
                         [](Settings& s, const QVariant& v) { s.voice = v.toString().toStdWString(); }, Voice::ReloadVoice } },
        };
        return fields;
    }
#undef STR
#undef INT
#undef BOOL

    // после записи строки ini — кому сказать
    void AfterIni(const std::string& section, const std::string& key) {
        if (section == "overlay") { Config::ForgetSection("overlay"); Notch::Reload(); Overlay::Reload(); }
        else if (section == "translate" || section == "screenshot" || (section == "search" && key != "files")) ScreenTranslate::Reload();
        else if (section == "telegram") Telegram::Reload();
        else if (section == "discord") DiscordRpc::Reload();
        else if (section == "rates") Rates::Reload();
        else if (section == "look") Theme::ReloadOptions();
        else if (section == "pie" && key == "trigger") PieMenu::ReloadTrigger();
        else if (section == "keys") KeyBinds::Reload();
        else if (section == "ai" && key == "cloud") Ai::CloudChanged();
    }

    std::mutex g_statusMutex;
    QHash<QString, QString> g_status; // итог фоновых действий (поиск города, проверка обновлений)
    std::atomic<bool> g_busy{ false };
    void SetStatus(const QString& id, const QString& text) { std::lock_guard lock(g_statusMutex); g_status[id] = text; }
}

namespace { Prefs* g_prefs = nullptr; }
Prefs* Prefs::create(QQmlEngine*, QJSEngine*) {
    if (!g_prefs) g_prefs = new Prefs(nullptr);
    QJSEngine::setObjectOwnership(g_prefs, QJSEngine::CppOwnership);
    return g_prefs;
}
Prefs* Prefs::instance() { if (!g_prefs) g_prefs = new Prefs(nullptr); return g_prefs; }

Prefs::Prefs(QObject* parent) : QObject(parent) {
    m_poll.setInterval(500);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        static std::string last;
        const ModelStore::Progress p = ModelStore::Now();
        const auto login = TelegramLogin::Current();
        const std::string now = std::to_string(p.running) + std::to_string(p.done >> 20) + p.status + std::to_string(static_cast<int>(login.phase)) +
                                TelegramLogin::Account() + Telegram::Status();
        bool got = false;
        for (const auto& [owner, section, key] : { std::tuple{ 1, "translate", "hotkey" }, std::tuple{ 2, "search", "hotkey" }, std::tuple{ 3, "screenshot", "hotkey" }, std::tuple{ 10, "pie", "trigger" },
                                                    std::tuple{ 20, "keys", "mouse_key" }, std::tuple{ 21, "keys", "bind1_key" }, std::tuple{ 22, "keys", "bind2_key" }, std::tuple{ 23, "keys", "bind3_key" } }) {
            std::string trigger;
            if (!PieMenu::TakeCaptured(trigger, owner) || trigger.empty()) continue;
            if (owner == 10) { // у кругового меню сочетаний до 8 через «;» — меняем первое
                const std::string all = Config::Value("pie", "trigger", "0|m|3");
                const size_t semi = all.find(';');
                trigger += semi == std::string::npos ? "" : all.substr(semi);
            }
            Config::SetValue(section, key, trigger);
            AfterIni(section, key);
            got = true;
        }
        if (got || now != last) { last = now; Bump(); }
    });
    m_poll.start();
}

QVariant Prefs::get(const QString& id, const QVariant& fallback) const {
    if (id.startsWith('@')) {
        const auto it = Fields().find(id.mid(1));
        return it == Fields().end() ? fallback : it->get(Config::Get());
    }
    if (id.startsWith('!')) {
        const QString n = id.mid(1);
        if (n == "autostart") return Autostart::Enabled();
        if (n == "ai") return Ai::Enabled();
        if (n == "mode") return Theme::Mode();
        if (n == "atmosphere") return Theme::Atmosphere();
        if (n == "font") return Theme::FontIndex();
        if (n == "fontScale") return Theme::FontScale();
        if (n == "account") return Q(TelegramLogin::Account());
        if (n == "loginPhase") return static_cast<int>(TelegramLogin::Current().phase);
        if (n == "version") return QString::fromLatin1(Updater::kVersion);
        if (n == "model") return Q(Ai::ActiveModel());
        if (n == "profile") return Ai::Profile();
        if (n.startsWith("capturing")) return PieMenu::Capturing(n.mid(9).toInt());
        if (n == "city") return Q(Config::Value("weather", "city", ""));
        return fallback;
    }
    const qsizetype slash = id.indexOf('/');
    if (slash < 0) return fallback;
    const std::string def = S(fallback.toString());
    return Q(Config::Value(S(id.left(slash)).c_str(), S(id.mid(slash + 1)).c_str(), def.c_str()));
}

void Prefs::set(const QString& id, const QVariant& value) {
    if (id.startsWith('@')) {
        const auto it = Fields().find(id.mid(1));
        if (it == Fields().end()) return;
        Config::Update([&](Settings& s) { it->set(s, value); }, value.typeId() != QMetaType::QString); // текст пишется сам через ~0,8 с
        if (it->after) it->after();
    } else if (id.startsWith('!')) {
        const QString n = id.mid(1);
        if (n == "autostart") Autostart::Set(value.toBool());
        else if (n == "ai") Ai::SetEnabled(value.toBool());
        else if (n == "mode") { Theme::SetAtmosphere(Theme::kAtmosphereAurora); Theme::SetMode(value.toInt()); Theme::ReloadOptions(); }
        else if (n == "atmosphere") { Theme::SetAtmosphere(value.toInt()); Theme::ReloadOptions(); }
        else if (n == "font") { Config::SetValue("look", "font", std::to_string(value.toInt())); Theme::ReloadOptions(); }
        else if (n == "fontScale") { Config::SetValue("look", "font_scale", std::to_string(value.toInt())); Theme::ReloadOptions(); }
        else if (n == "lang") { Config::SetValue("app", "lang", S(value.toString())); Lang::Reload(); Ears::ReloadModel(); emit languageChanged(); }
        else if (n == "profile") Ai::SetProfile(value.toInt());
        else if (n == "model") { const std::string m = S(value.toString()); Config::Update([&](Settings& s) { s.model = m; }); Ai::Restart(); }
        else return;
    } else {
        const qsizetype slash = id.indexOf('/');
        if (slash < 0) return;
        const std::string section = S(id.left(slash)), key = S(id.mid(slash + 1));
        const QVariant v = value.typeId() == QMetaType::Bool ? QVariant(value.toBool() ? "1" : "0") : value;
        Config::SetValue(section.c_str(), key.c_str(), S(v.toString()));
        AfterIni(section, key);
    }
    Bump();
}

QVariantList Prefs::options(const QString& id) const {
    QVariantList out;
    const auto add = [&](const QString& text, const QVariant& value) { out.push_back(QVariantMap{ { "text", text }, { "value", value } }); };
    if (id == "voices") {
        for (const Voice::Info& v : Voice::List()) add(QString::fromStdWString(v.name), QString::fromStdWString(v.name));
    } else if (id == "models") {
        for (const std::string& path : Ai::Models()) add(QFileInfo(Q(path)).completeBaseName(), Q(path));
    } else if (id == "store") { // каталог: нейросети, потом распознавание; value — номер в ModelStore
        const int first = ModelStore::SpeechFirst();
        for (int i = 0; i < first + ModelStore::SpeechCount(); ++i) {
            const auto& m = ModelStore::Get(i);
            if (!m.files[0].url && !ModelStore::Installed(i)) continue; // скачать её неоткуда — не показываем кнопку, которая ничего не даст
            out.push_back(QVariantMap{ { "text", Q(m.name) }, { "value", i }, { "about", Q(m.about) }, { "tech", Q(m.tech) },
                                       { "speech", i >= first }, { "installed", ModelStore::Installed(i) },
                                       { "sizeMb", static_cast<double>(ModelStore::SizeOf(i) >> 20) }, { "path", Q(ModelStore::Path(i)) } });
        }
    } else if (id == "languages") {
        int n = 0;
        const ScreenTranslate::Language* langs = ScreenTranslate::Languages(n);
        for (int i = 0; i < n; ++i) add(Lang::IsEnglish() ? Q(langs[i].english) : Q(langs[i].name), Q(langs[i].code));
    } else if (id == "wallpapers") {
        const QString current = QString::fromStdString(Config::Value("look", "bg_file", ""));
        const QVariantList found = Wallpapers::List();
        bool listed = current.isEmpty();
        for (const QVariant& v : found) listed |= v.toMap().value("value").toString().compare(current, Qt::CaseInsensitive) == 0;
        if (!listed) add(QFileInfo(current).fileName(), current); // свой файл — тоже в списке, чтобы было видно, что выбрано
        for (const QVariant& v : found) out.push_back(v);
        if (out.isEmpty()) add(QCoreApplication::translate("Prefs", "Wallpaper Engine не найден — выбери файл"), QString());
    } else if (id == "profiles") {
        for (int i = 0; i < Ai::kProfiles; ++i) add(Q(Lang::Tr(Ai::ProfileName(i))), i);
    }
    return out;
}

void Prefs::act(const QString& id, const QVariant& arg) {
    if (id == "login") TelegramLogin::Begin();
    else if (id == "loginCancel") TelegramLogin::Cancel();
    else if (id == "logout") TelegramLogin::SignOut();
    else if (id == "profile") Ai::SetProfile(arg.toInt());
    else if (id == "aiRestart") Ai::Restart();
    else if (id == "testCloud") Ai::TestCloud();
    else if (id == "download") ModelStore::Download(arg.toInt());
    else if (id == "downloadCancel") ModelStore::Cancel();
    else if (id == "useSpeech") { Config::SetValue("ears", "model", S(QFileInfo(arg.toString()).fileName())); Ears::ReloadModel(); }
    else if (id == "resetAll") Uninstall::ResetSettings();
    else if (id == "removeAll") Uninstall::RemoveEverything();
    else if (id == "openSite") QDesktopServices::openUrl(QUrl(QStringLiteral("https://zaviria.org")));
    else if (id == "openSupport") QDesktopServices::openUrl(QUrl(QStringLiteral("https://t.me/ZAVIRIA_support")));
    else if (id == "tour") emit tourRequested();
    else if (id == "fpsExact") std::thread([] { Fps::AllowExact(); }).detach(); // окно Windows «Разрешить?» — не держим интерфейс
    else if (id == "installUpdate") Updater::InstallNow();
    else if (id == "openLog") QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdWString(Text::LogFile(L"zaviria.log"))));
    else if (id == "capture") PieMenu::StartCapture(arg.toInt());
    else if (id == "inputAccess") KeyBinds::RequestAccess();
    else if (id == "lookSave") LookFile::SaveWithDialog();
    else if (id == "lookOpen") LookFile::OpenWithDialog();
    else if (id == "wallFile") {
        const QString file = Wallpapers::PickFile();
        if (!file.isEmpty()) Config::SetValue("look", "bg_file", S(file));
    }
    else if (id == "translateNow") ScreenTranslate::Run();
    else if (id == "searchNow") ScreenTranslate::RunSearch();
    else if (id == "shotNow") ScreenTranslate::RunShot();
    else if (id == "city") {
        if (g_busy.exchange(true)) return;
        SetStatus("city", QCoreApplication::translate("Prefs", "ищу…"));
        std::thread([name = S(arg.toString())] {
            const auto city = Weather::FindCity(name);
            if (city) Weather::SetCity(*city);
            SetStatus("city", city ? QCoreApplication::translate("Prefs", "нашла: %1").arg(Q(city->name + (city->country.empty() ? "" : ", " + city->country))) : QCoreApplication::translate("Prefs", "не нашла такой город"));
            g_busy = false;
        }).detach();
    }
    Bump();
}

QString Prefs::status(const QString& id) const {
    bool good = false;
    if (id.startsWith("key:")) { // key:раздел/ключ|по умолчанию — первое сочетание словами
        const QStringList parts = id.mid(4).split('|');
        const qsizetype slash = parts[0].indexOf('/');
        std::string all = Config::Value(S(parts[0].left(slash)).c_str(), S(parts[0].mid(slash + 1)).c_str(), S(parts.mid(1).join('|')).c_str());
        if (const size_t semi = all.find(';'); semi != std::string::npos) all.resize(semi);
        return all.empty() ? QString() : Q(Lang::Tr(PieMenu::TriggerName(all).c_str()));
    }
    if (id == "look") return Q(Lang::Tr(LookFile::Status().c_str()));
    if (id == "source") { // откуда скачан установщик — запоминает сам установщик; иначе честно «не знаю»
        const std::string from = Config::Value("app", "source", "");
        if (from.empty()) return QCoreApplication::translate("Prefs", "неизвестно");
        const QUrl url(Q(from));
        const QString host = url.host().isEmpty() ? Q(from) : url.host();
        const bool official = host == QLatin1String("zaviria.org") || host.endsWith(QLatin1String(".zaviria.org")) || from.find("github.com/zephiro4ka/") != std::string::npos;
        return official ? host + QCoreApplication::translate("Prefs", " · официальный") : host + QCoreApplication::translate("Prefs", " · не официальный источник");
    }
    if (id == "telegram") return Q(Lang::Tr(Telegram::Status().c_str()));
    if (id == "discord") return Q(Lang::Tr(DiscordRpc::Status().c_str()));
    if (id == "update") {
        const std::string st = Updater::Status();
        return QStringLiteral("ZAVIRIA %1").arg(QString::fromLatin1(Updater::kVersion)) + (st.empty() ? QString() : " · " + Q(Lang::Tr(st.c_str())));
    }
    if (id == "cloud") return Q(Lang::Tr(Ai::CloudStatus(good).c_str()));
    if (id == "input") return KeyBinds::HasAccess() ? QString() : QCoreApplication::translate("Prefs", "нужно разрешение");
    if (id == "fps") { // как считается FPS для окна нагрузки
        switch (Fps::Peek().state) {
        case Fps::State::NeedRights: case Fps::State::Approx: return QCoreApplication::translate("Prefs", "примерно — нет прав на точный счёт");
        case Fps::State::Ok: case Fps::State::Desktop: case Fps::State::NoGame: return QCoreApplication::translate("Prefs", "точно");
        default: return QCoreApplication::translate("Prefs", "включи окно нагрузки с FPS");
        }
    }
    if (id == "login") return Q(Lang::Tr(TelegramLogin::Current().message.c_str()));
    if (id == "download") {
        const ModelStore::Progress p = ModelStore::Now();
        if (!p.running) return p.status.empty() ? QString() : Q(Lang::Tr(p.status.c_str()));
        return QStringLiteral("%1|%2|%3").arg(p.index).arg(p.total ? double(p.done) / double(p.total) : 0.0).arg(Q(Lang::Tr(p.status.c_str())));
    }
    std::lock_guard lock(g_statusMutex);
    return g_status.value(id);
}

QVariantMap Prefs::glyph(const QString& title) const {
    Glyphs::Tone tone = Glyphs::Tone::Blu;
    const std::string t = S(title);
    const int id = static_cast<int>(Glyphs::ForTitle(t.c_str(), &tone));
    const QColor c = C(Theme::Tone(tone));
    return { { "src", QStringLiteral("image://glyph/%1?%2").arg(id).arg(c.name()) }, { "tone", c } };
}

QVariantMap Prefs::glyphById(int id, int tone) const {
    id = std::clamp(id, 0, static_cast<int>(Glyphs::Id::kCount) - 1);
    const QColor c = C(Theme::Tone(static_cast<Glyphs::Tone>(std::clamp(tone, 0, 5))));
    return { { "src", QStringLiteral("image://glyph/%1?%2").arg(id).arg(c.name()) }, { "tone", c } };
}

QVariantMap Prefs::wallpaper(const QString& path) const { return Wallpapers::Resolve(path); }

QColor Prefs::accentPreset(int index) const { return C(Theme::AccentPreset(index)); }

QImage GlyphProvider::requestImage(const QString& id, QSize* size, const QSize& requested) {
    const qsizetype q = id.indexOf('?');
    const int index = std::clamp(id.left(q).toInt(), 0, static_cast<int>(Glyphs::Id::kCount) - 1);
    const QString color = q >= 0 ? id.mid(q + 1) : QStringLiteral("#ffffff");
    QString svg = Q(Glyphs::Svg(static_cast<Glyphs::Id>(index)));
    svg.replace("currentColor", color).replace("var(--surface,#fff)", "none");
    const QSize out = requested.isValid() && !requested.isEmpty() ? requested : QSize(48, 48);
    QImage image(out, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QSvgRenderer renderer(svg.toUtf8());
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    if (size) *size = out;
    return image;
}

QVariantList Prefs::resPreview(const QString& items, int detail) const {
    QVariantList out;
    const auto lines = ResLines::Build(ResLines::Mask(S(items)), std::clamp(detail, 0, 2), SystemMonitor::Snapshot(), Fps::Peek());
    for (const auto& l : lines)
        out.push_back(QVariantMap{ { "key", QString::fromUtf8(l.key) }, { "label", QString::fromStdString(l.label) }, { "value", QString::fromStdString(l.value) },
                                   { "sub", QString::fromStdString(l.sub) }, { "hot", l.hot }, { "big", l.big }, { "muted", l.muted } });
    return out;
}

QImage ResProvider::requestImage(const QString& id, QSize* size, const QSize&) {
    const QStringList parts = QUrl::fromPercentEncoding(id.toUtf8()).split('|'); // «|» и «+» приходят закодированными
    const auto pic = Overlay::Preview(parts.value(0).toStdString(), parts.value(1).toStdString(), parts.size() > 2 ? parts[2].toInt() : -1);
    QImage image(pic.bgra.data(), pic.width, pic.height, pic.width * 4, QImage::Format_ARGB32_Premultiplied);
    QImage out = image.copy();
    if (size) *size = out.size();
    return out;
}
