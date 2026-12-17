#include "WinShim.h"

#include "../../platform/Desktop.h"

#include <QBackingStore>
#include <QAction>
#include <QDrag>
#include <QFileInfo>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QKeyEvent>
#include <QMimeDatabase>
#include <QFile>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <QWindow>
#include <QtMath>

#include <LayerShellQt/Window>
#include <KGlobalAccel>

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <time.h>
#include <vector>

#include <sys/stat.h>

namespace {
    class Host;

    struct Win {
        WNDPROC proc = nullptr;
        std::thread::id owner;
        QPointer<Host> host;            // живёт в главном потоке
        DWORD exStyle = 0;
        bool visible = false;
        int x = 0, y = 0, w = 0, h = 0; // пиксели экрана
        int ax = 0, ay = 0;             // где окно стоит сейчас (главный поток уже применил)
        std::vector<std::wstring> dropped;
        QImage frame;                   // последний кадр, ещё не нарисованный
        int canvasW = 0, canvasH = 0, fx = 0, fy = 0; // окно больше кадра (см. ShimPresent)
        bool keyboard = false;
        bool framePending = false;
        RECT input{};
        bool inputSet = false;          // false — ловит мышь всем окном
        bool inputDirty = false;
        bool hand = false;
    };

    std::mutex g_mutex;
    std::condition_variable g_wake;
    std::map<std::thread::id, std::deque<MSG>> g_queues;
    std::map<std::wstring, WNDPROC> g_classes;
    struct Pointer { Win* over = nullptr; POINT pos{ -100000, -100000 }; bool lmb = false, rmb = false; } g_pointer;
    // Wayland не шлёт Leave, если окно спрятали или оно перестало ловить мышь, — иначе осталась бы «призрачная» мышь
    void ForgetPointer(Win* win) { // под g_mutex
        if (g_pointer.over != win) return;
        g_pointer.over = nullptr;
        g_pointer.pos = { -100000, -100000 };
        g_pointer.lmb = g_pointer.rmb = false;
    }
    thread_local Win* t_dispatching = nullptr;

    // экран — только из главного потока, здесь копия
    struct ScreenInfo { int w = 1920, h = 1080; float scale = 1.0f; bool ready = false; } g_screen;

    template <class F> void OnGui(F&& f, bool wait) {
        if (!qApp) return;
        if (QThread::currentThread() == qApp->thread()) { f(); return; }
        QMetaObject::invokeMethod(qApp, std::forward<F>(f), wait ? Qt::BlockingQueuedConnection : Qt::QueuedConnection);
    }

    // Настоящий масштаб экрана (1.25 при 125%). QScreen в Wayland знает только целый (2), а окна рисуются с дробным —
    // кадр под «2» KDE ужимал: островок мылился, мышь и щелчки попадали не туда. Берём из настроек KWin, точнее — у самого окна
    float g_learnedScale = 0; // масштаб, который KDE сообщил нашему окну на основном экране
    float KwinScale(const QString& connector) {
        QFile file(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/kwinoutputconfig.json"));
        if (!file.open(QIODevice::ReadOnly)) return 0;
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        for (const QJsonValue& section : doc.array()) {
            if (section[QStringLiteral("name")].toString() != QLatin1String("outputs")) continue;
            for (const QJsonValue& out : section[QStringLiteral("data")].toArray())
                if (out[QStringLiteral("connectorName")].toString() == connector) return static_cast<float>(out[QStringLiteral("scale")].toDouble());
        }
        return 0;
    }
    void ReadScreen() { // в главном потоке
        QScreen* s = QGuiApplication::primaryScreen();
        if (!s) return;
        float scale = g_learnedScale;
        if (scale < 0.5f || scale > 8.0f) scale = KwinScale(s->name());
        if (scale < 0.5f || scale > 8.0f) scale = static_cast<float>(s->devicePixelRatio());
        std::lock_guard lock(g_mutex);
        g_screen.scale = scale;
        g_screen.w = static_cast<int>(s->geometry().width() * g_screen.scale + 0.5);
        g_screen.h = static_cast<int>(s->geometry().height() * g_screen.scale + 0.5);
        g_screen.ready = true;
    }
    void EnsureScreen() {
        { std::lock_guard lock(g_mutex); if (g_screen.ready) return; }
        OnGui([] {
            ReadScreen();
            static bool watching = false;
            if (watching) return;
            watching = true;
            auto watch = [](QScreen* s) {
                if (!s) return;
                QObject::connect(s, &QScreen::geometryChanged, qApp, [] { ReadScreen(); });
                QObject::connect(s, &QScreen::physicalDotsPerInchChanged, qApp, [] { ReadScreen(); });
            };
            watch(QGuiApplication::primaryScreen());
            QObject::connect(qApp, &QGuiApplication::primaryScreenChanged, qApp, [watch](QScreen* s) { ReadScreen(); watch(s); });
        }, true);
    }

    void Post(Win* w, UINT message, WPARAM wp, LPARAM lp) {
        {
            std::lock_guard lock(g_mutex);
            auto& q = g_queues[w->owner];
            // мышь движется часто — держим в очереди только последнее движение
            if (message == WM_MOUSEMOVE && !q.empty() && q.back().message == WM_MOUSEMOVE && q.back().hwnd == w) q.back() = { w, message, wp, lp };
            else q.push_back({ w, message, wp, lp });
        }
        g_wake.notify_all();
    }

    bool IsWayland() { return QGuiApplication::platformName().startsWith(QLatin1String("wayland")); }

    class Host;
    std::vector<QPointer<Host>>& Hosts() { static std::vector<QPointer<Host>> v; return v; } // в главном потоке
    void RehomeAll();

    // После сна KDE пересоздаёт экраны: окно уезжало на другой монитор, масштаб путался — островок прыгал и тормозил.
    // Сон замечаем по часам: CLOCK_BOOTTIME идёт и во сне, CLOCK_MONOTONIC — нет
    void WatchSleep() {
        static bool started = false;
        if (started) return;
        started = true;
        auto* timer = new QTimer(qApp);
        timer->setInterval(2000);
        QObject::connect(timer, &QTimer::timeout, qApp, [] {
            const auto ms = [](clockid_t id) { timespec t{}; clock_gettime(id, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; };
            static long long s_gap = ms(CLOCK_BOOTTIME) - ms(CLOCK_MONOTONIC);
            const long long gap = ms(CLOCK_BOOTTIME) - ms(CLOCK_MONOTONIC);
            if (gap - s_gap > 3000) QTimer::singleShot(1500, qApp, [] { RehomeAll(); }); // проснулись — экраны уже вернулись
            s_gap = gap;
        });
        timer->start();
        const auto later = [] { QTimer::singleShot(800, qApp, [] { RehomeAll(); }); };
        QObject::connect(qApp, &QGuiApplication::screenAdded, qApp, later);
        QObject::connect(qApp, &QGuiApplication::screenRemoved, qApp, later);
        QObject::connect(qApp, &QGuiApplication::primaryScreenChanged, qApp, later);
    }

    class Host : public QWindow {
    public:
        // окно не на главном экране (или экран пропал) — пересоздаём поверхность на главном; видимое снова показываем
        void Rehome() {
            QScreen* primary = QGuiApplication::primaryScreen();
            if (!primary) return;
            const bool was = isVisible();
            if (screen() == primary && was && isExposed()) { requestUpdate(); return; }
            if (was) hide();
            setScreen(primary);
            if (was) { show(); if (!frame_.isNull()) Paint(); }
        }
        explicit Host(Win* win) : win_(win), store_(this) {
            Hosts().push_back(this);
            WatchSleep();
            setFlags(Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::BypassWindowManagerHint);
            setSurfaceType(QSurface::RasterSurface);
            QSurfaceFormat f = format();
            f.setAlphaBufferSize(8);
            setFormat(f);
            setScreen(QGuiApplication::primaryScreen());
            if (IsWayland()) // поверх всех окон и панелей, к экрану — по отступам от угла, клавиатуру не берёт
                if (auto* layer = LayerShellQt::Window::get(this)) {
                    layer->setLayer(LayerShellQt::Window::LayerOverlay);
                    layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorLeft));
                    layer->setExclusiveZone(-1);
                    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
                    layer->setScope(QStringLiteral("zaviria"));
                    layer->setScreenConfiguration(LayerShellQt::Window::ScreenFromQWindow);
                    layer_ = layer;
                }
        }

        // новый кадр из потока модуля (под g_mutex его положили в win_->frame)
        void Update() {
            QImage frame;
            int x = 0, y = 0;
            RECT input{};
            bool inputDirty = false, inputSet = false, passThrough = false, keyboard = false;
            int cw = 0, ch = 0, fx = 0, fy = 0;
            {
                std::lock_guard lock(g_mutex);
                if (!win_->framePending) return;
                frame = std::move(win_->frame);
                win_->framePending = false;
                x = win_->x;
                y = win_->y;
                input = win_->input;
                inputSet = win_->inputSet;
                inputDirty = win_->inputDirty;
                passThrough = win_->exStyle & WS_EX_TRANSPARENT;
                win_->inputDirty = false;
                win_->ax = x;
                win_->ay = y;
                cw = win_->canvasW; ch = win_->canvasH; fx = win_->fx; fy = win_->fy;
                keyboard = win_->keyboard;
            }
            const qreal dpr = frame.devicePixelRatio();
            const int pw = cw > 0 && ch > 0 ? cw : frame.width(), ph = cw > 0 && ch > 0 ? ch : frame.height();
            const QSize logical(Snap(qMax(1, qCeil(pw / dpr - 0.001)), dpr), Snap(qMax(1, qCeil(ph / dpr - 0.001)), dpr));
            if (layer_) {
                const auto want = keyboard ? LayerShellQt::Window::KeyboardInteractivityExclusive : LayerShellQt::Window::KeyboardInteractivityNone;
                if (layer_->keyboardInteractivity() != want) layer_->setKeyboardInteractivity(want);
            }
            const QRect old = frame_.isNull() ? QRect() : QRectF(offset_, frame_.deviceIndependentSize()).toAlignedRect();
            offset_ = QPointF(fx / dpr, fy / dpr); // в целых пикселях экрана — кадр не пересэмплируется
            dirty_ = cw > 0 ? old.united(QRectF(offset_, frame.deviceIndependentSize()).toAlignedRect()).adjusted(-1, -1, 1, 1) : QRect();
            if (size() != logical) resize(logical);
            const QPoint at(Snap(qRound(x / dpr), dpr), Snap(qRound(y / dpr), dpr));
            if (layer_) {
                if (layer_->margins() != QMargins(at.x(), at.y(), 0, 0)) layer_->setMargins(QMargins(at.x(), at.y(), 0, 0));
            } else if (position() != at) setPosition(at);
            QRect r;
            if (inputSet) {
                r = QRect(qFloor(input.left / dpr), qFloor(input.top / dpr), qCeil((input.right - input.left) / dpr), qCeil((input.bottom - input.top) / dpr));
                r = r.intersected(QRect(QPoint(0, 0), logical));
            }
            // мышь насквозь: WS_EX_TRANSPARENT или пустая область (пустая маска в Qt значит «ловить везде», поэтому — флагом)
            const bool none = passThrough || (inputSet && r.isEmpty());
            {
                std::lock_guard lock(g_mutex);
                if (g_pointer.over == win_) {
                    const QPoint at(qFloor((g_pointer.pos.x - x) / dpr), qFloor((g_pointer.pos.y - y) / dpr));
                    if (none || (inputSet && !r.contains(at))) ForgetPointer(win_);
                }
            }
            if (flags().testFlag(Qt::WindowTransparentForInput) != none) setFlag(Qt::WindowTransparentForInput, none);
            if (inputDirty) setMask(inputSet && !none ? QRegion(r) : QRegion());
            if (inputDirty && qEnvironmentVariableIsSet("ZAVIRIA_TRACE_POINTER"))
                std::fprintf(stderr, "input %s none=%d rect %d,%d %dx%d at %d,%d size %dx%d\n", title().toUtf8().constData(), none, r.x(), r.y(), r.width(), r.height(), at.x(), at.y(), logical.width(), logical.height());
            frame_ = std::move(frame);
            if (isExposed()) Paint();
        }

        void Paint() {
            if (frame_.isNull()) return;
            const QRect full(QPoint(0, 0), size());
            const bool resized = store_.size() != size();
            store_.resize(size());
            // окно больше кадра — перерисовываем только где кадр был и где он теперь
            const QRect rect = !resized && !dirty_.isEmpty() ? dirty_.intersected(full) : full;
            dirty_ = QRect();
            store_.beginPaint(rect);
            QPaintDevice* device = store_.paintDevice();
            {
                QPainter p(device);
                p.setCompositionMode(QPainter::CompositionMode_Source);
                p.fillRect(rect, Qt::transparent);
                p.setClipRect(rect);
                p.drawImage(QRectF(offset_, frame_.deviceIndependentSize()), frame_);
            }
            store_.endPaint();
            store_.flush(rect);
        }

        void SetHand(bool hand) { setCursor(hand ? Qt::PointingHandCursor : Qt::ArrowCursor); }

    protected:
        bool event(QEvent* e) override {
            switch (e->type()) {
            case QEvent::DevicePixelRatioChange: // KDE сообщил окну настоящий (дробный) масштаб
                if (screen() == QGuiApplication::primaryScreen() && qAbs(devicePixelRatio() - g_learnedScale) > 0.001) {
                    g_learnedScale = static_cast<float>(devicePixelRatio());
                    ReadScreen();
                }
                return QWindow::event(e);
            case QEvent::Expose:
            case QEvent::UpdateRequest:
                if (isExposed()) Paint();
                return true;
            case QEvent::MouseMove:
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonRelease:
            case QEvent::MouseButtonDblClick: {
                auto* m = static_cast<QMouseEvent*>(e);
                const POINT p = Local(m->position());
                WPARAM keys = 0;
                if (m->buttons() & Qt::LeftButton) keys |= MK_LBUTTON;
                if (m->buttons() & Qt::RightButton) keys |= MK_RBUTTON;
                Track(p, m->buttons());
                const LPARAM lp = MAKELPARAM(p.x, p.y);
                if (e->type() == QEvent::MouseMove) { Post(win_, WM_SETCURSOR, 0, 0); Post(win_, WM_MOUSEMOVE, keys, lp); }
                else if (e->type() == QEvent::MouseButtonRelease) Post(win_, m->button() == Qt::RightButton ? WM_RBUTTONUP : WM_LBUTTONUP, keys, lp);
                else Post(win_, m->button() == Qt::RightButton ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, keys, lp);
                return true;
            }
            case QEvent::Wheel: {
                auto* w = static_cast<QWheelEvent*>(e);
                const POINT p = Local(w->position());
                const int delta = w->angleDelta().y() ? w->angleDelta().y() : w->angleDelta().x();
                if (delta) Post(win_, WM_MOUSEWHEEL, static_cast<WPARAM>(static_cast<uint16_t>(static_cast<short>(delta))) << 16, MAKELPARAM(p.x, p.y));
                return true;
            }
            case QEvent::Enter: { // окно появилось под мышью — Wayland сразу говорит где она
                const POINT p = Local(static_cast<QEnterEvent*>(e)->position());
                Track(p, QGuiApplication::mouseButtons());
                Post(win_, WM_MOUSEMOVE, 0, MAKELPARAM(p.x, p.y));
                break;
            }
            case QEvent::KeyPress: {
                const int key = static_cast<QKeyEvent*>(e)->key();
                const WPARAM vk = key == Qt::Key_Escape ? VK_ESCAPE : key == Qt::Key_Backspace ? VK_BACK : key == Qt::Key_Return || key == Qt::Key_Enter ? VK_RETURN : 0;
                if (vk) Post(win_, WM_KEYDOWN, vk, 0);
                return true;
            }
            case QEvent::Leave: {
                if (qEnvironmentVariableIsSet("ZAVIRIA_TRACE_POINTER")) std::fprintf(stderr, "leave %s\n", title().toUtf8().constData());
                std::lock_guard lock(g_mutex);
                ForgetPointer(win_);
                break;
            }
            case QEvent::DragEnter:
            case QEvent::DragMove: {
                auto* d = static_cast<QDropEvent*>(e);
                const std::vector<std::wstring> files = Files(d->mimeData());
                if (files.empty()) { d->ignore(); return true; }
                d->setDropAction(Qt::CopyAction);
                d->accept();
                Track(Local(d->position()), Qt::LeftButton);
                if (e->type() == QEvent::DragEnter) {
                    { std::lock_guard lock(g_mutex); win_->dropped = files; }
                    Post(win_, WM_ZDRAGENTER, 0, 0);
                }
                return true;
            }
            case QEvent::DragLeave:
                Post(win_, WM_ZDRAGLEAVE, 0, 0);
                return true;
            case QEvent::Drop: {
                auto* d = static_cast<QDropEvent*>(e);
                const std::vector<std::wstring> files = Files(d->mimeData());
                d->setDropAction(Qt::MoveAction);
                d->accept();
                { std::lock_guard lock(g_mutex); win_->dropped = files; }
                Post(win_, WM_ZDROP, 0, 0);
                return true;
            }
            default:
                break;
            }
            return QWindow::event(e);
        }

    private:
        // При дробном масштабе (125%) окно, чей размер в точках не даёт целых пикселей, KWin чуть растягивает — текст мылится.
        // Берём ближайшее число точек (не больше +3), которое ложится на пиксели ровно.
        static int Snap(int v, qreal dpr) {
            for (int n = v; n < v + 8; ++n) {
                const qreal px = n * dpr;
                if (qAbs(px - qRound(px)) < 0.001) return n;
            }
            return v;
        }
        POINT Local(const QPointF& at) const {
            const qreal dpr = devicePixelRatio();
            return { static_cast<LONG>(at.x() * dpr), static_cast<LONG>(at.y() * dpr) };
        }
        void Track(const POINT& p, Qt::MouseButtons buttons) {
            static const bool trace = qEnvironmentVariableIsSet("ZAVIRIA_TRACE_POINTER");
            if (trace) std::fprintf(stderr, "pointer %s %ld,%ld win %d,%d\n", title().toUtf8().constData(), static_cast<long>(p.x), static_cast<long>(p.y), win_->ax, win_->ay);
            std::lock_guard lock(g_mutex);
            g_pointer.over = win_;
            g_pointer.pos = { win_->ax + p.x, win_->ay + p.y };
            g_pointer.lmb = buttons & Qt::LeftButton;
            g_pointer.rmb = buttons & Qt::RightButton;
        }
        static std::vector<std::wstring> Files(const QMimeData* mime) {
            std::vector<std::wstring> out;
            if (!mime) return out;
            for (const QUrl& u : mime->urls())
                if (u.isLocalFile()) out.push_back(u.toLocalFile().toStdWString());
            return out;
        }

        Win* win_;
        QBackingStore store_;
        QImage frame_;
        QPointF offset_;
        QRect dirty_;
        LayerShellQt::Window* layer_ = nullptr;
    };
}

HINSTANCE GetModuleHandleW(const wchar_t*) { return reinterpret_cast<HINSTANCE>(1); }

WORD RegisterClassW(const WNDCLASSW* wc) {
    if (!wc || !wc->lpszClassName) return 0;
    std::lock_guard lock(g_mutex);
    g_classes[wc->lpszClassName] = wc->lpfnWndProc;
    return 1;
}

HWND CreateWindowExW(DWORD exStyle, const wchar_t* cls, const wchar_t* title, DWORD, int x, int y, int w, int h, HWND, void*, HINSTANCE, void*) {
    EnsureScreen();
    auto* win = new Win();
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_classes.find(cls ? cls : L"");
        win->proc = it == g_classes.end() ? nullptr : it->second;
    }
    win->owner = std::this_thread::get_id();
    win->exStyle = exStyle;
    win->x = x; win->y = y; win->w = w; win->h = h;
    const QString name = QString::fromWCharArray(title ? title : L"");
    OnGui([win, name] {
        win->host = new Host(win);
        win->host->setTitle(name);
    }, true);
    return win;
}

namespace {
    void RehomeAll() {
        g_learnedScale = 0; // масштаб мог смениться вместе с экраном — узнаем заново
        ReadScreen();
        auto& hosts = Hosts();
        std::erase_if(hosts, [](const QPointer<Host>& h) { return h.isNull(); });
        for (const auto& h : hosts) h->Rehome();
    }
}

BOOL DestroyWindow(HWND hwnd) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return FALSE;
    OnGui([win] { delete win->host.data(); }, true);
    std::lock_guard lock(g_mutex);
    ForgetPointer(win);
    return TRUE; // сам Win не удаляем: в очереди ещё могут быть его сообщения
}

LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM) { return 0; }

BOOL PeekMessageW(MSG* msg, HWND, UINT, UINT, UINT) {
    std::lock_guard lock(g_mutex);
    auto& q = g_queues[std::this_thread::get_id()];
    if (q.empty()) return FALSE;
    *msg = q.front();
    q.pop_front();
    return TRUE;
}

BOOL TranslateMessage(const MSG*) { return TRUE; }

BOOL PostMessageW(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return FALSE;
    Post(win, message, wp, lp);
    return TRUE;
}

LRESULT DispatchMessageW(const MSG* msg) {
    auto* win = static_cast<Win*>(msg->hwnd);
    if (!win || !win->proc) return 0;
    Win* was = t_dispatching;
    t_dispatching = win;
    const LRESULT r = win->proc(msg->hwnd, msg->message, msg->wParam, msg->lParam);
    t_dispatching = was;
    return r;
}

DWORD MsgWaitForMultipleObjects(DWORD, const void*, BOOL, DWORD ms, DWORD) {
    std::unique_lock lock(g_mutex);
    const auto id = std::this_thread::get_id();
    g_wake.wait_for(lock, std::chrono::milliseconds(ms), [&] { return !g_queues[id].empty(); });
    return 0;
}

BOOL ShowWindow(HWND hwnd, int cmd) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return FALSE;
    bool was;
    {
        std::lock_guard lock(g_mutex);
        was = win->visible;
        win->visible = cmd != SW_HIDE;
        if (cmd == SW_HIDE) ForgetPointer(win);
    }
    const bool show = cmd != SW_HIDE;
    if (show != was)
        OnGui([win, show] {
            if (!win->host) return;
            if (show) { win->host->Update(); win->host->show(); }
            else win->host->hide();
        }, false);
    return was;
}

BOOL IsWindowVisible(HWND hwnd) {
    auto* win = static_cast<Win*>(hwnd);
    std::lock_guard lock(g_mutex);
    return win && win->visible;
}

BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return TRUE; } // слой Overlay и так выше всех

LONG_PTR GetWindowLongPtrW(HWND hwnd, int index) {
    auto* win = static_cast<Win*>(hwnd);
    std::lock_guard lock(g_mutex);
    return win && index == GWL_EXSTYLE ? static_cast<LONG_PTR>(win->exStyle) : 0;
}

LONG_PTR SetWindowLongPtrW(HWND hwnd, int index, LONG_PTR value) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win || index != GWL_EXSTYLE) return 0;
    std::lock_guard lock(g_mutex);
    const LONG_PTR was = win->exStyle;
    win->exStyle = static_cast<DWORD>(value);
    if (was != value) win->inputDirty = true; // применится со следующим кадром
    return was;
}

BOOL GetWindowRect(HWND hwnd, RECT* r) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return FALSE;
    std::lock_guard lock(g_mutex);
    *r = { win->x, win->y, win->x + win->w, win->y + win->h };
    return TRUE;
}

HCURSOR LoadCursorW(HINSTANCE, const wchar_t* id) { return const_cast<wchar_t*>(id); }

HCURSOR SetCursor(HCURSOR cursor) {
    Win* win = t_dispatching;
    if (!win) return nullptr;
    const bool hand = cursor == IDC_HAND;
    bool changed;
    {
        std::lock_guard lock(g_mutex);
        changed = win->hand != hand;
        win->hand = hand;
    }
    if (changed) OnGui([win, hand] { if (win->host) win->host->SetHand(hand); }, false);
    return nullptr;
}

HWND SetCapture(HWND hwnd) { return hwnd; } // в Wayland окно и так получает мышь, пока кнопка зажата
BOOL ReleaseCapture() { return TRUE; }

HRESULT DwmFlush() { // кадр ~60 раз в секунду: на 120 Гц иначе грузим и себя, и KWin
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    return S_OK;
}

BOOL GetCursorPos(POINT* p) {
    std::lock_guard lock(g_mutex);
    *p = g_pointer.over ? g_pointer.pos : POINT{ -100000, -100000 };
    return TRUE;
}

BOOL ScreenToClient(HWND hwnd, POINT* p) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return FALSE;
    std::lock_guard lock(g_mutex);
    p->x -= win->ax;
    p->y -= win->ay;
    return TRUE;
}

short GetAsyncKeyState(int key) {
    std::lock_guard lock(g_mutex);
    if (key == VK_LBUTTON) return g_pointer.lmb ? static_cast<short>(0x8000) : 0;
    if (key == VK_RBUTTON) return g_pointer.rmb ? static_cast<short>(0x8000) : 0;
    return 0;
}

int GetSystemMetrics(int index) {
    EnsureScreen();
    std::lock_guard lock(g_mutex);
    switch (index) {
    case SM_CXSCREEN: return g_screen.w;
    case SM_CYSCREEN: return g_screen.h;
    case SM_CXDRAG: case SM_CYDRAG: return static_cast<int>(4 * g_screen.scale + 0.5f);
    default: return 0;
    }
}

void* MonitorFromPoint(POINT, DWORD) { return reinterpret_cast<void*>(1); }
void* MonitorFromWindow(HWND, DWORD) { return reinterpret_cast<void*>(1); }
void* MonitorFromRect(const RECT*, DWORD) { return reinterpret_cast<void*>(1); }

BOOL GetMonitorInfoW(void*, MONITORINFO* info) { // отступы layer-shell — от угла самого экрана, поэтому начало в (0, 0)
    EnsureScreen();
    std::lock_guard lock(g_mutex);
    info->rcMonitor = { 0, 0, g_screen.w, g_screen.h };
    info->rcWork = info->rcMonitor;
    info->dwFlags = MONITORINFOF_PRIMARY;
    return TRUE;
}

HWND WindowFromPoint(POINT) { return nullptr; } // чужие окна в Wayland не видны
HWND GetAncestor(HWND hwnd, UINT) { return hwnd; }
HWND GetForegroundWindow() { return nullptr; }
DWORD GetWindowThreadProcessId(HWND, DWORD* pid) { if (pid) *pid = 0; return 0; }

BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000LL; return TRUE; }
BOOL QueryPerformanceCounter(LARGE_INTEGER* c) {
    c->QuadPart = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return TRUE;
}

BOOL GetSystemPowerStatus(SYSTEM_POWER_STATUS* s) {
    namespace fs = std::filesystem;
    *s = {};
    auto read = [](const fs::path& p) { std::ifstream f(p); std::string v; std::getline(f, v); return v; };
    bool battery = false, online = false, mains = false, charging = false;
    int capacity = -1;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator("/sys/class/power_supply", ec)) {
        const std::string type = read(e.path() / "type");
        if (type == "Mains" || type == "USB") { mains = true; if (read(e.path() / "online") == "1") online = true; }
        else if (type == "Battery" && read(e.path() / "scope") != "Device") { // мышь и наушники — не батарея ноутбука
            battery = true;
            try { capacity = std::stoi(read(e.path() / "capacity")); } catch (...) {}
            const std::string st = read(e.path() / "status");
            if (st == "Charging" || st == "Full") charging = st == "Charging";
            if (st == "Charging" || st == "Full" || st == "Not charging") online = true;
        }
    }
    if (!battery) return TRUE; // ПК без батареи: BatteryFlag 128
    s->ACLineStatus = online || (!mains && charging) ? 1 : 0;
    s->BatteryLifePercent = capacity >= 0 ? static_cast<BYTE>(std::min(capacity, 100)) : 255;
    s->BatteryFlag = static_cast<BYTE>((charging ? 8 : 0) | (capacity >= 0 && capacity < 5 ? 4 : capacity >= 0 && capacity < 33 ? 2 : 1));
    return TRUE;
}

BOOL GetFileAttributesExW(const wchar_t* path, GET_FILEEX_INFO_LEVELS, void* out) {
    struct stat st{};
    if (::stat(Os::ToUtf8(path).c_str(), &st) != 0) return FALSE;
    auto* d = static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(out);
    *d = {};
    d->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    const uint64_t size = static_cast<uint64_t>(st.st_size);
    d->nFileSizeHigh = static_cast<DWORD>(size >> 32);
    d->nFileSizeLow = static_cast<DWORD>(size);
    const int64_t write = CompatTime::kEpoch + static_cast<int64_t>(st.st_mtim.tv_sec) * 10000000 + st.st_mtim.tv_nsec / 100;
    d->ftLastWriteTime = d->ftCreationTime = d->ftLastAccessTime = CompatTime::Make(write);
    return TRUE;
}

DWORD GetModuleFileNameW(HINSTANCE, wchar_t* out, DWORD size) {
    std::error_code ec;
    const std::wstring path = Os::FromFsPath(std::filesystem::read_symlink("/proc/self/exe", ec));
    if (ec || !size) return 0;
    const size_t n = std::min<size_t>(path.size(), size - 1);
    std::wmemcpy(out, path.data(), n);
    out[n] = 0;
    return static_cast<DWORD>(n);
}

HINSTANCE ShellExecuteW(HWND, const wchar_t*, const wchar_t* file, const wchar_t*, const wchar_t*, int) {
    return reinterpret_cast<HINSTANCE>(static_cast<intptr_t>(file && Desktop::Open(file) ? 42 : 2)); // > 32 — открылось, как в Windows
}

void ShimPresent(HWND hwnd, const void* bits, int width, int height, int x, int y, int canvasW, int canvasH, int fx, int fy) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win || !bits || width <= 0 || height <= 0) return;
    QImage frame = QImage(static_cast<const uchar*>(bits), width, height, width * 4, QImage::Format_ARGB32_Premultiplied).copy();
    frame.setDevicePixelRatio(ShimScale());
    bool post;
    {
        std::lock_guard lock(g_mutex);
        win->frame = std::move(frame);
        win->x = x; win->y = y;
        win->w = canvasW > 0 ? canvasW : width;
        win->h = canvasH > 0 ? canvasH : height;
        win->canvasW = canvasW; win->canvasH = canvasH; win->fx = fx; win->fy = fy;
        post = !win->framePending; // главный поток ещё не взял прошлый кадр — просто заменили его
        win->framePending = true;
    }
    if (post) OnGui([win] { if (win->host) win->host->Update(); }, false);
}

void ShimSetInput(HWND hwnd, const RECT& rect) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return;
    std::lock_guard lock(g_mutex);
    if (win->inputSet && win->input.left == rect.left && win->input.top == rect.top && win->input.right == rect.right && win->input.bottom == rect.bottom) return;
    win->input = rect;
    win->inputSet = true;
    win->inputDirty = true;
}

float ShimScale() {
    EnsureScreen();
    std::lock_guard lock(g_mutex);
    return g_screen.scale;
}

std::vector<std::wstring> ShimDroppedFiles(HWND hwnd) {
    auto* win = static_cast<Win*>(hwnd);
    std::lock_guard lock(g_mutex);
    return win ? win->dropped : std::vector<std::wstring>{};
}

void ShimCopyFiles(const std::vector<std::wstring>& paths) {
    // wl-copy кладёт в буфер и без фокуса клавиатуры (у окна поверх экрана его нет); список — как у Dolphin
    std::string list;
    for (const auto& p : paths) list += QUrl::fromLocalFile(QString::fromStdWString(p)).toEncoded().toStdString() + "\r\n";
    if (list.empty()) return;
    if (FILE* f = ::popen("wl-copy --type text/uri-list 2>/dev/null", "w")) {
        std::fwrite(list.data(), 1, list.size(), f);
        ::pclose(f);
    }
}

bool ShimDragFiles(HWND hwnd, const std::wstring& path) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return false;
    OnGui([win, path] {
        if (!win->host) return;
        auto* drag = new QDrag(win->host.data());
        auto* mime = new QMimeData();
        mime->setUrls({ QUrl::fromLocalFile(QString::fromStdWString(path)) });
        drag->setMimeData(mime);
        drag->exec(Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, Qt::CopyAction);
        drag->deleteLater();
    }, true);
    std::lock_guard lock(g_mutex);
    g_pointer.lmb = false;
    std::error_code ec;
    return !std::filesystem::exists(Os::FsPath(path), ec);
}

void ShimSetKeyboard(HWND hwnd, bool take) {
    auto* win = static_cast<Win*>(hwnd);
    if (!win) return;
    std::lock_guard lock(g_mutex);
    win->keyboard = take; // применится со следующим кадром
}

namespace {
    std::map<std::string, QAction*> g_shortcuts; // только в главном потоке

    // клавиша по положению на клавиатуре (evdev), чтобы русская раскладка не мешала: Alt+Е — это та же Alt+T
    int VkFromScan(quint32 scan) {
        if (scan < 8) return 0;
        static const char kRow[] = "\0\0" "1234567890" "\0\0\0\0" "QWERTYUIOP" "\0\0\0\0" "ASDFGHJKL" "\0\0\0\0\0" "ZXCVBNM";
        const quint32 code = scan - 8; // keycode X11/Wayland = evdev + 8
        if (code < sizeof(kRow) - 1 && kRow[code]) return static_cast<unsigned char>(kRow[code]);
        switch (code) {
        case 12: return 0xBD; case 13: return 0xBB; case 26: return 0xDB; case 27: return 0xDD; case 39: return 0xBA;
        case 40: return 0xDE; case 41: return 0xC0; case 43: return 0xDC; case 51: return 0xBC; case 52: return 0xBE; case 53: return 0xBF;
        default: return 0;
        }
    }
    int VkFromQt(int key) {
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) return key; // как VK в Windows
        if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return 0x70 + (key - Qt::Key_F1);
        switch (key) {
        case Qt::Key_Space: return 0x20; case Qt::Key_Return: case Qt::Key_Enter: return 0x0D; case Qt::Key_Tab: return 0x09;
        case Qt::Key_Backspace: return 0x08; case Qt::Key_Insert: return 0x2D; case Qt::Key_Delete: return 0x2E; case Qt::Key_Home: return 0x24;
        case Qt::Key_End: return 0x23; case Qt::Key_PageUp: return 0x21; case Qt::Key_PageDown: return 0x22; case Qt::Key_Left: return 0x25;
        case Qt::Key_Up: return 0x26; case Qt::Key_Right: return 0x27; case Qt::Key_Down: return 0x28; case Qt::Key_Print: return 0x2C;
        case Qt::Key_Pause: return 0x13;
        default: return 0;
        }
    }
    int QtFromVk(int vk) {
        if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return vk;
        if (vk >= 0x70 && vk <= 0x87) return Qt::Key_F1 + (vk - 0x70);
        switch (vk) {
        case 0x20: return Qt::Key_Space; case 0x0D: return Qt::Key_Return; case 0x09: return Qt::Key_Tab; case 0x08: return Qt::Key_Backspace;
        case 0x2D: return Qt::Key_Insert; case 0x2E: return Qt::Key_Delete; case 0x24: return Qt::Key_Home; case 0x23: return Qt::Key_End;
        case 0x21: return Qt::Key_PageUp; case 0x22: return Qt::Key_PageDown; case 0x25: return Qt::Key_Left; case 0x26: return Qt::Key_Up;
        case 0x27: return Qt::Key_Right; case 0x28: return Qt::Key_Down; case 0x2C: return Qt::Key_Print; case 0x13: return Qt::Key_Pause;
        case 0xBD: return Qt::Key_Minus; case 0xBB: return Qt::Key_Equal; case 0xDB: return Qt::Key_BracketLeft; case 0xDD: return Qt::Key_BracketRight;
        case 0xBA: return Qt::Key_Semicolon; case 0xDE: return Qt::Key_Apostrophe; case 0xC0: return Qt::Key_QuoteLeft; case 0xDC: return Qt::Key_Backslash;
        case 0xBC: return Qt::Key_Comma; case 0xBE: return Qt::Key_Period; case 0xBF: return Qt::Key_Slash;
        default: return 0;
        }
    }
    QKeySequence ToSequence(const std::string& trigger) {
        int mods = 0, vk = 0;
        char kind = 0;
        if (std::sscanf(trigger.c_str(), "%d|%c|%d", &mods, &kind, &vk) != 3 || kind != 'k') return {};
        const int key = QtFromVk(vk);
        if (!key) return {};
        Qt::KeyboardModifiers m;
        if (mods & 1) m |= Qt::ControlModifier;
        if (mods & 2) m |= Qt::AltModifier;
        if (mods & 4) m |= Qt::ShiftModifier;
        if (mods & 8) m |= Qt::MetaModifier;
        return QKeySequence(QKeyCombination(m, static_cast<Qt::Key>(key)));
    }

    // ловушка следующего нажатия для ShimCaptureHotkey (главный поток)
    class Capture : public QObject {
    public:
        explicit Capture(void (*done)(const std::string&)) : done_(done) {
            // свои сочетания на время записи снимаем — иначе их не назначить заново (KDE перехватит нажатие)
            for (const auto& [id, action] : g_shortcuts) {
                saved_[action] = KGlobalAccel::self()->shortcut(action);
                KGlobalAccel::self()->setShortcut(action, {}, KGlobalAccel::NoAutoloading);
            }
            qApp->installEventFilter(this);
            timer_ = startTimer(15000);
        }
        void Finish(const std::string& trigger) {
            if (finished_) return;
            finished_ = true;
            qApp->removeEventFilter(this);
            for (const auto& [action, keys] : saved_) KGlobalAccel::self()->setShortcut(action, keys, KGlobalAccel::NoAutoloading);
            done_(trigger);
            deleteLater();
        }
        static QPointer<Capture> current;
    protected:
        bool eventFilter(QObject*, QEvent* e) override {
            if (e->type() != QEvent::KeyPress) return false;
            auto* k = static_cast<QKeyEvent*>(e);
            const int key = k->key();
            if (key == Qt::Key_Escape) { Finish({}); return true; }
            if (key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Shift || key == Qt::Key_Meta || key == Qt::Key_Super_L ||
                key == Qt::Key_Super_R || key == Qt::Key_AltGr || key == Qt::Key_unknown) return true; // ждём саму клавишу
            int vk = VkFromScan(k->nativeScanCode());
            if (!vk) vk = VkFromQt(key);
            if (!vk) return true; // такую клавишу не назначить — ждём другую
            int mods = 0;
            const Qt::KeyboardModifiers m = k->modifiers();
            if (m & Qt::ControlModifier) mods |= 1;
            if (m & Qt::AltModifier) mods |= 2;
            if (m & Qt::ShiftModifier) mods |= 4;
            if (m & Qt::MetaModifier) mods |= 8;
            if (!mods && !(vk >= 0x70 && vk <= 0x87)) return true; // одна буква без Ctrl/Alt/Win сломала бы набор текста — ждём с модификатором
            Finish(std::to_string(mods) + "|k|" + std::to_string(vk));
            return true;
        }
        void timerEvent(QTimerEvent*) override { Finish({}); }
    private:
        void (*done_)(const std::string&);
        std::map<QAction*, QList<QKeySequence>> saved_;
        int timer_ = 0;
        bool finished_ = false;
    };
    QPointer<Capture> Capture::current;
}

void ShimGlobalShortcut(const char* id, const std::wstring& text, const std::string& trigger, void (*pressed)()) {
    const QString name = QString::fromLatin1(id), label = QString::fromStdWString(text);
    OnGui([name, label, trigger, pressed] {
        const QKeySequence seq = ToSequence(trigger);
        QAction*& action = g_shortcuts[name.toStdString()];
        if (!action) {
            action = new QAction(label, qApp);
            action->setObjectName(name);
            action->setProperty("componentName", QStringLiteral("zaviria"));
            action->setProperty("componentDisplayName", QStringLiteral("ZAVIRIA"));
            QObject::connect(action, &QAction::triggered, qApp, [pressed] { pressed(); });
        }
        // NoAutoloading: сочетание из настроек программы, а не то, что KDE запомнил раньше
        const QList<QKeySequence> keys = seq.isEmpty() ? QList<QKeySequence>{} : QList<QKeySequence>{ seq };
        KGlobalAccel::self()->setDefaultShortcut(action, keys, KGlobalAccel::NoAutoloading);
        KGlobalAccel::self()->setShortcut(action, keys, KGlobalAccel::NoAutoloading);
    }, true);
}

std::string ShimHotkeyName(const std::string& trigger) {
    const QKeySequence seq = ToSequence(trigger);
    if (seq.isEmpty()) return {};
    QString text = seq.toString(QKeySequence::PortableText);
    text.replace(QLatin1String("Meta"), QLatin1String("Win")).replace(QLatin1String("Space"), QStringLiteral("Пробел")).replace(QLatin1Char('+'), QLatin1String(" + "));
    return text.toStdString();
}

void ShimCaptureHotkey(void (*done)(const std::string& trigger)) {
    OnGui([done] {
        if (Capture::current) Capture::current->Finish({}); // прошлое ожидание — отменено
        Capture::current = new Capture(done);
    }, false);
}

bool ShimIcon(const std::wstring& target, int size, std::vector<uint32_t>& px, int& width, int& height) {
    width = height = 0;
    if (target.empty() || size <= 0) return false;
    QImage img;
    OnGui([&] { // QIcon и темы значков — только в главном потоке
        const QString path = QString::fromStdWString(target);
        QIcon icon;
        if (path.endsWith(QLatin1String(".desktop"))) {
            QString name;
            QFile file(path);
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                bool main = false;
                while (!file.atEnd()) {
                    const QString line = QString::fromUtf8(file.readLine()).trimmed();
                    if (line.startsWith(QLatin1Char('['))) { main = line == QLatin1String("[Desktop Entry]"); continue; }
                    if (main && line.startsWith(QLatin1String("Icon="))) { name = line.mid(5).trimmed(); break; }
                }
            }
            if (name.startsWith(QLatin1Char('/'))) icon = QIcon(name);
            else if (!name.isEmpty()) icon = QIcon::fromTheme(name);
        } else {
            const QMimeType mime = QMimeDatabase().mimeTypeForFile(path);
            icon = QIcon::fromTheme(mime.iconName(), QIcon::fromTheme(mime.genericIconName()));
            if (icon.isNull() && QFileInfo(path).isDir()) icon = QIcon::fromTheme(QStringLiteral("folder"));
        }
        if (!icon.isNull()) img = icon.pixmap(QSize(size, size)).toImage();
    }, true);
    if (img.isNull()) return false;
    img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    width = img.width();
    height = img.height();
    px.resize(static_cast<size_t>(width) * height);
    for (int y = 0; y < height; ++y) std::memcpy(&px[static_cast<size_t>(y) * width], img.constScanLine(y), static_cast<size_t>(width) * 4);
    return true;
}
