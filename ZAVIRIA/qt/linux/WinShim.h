#pragma once
// Linux: окна поверх экрана (островок, оверлей, круговое меню) написаны на Win32 — свой поток, своя очередь сообщений,
// попиксельная альфа. Здесь те же вызовы поверх Qt и layer-shell (KWin держит окно над всеми, без рамки и фокуса).
// Окно живёт в главном потоке Qt; поток модуля шлёт ему кадры и забирает события мыши из своей очереди.
// Координаты — в пикселях экрана (как в Windows с масштабом 100 %), от левого верхнего угла основного монитора.
#include "../../platform/Compat.h"

#include <cstdint>
#include <string>
#include <vector>

using LRESULT = intptr_t;
using WPARAM = uintptr_t;
using LPARAM = intptr_t;
using LONG = int32_t;
using LONG_PTR = intptr_t;
using UINT_PTR = uintptr_t;
using HINSTANCE = void*;
using HCURSOR = void*;
using HRESULT = int32_t;
using LANGID = uint16_t;
using UINT16 = uint16_t;
using ULONG_PTR = uintptr_t;
#define CALLBACK
#define WINAPI
using WNDPROC = LRESULT (*)(HWND, UINT, WPARAM, LPARAM);

struct POINT { LONG x = 0, y = 0; };
struct SIZE { LONG cx = 0, cy = 0; };
struct RECT { LONG left = 0, top = 0, right = 0, bottom = 0; };
struct MSG { HWND hwnd = nullptr; UINT message = 0; WPARAM wParam = 0; LPARAM lParam = 0; };
struct WNDCLASSW { UINT style = 0; WNDPROC lpfnWndProc = nullptr; int cbClsExtra = 0, cbWndExtra = 0; HINSTANCE hInstance = nullptr; void* hIcon = nullptr; HCURSOR hCursor = nullptr; void* hbrBackground = nullptr; const wchar_t* lpszMenuName = nullptr; const wchar_t* lpszClassName = nullptr; };
struct MONITORINFO { DWORD cbSize = sizeof(MONITORINFO); RECT rcMonitor, rcWork; DWORD dwFlags = 0; };
union LARGE_INTEGER { struct { DWORD LowPart; LONG HighPart; }; long long QuadPart; };
union ULARGE_INTEGER { struct { DWORD LowPart; DWORD HighPart; }; unsigned long long QuadPart; };
struct SYSTEM_POWER_STATUS { BYTE ACLineStatus = 255, BatteryFlag = 128, BatteryLifePercent = 255, SystemStatusFlag = 0; DWORD BatteryLifeTime = 0xFFFFFFFF, BatteryFullLifeTime = 0xFFFFFFFF; };
struct WIN32_FILE_ATTRIBUTE_DATA { DWORD dwFileAttributes = 0; FILETIME ftCreationTime{}, ftLastAccessTime{}, ftLastWriteTime{}; DWORD nFileSizeHigh = 0, nFileSizeLow = 0; };
enum GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard };

#define WM_SETCURSOR 0x0020
#define WM_MOUSEACTIVATE 0x0021
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_MOUSEWHEEL 0x020A
#define WM_MOUSELEAVE 0x02A3
#define WM_TIMER 0x0113
#define WM_EXITSIZEMOVE 0x0232
#define WM_KEYDOWN 0x0100
#define WM_APP 0x8000
// перетаскивание файлов на окно (в Windows — IDropTarget): список путей — ShimDroppedFiles
#define WM_ZDRAGENTER 0x8101
#define WM_ZDRAGLEAVE 0x8102
#define WM_ZDROP 0x8103
#define MA_NOACTIVATE 3
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define WHEEL_DELTA 120
#define PM_REMOVE 1
#define QS_ALLINPUT 0x04FF
#define GWL_EXSTYLE (-20)
#define WS_POPUP 0x80000000u
#define WS_EX_TOPMOST 0x00000008u
#define WS_EX_TRANSPARENT 0x00000020u
#define WS_EX_TOOLWINDOW 0x00000080u
#define WS_EX_LAYERED 0x00080000u
#define WS_EX_NOACTIVATE 0x08000000u
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOW 5
#define SW_SHOWNA 8
#define SW_SHOWNOACTIVATE 4
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOACTIVATE 0x0010
#define SWP_NOOWNERZORDER 0x0200
#define HWND_TOPMOST (reinterpret_cast<HWND>(-1))
#define MONITOR_DEFAULTTOPRIMARY 1
#define MONITOR_DEFAULTTONEAREST 2
#define MONITORINFOF_PRIMARY 1
#define GA_ROOT 2
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_SWAPBUTTON 23
#define SM_CXDRAG 68
#define SM_CYDRAG 69
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_BACK 0x08
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B
#define S_OK 0
#define FAILED(hr) ((hr) < 0)
#define SUCCEEDED(hr) ((hr) >= 0)
#define IDC_ARROW (reinterpret_cast<const wchar_t*>(32512))
#define IDC_HAND (reinterpret_cast<const wchar_t*>(32649))
#define IDC_SIZEALL (reinterpret_cast<const wchar_t*>(32646))

inline WORD LOWORD(uintptr_t v) { return static_cast<WORD>(v & 0xFFFF); }
inline WORD HIWORD(uintptr_t v) { return static_cast<WORD>((v >> 16) & 0xFFFF); }
inline LPARAM MAKELPARAM(int lo, int hi) { return static_cast<LPARAM>((static_cast<uint32_t>(static_cast<uint16_t>(lo))) | (static_cast<uint32_t>(static_cast<uint16_t>(hi)) << 16)); }
inline short GET_WHEEL_DELTA_WPARAM(WPARAM w) { return static_cast<short>(HIWORD(w)); }
inline BOOL PtInRect(const RECT* r, POINT p) { return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom; }
inline BOOL InflateRect(RECT* r, int dx, int dy) { r->left -= dx; r->top -= dy; r->right += dx; r->bottom += dy; return TRUE; }
inline BOOL IntersectRect(RECT* out, const RECT* a, const RECT* b) {
    RECT r{ std::max(a->left, b->left), std::max(a->top, b->top), std::min(a->right, b->right), std::min(a->bottom, b->bottom) };
    const bool hit = r.left < r.right && r.top < r.bottom;
    *out = hit ? r : RECT{};
    return hit;
}

// окна и сообщения
HINSTANCE GetModuleHandleW(const wchar_t*);
WORD RegisterClassW(const WNDCLASSW* wc);
HWND CreateWindowExW(DWORD exStyle, const wchar_t* cls, const wchar_t* title, DWORD style, int x, int y, int w, int h, HWND parent, void* menu, HINSTANCE inst, void* param);
BOOL DestroyWindow(HWND hwnd);
LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
BOOL PeekMessageW(MSG* msg, HWND hwnd, UINT, UINT, UINT remove);
BOOL TranslateMessage(const MSG*);
LRESULT DispatchMessageW(const MSG* msg);
BOOL PostMessageW(HWND hwnd, UINT message, WPARAM wp, LPARAM lp); // из любого потока — в очередь потока окна
DWORD MsgWaitForMultipleObjects(DWORD, const void*, BOOL, DWORD ms, DWORD);
BOOL ShowWindow(HWND hwnd, int cmd);
BOOL IsWindowVisible(HWND hwnd);
BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT);
BOOL GetWindowRect(HWND hwnd, RECT* r);
LONG_PTR GetWindowLongPtrW(HWND hwnd, int index);
LONG_PTR SetWindowLongPtrW(HWND hwnd, int index, LONG_PTR value);
HCURSOR LoadCursorW(HINSTANCE, const wchar_t* id);
HCURSOR SetCursor(HCURSOR cursor);
HWND SetCapture(HWND hwnd);
BOOL ReleaseCapture();
HRESULT DwmFlush();

// мышь, экран, время
BOOL GetCursorPos(POINT* p);          // где мышь, если она над одним из наших окон; иначе — далеко за экраном
BOOL ScreenToClient(HWND hwnd, POINT* p);
short GetAsyncKeyState(int key);      // только кнопки мыши над нашими окнами
int GetSystemMetrics(int index);
void* MonitorFromPoint(POINT, DWORD);
void* MonitorFromWindow(HWND, DWORD);
void* MonitorFromRect(const RECT*, DWORD);
BOOL GetMonitorInfoW(void* monitor, MONITORINFO* info);
HWND WindowFromPoint(POINT);
HWND GetAncestor(HWND, UINT);
HWND GetForegroundWindow();
DWORD GetWindowThreadProcessId(HWND, DWORD* pid);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* f);
BOOL QueryPerformanceCounter(LARGE_INTEGER* c);
BOOL GetSystemPowerStatus(SYSTEM_POWER_STATUS* s);
BOOL GetFileAttributesExW(const wchar_t* path, GET_FILEEX_INFO_LEVELS, void* out);
DWORD GetModuleFileNameW(HINSTANCE, wchar_t* out, DWORD size);
HINSTANCE ShellExecuteW(HWND, const wchar_t* op, const wchar_t* file, const wchar_t* params, const wchar_t* dir, int show); // «open» — xdg-open

// своё для Linux
// кадр окна: BGRA с предумноженной альфой (как у UpdateLayeredWindow), левый верхний угол (x, y) в пикселях экрана
// canvasW/H > 0 — окно размером canvas в (x, y), а кадр — внутри него в (fx, fy): круговое меню во весь экран ловит мышь везде
void ShimPresent(HWND hwnd, const void* bits, int width, int height, int x, int y, int canvasW = 0, int canvasH = 0, int fx = 0, int fy = 0);
// где окно ловит мышь (в пикселях окна); вне — мышь проходит насквозь. Пусто — нигде
void ShimSetInput(HWND hwnd, const RECT& rect);
float ShimScale();                                 // масштаб основного экрана (1, 1.25…)
std::vector<std::wstring> ShimDroppedFiles(HWND hwnd); // пути последнего WM_ZDRAGENTER / WM_ZDROP
void ShimCopyFiles(const std::vector<std::wstring>& paths);  // в буфер обмена, как «Копировать» в Dolphin
bool ShimDragFiles(HWND hwnd, const std::wstring& path);     // перетащить файл из окна; true — его переместили
void ShimSetKeyboard(HWND hwnd, bool take);  // окно забирает клавиатуру, пока видно (Esc, Enter…) → WM_KEYDOWN с кодом VK_*
// Глобальные сочетания через KDE (KGlobalAccel), но хозяйка — программа: сочетание берётся из её настроек и ставится в KDE само.
// trigger — как в настройках: «моды|k|код клавиши» (моды: 1 Ctrl, 2 Alt, 4 Shift, 8 Win; код — как VK_* в Windows).
// Повторный вызов с тем же id меняет сочетание; пустой trigger — снять.
void ShimGlobalShortcut(const char* id, const std::wstring& text, const std::string& trigger, void (*pressed)());
std::string ShimHotkeyName(const std::string& trigger); // «Alt + T»; пусто — не клавиша
// следующее нажатие клавиш в окнах программы станет сочетанием (Esc или 15 с тишины — отмена: пустая строка).
// Пока ждём, сочетания KDE выключены — иначе их нельзя было бы выбрать. done зовётся в главном потоке
void ShimCaptureHotkey(void (*done)(const std::string& trigger));
// значок программы (.desktop) или файла по типу — BGRA с умноженной прозрачностью; false — нет значка
bool ShimIcon(const std::wstring& target, int size, std::vector<uint32_t>& px, int& width, int& height);
