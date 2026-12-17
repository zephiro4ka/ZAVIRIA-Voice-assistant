// ZAVIRIA — точка входа интерфейса на Qt Quick.
// Ядро (слух, голос, нейросеть, Telegram, телефон…) запускается так же, как в старом ZAVIRIA.cpp;
// окно и экраны — QML (папка qml/), связь с ядром — AppBridge.
// Ключи для проверки: --shot файл.png [--shot-delay мс] [--theme dark|light] [--size ШxВ] — снимок окна и выход.

#include "AppBridge.h"
#include "Http.h"
#include "KeyBinds.h"
#include "Watchdog.h"
#include "CoverProvider.h"
#include "Prefs.h"
#include "PieEd.h"
#include "WindowFrame.h"

#include "Autostart.h"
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
#include "LookFile.h"
#include "Lyrics.h"
#include "MediaNow.h"
#include "Notch.h"
#include "Notifications.h"
#include "Overlay.h"
#include "Pc.h"
#include "PieMenu.h"
#include "PowerMode.h"
#include "ProcessGovernor.h"
#include "ProcessMonitor.h"
#include "RemoteDesktop.h"
#include "Scenarios.h"
#include "ScreenTranslate.h"
#include "Security.h"
#include "Settings.h"
#include "State.h"
#include "SystemMonitor.h"
#include "Telegram.h"
#include "TextUtils.h"
#include "ThemeCore.h"
#include "Uninstall.h"
#include "Updater.h"
#include "Voice.h"
#include "Weather.h"
#include "Resource.h"

#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlApplicationEngine>
#include "MemorySaver.h"
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <QTranslator>

#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

namespace {
    constexpr UINT kTrayMessage = WM_APP + 7;
    constexpr UINT kStandbyMessage = WM_APP + 8; // ярлык «Выключить (Аня на связи)» → уже запущенной копии
    constexpr UINT kShowMessage = WM_APP + 9;    // запустили второй раз — показать первую
    constexpr UINT kWakeMessage = WM_APP + 10;   // «--wake» — включить экран и звук обратно
    constexpr UINT kOpenIslandPage = WM_APP + 12;

    HWND g_helper = nullptr;        // скрытое окно «ZaviriaWindow»: второй запуск, трей, блокировка, просьбы install-pc.ps1
    QQuickWindow* g_window = nullptr;
    WindowFrame* g_frame = nullptr;
    bool g_trayIcon = false;

    void TrayIcon(bool show) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = g_helper;
        nid.uID = 1;
        if (!show) {
            if (g_trayIcon) Shell_NotifyIconW(NIM_DELETE, &nid);
            g_trayIcon = false;
            return;
        }
        if (g_trayIcon) return;
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = kTrayMessage;
        nid.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_SMALL), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        wcsncpy_s(nid.szTip, (Text::ToWide(Config::Get().assistant) + L" — нажми, чтобы открыть").c_str(), _TRUNCATE);
        g_trayIcon = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
    }

    void ShowMain() {
        if (!g_window) return;
        if (g_window->visibility() == QWindow::Hidden) { g_window->showMaximized(); if (g_frame) g_frame->CenterNormal(1180, 800); }
        else if (g_window->visibility() == QWindow::Minimized) ShowWindow(reinterpret_cast<HWND>(g_window->winId()), SW_RESTORE); // вернуть прежний вид, а не всегда во весь экран
        g_window->raise();
        g_window->requestActivate();
        SetForegroundWindow(reinterpret_cast<HWND>(g_window->winId()));
    }

    std::wstring Tr(const wchar_t* ru, const wchar_t* en) { return Lang::IsEnglish() ? en : ru; }

    // Тёмные системные меню: недокументированные функции uxtheme (так делают Проводник и Notepad++), с Windows 10 1903
    void DarkMenus() {
        static bool done = false;
        if (done) return;
        done = true;
        const HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!ux) return;
        using SetMode = int(WINAPI*)(int);
        using AllowWnd = bool(WINAPI*)(HWND, bool);
        using Flush = void(WINAPI*)();
        const auto setMode = reinterpret_cast<SetMode>(GetProcAddress(ux, MAKEINTRESOURCEA(135)));
        const auto allow = reinterpret_cast<AllowWnd>(GetProcAddress(ux, MAKEINTRESOURCEA(133)));
        const auto flush = reinterpret_cast<Flush>(GetProcAddress(ux, MAKEINTRESOURCEA(136)));
        if (setMode) setMode(2); // ForceDark
        if (allow && g_helper) allow(g_helper, true);
        if (flush) flush();
    }

    // Значок пункта меню: глиф Segoe Fluent Icons (запасной — Segoe MDL2 Assets) белым в 32-битном DIB с альфой
    HBITMAP GlyphBitmap(wchar_t glyph) {
        const int size = GetSystemMetrics(SM_CXSMICON);
        BITMAPINFO bi{};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB };
        void* bits = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bmp || !bits) { DeleteDC(dc); return nullptr; }
        const HGDIOBJ oldBmp = SelectObject(dc, bmp);
        HFONT font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe Fluent Icons");
        const HGDIOBJ oldFont = SelectObject(dc, font);
        wchar_t face[LF_FACESIZE]{};
        GetTextFaceW(dc, LF_FACESIZE, face);
        if (wcscmp(face, L"Segoe Fluent Icons") != 0) {
            SelectObject(dc, oldFont);
            DeleteObject(font);
            font = CreateFontW(-size, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe MDL2 Assets");
            SelectObject(dc, font);
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT r{ 0, 0, size, size };
        DrawTextW(dc, &glyph, 1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        auto* px = static_cast<uint32_t*>(bits);
        for (int i = 0; i < size * size; ++i) {
            const uint32_t c = px[i];
            const uint32_t a = (std::max)({ c & 0xFF, (c >> 8) & 0xFF, (c >> 16) & 0xFF }) * 235 / 255; // предумноженный белый
            px[i] = (a << 24) | (a << 16) | (a << 8) | a;
        }
        SelectObject(dc, oldFont);
        DeleteObject(font);
        SelectObject(dc, oldBmp);
        DeleteDC(dc);
        return bmp;
    }

    enum TrayCmd : UINT {
        kOpen = 1, kQuit, kSettings, kListen, kMic, kPlay, kNext, kPrev, kMute, kShot, kTranslate, kSearch, kClean,
        kIsland, kLoad, kScenario = 1000
    };

    void MediaKey(WORD vk) {
        INPUT in[2]{};
        in[0].type = in[1].type = INPUT_KEYBOARD;
        in[0].ki.wVk = in[1].ki.wVk = vk;
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
    }

    void ToggleOverlay(const char* key, const char* def) {
        Config::SetValue("overlay", key, Config::Value("overlay", key, def) == "1" ? "0" : "1");
        Config::ForgetSection("overlay");
        Overlay::Reload();
        Notch::Reload();
    }

    void TrayMenu() {
        DarkMenus();
        std::vector<HBITMAP> bitmaps;
        auto add = [&](HMENU m, UINT id, const std::wstring& text, wchar_t glyph, bool checked = false, HMENU sub = nullptr) {
            MENUITEMINFOW mi{ sizeof(mi) };
            mi.fMask = MIIM_STRING | MIIM_ID | MIIM_STATE | (glyph ? MIIM_BITMAP : 0u) | (sub ? MIIM_SUBMENU : 0u);
            mi.wID = id;
            mi.fState = (checked ? MFS_CHECKED : 0u) | (id == kOpen ? MFS_DEFAULT : 0u);
            mi.dwTypeData = const_cast<wchar_t*>(text.c_str());
            mi.hSubMenu = sub;
            if (glyph) { mi.hbmpItem = GlyphBitmap(glyph); bitmaps.push_back(mi.hbmpItem); }
            InsertMenuItemW(m, GetMenuItemCount(m), TRUE, &mi);
        };
        auto line = [](HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
        const Settings st = Config::Get();

        HMENU music = CreatePopupMenu();
        add(music, kPlay, Tr(L"Пауза / играть", L"Pause / play"), L'');
        add(music, kNext, Tr(L"Следующий трек", L"Next track"), L'');
        add(music, kPrev, Tr(L"Предыдущий трек", L"Previous track"), L'');
        line(music);
        add(music, kMute, Tr(L"Без звука", L"Mute"), L'', Pc::IsMuted());

        HMENU scen = CreatePopupMenu();
        const auto scenarios = Scenarios::Load();
        for (size_t i = 0; i < scenarios.size() && i < 30; ++i)
            if (scenarios[i].enabled) add(scen, kScenario + static_cast<UINT>(i), Text::ToWide(scenarios[i].name), L'');
        if (GetMenuItemCount(scen) == 0) AppendMenuW(scen, MF_STRING | MF_GRAYED, 0, Tr(L"Сценариев пока нет", L"No scenarios yet").c_str());

        HMENU menu = CreatePopupMenu();
        add(menu, kOpen, Tr(L"Открыть ", L"Open ") + Text::ToWide(Text::NameForm(st.assistant, 3)), L'');
        line(menu);
        add(menu, kListen, Tr(L"Слушать всегда", L"Always listen"), L'', st.wakeWord);
        add(menu, kMic, Tr(L"Микрофон", L"Microphone"), L'', g_app.micEnabled.load());
        add(menu, 0, Tr(L"Музыка", L"Music"), L'', false, music);
        line(menu);
        add(menu, kShot, Tr(L"Снимок области\tCtrl+Alt", L"Capture area\tCtrl+Alt"), L'');
        add(menu, kTranslate, Tr(L"Перевести с экрана", L"Translate screen"), L'');
        add(menu, kSearch, Tr(L"Поиск по выделению", L"Search selection"), L'');
        add(menu, kClean, Tr(L"Очистить память", L"Free up memory"), L'');
        add(menu, 0, Tr(L"Сценарии", L"Scenarios"), L'', false, scen);
        line(menu);
        add(menu, kIsland, Tr(L"Островок", L"Island"), L'', Config::Value("overlay", "notch", "1") == "1");
        add(menu, kLoad, Tr(L"Окно нагрузки", L"Performance overlay"), L'', Config::Value("overlay", "res", "0") == "1");
        add(menu, kSettings, Tr(L"Настройки", L"Settings"), L'');
        line(menu);
        add(menu, kQuit, Tr(L"Выход", L"Quit"), L'');

        POINT pt;
        GetCursorPos(&pt);
        SetForegroundWindow(g_helper);
        const UINT choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_helper, nullptr);
        PostMessageW(g_helper, WM_NULL, 0, 0); // иначе меню трея иногда не закрывается со второго раза
        DestroyMenu(menu); // вместе с подменю
        for (HBITMAP b : bitmaps) if (b) DeleteObject(b);

        switch (choice) {
        case kOpen: ShowMain(); break;
        case kQuit: // quit() в Qt 6 сначала закрывает окна, а главное окно прячется в трей и отменяет выход
            ChatHistory::SaveNow();
            Config::SaveIfDirty(true);
            QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
            break;
        case kSettings: ShowMain(); if (g_window) QMetaObject::invokeMethod(g_window, "openSettings", Qt::QueuedConnection); break;
        case kListen: Config::Update([on = !st.wakeWord](Settings& x) { x.wakeWord = on; }); break;
        case kMic:
            g_app.micEnabled = !g_app.micEnabled;
            Caption::Set(g_app.micEnabled ? "микрофон снова включён" : "микрофон выключен (F8 — включить)");
            break;
        case kPlay: MediaKey(VK_MEDIA_PLAY_PAUSE); break;
        case kNext: MediaKey(VK_MEDIA_NEXT_TRACK); break;
        case kPrev: MediaKey(VK_MEDIA_PREV_TRACK); break;
        case kMute: Pc::SetMute(!Pc::IsMuted()); break;
        case kShot: ScreenTranslate::RunShot(); break;
        case kTranslate: ScreenTranslate::Run(); break;
        case kSearch: ScreenTranslate::RunSearch(); break;
        case kClean:
            std::thread([] {
                const auto r = ProcessMonitor::CleanMemory(false);
                Scenarios::SystemNotify("ZAVIRIA", Lang::IsEnglish() ? "Freed " + std::to_string(r.freed >> 20) + " MB"
                                                                     : "Освобождено " + std::to_string(r.freed >> 20) + " МБ");
            }).detach();
            break;
        case kIsland: ToggleOverlay("notch", "1"); break;
        case kLoad: ToggleOverlay("res", "0"); break;
        default:
            if (choice >= kScenario && choice - kScenario < scenarios.size()) Scenarios::Run(scenarios[choice - kScenario]);
        }
    }

    LRESULT CALLBACK HelperProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        static const UINT kSaveNow = RegisterWindowMessageW(L"ZAVIRIA.SaveNow");
        static const UINT kQuitNow = RegisterWindowMessageW(L"ZAVIRIA.Quit"); // от «ZAVIRIA.exe --quit» и скрипта установки: обычный выход
        if (msg == kSaveNow) { ChatHistory::SaveNow(); Config::SaveIfDirty(true); return 1; }
        if (msg == kQuitNow) { ChatHistory::SaveNow(); Config::SaveIfDirty(true); QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection); return 1; }
        switch (msg) {
        case WM_QUERYENDSESSION:
            ChatHistory::SaveNow();
            Config::SaveIfDirty(true);
            return TRUE;
        case WM_ENDSESSION:
            if (wParam) { ChatHistory::SaveNow(); Config::SaveIfDirty(true); }
            return 0;
        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_LOCK) Telegram::OnLockChanged(true);
            if (wParam == WTS_SESSION_UNLOCK) Telegram::OnLockChanged(false);
            return 0;
        case kStandbyMessage: PowerMode::Standby(); return 0;
        case kWakeMessage: PowerMode::Wake(); return 0;
        case kShowMessage:
        case kOpenIslandPage: ShowMain(); if (g_window) QMetaObject::invokeMethod(g_window, "openIslandSettings", Qt::QueuedConnection); return 0;
        case kTrayMessage:
            if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_LBUTTONDBLCLK) ShowMain();
            if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) TrayMenu();
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    HWND CreateHelper(HINSTANCE instance) {
        WNDCLASSEXW wc{ sizeof(wc) };
        wc.lpfnWndProc = HelperProc;
        wc.hInstance = instance;
        wc.lpszClassName = L"ZaviriaWindow";
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_ZAVIRIA));
        RegisterClassExW(&wc);
        // обычное (не message-only) скрытое окно: его находит FindWindowW у второго запуска и у install-pc.ps1
        return CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"ZAVIRIA", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    }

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
}

namespace {
    // предупреждения Qt и ошибки QML — в zaviria.log (у оконной программы нет консоли)
    void QtLog(QtMsgType type, const QMessageLogContext&, const QString& text) {
        if (type == QtDebugMsg) return;
        Log::Write("qt: " + text.toStdString());
    }
}

void HideMainWindowToTray() {
    TrayIcon(true);
    if (g_window) g_window->hide();
}

int main(int argc, char* argv[]) {
    Http::LocalToken(); // ключ помощников — в окружение, пока потоков ещё нет
    const std::wstring args = GetCommandLineW();
    const bool autostart = args.find(Autostart::kFlag) != std::wstring::npos;
    Layout::Migrate();
    Autostart::Migrate();
    if (args.find(Lyrics::kTestFlag) != std::wstring::npos) return Lyrics::RunTest(args);
    if (args.find(L"--clean-memory") != std::wstring::npos) return ProcessMonitor::CleanAsAdmin();
    if (args.find(Uninstall::kUninstallFlag) != std::wstring::npos) return Uninstall::RunUninstall();
    std::thread(Uninstall::RegisterApp).detach();

    Security::HardenDllSearch();
    AddDllDirectory(Text::RuntimeDirectory().c_str()); // модули Qt из runtime
    if (const auto changed = Security::ChangedFiles(); !changed.empty()) {
        std::wstring text = L"Файлы программы изменились и не совпадают с контрольными суммами:\n\n";
        for (const auto& name : changed) text += Text::ToWide(name) + L"\n";
        text += L"\nЭто может быть вирус или неполное обновление. Лучше проверить компьютер антивирусом и переустановить ZAVIRIA.\n\nЗапустить всё равно?";
        if (MessageBoxW(nullptr, text.c_str(), L"ZAVIRIA: файлы изменены", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
        Security::AcceptChangedFiles();
    }

    const std::wstring shotPath = Arg(args, L"--shot ");
    const bool shotMode = !shotPath.empty();
    if (!shotMode) {
        if (args.find(L"--quit") != std::wstring::npos) { // закрыть запущенную копию как «Выход» в трее
            if (const HWND running = FindWindowW(L"ZaviriaWindow", nullptr)) PostMessageW(running, RegisterWindowMessageW(L"ZAVIRIA.Quit"), 0, 0);
            return 0;
        }
        if (const HWND running = FindWindowW(L"ZaviriaWindow", nullptr)) {
            const UINT message = args.find(L"--standby") != std::wstring::npos ? kStandbyMessage
                               : args.find(L"--wake") != std::wstring::npos ? kWakeMessage : kShowMessage;
            PostMessageW(running, message, 0, 0);
            return 0;
        }
        if (Updater::ApplyPendingAtStartup()) return 0;
    }
    Config::RestoreBackup();
    Config::Load();
    Lang::Reload();
    EcoMode::RecoverAfterCrash();
    Config::StartBackups();
    if (!shotMode) { Updater::Start(); RemoteDesktop::KeepForPhone(); }

    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QQuickWindow::setDefaultAlphaBuffer(false);
    qInstallMessageHandler(QtLog);
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("ZAVIRIA"));
    { // свои шрифты (почерки и др.) — сразу, чтобы список шрифтов показывал каждый своим видом
        const QDir dir(QString::fromStdWString(Text::RuntimeDirectory()) + QStringLiteral("/fonts"));
        for (const QString& f : dir.entryList({ QStringLiteral("*.ttf"), QStringLiteral("*.otf") }, QDir::Files))
            QFontDatabase::addApplicationFont(dir.filePath(f));
    }
    QGuiApplication::setQuitOnLastWindowClosed(false);

    QTranslator translator;
    if (Lang::IsEnglish() && translator.load(QStringLiteral(":/i18n/zaviria_en.qm"))) QGuiApplication::installTranslator(&translator);

    g_helper = CreateHelper(GetModuleHandleW(nullptr));
    WTSRegisterSessionNotification(g_helper, NOTIFY_FOR_THIS_SESSION);

    WindowFrame frame;
    AppBridge bridge(nullptr);
    auto* covers = new CoverProvider; // владеет движок QML
    bridge.SetFrame(&frame);
    bridge.SetCovers(covers);
    if (const std::wstring bd = Arg(args, L"--backdrop "); shotMode && !bd.empty()) // снимок фона: --backdrop 24|30|31|32 (в памяти, ini не пишется)
        Config::Update([&](Settings& x) { x.backdrop = static_cast<Backdrop>(_wtoi(bd.c_str())); }, false);
    const std::wstring theme = Arg(args, L"--theme ");
    if (theme == L"light") bridge.SetThemeOverride(1);
    if (theme == L"dark") bridge.SetThemeOverride(0);

    if (!shotMode) { // ядро — тот же порядок, что в старом главном цикле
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
        if (const std::wstring ask = Arg(args, L"--ask "); !ask.empty()) { // проверка ленты: вопрос Ави без микрофона и голоса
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
        QGuiApplication::removeTranslator(&translator);
        if (Lang::IsEnglish() && translator.load(QStringLiteral(":/i18n/zaviria_en.qm"))) QGuiApplication::installTranslator(&translator);
        engine.retranslate();
    });
    engine.rootContext()->setContextProperty(QStringLiteral("startTab"), _wtoi(Arg(args, L"--tab ").c_str()));
    engine.rootContext()->setContextProperty(QStringLiteral("startPage"), QString::fromStdWString(Arg(args, L"--page ")));
    engine.rootContext()->setContextProperty(QStringLiteral("shotMode"), shotMode);
    { // снимок мастера/обучения: --wizard N, --tour N (без ключа — -1)
        const std::wstring wz = Arg(args, L"--wizard "), tr = Arg(args, L"--tour ");
        engine.rootContext()->setContextProperty(QStringLiteral("startWizard"), wz.empty() ? -1 : _wtoi(wz.c_str()));
        engine.rootContext()->setContextProperty(QStringLiteral("startTour"), tr.empty() ? -1 : _wtoi(tr.c_str()));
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
        if (!size.empty()) swscanf_s(size.c_str(), L"%dx%d", &w, &h);
        g_window->resize(w, h);
        g_window->show();
        const int delay = Arg(args, L"--shot-delay ").empty() ? 5000 : _wtoi(Arg(args, L"--shot-delay ").c_str());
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
        Sleep(3000);
        Log::Write("выход: завис дольше 3 с — закрываюсь принудительно");
        TerminateProcess(GetCurrentProcess(), 0);
    }).detach();
    ChatHistory::SaveNow();
    Config::SaveIfDirty(true);
    if (!shotMode) {
        EcoMode::Shutdown();
        Voice::Stop();
        Ears::Shutdown();
        Voice::Shutdown();
        Scenarios::StopTriggers();
        Brain::Shutdown();
        Config::BackupNow();
    }
    WTSUnRegisterSessionNotification(g_helper);
    TrayIcon(false);
    Log::Write("выход: всё остановлено");
    // Всё сохранено. Не ExitProcess: он выгружает DLL (nvml, хуки OBS, драйвер, Qt-рендер) под замком загрузчика,
    // и процесс иногда навсегда зависал с окном «не отвечает». Завершаемся сразу.
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
}
