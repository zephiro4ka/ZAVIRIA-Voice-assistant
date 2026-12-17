// Linux (KWin, Wayland и X11): окно без системной шапки. Тень и скругление рисует KWin,
// растягивание за края — startSystemResize() по нажатию у края, курсор — по наведению.

#include "../WindowFrame.h"

#include <QCursor>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QScreen>

#include <algorithm>

namespace {
    constexpr int kBorder = 6; // ширина «хватательного» края, логические пиксели

    Qt::Edges EdgesAt(const QWindow* window, const QPointF& pos) {
        Qt::Edges edges;
        if (pos.x() < kBorder) edges |= Qt::LeftEdge;
        if (pos.x() >= window->width() - kBorder) edges |= Qt::RightEdge;
        if (pos.y() < kBorder) edges |= Qt::TopEdge;
        if (pos.y() >= window->height() - kBorder) edges |= Qt::BottomEdge;
        return edges;
    }

    Qt::CursorShape CursorFor(Qt::Edges e) {
        if (e == (Qt::LeftEdge | Qt::TopEdge) || e == (Qt::RightEdge | Qt::BottomEdge)) return Qt::SizeFDiagCursor;
        if (e == (Qt::RightEdge | Qt::TopEdge) || e == (Qt::LeftEdge | Qt::BottomEdge)) return Qt::SizeBDiagCursor;
        if (e & (Qt::LeftEdge | Qt::RightEdge)) return Qt::SizeHorCursor;
        if (e & (Qt::TopEdge | Qt::BottomEdge)) return Qt::SizeVerCursor;
        return Qt::ArrowCursor;
    }

    class EdgeResizer : public QObject {
    public:
        explicit EdgeResizer(QQuickWindow* window) : QObject(window), m_window(window) {}

    protected:
        bool eventFilter(QObject*, QEvent* event) override {
            const bool normal = m_window->visibility() == QWindow::Windowed;
            switch (event->type()) {
            case QEvent::MouseMove: {
                if (!normal) break;
                const auto* e = static_cast<QMouseEvent*>(event);
                if (e->buttons() != Qt::NoButton) break;
                const Qt::Edges edges = EdgesAt(m_window, e->position());
                if (edges) { m_window->setCursor(CursorFor(edges)); m_overridden = true; }
                else if (m_overridden) { m_window->unsetCursor(); m_overridden = false; }
                break;
            }
            case QEvent::MouseButtonPress: {
                if (!normal) break;
                const auto* e = static_cast<QMouseEvent*>(event);
                if (e->button() != Qt::LeftButton) break;
                const Qt::Edges edges = EdgesAt(m_window, e->position());
                if (edges && m_window->startSystemResize(edges)) return true; // нажатие у края — это растягивание, QML его не видит
                break;
            }
            case QEvent::Leave:
                if (m_overridden) { m_window->unsetCursor(); m_overridden = false; }
                break;
            default:
                break;
            }
            return false;
        }

    private:
        QQuickWindow* m_window;
        bool m_overridden = false;
    };
}

WindowFrame::WindowFrame(QObject* parent) : QObject(parent) {}

void WindowFrame::Attach(QQuickWindow* window) {
    m_window = window;
    window->installEventFilter(new EdgeResizer(window));
}

void WindowFrame::SetBorderColor(const QColor&, bool) {} // рамку и тень рисует KWin

bool WindowFrame::nativeEventFilter(const QByteArray&, void*, qintptr*) { return false; }

void WindowFrame::minimize() { if (m_window) m_window->showMinimized(); }
void WindowFrame::toggleMaximize() {
    if (!m_window) return;
    if (m_window->visibility() == QWindow::Maximized || m_window->visibility() == QWindow::FullScreen) m_window->showNormal();
    else m_window->showMaximized();
}

// В Wayland положение окна задаёт KWin; размер задаём, а X11 ещё и центрирует
void WindowFrame::CenterNormal(int width, int height) {
    if (!m_window) return;
    const QScreen* screen = m_window->screen() ? m_window->screen() : QGuiApplication::primaryScreen();
    if (!screen) return;
    const QRect work = screen->availableGeometry();
    const int w = std::min(width, work.width() * 9 / 10), h = std::min(height, work.height() * 9 / 10);
    if (m_window->visibility() == QWindow::Windowed) m_window->setGeometry(work.x() + (work.width() - w) / 2, work.y() + (work.height() - h) / 2, w, h);
    else { m_window->setWidth(w); m_window->setHeight(h); } // размер, к которому окно вернётся из «развернуть»
}

void WindowFrame::startMove() { if (m_window) m_window->startSystemMove(); }
bool WindowFrame::isMaximized() const { return m_window && m_window->visibility() == QWindow::Maximized; }
