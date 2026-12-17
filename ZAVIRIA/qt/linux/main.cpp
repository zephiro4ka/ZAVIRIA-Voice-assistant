// ZAVIRIA для Linux (KDE Plasma, Wayland/X11) — точка входа интерфейса на Qt Quick.
// То же, что qt/main.cpp, но вместо скрытого окна Win32: трей — QSystemTrayIcon, второй запуск — QLocalServer,
// блокировка экрана и выход из сеанса — D-Bus (org.freedesktop.ScreenSaver, logind).
// Ключи для проверки: --shot файл.png [--shot-delay мс] [--theme dark|light] [--size ШxВ] — снимок окна и выход.

#include <clocale>
#include "../AppBridge.h"
#include "Http.h"
#include "../CoverProvider.h"
#include "../Prefs.h"
#include "../PieEd.h"
#include "../WindowFrame.h"

#include "Autostart.h"
#include "KeyBinds.h"
#include "Watchdog.h"
#include "Brain.h"
#include "ChatHistory.h"
#include "DiscordRpc.h"
#include "Ears.h"
#include "EcoMode.h"
#include "Lang.h"
#include "Launcher.h"
#include "Layout.h"
#include "LocalAi.h"
#include "Log.h"
#include "Lyrics.h"
#include "MediaNow.h"
#include "Notch.h"
#include "Notifications.h"
#include "Overlay.h"
#include "Pc.h"
#include "PieMenu.h"
#include "Platform.h"
#include "PowerMode.h"
#include "ProcessGovernor.h"
#include "ProcessMonitor.h"
#include "RemoteDesktop.h"
#include "platform/Desktop.h"
#include "Scenarios.h"
#include "ScreenTranslate.h"
#include "Security.h"
#include "Settings.h"
#include "State.h"
#include "SystemMonitor.h"
#include "Telegram.h"
#include "TextUtils.h"
#include "ThemeCore.h"

#include <QScreen>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSaveFile>
#include <QStandardPaths>
#include "Uninstall.h"
#include "Updater.h"
#include "Voice.h"
#include "Weather.h"

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDir>
#include <QFontDatabase>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QMessageBox>
#include <QQmlApplicationEngine>
#include "MemorySaver.h"
#include "Installer.h"
#include <QQmlContext>
#include <QQuickWindow>
#include <QSessionManager>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QTranslator>

#include <unistd.h>
#include <sys/stat.h>

#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

void OpenIslandPage();

float ShimScale(); // qt/linux/WinShim.cpp — настоящий масштаб основного экрана

namespace {
    // Ярлык в меню KDE (~/.local/share/applications/zaviria.desktop) и значок: по нему KDE и порталы узнают программу
    // (без него — «App info not found for 'zaviria'»). Переписываем, только если программа переехала или файла нет.
    void RegisterDesktopEntry() {
        const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        if (data.isEmpty()) return;
        const QString exe = QCoreApplication::applicationFilePath();
        const QString file = data + QStringLiteral("/applications/zaviria.desktop");
        const QString icon = data + QStringLiteral("/icons/hicolor/256x256/apps/zaviria.png");
        QString text = QStringLiteral("[Desktop Entry]\nType=Application\nName=ZAVIRIA\nGenericName=Голосовой ассистент\nGenericName[en]=Voice assistant\n"
                                      "Icon=zaviria\nExec=\"%1\"\nTerminal=false\nCategories=Utility;\nStartupWMClass=zaviria\n"
                                      // KWin даёт снимок экрана без вопросов только программам с этой строкой в ярлыке (перевод и поиск по выделению)
                                      "X-KDE-DBUS-Restricted-Interfaces=org.kde.KWin.ScreenShot2\n").arg(exe);
        QFile old(file);
        if (old.open(QIODevice::ReadOnly) && QString::fromUtf8(old.readAll()) == text && QFile::exists(icon)) return;
        old.close();
        QDir().mkpath(QFileInfo(file).absolutePath());
        QDir().mkpath(QFileInfo(icon).absolutePath());
        QImage logo(QStringLiteral(":/img/logo.png"));
        if (!logo.isNull()) logo.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(icon);
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly)) { out.write(text.toUtf8()); out.commit(); }
        Desktop::Run({ "kbuildsycoca6" }); // KDE перечитывает ярлыки — иначе KWin не узнает про разрешение на снимки до перезахода
    }

    QQuickWindow* g_window = nullptr;
    WindowFrame* g_frame = nullptr;
    QSystemTrayIcon* g_tray = nullptr;

    QString Tr(const char* ru, const char* en) { return QString::fromUtf8(Lang::IsEnglish() ? en : ru); }

    // имя локального сокета: одно на пользователя
    QString InstanceName() { return QStringLiteral("zaviria-") + QString::number(getuid()); }

    void SaveAll() { ChatHistory::SaveNow(); Config::SaveIfDirty(true); }

    void Quit() { // quit() сначала закрывает окна, а главное окно прячется в трей и отменяет выход
        SaveAll();
        QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
    }

    void ShowMain() {
        if (!g_window) return;
        if (g_window->visibility() == QWindow::Hidden) { g_window->showMaximized(); if (g_frame) g_frame->CenterNormal(1180, 800); }
        else if (g_window->visibility() == QWindow::Minimized) g_window->showNormal();
        g_window->raise();
        g_window->requestActivate();
    }

    // музыка: команда первому плееру MPRIS (браузер, Spotify, Elisa…)
    void MediaCommand(const char* method) {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.interface()) return;
        const QStringList names = bus.interface()->registeredServiceNames().value();
        for (const QString& name : names) {
            if (!name.startsWith(QStringLiteral("org.mpris.MediaPlayer2."))) continue;
            QDBusInterface player(name, QStringLiteral("/org/mpris/MediaPlayer2"), QStringLiteral("org.mpris.MediaPlayer2.Player"), bus);
            if (player.isValid()) { player.call(QDBus::NoBlock, QString::fromLatin1(method)); return; }
        }
    }

    void ToggleOverlay(const char* key, const char* def) {
        Config::SetValue("overlay", key, Config::Value("overlay", key, def) == "1" ? "0" : "1");
        Config::ForgetSection("overlay");
        Overlay::Reload();
        Notch::Reload();
    }

    // меню трея собираем заново при каждом открытии: галочки и сценарии всегда свежие
    void FillTrayMenu(QMenu* menu) {
        menu->clear();
        const Settings st = Config::Get();
        auto add = [](QMenu* m, const QString& text, auto action, bool checkable = false, bool checked = false) {
            QAction* a = m->addAction(text);
            if (checkable) { a->setCheckable(true); a->setChecked(checked); }
            QObject::connect(a, &QAction::triggered, a, action);
            return a;
        };
        QAction* open = add(menu, Tr("Открыть ", "Open ") + QString::fromStdString(Text::NameForm(st.assistant, 3)), [] { ShowMain(); });
        QFont bold = open->font();
        bold.setBold(true);
        open->setFont(bold);
        menu->addSeparator();
        add(menu, Tr("Слушать всегда", "Always listen"), [on = !st.wakeWord] { Config::Update([on](Settings& x) { x.wakeWord = on; }); }, true, st.wakeWord);
        add(menu, Tr("Микрофон", "Microphone"), [] {
            g_app.micEnabled = !g_app.micEnabled;
            Caption::Set(g_app.micEnabled ? "микрофон снова включён" : "микрофон выключен (F8 — включить)");
        }, true, g_app.micEnabled.load());
        QMenu* music = menu->addMenu(Tr("Музыка", "Music"));
        add(music, Tr("Пауза / играть", "Pause / play"), [] { MediaCommand("PlayPause"); });
        add(music, Tr("Следующий трек", "Next track"), [] { MediaCommand("Next"); });
        add(music, Tr("Предыдущий трек", "Previous track"), [] { MediaCommand("Previous"); });
        music->addSeparator();
        add(music, Tr("Без звука", "Mute"), [] { Pc::SetMute(!Pc::IsMuted()); }, true, Pc::IsMuted());
        menu->addSeparator();
        add(menu, Tr("Снимок области", "Capture area"), [] { ScreenTranslate::RunShot(); });
        add(menu, Tr("Перевести с экрана", "Translate screen"), [] { ScreenTranslate::Run(); });
        add(menu, Tr("Поиск по выделению", "Search selection"), [] { ScreenTranslate::RunSearch(); });
        add(menu, Tr("Очистить память", "Free up memory"), [] {
            std::thread([] {
                const auto r = ProcessMonitor::CleanMemory(false);
                Scenarios::SystemNotify("ZAVIRIA", Lang::IsEnglish() ? "Freed " + std::to_string(r.freed >> 20) + " MB"
                                                                     : "Освобождено " + std::to_string(r.freed >> 20) + " МБ");
            }).detach();
        });
        QMenu* scen = menu->addMenu(Tr("Сценарии", "Scenarios"));
        const auto scenarios = Scenarios::Load();
        for (size_t i = 0; i < scenarios.size() && i < 30; ++i)
            if (scenarios[i].enabled) add(scen, QString::fromStdString(scenarios[i].name), [s = scenarios[i]] { Scenarios::Run(s); });
        if (scen->isEmpty()) scen->addAction(Tr("Сценариев пока нет", "No scenarios yet"))->setEnabled(false);
        menu->addSeparator();
        add(menu, Tr("Островок", "Island"), [] { ToggleOverlay("notch", "1"); }, true, Config::Value("overlay", "notch", "1") == "1");
        add(menu, Tr("Окно нагрузки", "Performance overlay"), [] { ToggleOverlay("res", "0"); }, true, Config::Value("overlay", "res", "0") == "1");
        add(menu, Tr("Настройки", "Settings"), [] { ShowMain(); if (g_window) QMetaObject::invokeMethod(g_window, "openSettings", Qt::QueuedConnection); });
        menu->addSeparator();
        add(menu, Tr("Выход", "Quit"), [] { Quit(); });
    }

    void TrayIcon(bool show) {
        if (!g_tray) {
            if (!show || !QSystemTrayIcon::isSystemTrayAvailable()) return;
            g_tray = new QSystemTrayIcon(QIcon(QStringLiteral(":/img/logo.png")), qApp);
            auto* menu = new QMenu;
            QObject::connect(menu, &QMenu::aboutToShow, menu, [menu] { FillTrayMenu(menu); });
            FillTrayMenu(menu);
            g_tray->setContextMenu(menu);
            QObject::connect(g_tray, &QSystemTrayIcon::activated, g_tray, [](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) ShowMain();
            });
        }
        g_tray->setToolTip(QString::fromStdString(Config::Get().assistant) + Tr(" — нажми, чтобы открыть", " — click to open"));
        g_tray->setVisible(show);
    }

    // просьбы второго запуска: show | quit | standby | wake | island
    void HandleRequest(const QByteArray& request) {
        if (request == "quit") Quit();
        else if (request == "standby") PowerMode::Standby();
        else if (request == "wake") PowerMode::Wake();
        else if (request == "island") OpenIslandPage();
        else ShowMain();
    }

    bool SendToRunning(const QByteArray& request) {
        QLocalSocket socket;
        socket.connectToServer(InstanceName());
        if (!socket.waitForConnected(500)) return false;
        socket.write(request + '\n');
        socket.waitForBytesWritten(500);
        socket.disconnectFromServer();
        return true;
    }

    void ListenForRequests(QLocalServer& server) {
        QObject::connect(&server, &QLocalServer::newConnection, &server, [&server] {
            while (QLocalSocket* socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket] {
                    while (socket->canReadLine()) HandleRequest(socket->readLine().trimmed());
                });
            }
        });
        server.setSocketOptions(QLocalServer::UserAccessOption); // команды quit/standby/wake — только от своего пользователя
        if (!server.listen(InstanceName())) { // сокет остался после падения — убираем и слушаем снова
            QLocalServer::removeServer(InstanceName());
            server.listen(InstanceName());
        }
    }

    // блокировка экрана → Telegram (как WM_WTSSESSION_CHANGE)
    class LockWatcher : public QObject {
        Q_OBJECT
    public:
        explicit LockWatcher(QObject* parent) : QObject(parent) {
            QDBusConnection::sessionBus().connect(QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("/org/freedesktop/ScreenSaver"),
                                                  QStringLiteral("org.freedesktop.ScreenSaver"), QStringLiteral("ActiveChanged"), this, SLOT(onActive(bool)));
        }
    public slots:
        void onActive(bool locked) { Telegram::OnLockChanged(locked); }
    };

    std::wstring Arg(const std::wstring& args, const wchar_t* key) {
        const size_t at = args.find(key);
        if (at == std::wstring::npos) return {};
        size_t from = at + wcslen(key);
        while (from < args.size() && args[from] == L' ') ++from;
        if (from < args.size() && args[from] == L'"') {
            const size_t end = args.find(L'"', from + 1);
            return args.substr(from + 1, end == std::wstring::npos ? std::wstring::npos : end - from - 1);
        }
        const size_t end = args.find(L' ', from);
        return args.substr(from, end == std::wstring::npos ? std::wstring::npos : end - from);
    }

    int ToInt(const std::wstring& s) { return std::wcstol(s.c_str(), nullptr, 10); }

    // строка аргументов как GetCommandLineW: значения с пробелами — в кавычках
    std::wstring CommandLine(int argc, char* argv[]) {
        std::wstring out;
        for (int i = 0; i < argc; ++i) {
            std::wstring a = Os::FromUtf8(argv[i]);
            if (a.find(L' ') != std::wstring::npos) a = L'"' + a + L'"';
            if (!out.empty()) out += L' ';
            out += a;
        }
        return out;
    }

    // предупреждения Qt и ошибки QML — в zaviria.log
    void QtLog(QtMsgType type, const QMessageLogContext&, const QString& text) {
        if (type == QtDebugMsg) return;
        Log::Write("qt: " + text.toStdString());
    }
}

// шестерёнка в островке (LegacyHooks): главное окно + страница «Островок»
void OpenIslandPage() {
    QMetaObject::invokeMethod(qApp, [] { ShowMain(); if (g_window) QMetaObject::invokeMethod(g_window, "openIslandSettings", Qt::QueuedConnection); }, Qt::QueuedConnection);
}

void HideMainWindowToTray() {
    TrayIcon(true);
    if (g_window) g_window->hide();
}

int main(int argc, char* argv[]) {
    Http::LocalToken(); // ключ помощников — в окружение, пока потоков ещё нет
    umask(077); // настройки, журналы, ключи и данные Ави — только для своего пользователя (и у помощников: нейросеть, голос)
    const std::wstring args = CommandLine(argc, argv);
    const bool autostart = args.find(Autostart::kFlag) != std::wstring::npos;
    Layout::Migrate();
    Autostart::Migrate();
    if (args.find(Lyrics::kTestFlag) != std::wstring::npos) return Lyrics::RunTest(args);
    Security::HardenDllSearch();

    const std::wstring shotPath = Arg(args, L"--shot ");
    const bool shotMode = !shotPath.empty();

    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QQuickWindow::setDefaultAlphaBuffer(false);
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering); // при 125% текст Qt Quick иначе мыльный
    QGuiApplication::setDesktopFileName(QStringLiteral("zaviria")); // значок и группировка окна в панели KDE
    qInstallMessageHandler(QtLog);
    QApplication app(argc, argv);
    // Qt в Linux включает язык системы целиком: strtod/printf начинают ждать «12,5» вместо «12.5» и ломают JSON, настройки и погоду
    std::setlocale(LC_NUMERIC, "C");
    // масштаб экрана (1, 1.25…): окна поверх экрана рисуют в пикселях. Не QScreen::devicePixelRatio — в Wayland он целый (2 при 125%)
    Theme::SetSystemDpi(ShimScale());
    QApplication::setApplicationName(QStringLiteral("ZAVIRIA"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/img/logo.png")));
    if (args.find(L"--install") != std::wstring::npos) return RunInstaller(app); // окно установщика из ZAVIRIA-Setup.run
    if (!shotMode) RegisterDesktopEntry();

    QLocalServer server;
    if (!shotMode) {
        if (args.find(L"--quit") != std::wstring::npos) { SendToRunning("quit"); return 0; } // закрыть запущенную копию как «Выход» в трее
        const QByteArray request = args.find(L"--standby") != std::wstring::npos ? "standby" : args.find(L"--wake") != std::wstring::npos ? "wake" : "show";
        if (SendToRunning(request)) return 0; // уже запущена — показали её
        ListenForRequests(server);
    }

    if (const auto changed = Security::ChangedFiles(); !changed.empty()) {
        QString text = QStringLiteral("Файлы программы изменились и не совпадают с контрольными суммами:\n\n");
        for (const auto& name : changed) text += QString::fromStdString(name) + '\n';
        text += QStringLiteral("\nЭто может быть вирус или неполное обновление. Лучше переустановить ZAVIRIA.\n\nЗапустить всё равно?");
        if (QMessageBox::warning(nullptr, QStringLiteral("ZAVIRIA: файлы изменены"), text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return 0;
        Security::AcceptChangedFiles();
    }

    Config::RestoreBackup();
    Config::Load();
    Lang::Reload();
    EcoMode::RecoverAfterCrash();
    Config::StartBackups();
    if (!shotMode) RemoteDesktop::KeepForPhone();

    { // свои шрифты (почерки и др.) — сразу, чтобы список шрифтов показывал каждый своим видом
        const QDir dir(QString::fromStdWString(Text::RuntimeDirectory()) + QStringLiteral("/fonts"));
        for (const QString& f : dir.entryList({ QStringLiteral("*.ttf"), QStringLiteral("*.otf") }, QDir::Files))
            QFontDatabase::addApplicationFont(dir.filePath(f));
    }
    QApplication::setQuitOnLastWindowClosed(false);
    // выход из сеанса KDE: сохраняем всё заранее
    QObject::connect(&app, &QGuiApplication::commitDataRequest, &app, [](QSessionManager&) { SaveAll(); });

    QTranslator translator;
    if (Lang::IsEnglish() && translator.load(QStringLiteral(":/i18n/zaviria_en.qm"))) QApplication::installTranslator(&translator);
    new LockWatcher(&app);

    WindowFrame frame;
    AppBridge bridge(nullptr);
    auto* covers = new CoverProvider; // владеет движок QML
    bridge.SetFrame(&frame);
    bridge.SetCovers(covers);
    if (const std::wstring bd = Arg(args, L"--backdrop "); shotMode && !bd.empty()) // снимок фона: --backdrop 24|30|31|32 (в памяти, ini не пишется)
        Config::Update([&](Settings& x) { x.backdrop = static_cast<Backdrop>(ToInt(bd)); }, false);
    const std::wstring theme = Arg(args, L"--theme ");
    if (theme == L"light") bridge.SetThemeOverride(1);
    if (theme == L"dark") bridge.SetThemeOverride(0);

    if (!shotMode) { // ядро — тот же порядок, что в Windows
        Voice::Start();
        Brain::Start();
        Scenarios::StartTriggers();
        Ears::Start();
        Launcher::Start();
        Weather::Start();
        SystemMonitor::Start();
        Notifications::Start();
        ProcessMonitor::StartMemoryGuard();
        ProcessGovernor::Start();
        MediaNow::Start();
        Notch::Start();
        Overlay::Start();
        PieMenu::Start();
        ScreenTranslate::Start();
        Telegram::Start();
        DiscordRpc::Start();
        KeyBinds::Start(); // особые клавиши: мышь поверх игры и свои сочетания
        Watchdog::Start(); // присматривает за островком и оверлеем: завис — перезапуск
        Ai::Start();
    } else { // снимок: без микрофона, голоса и бота, но с погодой и музыкой для живой картинки
        Weather::Start();
        SystemMonitor::Start();
        MediaNow::Start();
        if (const std::wstring dump = Arg(args, L"--notchdump "); !dump.empty()) { Notch::Start(); Notch::Dump(Text::ToUtf8(dump)); } // картинки состояний островка
        if (const std::wstring dump = Arg(args, L"--overlaydump "); !dump.empty()) { Overlay::Start(); Overlay::Dump(Text::ToUtf8(dump)); } // картинка окна нагрузки
        if (const std::wstring ask = Arg(args, L"--ask "); !ask.empty()) { // проверка ленты: вопрос без микрофона и голоса
            Brain::Start();
            const std::string question = Text::ToUtf8(ask);
            QTimer::singleShot(800, [question] { Brain::Submit(question); });
        }
    }

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("cover"), covers);
    engine.addImageProvider(QStringLiteral("glyph"), new GlyphProvider);
    engine.addImageProvider(QStringLiteral("res"), new ResProvider);
    engine.addImageProvider(QStringLiteral("pieicon"), new PieIconProvider);
    QObject::connect(Prefs::instance(), &Prefs::languageChanged, &engine, [&engine, &translator] {
        QApplication::removeTranslator(&translator);
        if (Lang::IsEnglish() && translator.load(QStringLiteral(":/i18n/zaviria_en.qm"))) QApplication::installTranslator(&translator);
        engine.retranslate();
    });
    engine.rootContext()->setContextProperty(QStringLiteral("startTab"), ToInt(Arg(args, L"--tab ")));
    engine.rootContext()->setContextProperty(QStringLiteral("startPage"), QString::fromStdWString(Arg(args, L"--page ")));
    engine.rootContext()->setContextProperty(QStringLiteral("shotMode"), shotMode);
    { // снимок мастера/обучения: --wizard N, --tour N (без ключа — -1)
        const std::wstring wz = Arg(args, L"--wizard "), tr = Arg(args, L"--tour ");
        engine.rootContext()->setContextProperty(QStringLiteral("startWizard"), wz.empty() ? -1 : ToInt(wz));
        engine.rootContext()->setContextProperty(QStringLiteral("startTour"), tr.empty() ? -1 : ToInt(tr));
    }
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Zaviria", "Main");
    if (engine.rootObjects().isEmpty()) return 1;
    g_window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!g_window) return 1;
    MemorySaver::Attach(g_window, &engine);
    frame.Attach(g_window);
    g_frame = &frame;

    const std::wstring size = Arg(args, L"--size ");
    if (shotMode) {
        int w = 1280, h = 800;
        if (!size.empty()) std::swscanf(size.c_str(), L"%dx%d", &w, &h);
        g_window->resize(w, h);
        g_window->show();
        const int delay = Arg(args, L"--shot-delay ").empty() ? 5000 : ToInt(Arg(args, L"--shot-delay "));
        QTimer::singleShot(delay, &app, [shotPath] {
            const QImage image = g_window->grabWindow();
            const bool ok = image.save(QString::fromStdWString(shotPath));
            Log::Write(std::string("снимок окна: ") + (ok ? "сохранён " : "не сохранился ") + Text::ToUtf8(shotPath));
            QCoreApplication::exit(ok ? 0 : 2);
        });
    } else if (autostart || Config::Value("app", "start_hidden", "0") == "1") {
        TrayIcon(true);
    } else {
        ShowMain();
    }

    const int code = app.exec();
    g_frame = nullptr;

    g_app.running = false;
    Log::Write("выход: начинаю");
    std::thread([] {
        Os::SleepMs(3000);
        Log::Write("выход: завис дольше 3 с — закрываюсь принудительно");
        std::_Exit(0);
    }).detach();
    SaveAll();
    if (!shotMode) {
        EcoMode::Shutdown();
        Voice::Stop();
        Ears::Shutdown();
        Voice::Shutdown();
        Scenarios::StopTriggers();
        Brain::Shutdown();
        Config::BackupNow();
    }
    TrayIcon(false);
    Log::Write("выход: всё остановлено");
    std::_Exit(code); // всё сохранено; деструкторы библиотек (драйвер, Qt-рендер) не ждём — как TerminateProcess в Windows
}

#include "main.moc"
