// Красивое окно установщика ZAVIRIA. Сами файлы, ярлыки и удаление делает встроенный Inno Setup (ресурс ENGINE),
// который запускается без своего окна и пишет ход работы в файл.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define IMGUI_DEFINE_MATH_OPERATORS
#include "../../ZAVIRIA/app/Updater.h"
#include <windows.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
    constexpr const char* kVersion = Updater::kVersion; // одна версия с программой
    constexpr float kW = 820, kH = 720;

    HWND g_hwnd = nullptr;
    ID3D11Device* g_device = nullptr;
    ID3D11DeviceContext* g_context = nullptr;
    IDXGISwapChain* g_swap = nullptr;
    ID3D11RenderTargetView* g_target = nullptr;
    ID3D11ShaderResourceView* g_logo = nullptr;
    ImFont* g_body = nullptr, *g_semi = nullptr, *g_bold = nullptr;
    float g_dpi = 1, g_alpha = 1;

    enum Page { Welcome, Folder, Modules, Model, Installing, Done };
    int g_page = Welcome, g_next = Welcome, g_direction = 1;
    float g_fade = 1;

    char g_dir[1024] = {};
    bool g_startMenu = true, g_desktop = false, g_autostart = false, g_autoUpdate = false; // честно: лишнее выключено, человек включает сам
    // модули: что включить сразу. Ненужное по умолчанию выключено; у каждого — главная настройка
    struct Module { const char* key; const char* section; const char* ini; const char* title; const char* hint; bool on;
                    const char* optSection; const char* optKey; const char* optNames[3]; const char* optValues[3]; int opt; };
    Module g_modules[] = {
        { "island", "overlay", "notch", "Островок", "Музыка, текст песен, таймеры и загрузки у края экрана.", true,
          "overlay", "notch_along", { "слева", "по центру", "справа" }, { "0", "500", "1000" }, 1 },
        { "pie", "pie", "enabled", "Круговое меню", "Любимые программы вокруг курсора по зажатому колёсику.", false,
          "pie", "tap_open", { "зажать", "нажать", nullptr }, { "0", "1", nullptr }, 0 },
        { "load", "overlay", "res", "Окно нагрузки", "FPS, процессор и память поверх игр.", false,
          "overlay", "res_detail", { "базовое", "обычное", "подробное" }, { "0", "1", "2" }, 1 },
        { "translate", "translate", "enabled", "Переводчик экрана", "Выдели текст на экране — рядом появится перевод.", false,
          "translate", "engine", { "быстро", "нейросетью", nullptr }, { "fast", "ai", nullptr }, 0 },
        { "mouse", "keys", "mouse", "Мышь поверх игры", "Зажал Ctrl + ` — курсор свободен, можно переключить трек.", false,
          nullptr, nullptr, { nullptr, nullptr, nullptr }, { nullptr, nullptr, nullptr }, 0 },
        { "discord", "discord", "enabled", "Статус в Discord", "Друзья видят, что у тебя играет.", false,
          "discord", "show_music", { "с музыкой", "без музыки", nullptr }, { "1", "0", nullptr }, 0 },
    };
    bool g_freshDir = false; // папки с программой до установки не было — при отмене убираем всё, что успело появиться
    int g_theme = 0; // 0 тёмная, 1 светлая, 2 как в Windows; остальное настраивается в самой программе
    int g_model = 2;
    std::string g_error;

    // ход установки
    HANDLE g_job = nullptr, g_process = nullptr;
    std::wstring g_tempDir, g_progressFile;
    int g_percent = 0, g_item = 0;
    float g_shownPercent = 0;
    std::string g_stage = "Готовлюсь…";
    bool g_failed = false;
    std::string g_warnings;
    double g_lastRead = 0;

    struct ModelInfo { const char* name; const char* size; const char* about; double gb; };
    const ModelInfo kModels[] = {
        { "Самая лёгкая", "0,7 ГБ", "Для слабых компьютеров. Быстрая, но простоватая.", 0.7 },
        { "Лёгкая", "1,8 ГБ", "Если видеокарта на 4 ГБ или её нет.", 1.8 },
        { "Обычная", "3,2 ГБ", "Для видеокарты от 6 ГБ. Хороший баланс.", 3.2 },
        { "Умная", "6,1 ГБ", "Для видеокарты от 8 ГБ. Умнее, но медленнее.", 6.1 },
        { "Пока не скачивать", "0 ГБ", "Выберешь потом в настройках программы.", 0 },
    };

    std::wstring Wide(const std::string& s) {
        if (s.empty()) return {};
        std::wstring out(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
        return out;
    }
    std::string Utf8(const std::wstring& s) {
        if (s.empty()) return {};
        std::string out(WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr), '\0');
        WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()), nullptr, nullptr);
        return out;
    }

    bool g_english = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_RUSSIAN;

    // Подписи окна на выбранном языке; язык можно сменить кнопками RU и EN
    const char* Tr(const char* text) {
        if (!g_english) return text;
        static const std::unordered_map<std::string, const char*> table = {
            { "Установка ZAVIRIA", "ZAVIRIA Setup" },
            { "Версия ", "Version " },
            { "Далее", "Next" },
            { "Назад", "Back" },
            { "Установить", "Install" },
            { "Обзор…", "Browse…" },
            { "Отменить", "Cancel" },
            { "Закрыть", "Close" },
            { "Запустить", "Launch" },
            { "советую", "recommended" },
            { "Папка установки", "Install folder" },
            { "Какую нейросеть поставить?", "Which AI model to install?" },
            { "Установка в ", "Installing to " },
            { "Привет! Сейчас поставим твою помощницу", "Hi! Let's install your assistant" },
            { "Ничего настраивать не нужно. Нажимай «Далее», всё нужное скачается само. Понадобится интернет.", "Nothing to configure. Click Next and everything downloads by itself. You will need internet." },
            { "Слышит и отвечает", "Hears and answers" },
            { "Говори с ней голосом, она поймёт и ответит вслух.", "Talk to her and she answers out loud." },
            { "Управляет компьютером", "Controls your computer" },
            { "Откроет программу, включит музыку, найдёт в интернете.", "Opens apps, plays music, searches the web." },
            { "Работает у тебя", "Runs on your PC" },
            { "Нейросеть и распознавание речи стоят на твоём компьютере.", "The AI and speech recognition stay on your computer." },
            { "Лучше оставить как есть. Программа хранит настройки рядом с собой, поэтому «Program Files» не подойдёт.", "Best left as is. Settings are kept next to the app, so Program Files will not work." },
            { "Добавить ZAVIRIA в меню «Пуск»", "Add ZAVIRIA to the Start menu" },
            { "Будет в списке всех приложений.", "It will appear in the app list." },
            { "Создать ярлык на рабочем столе", "Create a desktop shortcut" },
            { "Оформление", "Theme" }, { "Остальное настроишь в программе.", "Everything else is in the app settings." },
            { "Тёмная", "Dark" }, { "Светлая", "Light" }, { "Системная", "System" },
            { "Чтобы открывать одним двойным нажатием.", "Open it with a double click." },
            { "Запускать вместе с Windows", "Start with Windows" }, { "Тихо стартует в трее, когда включаешь компьютер.", "Starts quietly in the tray when you turn on the PC." },
            { "Это её мозги. Не знаешь — оставь как есть, поменять можно потом.", "This is her brain. Not sure? Leave it, you can change it later." },
            { "Самая лёгкая", "Lightest" },
            { "Лёгкая", "Light" },
            { "Обычная", "Standard" },
            { "Умная", "Smart" },
            { "Пока не скачивать", "Skip for now" },
            { "Для слабых компьютеров. Быстрая, но простоватая.", "For weak computers. Fast but simple." },
            { "Если видеокарта на 4 ГБ или её нет.", "For a 4 GB GPU or no GPU." },
            { "Для видеокарты от 6 ГБ. Хороший баланс.", "For 6 GB GPUs and up. Good balance." },
            { "Для видеокарты от 8 ГБ. Умнее, но медленнее.", "For 8 GB GPUs and up. Smarter but slower." },
            { "Выберешь потом в настройках программы.", "Choose later in the app settings." },
            { "Устанавливаю ZAVIRIA", "Installing ZAVIRIA" },
            { "Можно пойти налить чай. Когда всё будет готово, здесь появится кнопка запуска.", "Go grab a tea. A launch button appears here when it is done." },
            { "Распознавание речи", "Speech recognition" },
            { "Голос", "Voice" },
            { "Пульт в Telegram", "Telegram remote" },
            { "Нейросеть", "AI model" },
            { "Установка файлов", "Installing files" },
            { "готово", "done" },
            { "ждёт", "waiting" },
            { "ZAVIRIA установлена!", "ZAVIRIA is installed!" },
            { "привет", "hello" }, { "папка", "folder" }, { "модули", "modules" }, { "нейросеть", "AI model" },
            { "Куда поставить?", "Where to install?" },
            { "Что включить сразу?", "What to turn on now?" },
            { "Нажми, чтобы включить. Остальное — потом в настройках.", "Tap to turn on. Everything else is in settings later." },
            { "Меню «Пуск»", "Start menu" }, { "В списке приложений", "In the app list" },
            { "Рабочий стол", "Desktop" }, { "Ярлык на двойной щелчок", "Double-click shortcut" },
            { "С Windows", "With Windows" }, { "Тихо в трее при входе", "Quietly in the tray at sign-in" }
        };
        const auto it = table.find(text);
        return it == table.end() ? text : it->second;
    }

    // ------------------------------------------------------------ вид «Островок»: как сама программа — графит, линия Ави, один фиолетовый акцент
    float P(float v) { return v * g_dpi; }
    ImU32 C(int r, int g, int b, float a = 1) { return IM_COL32(r, g, b, static_cast<int>(std::clamp(a * g_alpha, 0.0f, 1.0f) * 255)); }
    ImU32 Ink(float a = 1) { return C(242, 242, 244, a); }
    ImU32 Muted(float a = 1) { return C(242, 242, 244, 0.50f * a); }
    ImU32 Violet(float a = 1) { return C(140, 108, 255, a); }
    ImU32 Danger(float a = 1) { return C(255, 159, 176, a); }
    ImFont* g_hero = nullptr; // крупные заголовки — Segoe UI Black

    float Anim(const char* id, bool on, float speed = 12) {
        static std::unordered_map<ImGuiID, float> values;
        float& v = values[ImGui::GetID(id)];
        v += ((on ? 1.0f : 0.0f) - v) * (1 - std::exp(-ImGui::GetIO().DeltaTime * speed));
        return v;
    }

    ImVec2 Measure(ImFont* f, float size, const char* text, float wrap = 0) { return f->CalcTextSizeA(P(size), FLT_MAX, wrap, Tr(text)); }
    float Text(ImFont* f, float size, ImVec2 pos, ImU32 col, const char* text, float wrap = 0) {
        ImGui::GetWindowDrawList()->AddText(f, P(size), pos, col, Tr(text), nullptr, wrap);
        return Measure(f, size, text, wrap).y;
    }
    // по центру; длинный текст переносится внутри [x0, x1]
    float TextC(ImFont* f, float size, float x0, float x1, float y, ImU32 col, const char* text) {
        const ImVec2 one = Measure(f, size, text);
        if (one.x <= x1 - x0) return Text(f, size, ImVec2((x0 + x1 - one.x) * 0.5f, y), col, text);
        return Text(f, size, ImVec2(x0, y), col, text, x1 - x0);
    }

    // одна строка, не шире maxW: лишнее заменяется на «…» (режем по целым буквам UTF-8)
    std::string Ellipsize(ImFont* f, float size, const char* text, float maxW) {
        std::string s = Tr(text);
        if (f->CalcTextSizeA(P(size), FLT_MAX, 0, s.c_str()).x <= maxW) return s;
        while (!s.empty()) {
            do s.pop_back(); while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
            if (!s.empty()) s.pop_back(); // первый байт буквы
            while (!s.empty() && s.back() == ' ') s.pop_back();
            if (f->CalcTextSizeA(P(size), FLT_MAX, 0, (s + "…").c_str()).x <= maxW) return s + "…";
        }
        return "…";
    }

    // главная кнопка экрана: белая капсула по центру
    bool MainButton(const char* id, const char* label, float cx, float y, bool enabled = true) {
        const float w = std::max(P(220), Measure(g_semi, 15, label).x + P(64)), h = P(50);
        const ImVec2 a(cx - w * 0.5f, y), b(cx + w * 0.5f, y + h);
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton(id, b - a) && enabled;
        const float hover = Anim(id, ImGui::IsItemHovered() && enabled);
        const bool down = ImGui::IsItemActive() && enabled;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (!enabled) dl->AddRectFilled(a, b, C(255, 255, 255, 0.12f), h * 0.5f);
        else {
            dl->AddRectFilled(a + ImVec2(0, P(6)), b + ImVec2(0, P(8)), C(0, 0, 0, 0.25f), h * 0.5f); // мягкая тень снизу
            const int v = down ? 217 : static_cast<int>(242 + 13 * hover);
            dl->AddRectFilled(a, b, C(v, v, std::min(255, v + 2)), h * 0.5f);
        }
        const ImVec2 size = Measure(g_semi, 15, label);
        Text(g_semi, 15, ImVec2(cx - size.x * 0.5f, y + (h - size.y) * 0.5f), enabled ? C(12, 12, 14) : Muted(0.8f), label);
        return clicked;
    }
    // тихая кнопка-ссылка под главной
    bool LinkButton(const char* id, const char* label, float cx, float y, bool warn = false) {
        const ImVec2 size = Measure(g_body, 13, label);
        const ImVec2 a(cx - size.x * 0.5f - P(10), y - P(6)), b(cx + size.x * 0.5f + P(10), y + size.y + P(6));
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton(id, b - a);
        const float hover = Anim(id, ImGui::IsItemHovered());
        Text(g_body, 13, ImVec2(cx - size.x * 0.5f, y), warn ? Danger(0.85f + 0.15f * hover) : Muted(1.0f + 0.9f * hover), label);
        return clicked;
    }
    // маленькая капсула выбора: выбранная — белая
    bool Chip(const char* id, const char* label, ImVec2 a, ImVec2 b, bool selected, float size = 12) {
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton(id, b - a);
        const float hover = Anim(id, ImGui::IsItemHovered()), on = Anim((std::string(id) + "#on").c_str(), selected, 14);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float r = (b.y - a.y) * 0.5f;
        dl->AddRectFilled(a, b, C(255, 255, 255, 0.07f + 0.05f * hover), r);
        if (on > 0.01f) dl->AddRectFilled(a, b, Ink(on), r);
        const ImVec2 sz = Measure(g_semi, size, label);
        const int v = static_cast<int>(242 - 230 * on);
        dl->PushClipRect(a, b, true);
        Text(g_semi, size, ImVec2((a.x + b.x - sz.x) * 0.5f, (a.y + b.y - sz.y) * 0.5f), C(v, v, v + 2 > 255 ? 255 : v + 2), label);
        dl->PopClipRect();
        return clicked;
    }
    // круг карточки: «+» или галка; on — от 0 до 1
    void Mark(ImVec2 c, float r, float on) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float k = 0.92f + 0.08f * on;
        dl->AddCircleFilled(c, r * k, C(255, 255, 255, 0.06f * (1 - on)), 40);
        if (on > 0.01f) {
            dl->AddCircleFilled(c, r * k + P(6) * on, Violet(0.10f * on), 40); // тихое свечение
            dl->AddCircleFilled(c, r * k, Violet(on), 40);
            const float s = r * 0.42f;
            ImVec2 tick[3] = { c + ImVec2(-s, 0), c + ImVec2(-s * 0.25f, s * 0.75f), c + ImVec2(s, -s * 0.7f) };
            dl->AddPolyline(tick, 3, Ink(on), 0, P(2.4f));
        }
        if (on < 0.99f) {
            const float s = r * 0.32f;
            dl->AddLine(c - ImVec2(s, 0), c + ImVec2(s, 0), Muted(1 - on), P(1.8f));
            dl->AddLine(c - ImVec2(0, s), c + ImVec2(0, s), Muted(1 - on), P(1.8f));
        }
    }
    // карточка-переключатель: нажал — загорелась. Подсказка обрезается по краю карточки
    bool Tile(const char* id, ImVec2 a, ImVec2 b, const char* title, const char* hint, bool on) {
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton(id, b - a);
        const float hover = Anim(id, ImGui::IsItemHovered()), lit = Anim((std::string(id) + "#on").c_str(), on, 14);
        const bool down = ImGui::IsItemActive();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float r = P(22);
        if (down) { const ImVec2 in(P(2), P(2)); a += in; b -= in; } // чуть проседает под пальцем
        dl->AddRectFilled(a, b, C(255, 255, 255, 0.035f + 0.065f * lit + 0.03f * hover), r);
        dl->AddRect(a, b, C(255, 255, 255, 0.06f + 0.16f * lit), r, 0, P(1));
        Mark(ImVec2(a.x + P(36), a.y + P(42)), P(20), lit);
        const float textW = b.x - a.x - P(70) - P(16);
        Text(g_semi, 15, ImVec2(a.x + P(70), a.y + P(19)), Ink(), Ellipsize(g_semi, 15, title, textW).c_str());
        Text(g_body, 13, ImVec2(a.x + P(70), a.y + P(43)), Muted(), Ellipsize(g_body, 13, hint, textW).c_str());
        return clicked;
    }

    // фон: графит, мягкий ореол сверху и линия Ави внизу — белая в середине, фиолетовая к краям
    void DrawBackground(ImVec2 size, float level) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilledMultiColor(ImVec2(0, 0), size, IM_COL32(12, 12, 14, 255), IM_COL32(12, 12, 14, 255), IM_COL32(23, 22, 27, 255), IM_COL32(23, 22, 27, 255));
        for (int i = 16; i >= 1; --i) dl->AddCircleFilled(ImVec2(size.x * 0.5f, -size.y * 0.18f), size.x * 0.62f * i / 16.0f, IM_COL32(140, 108, 255, 3), 64);
        const float t = static_cast<float>(ImGui::GetTime()) * 0.35f;
        const float base = size.y * 0.80f, amp = P(14) * (1 + 0.6f * level);
        constexpr int kSeg = 96;
        for (int strand = 0; strand < 3; ++strand) {
            const float ph = strand * 2.1f, f = 2.2f + strand * 0.55f;
            ImVec2 pts[kSeg + 1];
            for (int i = 0; i <= kSeg; ++i) {
                const float u = static_cast<float>(i) / kSeg, env = std::sin(u * 3.1416f);
                pts[i] = ImVec2(size.x * u, base + amp * env * (std::sin(u * f * 3.1416f + t + ph) + 0.4f * std::sin(u * 7.0f - t * 1.3f + ph)));
            }
            for (int pass = 0; pass < 3; ++pass) { // свечение: широкое и прозрачное → тонкое и яркое
                const float width = pass == 0 ? P(10) : pass == 1 ? P(4) : P(1.4f), alpha = pass == 0 ? 0.07f : pass == 1 ? 0.15f : 0.75f;
                for (int i = 0; i < kSeg; ++i) {
                    const float u = (i + 0.5f) / kSeg, mid = std::sin(u * 3.1416f), white = mid * mid; // к середине — белее и ярче
                    const int r = static_cast<int>(140 + 102 * white), g = static_cast<int>(108 + 134 * white);
                    dl->AddLine(pts[i], pts[i + 1], IM_COL32(r, g, 255, static_cast<int>(255 * alpha * (0.25f + 0.75f * mid) * (strand == 0 ? 1.0f : 0.55f))), width);
                }
            }
        }
    }

    void DrawCheck(ImVec2 c, float r) { Mark(c, r, 1); }

    // ------------------------------------------------------------ установка
    std::wstring TrimDir() {
        std::wstring dir = Wide(g_dir);
        while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/' || dir.back() == L' ')) dir.pop_back();
        return dir;
    }

    bool ReadableFile(const std::wstring& path, std::string& out) {
        const HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        char buffer[8192]; DWORD got = 0;
        const BOOL ok = ReadFile(f, buffer, sizeof(buffer) - 1, &got, nullptr);
        CloseHandle(f);
        if (!ok || got == 0) return false;
        out.assign(buffer, got);
        if (out.size() >= 3 && out.compare(0, 3, "\xEF\xBB\xBF") == 0) out.erase(0, 3);
        return true;
    }

    bool ExtractEngine(const std::wstring& target) {
        const HRSRC res = FindResourceW(nullptr, L"ENGINE", MAKEINTRESOURCEW(10));
        if (!res) return false;
        const HGLOBAL data = LoadResource(nullptr, res);
        const DWORD size = SizeofResource(nullptr, res);
        const HANDLE f = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        const BOOL ok = WriteFile(f, LockResource(data), size, &written, nullptr);
        CloseHandle(f);
        return ok && written == size;
    }

    void Go(int page) { g_direction = page >= g_page ? 1 : -1; g_next = page; }

    void CleanupTemp() {
        if (g_tempDir.empty()) return;
        DeleteFileW((g_tempDir + L"\\ZAVIRIA-Engine.exe").c_str());
        DeleteFileW(g_progressFile.c_str());
        DeleteFileW((g_progressFile + L".failed").c_str());
        DeleteFileW((g_tempDir + L"\\engine.log").c_str());
        RemoveDirectoryW(g_tempDir.c_str());
    }

    void StartInstall() {
        g_error.clear();
        const std::wstring dir = TrimDir();
        if (dir.size() < 4 || dir[1] != L':' || dir[2] != L'\\') { g_error = "Укажи полный путь, например C:\\Games\\ZAVIRIA."; return; }
        const int made = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        if (made != ERROR_SUCCESS && made != ERROR_ALREADY_EXISTS && made != ERROR_FILE_EXISTS) { g_error = "Не получилось создать эту папку. Выбери другую."; return; }
        const HANDLE test = CreateFileW((dir + L"\\.zaviria-test").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (test == INVALID_HANDLE_VALUE) { g_error = "В эту папку нельзя записывать. Выбери другую."; return; }
        CloseHandle(test);
        g_freshDir = GetFileAttributesW((dir + L"\\ZAVIRIA.exe").c_str()) == INVALID_FILE_ATTRIBUTES;

        wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp);
        g_tempDir = std::wstring(temp) + L"zaviria-setup-" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(g_tempDir.c_str(), nullptr);
        g_progressFile = g_tempDir + L"\\progress.txt";
        const std::wstring engine = g_tempDir + L"\\ZAVIRIA-Engine.exe";
        if (!ExtractEngine(engine)) { g_error = "Не получилось подготовить установку. Проверь, есть ли место на диске."; return; }

        std::wstring tasks;
        if (g_startMenu) tasks = L"startmenu";
        if (g_desktop) tasks += std::wstring(tasks.empty() ? L"" : L",") + L"desktopicon";
        if (g_autostart) tasks += std::wstring(tasks.empty() ? L"" : L",") + L"autostart";
        std::wstring cmd = L"\"" + engine + L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR=\"" + dir + L"\" /TASKS=\"" + tasks + L"\" /MODEL=" + std::to_wstring(g_model)
            + L" /PROGRESS=\"" + g_progressFile + L"\" /LOG=\"" + g_tempDir + L"\\engine.log\"";

        g_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, g_tempDir.c_str(), &si, &pi)) { g_error = "Не получилось запустить установку."; return; }
        AssignProcessToJobObject(g_job, pi.hProcess);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        g_process = pi.hProcess;
        g_percent = 0; g_item = 0; g_shownPercent = 0; g_stage = "Готовлюсь…"; g_failed = false; g_warnings.clear();
        Go(Installing);
    }

    // Отмена посреди установки: остановить её и убрать то, что успело появиться (если ставили с нуля, а не обновляли)
    void CancelInstall() {
        const bool wasRunning = g_process != nullptr;
        if (g_job) { TerminateJobObject(g_job, 1); CloseHandle(g_job); g_job = nullptr; }
        if (g_process) { WaitForSingleObject(g_process, 5000); CloseHandle(g_process); g_process = nullptr; }
        if (!wasRunning || !g_freshDir) return;
        const std::wstring dir = TrimDir();
        if (dir.size() < 4) return;
        std::wstring from = dir + L'\0'; // SHFileOperation ждёт двойной ноль в конце
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_NO_UI;
        SHFileOperationW(&op);
        for (const KNOWNFOLDERID& where : { FOLDERID_Desktop, FOLDERID_Programs }) {
            PWSTR folder = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(where, 0, nullptr, &folder))) { DeleteFileW((std::wstring(folder) + L"\\ZAVIRIA.lnk").c_str()); CoTaskMemFree(folder); }
        }
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{7E3C1A52-9B46-4D1E-8F27-5A0C6D2B9E11}_is1");
        HKEY run = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &run) == ERROR_SUCCESS) {
            RegDeleteValueW(run, L"ZAVIRIA");
            RegCloseKey(run);
        }
    }

    void LaunchApp();

    void PollInstall() {
        if (!g_process) return;
        const double now = ImGui::GetTime();
        if (now - g_lastRead > 0.2) {
            g_lastRead = now;
            std::string text;
            if (ReadableFile(g_progressFile, text)) {
                std::istringstream in(text);
                std::string a, b;
                if (std::getline(in, a) && std::getline(in, b)) {
                    if (!b.empty() && b.back() == '\r') b.pop_back();
                    int item = g_item; // пункт списка узнаём по подписи, назад он не откатывается
                    if (b.find("распознавание") != std::string::npos) item = 0;
                    else if (b.find("голос") != std::string::npos) item = 1;
                    else if (b.find("пульт") != std::string::npos) item = 2;
                    else if (b.find("нейросеть") != std::string::npos) item = 3;
                    else if (b.find("Копирую") != std::string::npos) item = 4;
                    if (item >= g_item) { g_item = item; g_percent = std::clamp(std::atoi(a.c_str()), 0, 100); }
                    if (!b.empty()) g_stage = b;
                }
            }
        }
        if (WaitForSingleObject(g_process, 0) != WAIT_OBJECT_0) return;
        DWORD code = 1;
        GetExitCodeProcess(g_process, &code);
        CloseHandle(g_process); g_process = nullptr;
        if (g_job) { CloseHandle(g_job); g_job = nullptr; }
        WritePrivateProfileStringW(L"app", L"lang", g_english ? L"en" : L"ru", (TrimDir() + L"\\zaviria.ini").c_str()); // выбранный язык сохраняем для программы
        if (!g_autoUpdate) { // при обновлении оформление и модули не трогаем
            const std::wstring ini = TrimDir() + L"\\zaviria.ini";
            WritePrivateProfileStringW(L"look", L"mode", std::to_wstring(g_theme).c_str(), ini.c_str());
            { // откуда скачан установщик: браузер пишет адрес в метку файла (Zone.Identifier) — программа покажет его в «О приложении»
                wchar_t self[MAX_PATH] = {};
                GetModuleFileNameW(nullptr, self, MAX_PATH);
                const std::wstring zone = std::wstring(self) + L":Zone.Identifier";
                wchar_t url[2048] = {};
                if (!GetPrivateProfileStringW(L"ZoneTransfer", L"ReferrerUrl", L"", url, 2048, zone.c_str()))
                    GetPrivateProfileStringW(L"ZoneTransfer", L"HostUrl", L"", url, 2048, zone.c_str());
                if (*url && _wcsnicmp(url, L"about:", 6) != 0) WritePrivateProfileStringW(L"app", L"source", url, ini.c_str());
            }
            for (const Module& m : g_modules) {
                WritePrivateProfileStringW(Wide(m.section).c_str(), Wide(m.ini).c_str(), m.on ? L"1" : L"0", ini.c_str());
                if (m.on && m.optKey && m.optValues[m.opt]) WritePrivateProfileStringW(Wide(m.optSection).c_str(), Wide(m.optKey).c_str(), Wide(m.optValues[m.opt]).c_str(), ini.c_str());
            }
        }
        g_failed = code != 0 || GetFileAttributesW((TrimDir() + L"\\ZAVIRIA.exe").c_str()) == INVALID_FILE_ATTRIBUTES;
        std::string failed;
        if (!g_failed && ReadableFile(g_progressFile + L".failed", failed)) g_warnings = failed;
        if (g_failed) g_error = "Установка не завершилась (код " + std::to_string(code) + "). Попробуй ещё раз.";
        if (g_autoUpdate && !g_failed) { LaunchApp(); PostMessageW(g_hwnd, WM_CLOSE, 0, 0); return; }
        Go(g_failed ? Folder : Done);
    }

    void BrowseFolder() {
        IFileOpenDialog* dialog = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dialog->SetTitle(L"Куда установить ZAVIRIA");
        if (SUCCEEDED(dialog->Show(g_hwnd))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    std::wstring chosen = path;
                    CoTaskMemFree(path);
                    while (!chosen.empty() && chosen.back() == L'\\') chosen.pop_back();
                    if (chosen.size() < 7 || _wcsicmp(chosen.c_str() + chosen.size() - 7, L"\\ZAVIRIA") != 0) chosen += L"\\ZAVIRIA";
                    strncpy_s(g_dir, Utf8(chosen).c_str(), _TRUNCATE);
                    g_error.clear();
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    double FreeGb() {
        const std::wstring dir = TrimDir();
        if (dir.size() < 3) return -1;
        ULARGE_INTEGER free{};
        if (!GetDiskFreeSpaceExW(dir.substr(0, 3).c_str(), &free, nullptr, nullptr)) return -1;
        return static_cast<double>(free.QuadPart) / (1024.0 * 1024.0 * 1024.0);
    }
    double NeedGb() { return 1.2 + kModels[g_model].gb; }

    // ------------------------------------------------------------ страницы
    struct Area { float x0, x1, y0, y1; };

    // заголовок экрана: крупно по центру и тихая строка под ним; возвращает y под ними
    float Heading(const Area& r, const char* title, const char* sub) {
        float y = r.y0;
        y += TextC(g_hero, 34, r.x0, r.x1, y, Ink(), title) + P(10);
        y += TextC(g_body, 14, r.x0, r.x1, y, Muted(), sub);
        return y + P(26);
    }

    void PageWelcome(const Area& r) {
        if (g_logo) { // планета-логотип крупно, с тихим ореолом
            const float ls = P(104), cx = (r.x0 + r.x1) * 0.5f, cy = r.y0 + ls * 0.5f;
            for (int i = 10; i >= 1; --i) ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(cx, cy), ls * 0.85f * i / 10.0f, Violet(0.018f), 48);
            ImGui::GetWindowDrawList()->AddImage(reinterpret_cast<ImTextureID>(g_logo), ImVec2(cx - ls * 0.5f, cy - ls * 0.5f), ImVec2(cx + ls * 0.5f, cy + ls * 0.5f), ImVec2(0, 0), ImVec2(1, 1), C(255, 255, 255));
        }
        const Area under{ r.x0, r.x1, r.y0 + (g_logo ? P(124) : 0), r.y1 };
        float y = Heading(under, "Привет! Сейчас поставим твою помощницу", "Ничего настраивать не нужно. Нажимай «Далее», всё нужное скачается само. Понадобится интернет.");
        struct Row { const char* title; const char* text; };
        const Row rows[] = {
            { "Слышит и отвечает", "Говори с ней голосом, она поймёт и ответит вслух." },
            { "Управляет компьютером", "Откроет программу, включит музыку, найдёт в интернете." },
            { "Работает у тебя", "Нейросеть и распознавание речи стоят на твоём компьютере." },
        };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float gap = P(12), w = (r.x1 - r.x0 - gap * 2) / 3, h = P(146);
        for (int i = 0; i < 3; ++i) {
            const ImVec2 a(r.x0 + i * (w + gap), y), b(a.x + w, y + h);
            dl->AddRectFilled(a, b, C(255, 255, 255, 0.035f), P(22));
            dl->AddRect(a, b, C(255, 255, 255, 0.06f), P(22), 0, P(1));
            const ImVec2 c(a.x + P(36), a.y + P(38));
            dl->AddCircleFilled(c, P(20), Violet(0.16f), 40);
            char n[4]; sprintf_s(n, "%d", i + 1);
            const ImVec2 ns = Measure(g_semi, 15, n);
            Text(g_semi, 15, c - ns * 0.5f, C(200, 186, 255), n);
            Text(g_semi, 15, ImVec2(a.x + P(16), a.y + P(74)), Ink(), rows[i].title, w - P(32));
            Text(g_body, 13, ImVec2(a.x + P(16), a.y + P(98)), Muted(), rows[i].text, w - P(32));
        }
    }

    void PageFolder(const Area& r) {
        float y = Heading(r, "Куда поставить?", "Лучше оставить как есть. Программа хранит настройки рядом с собой, поэтому «Program Files» не подойдёт.");
        const float browseW = P(120), h = P(56), gap = P(10), inputW = r.x1 - r.x0 - browseW - gap;
        ImGui::SetCursorScreenPos(ImVec2(r.x0, y));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, P(22));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(P(20), (h - P(16)) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, P(1));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(255, 255, 255, 13));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(255, 255, 255, 18));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(255, 255, 255, 20));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 20));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(242, 242, 244, 255));
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, IM_COL32(140, 108, 255, 150));
        ImGui::SetNextItemWidth(inputW);
        ImGui::InputText("##dir", g_dir, sizeof(g_dir));
        const bool editing = ImGui::IsItemActive();
        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(3);
        if (editing) ImGui::GetWindowDrawList()->AddRect(ImVec2(r.x0, y), ImVec2(r.x0 + inputW, y + h), Violet(), P(22), 0, P(1.2f));
        if (Chip("browse", "Обзор…", ImVec2(r.x1 - browseW, y), ImVec2(r.x1, y + h), false, 14)) BrowseFolder();
        y += h + P(10);
        const double free = FreeGb();
        if (free >= 0) {
            char text[120];
            sprintf_s(text, g_english ? "About %.1f GB needed, %.1f GB free" : "Нужно около %.1f ГБ, свободно %.1f ГБ", NeedGb(), free);
            Text(g_body, 13, ImVec2(r.x0 + P(20), y), free < NeedGb() ? Danger() : Muted(), text);
        }
        y += P(36);
        const float tw = (r.x1 - r.x0 - P(24)) / 3, th = P(84);
        if (Tile("start", ImVec2(r.x0, y), ImVec2(r.x0 + tw, y + th), "Меню «Пуск»", "В списке приложений", g_startMenu)) g_startMenu = !g_startMenu;
        if (Tile("desk", ImVec2(r.x0 + tw + P(12), y), ImVec2(r.x0 + tw * 2 + P(12), y + th), "Рабочий стол", "Ярлык на двойной щелчок", g_desktop)) g_desktop = !g_desktop;
        if (Tile("auto", ImVec2(r.x1 - tw, y), ImVec2(r.x1, y + th), "С Windows", "Тихо в трее при входе", g_autostart)) g_autostart = !g_autostart;
        y += th + P(22);
        Text(g_semi, 15, ImVec2(r.x0 + P(4), y + P(6)), Ink(), "Оформление");
        const char* themes[] = { "Тёмная", "Светлая", "Системная" };
        const float cw = P(100), ch = P(32), cg = P(6);
        for (int i = 0; i < 3; ++i) {
            const float x = r.x1 - (3 - i) * cw - (2 - i) * cg;
            char id[16];
            sprintf_s(id, "theme%d", i);
            if (Chip(id, themes[i], ImVec2(x, y), ImVec2(x + cw, y + ch), g_theme == i, 13)) g_theme = i;
        }
        y += P(48);
        if (!g_error.empty()) TextC(g_semi, 14, r.x0, r.x1, y, Danger(), g_error.c_str());
    }

    void PageModules(const Area& r) {
        float y = Heading(r, "Что включить сразу?", "Нажми, чтобы включить. Остальное — потом в настройках.");
        const int n = static_cast<int>(sizeof(g_modules) / sizeof(g_modules[0]));
        const float gap = P(12), w = (r.x1 - r.x0 - gap) / 2;
        for (int row = 0; row * 2 < n; ++row) {
            float rowH = 0, opens[2] = { 0, 0 };
            for (int col = 0; col < 2 && row * 2 + col < n; ++col) { // ряд по высоте старшей карточки — раскрытая не оставляет дыр
                const Module& m = g_modules[row * 2 + col];
                opens[col] = Anim((std::string(m.key) + "#h").c_str(), m.on && m.optNames[0], 12);
                rowH = std::max(rowH, opens[col]);
            }
            const float h = P(84) + P(44) * rowH;
            for (int col = 0; col < 2 && row * 2 + col < n; ++col) {
                Module& m = g_modules[row * 2 + col];
                const ImVec2 a(r.x0 + col * (w + gap), y), b(a.x + w, y + h);
                if (Tile(m.key, a, b, m.title, m.hint, m.on)) m.on = !m.on;
                const float open = opens[col];
                if (open > 0.02f && m.optNames[0]) { // главная настройка — только у включённого
                    const float saved = g_alpha;
                    g_alpha *= open;
                    int count = 0;
                    while (count < 3 && m.optNames[count]) ++count;
                    const float cw = std::min(P(96), (w - P(86) - P(12)) / 3), ch = P(28);
                    for (int i = 0; i < count; ++i) {
                        char id[40];
                        sprintf_s(id, "%s-opt%d", m.key, i);
                        const float x = a.x + P(70) + i * (cw + P(6)), cy = a.y + P(84);
                        if (Chip(id, m.optNames[i], ImVec2(x, cy), ImVec2(x + cw, cy + ch), m.opt == i) && open > 0.6f) m.opt = i;
                    }
                    g_alpha = saved;
                }
            }
            y += h + gap;
        }
    }

    void PageModel(const Area& r) {
        float y = Heading(r, "Какую нейросеть поставить?", "Это её мозги. Не знаешь — оставь как есть, поменять можно потом.");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 5; ++i) {
            const ImVec2 a(r.x0, y), b(r.x1, y + P(58));
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(a);
            if (ImGui::InvisibleButton("card", b - a)) g_model = i;
            const float hover = Anim("hover", ImGui::IsItemHovered()), on = Anim("on", g_model == i, 14);
            ImGui::PopID();
            dl->AddRectFilled(a, b, C(255, 255, 255, 0.035f + 0.065f * on + 0.03f * hover), P(20));
            dl->AddRect(a, b, C(255, 255, 255, 0.06f + 0.16f * on), P(20), 0, P(1));
            const ImVec2 c(a.x + P(29), a.y + P(29));
            dl->AddCircle(c, P(10), C(255, 255, 255, 0.28f * (1 - on)), 32, P(1.6f));
            if (on > 0.01f) { dl->AddCircleFilled(c, P(10), Violet(on), 32); dl->AddCircleFilled(c, P(4) * on, Ink(on), 24); }
            Text(g_semi, 15, ImVec2(a.x + P(52), a.y + P(9)), Ink(), kModels[i].name);
            if (i == 2) {
                const float x = a.x + P(52) + Measure(g_semi, 15, kModels[i].name).x;
                const ImVec2 size = Measure(g_semi, 11, "советую"), p0(x + P(10), a.y + P(10)), p1 = p0 + ImVec2(size.x + P(16), P(19));
                dl->AddRectFilled(p0, p1, Violet(0.22f), P(10));
                Text(g_semi, 11, ImVec2(p0.x + P(8), p0.y + (P(19) - size.y) * 0.5f), C(200, 186, 255), "советую");
            }
            Text(g_body, 13, ImVec2(a.x + P(52), a.y + P(32)), Muted(), kModels[i].about);
            const ImVec2 sz = Measure(g_semi, 14, kModels[i].size);
            Text(g_semi, 14, ImVec2(b.x - sz.x - P(20), a.y + (P(58) - sz.y) * 0.5f), Ink(0.9f), kModels[i].size);
            y += P(66);
        }
    }

    float OverallPercent() {
        const double weights[] = { 0.2, 0.3, 0.05, kModels[g_model].gb, 0.2 };
        double total = 0, passed = 0;
        for (int i = 0; i < 5; ++i) {
            if (i == 3 && g_model == 4) continue;
            total += weights[i];
            if (i < g_item) passed += weights[i];
            else if (i == g_item) passed += weights[i] * g_percent / 100.0;
        }
        return total > 0 ? static_cast<float>(passed / total * 100.0) : 0;
    }

    void PageInstalling(const Area& r) {
        float y = Heading(r, "Устанавливаю ZAVIRIA", "Можно пойти налить чай. Когда всё будет готово, здесь появится кнопка запуска.");
        g_shownPercent += (OverallPercent() - g_shownPercent) * (1 - std::exp(-ImGui::GetIO().DeltaTime * 8));
        char pct[16];
        sprintf_s(pct, "%d%%", static_cast<int>(g_shownPercent + 0.5f));
        y += TextC(g_hero, 64, r.x0, r.x1, y - P(8), Ink(0.92f), pct);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float bw = std::min(P(360), r.x1 - r.x0), bx = (r.x0 + r.x1 - bw) * 0.5f;
        const ImVec2 a(bx, y + P(4)), b(bx + bw, y + P(10));
        dl->AddRectFilled(a, b, C(255, 255, 255, 0.10f), P(3));
        const float w = bw * g_shownPercent / 100.0f;
        if (w > P(6)) {
            dl->AddRectFilled(a - ImVec2(0, P(3)), ImVec2(a.x + w, b.y + P(3)), Violet(0.12f), P(6)); // свечение
            dl->AddRectFilled(a, ImVec2(a.x + w, b.y), Violet(), P(3));
            const float sweep = std::fmod(static_cast<float>(ImGui::GetTime()) * 0.7f, 1.0f); // блик бежит по заполненной части
            const float sx = a.x + (w + P(80)) * sweep - P(40);
            dl->PushClipRect(a, ImVec2(a.x + w, b.y), true);
            const ImU32 clear = C(255, 255, 255, 0.0f), shine = C(255, 255, 255, 0.45f);
            dl->AddRectFilledMultiColor(ImVec2(sx - P(40), a.y), ImVec2(sx, b.y), clear, shine, shine, clear);
            dl->AddRectFilledMultiColor(ImVec2(sx, a.y), ImVec2(sx + P(40), b.y), shine, clear, clear, shine);
            dl->PopClipRect();
        }
        y += P(34);
        const char* names[] = { "Распознавание речи", "Голос", "Пульт в Telegram", "Нейросеть", "Установка файлов" };
        const float lw = std::min(P(420), r.x1 - r.x0), lx = (r.x0 + r.x1 - lw) * 0.5f;
        for (int i = 0; i < 5; ++i) {
            if (i == 3 && g_model == 4) continue;
            const bool done = i < g_item, current = i == g_item;
            const ImVec2 p0(lx, y), p1(lx + lw, y + P(40));
            if (current) dl->AddRectFilled(p0, p1, C(255, 255, 255, 0.06f), P(20));
            const ImVec2 c(p0.x + P(22), p0.y + P(20));
            if (done) Mark(c, P(9), 1);
            else if (current) {
                const float t = static_cast<float>(ImGui::GetTime()) * 5;
                dl->PathArcTo(c, P(8), t, t + 4.4f, 28);
                dl->PathStroke(Violet(), 0, P(2.2f));
            } else dl->AddCircle(c, P(8), C(255, 255, 255, 0.22f), 28, P(1.4f));
            const float textY = p0.y + (P(40) - Measure(g_semi, 14, "А").y) * 0.5f;
            Text(current || done ? g_semi : g_body, 14, ImVec2(p0.x + P(44), textY), current || done ? Ink() : Muted(), names[i]);
            char status[24];
            if (done) strcpy_s(status, "готово");
            else if (current) sprintf_s(status, "%d%%", g_percent);
            else strcpy_s(status, "ждёт");
            const ImVec2 ss = Measure(g_body, 13, status);
            Text(g_body, 13, ImVec2(p1.x - ss.x - P(18), p0.y + (P(40) - ss.y) * 0.5f), current ? Ink() : Muted(), status);
            y += P(42);
        }
    }

    void PageDone(const Area& r) {
        float y = r.y0 + P(30);
        {
            static double s_since = -1;
            if (s_since < 0) s_since = ImGui::GetTime();
            const float t = static_cast<float>(ImGui::GetTime() - s_since);
            const ImVec2 c((r.x0 + r.x1) * 0.5f, y + P(42));
            const float pop = t < 0.45f ? 1.0f - std::pow(1.0f - t / 0.45f, 3.0f) + std::sin(t / 0.45f * 3.1416f) * 0.12f : 1.0f;
            ImDrawList* cdl = ImGui::GetWindowDrawList();
            for (int wave = 0; wave < 2; ++wave) { // расходящиеся кольца
                const float k = std::fmod(t * 0.6f + wave * 0.5f, 1.0f);
                cdl->AddCircle(c, P(40) * (1.0f + k * 0.9f), Violet(0.30f * (1.0f - k)), 64, P(1.6f));
            }
            for (int i = 0; i < 10; ++i) { // искорки разлетаются один раз
                const float k = std::min(1.0f, t / 1.2f), ang = i * 0.6283f + 0.3f;
                if (k >= 1.0f) break;
                const ImVec2 sp = c + ImVec2(std::cos(ang), std::sin(ang)) * (P(50) + P(70) * k);
                cdl->AddCircleFilled(sp, P(3.0f * (1.0f - k)), i % 2 ? Violet(1.0f - k) : Ink(1.0f - k), 12);
            }
            DrawCheck(c, P(40) * std::max(0.2f, pop));
        }
        y += P(116);
        y += TextC(g_hero, 34, r.x0, r.x1, y, Ink(), "ZAVIRIA установлена!") + P(10);
        std::string note = "При первом запуске она сама покажет, что и где находится.";
        if (g_startMenu && g_desktop) note += " Ярлыки добавлены в «Пуск» и на рабочий стол.";
        else if (g_startMenu) note += " Ярлык добавлен в «Пуск».";
        else if (g_desktop) note += " Ярлык добавлен на рабочий стол.";
        y += TextC(g_body, 14, r.x0, r.x1, y, Muted(), g_english ? "On first launch she will show you around." : note.c_str()) + P(18);
        if (!g_warnings.empty()) {
            std::string warn = "Не удалось скачать:\n" + g_warnings + "\nЭти функции заработают, если запустить установщик ещё раз с интернетом.";
            Text(g_body, 13, ImVec2(r.x0, y), C(200, 186, 255), warn.c_str(), r.x1 - r.x0);
        }
    }

    void LaunchApp() {
        const std::wstring dir = TrimDir(), exe = dir + L"\\ZAVIRIA.exe";
        ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    }

    // островок сверху: шаг, ход установки или итог. Ширина плавно подстраивается под текст
    void DrawIsland(ImVec2 screen) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const char* names[] = { "привет", "папка", "модули", "нейросеть" };
        char text[96];
        const int page = g_next;
        if (page == Installing) sprintf_s(text, g_english ? "Installing · %d%%" : "Ставлю · %d%%", static_cast<int>(g_shownPercent + 0.5f));
        else if (page == Done) strcpy_s(text, g_english ? "Done" : "Готово");
        else sprintf_s(text, g_english ? "Step %d of 4 · %s" : "Шаг %d из 4 · %s", page + 1, Tr(names[page]));
        const ImVec2 ts = g_semi->CalcTextSizeA(P(13), FLT_MAX, 0, text);
        const float extra = page == Installing ? P(90 + 10) : page == Done ? 0 : P(6 * 3 + 18 + 4 * 3 + 10);
        const float target = P(10) + P(26) + P(10) + ts.x + extra + P(16);
        static float width = 0;
        width = width <= 0 ? target : width + (target - width) * (1 - std::exp(-ImGui::GetIO().DeltaTime * 10));
        const float h = P(44), x0 = (screen.x - width) * 0.5f, y0 = P(16);
        const ImVec2 a(x0, y0), b(x0 + width, y0 + h);
        dl->AddRectFilled(a + ImVec2(0, P(4)), b + ImVec2(0, P(6)), IM_COL32(0, 0, 0, 70), h * 0.5f);
        dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255), h * 0.5f);
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 15), h * 0.5f, 0, P(1));
        dl->PushClipRect(a, b, true);
        if (g_logo) dl->AddImage(reinterpret_cast<ImTextureID>(g_logo), ImVec2(x0 + P(10), y0 + P(9)), ImVec2(x0 + P(36), y0 + P(35)));
        float x = x0 + P(46);
        dl->AddText(g_semi, P(13), ImVec2(x, y0 + (h - ts.y) * 0.5f), IM_COL32(242, 242, 244, 255), text);
        x += ts.x + P(10);
        const float cy = y0 + h * 0.5f;
        if (page == Installing) {
            dl->AddRectFilled(ImVec2(x, cy - P(3)), ImVec2(x + P(90), cy + P(3)), IM_COL32(255, 255, 255, 36), P(3));
            dl->AddRectFilled(ImVec2(x, cy - P(3)), ImVec2(x + P(90) * g_shownPercent / 100.0f, cy + P(3)), IM_COL32(140, 108, 255, 255), P(3));
        } else if (page != Done) {
            for (int i = 0; i < 4; ++i) {
                char id[16]; sprintf_s(id, "dot%d", i);
                const float cur = Anim(id, i == page, 10), w = P(6) + P(12) * cur;
                const ImU32 col = i < page ? IM_COL32(140, 108, 255, 255) : i == page ? IM_COL32(242, 242, 244, 255) : IM_COL32(255, 255, 255, 51);
                dl->AddRectFilled(ImVec2(x, cy - P(3)), ImVec2(x + w, cy + P(3)), col, P(3));
                x += w + P(4);
            }
        }
        dl->PopClipRect();
    }

    void Frame() {
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 screen = io.DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(screen);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::Begin("##setup", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::PopStyleVar();
        g_alpha = 1;
        PollInstall();
        DrawBackground(screen, g_page == Installing ? g_shownPercent / 100.0f : g_page == Done ? 1.0f : 0.0f);
        DrawIsland(screen);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // язык — слева сверху, свернуть и закрыть — справа
        const float by = P(22), bs = P(32), bx = screen.x - P(14);
        if (g_page != Installing) { // выбор языка сразу виден и понятен без перевода
            const float lw = P(44), lh = P(28), lx = P(18);
            if (Chip("langRu", "RU", ImVec2(lx, by + P(2)), ImVec2(lx + lw, by + P(2) + lh), !g_english)) g_english = false;
            if (Chip("langEn", "EN", ImVec2(lx + lw + P(4), by + P(2)), ImVec2(lx + lw * 2 + P(4), by + P(2) + lh), g_english)) g_english = true;
        }
        ImGui::SetCursorScreenPos(ImVec2(bx - bs, by));
        if (ImGui::InvisibleButton("close", ImVec2(bs, bs))) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
        { const float h = Anim("close", ImGui::IsItemHovered()); const ImVec2 c(bx - bs * 0.5f, by + bs * 0.5f); const float s = P(5.5f);
          dl->AddCircleFilled(c, bs * 0.5f, C(255, 255, 255, 0.10f * h), 32);
          dl->AddLine(c - ImVec2(s, s), c + ImVec2(s, s), Ink(0.6f + 0.4f * h), P(1.5f)); dl->AddLine(c + ImVec2(s, -s), c + ImVec2(-s, s), Ink(0.6f + 0.4f * h), P(1.5f)); }
        ImGui::SetCursorScreenPos(ImVec2(bx - bs * 2 - P(4), by));
        if (ImGui::InvisibleButton("min", ImVec2(bs, bs))) ShowWindow(g_hwnd, SW_MINIMIZE);
        { const float h = Anim("min", ImGui::IsItemHovered()); const ImVec2 c(bx - bs * 1.5f - P(4), by + bs * 0.5f);
          dl->AddCircleFilled(c, bs * 0.5f, C(255, 255, 255, 0.10f * h), 32);
          dl->AddLine(c - ImVec2(P(5.5f), 0), c + ImVec2(P(5.5f), 0), Ink(0.6f + 0.4f * h), P(1.5f)); }

        // плавная смена страниц
        const float dt = io.DeltaTime;
        if (g_next != g_page) { g_fade -= dt * 9; if (g_fade <= 0) { g_fade = 0; g_page = g_next; } }
        else g_fade = std::min(1.0f, g_fade + dt * 7);
        const float eased = g_fade * g_fade * (3 - 2 * g_fade), shift = (1 - eased) * P(26) * g_direction * (g_next != g_page ? -1.0f : 1.0f);
        const bool canClick = g_next == g_page;
        const float contentW = std::min(P(620), screen.x - P(80)), x0 = (screen.x - contentW) * 0.5f;
        const float linkY = screen.y - P(28) - P(18), mainY = linkY - P(14) - P(50);
        Area area{ x0 + shift, x0 + contentW + shift, P(96), mainY - P(16) };

        g_alpha = eased;
        ImGui::GetStyle().Alpha = std::max(eased, 0.01f);
        ImGui::BeginDisabled(!canClick);
        switch (g_page) {
        case Welcome: PageWelcome(area); break;
        case Folder: PageFolder(area); break;
        case Modules: PageModules(area); break;
        case Model: PageModel(area); break;
        case Installing: PageInstalling(area); break;
        case Done: PageDone(area); break;
        }

        // внизу: одна главная кнопка и тихая ссылка под ней
        const float cx = screen.x * 0.5f + shift;
        switch (g_page) {
        case Welcome: {
            if (MainButton("next", "Далее", cx, mainY) && canClick) Go(Folder);
            const std::string where = std::string(Tr("Установка в ")) + Utf8(TrimDir());
            TextC(g_body, 12, area.x0, area.x1, linkY, Muted(0.75f), where.c_str());
            break; }
        case Folder:
            if (MainButton("next", "Далее", cx, mainY, Utf8(TrimDir()).size() > 3) && canClick) { g_error.clear(); Go(Modules); }
            if (LinkButton("back", "Назад", cx, linkY) && canClick) Go(Welcome);
            break;
        case Modules:
            if (MainButton("next", "Далее", cx, mainY) && canClick) Go(Model);
            if (LinkButton("back", "Назад", cx, linkY) && canClick) Go(Folder);
            break;
        case Model: {
            const double free = FreeGb();
            const bool enough = free < 0 || free >= NeedGb();
            if (!enough) {
                char t[120];
                sprintf_s(t, g_english ? "About %.1f GB needed, %.1f GB free" : "Нужно около %.1f ГБ, свободно %.1f ГБ", NeedGb(), free);
                TextC(g_semi, 13, area.x0, area.x1, mainY - P(26), Danger(), t);
            }
            if (MainButton("next", "Установить", cx, mainY, enough) && canClick) { StartInstall(); if (!g_error.empty()) Go(Folder); }
            if (LinkButton("back", "Назад", cx, linkY) && canClick) Go(Modules);
            break; }
        case Installing:
            if (LinkButton("cancel", "Отменить", cx, linkY, true) && canClick) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
            break;
        case Done:
            if (MainButton("run", "Запустить", cx, mainY) && canClick) { LaunchApp(); PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
            if (LinkButton("closeAll", "Закрыть", cx, linkY) && canClick) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
            break;
        }
        ImGui::EndDisabled();
        ImGui::GetStyle().Alpha = 1;
        g_alpha = 1;
        ImGui::End();
    }

    // ------------------------------------------------------------ Windows и видеокарта
    void LoadLogo() {
        const HRSRC res = FindResourceW(nullptr, L"LOGO", MAKEINTRESOURCEW(10));
        if (!res) return;
        const auto* bytes = static_cast<BYTE*>(LockResource(LoadResource(nullptr, res)));
        IWICImagingFactory* factory = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return;
        IWICStream* stream = nullptr; IWICBitmapDecoder* decoder = nullptr; IWICBitmapFrameDecode* frame = nullptr; IWICFormatConverter* conv = nullptr;
        factory->CreateStream(&stream);
        stream->InitializeFromMemory(const_cast<BYTE*>(bytes), SizeofResource(nullptr, res));
        if (SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) && SUCCEEDED(decoder->GetFrame(0, &frame))) {
            factory->CreateFormatConverter(&conv);
            conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
            UINT w = 0, h = 0; conv->GetSize(&w, &h);
            std::vector<BYTE> pixels(static_cast<size_t>(w) * h * 4);
            conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data());
            D3D11_TEXTURE2D_DESC desc{}; desc.Width = w; desc.Height = h; desc.MipLevels = 1; desc.ArraySize = 1; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1; desc.Usage = D3D11_USAGE_IMMUTABLE; desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{ pixels.data(), w * 4, 0 };
            ID3D11Texture2D* texture = nullptr;
            if (SUCCEEDED(g_device->CreateTexture2D(&desc, &init, &texture))) { g_device->CreateShaderResourceView(texture, nullptr, &g_logo); texture->Release(); }
            conv->Release();
        }
        if (frame) frame->Release();
        if (decoder) decoder->Release();
        stream->Release();
        factory->Release();
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return TRUE;
        switch (msg) {
        case WM_NCHITTEST: {
            POINT p{ static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)) };
            ScreenToClient(hwnd, &p);
            RECT rc; GetClientRect(hwnd, &rc);
            // RU/EN слева сверху — кнопки, а не «за что тянуть окно» (иначе щелчок по ним начинал перетаскивание)
            const bool langButtons = p.y < static_cast<LONG>(P(64)) && p.x < static_cast<LONG>(P(124));
            return p.y < static_cast<LONG>(P(72)) && p.x < rc.right - static_cast<LONG>(P(96)) && !langButtons ? HTCAPTION : HTCLIENT;
        }
        case WM_CLOSE:
            if (g_process) {
                if (MessageBoxW(hwnd, L"Установка ещё идёт. Прервать её? Всё, что успело установиться, будет удалено.", L"ZAVIRIA", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return 0;
                CancelInstall();
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        strncpy_s(g_dir, Utf8(std::wstring(local) + L"\\ZAVIRIA").c_str(), _TRUNCATE);
        CoTaskMemFree(local);
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"ZAVIRIA.Setup";
    RegisterClassExW(&wc);

    POINT cursor{}; GetCursorPos(&cursor);
    const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    using GetDpiFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (const auto fn = reinterpret_cast<GetDpiFn>(GetProcAddress(LoadLibraryW(L"Shcore.dll"), "GetDpiForMonitor"))) fn(monitor, 0, &dpiX, &dpiY);
    g_dpi = dpiX / 96.0f;
    MONITORINFO info{ sizeof(info) }; GetMonitorInfoW(monitor, &info);
    const int w = static_cast<int>(kW * g_dpi), h = static_cast<int>(kH * g_dpi);
    const int x = info.rcWork.left + (info.rcWork.right - info.rcWork.left - w) / 2, y = info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - h) / 2;
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Установка ZAVIRIA", WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU, x, y, w, h, nullptr, nullptr, instance, nullptr);
    BOOL dark = TRUE; int round = 2;
    DwmSetWindowAttribute(g_hwnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(g_hwnd, 33, &round, sizeof(round));

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, nullptr, &g_context)) &&
        FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &g_swap, &g_device, nullptr, &g_context))) {
        MessageBoxW(nullptr, L"Не получилось запустить окно установки: видеокарта недоступна.", L"ZAVIRIA", MB_ICONERROR);
        return 1;
    }
    ID3D11Texture2D* back = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    g_device->CreateRenderTargetView(back, nullptr, &g_target);
    back->Release();

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    const auto font = [&](const char* name, const char* fallback) {
        const std::string path = std::string("C:\\Windows\\Fonts\\") + name;
        ImFont* f = GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES ? io.Fonts->AddFontFromFileTTF(path.c_str(), 16 * g_dpi) : nullptr;
        return f ? f : io.Fonts->AddFontFromFileTTF((std::string("C:\\Windows\\Fonts\\") + fallback).c_str(), 16 * g_dpi);
    };
    g_body = font("segoeui.ttf", "arial.ttf");
    g_semi = font("seguisb.ttf", "arial.ttf");
    g_bold = font("segoeuib.ttf", "arialbd.ttf");
    g_hero = font("seguibl.ttf", "segoeuib.ttf"); // Segoe UI Black — крупные заголовки
    io.FontDefault = g_body;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);
    LoadLogo();

    // Служебные ключи для проверки: --page N показывает страницу, --autorun ставит без нейросети
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool autorun = false;
    for (int i = 1; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--page") && i + 1 < argc) {
            g_page = g_next = std::clamp(_wtoi(argv[++i]), 0, 4);
            if (g_page == Installing) { g_percent = 66; g_item = 1; g_shownPercent = 8; g_stage = "Скачиваю: голос"; }
        }
        if (!wcscmp(argv[i], L"--autorun")) autorun = true;
        if (!wcscmp(argv[i], L"--update")) { autorun = true; g_autoUpdate = true; }
        if (!wcscmp(argv[i], L"--dir") && i + 1 < argc) strncpy_s(g_dir, Utf8(argv[++i]).c_str(), _TRUNCATE);
    }
    LocalFree(argv);

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    if (autorun) {
        g_model = 4;
        if (g_autoUpdate) { // обновление не трогает нейросеть и оставляет ярлыки как были
            PWSTR desktop = nullptr;
            g_desktop = false;
            g_autostart = false; // при обновлении автозапуск не трогаем — его включают и выключают в самой программе
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop))) {
                g_desktop = GetFileAttributesW((std::wstring(desktop) + L"\\ZAVIRIA.lnk").c_str()) != INVALID_FILE_ATTRIBUTES;
                CoTaskMemFree(desktop);
            }
        }
        StartInstall();
    }

    bool running = true;
    while (running) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        Frame();
        ImGui::Render();
        const float clear[4] = { 0.05f, 0.03f, 0.1f, 1 };
        g_context->OMSetRenderTargets(1, &g_target, nullptr);
        g_context->ClearRenderTargetView(g_target, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    CancelInstall();
    CleanupTemp();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
