#include "WindowFrame.h"

#include <QGuiApplication>
#include <algorithm>
#include <QQuickWindow>

#include <windows.h>
#include <dwmapi.h>
#include <windowsx.h>

WindowFrame::WindowFrame(QObject* parent) : QObject(parent) {}

void WindowFrame::Attach(QQuickWindow* window) {
    m_window = window;
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    m_hwnd = hwnd;
    // Qt::FramelessWindowHint убирает рамку целиком (и тень, и Snap) — возвращаем стили рамки, а саму рамку прячем в WM_NCCALCSIZE
    SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_THICKFRAME | WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    const DWORD rounded = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &rounded, sizeof(rounded));
    const MARGINS shadow = { 0, 0, 1, 0 }; // тень DWM у окна без шапки
    DwmExtendFrameIntoClientArea(hwnd, &shadow);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    QGuiApplication::instance()->installNativeEventFilter(this);
}

void WindowFrame::SetBorderColor(const QColor& color, bool dark) {
    if (!m_hwnd) return;
    const HWND hwnd = static_cast<HWND>(m_hwnd);
    const COLORREF border = RGB(color.red(), color.green(), color.blue());
    if (border == m_border) return;
    m_border = border;
    const BOOL darkMode = dark;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof(border));
}

bool WindowFrame::nativeEventFilter(const QByteArray& type, void* message, qintptr* result) {
    if (type != "windows_generic_MSG" || !m_hwnd) return false;
    MSG* msg = static_cast<MSG*>(message);
    if (msg->hwnd != static_cast<HWND>(m_hwnd)) return false;
    const HWND hwnd = msg->hwnd;
    switch (msg->message) {
    case WM_NCCALCSIZE:
        if (msg->wParam == TRUE) {
            if (IsZoomed(hwnd)) { // развёрнутое окно не должно вылезать за край экрана
                const UINT dpi = GetDpiForWindow(hwnd);
                const int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                RECT& r = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam)->rgrc[0];
                r.left += fx; r.right -= fx; r.top += fy; r.bottom -= fy;
            }
            *result = 0;
            return true;
        }
        return false;
    case WM_NCHITTEST: {
        if (IsZoomed(hwnd)) { *result = HTCLIENT; return true; }
        POINT pt = { GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam) };
        RECT rc;
        GetWindowRect(hwnd, &rc);
        const int border = MulDiv(6, GetDpiForWindow(hwnd), 96);
        const bool left = pt.x < rc.left + border, right = pt.x >= rc.right - border;
        const bool top = pt.y < rc.top + border, bottom = pt.y >= rc.bottom - border;
        LRESULT hit = HTCLIENT;
        if (top && left) hit = HTTOPLEFT;
        else if (top && right) hit = HTTOPRIGHT;
        else if (bottom && left) hit = HTBOTTOMLEFT;
        else if (bottom && right) hit = HTBOTTOMRIGHT;
        else if (left) hit = HTLEFT;
        else if (right) hit = HTRIGHT;
        else if (top) hit = HTTOP;
        else if (bottom) hit = HTBOTTOM;
        *result = hit;
        return true;
    }
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam);
        const UINT dpi = GetDpiForWindow(hwnd);
        info->ptMinTrackSize = { MulDiv(640, dpi, 96), MulDiv(560, dpi, 96) };
        *result = 0;
        return true;
    }
    case WM_SYSCOMMAND:
        if ((msg->wParam & 0xfff0) == SC_KEYMENU) { *result = 0; return true; } // Alt не открывает системное меню
        return false;
    default:
        return false;
    }
}

void WindowFrame::minimize() { if (m_window) m_window->showMinimized(); }
void WindowFrame::toggleMaximize() {
    if (!m_window) return;
    if (m_window->visibility() == QWindow::Maximized || m_window->visibility() == QWindow::FullScreen) m_window->showNormal();
    else m_window->showMaximized();
}
void WindowFrame::CenterNormal(int width, int height) {
    if (!m_hwnd) return;
    const HWND hwnd = static_cast<HWND>(m_hwnd);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    const RECT& work = mi.rcWork;
    const UINT dpi = GetDpiForWindow(hwnd);
    const int w = (std::min)(MulDiv(width, dpi, 96), int(work.right - work.left) * 9 / 10);
    const int h = (std::min)(MulDiv(height, dpi, 96), int(work.bottom - work.top) * 9 / 10);
    WINDOWPLACEMENT wp{ sizeof(wp) };
    if (!GetWindowPlacement(hwnd, &wp)) return;
    // rcNormalPosition — в координатах рабочей области основного монитора
    MONITORINFO pm{ sizeof(pm) };
    if (!GetMonitorInfoW(MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &pm)) return;
    const int x = work.left - pm.rcWork.left + (work.right - work.left - w) / 2;
    const int y = work.top - pm.rcWork.top + (work.bottom - work.top - h) / 2;
    wp.rcNormalPosition = { x, y, x + w, y + h };
    wp.showCmd = IsZoomed(hwnd) ? SW_SHOWMAXIMIZED : (IsIconic(hwnd) ? SW_SHOWMINIMIZED : SW_SHOWNORMAL);
    SetWindowPlacement(hwnd, &wp);
}
void WindowFrame::startMove() { if (m_window) m_window->startSystemMove(); }
bool WindowFrame::isMaximized() const { return m_hwnd && IsZoomed(static_cast<HWND>(m_hwnd)); }
