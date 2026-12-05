#pragma once
// Внешний вид: масштаб под DPI, шрифты, цвета, стиль ImGui, палитры настроений.

#include <string>
#include "../ImGui/imgui.h"

#include <cmath>

struct Settings;

namespace Theme {
    // Настроение Ани — от него зависят цвета сферы, фона и акцентов
    enum class Mood { Idle, Listening, Thinking, Speaking };

    struct Color {
        float r, g, b;
        ImU32 WithAlpha(float a) const;
        Color Mix(const Color& to, float t) const;
    };

    extern float dpi;          // 1.0 = 96 DPI
    extern ImFont* body;       // обычный текст
    extern ImFont* semibold;   // подписи, кнопки
    extern ImFont* display;    // заголовки
    extern ImFont* hero;       // крупное приветствие
    extern ImFont* plain;      // обычный чёткий шрифт: коды должны читаться при любом оформлении
    extern ImFont* title;      // названия настроек и карточек — жирный
    extern ImFont* poster;     // крупная надпись на главной — очень жирный
    extern ImFont* nameFont;   // имя помощницы на главной — Playfair Display курсив (fonts\, OFL)
    extern ImFont* num;        // цифры и заголовки виджетов главной — Segoe UI Bold (цифры одной ширины)
    extern ImFont* ui;         // подписи виджетов главной — Segoe UI: чётко при любом шрифте приложения
    extern ImFont* mono;       // поле ввода и мелкие подписи на главной — моноширинный

    extern ImU32 kInk, kInkSoft, kInkMuted; // цвет текста зависит от темы: светлый на тёмном, чернила на бумаге
    constexpr ImU32 kOk = IM_COL32(110, 231, 183, 255);
    constexpr ImU32 kBad = IM_COL32(251, 113, 133, 255);

    void Init(float dpiScale);      // шрифты + стиль
    void LoadFonts();               // загрузить шрифты по настройкам
    float Px(float value);          // значение в пикселях с учётом DPI
    constexpr float kControlText = 14.5f; // текст в кнопках, полях и списках (логические px) — один размер во всём приложении
    // Доля пути за кадр для плавного сближения: одинаково мягко при любой частоте кадров
    // dt ограничен 1/15 с: при 30 и 144 к/с движение одинаковое, а зависший кадр не даёт прыжка
    inline float Ease(float dt, float speed) { return 1.0f - std::exp(-std::fmin(dt, 1.0f / 15.0f) * speed); }
    // Единая система движения: три длительности (за столько проходится ~95 % пути) и одни кривые для всего интерфейса
    namespace Motion {
        constexpr float kFast = 0.15f;   // наведение, нажатие, цвет
        constexpr float kNormal = 0.25f; // переключатели, сегменты, строки
        constexpr float kLarge = 0.40f;  // страницы, вкладки, крупные блоки
        // мягкое приближение (ease-out): сразу трогается и плавно доезжает
        inline float To(float& value, float target, float dt, float duration) {
            value += (target - value) * Ease(dt, 3.0f / duration);
            if (std::fabs(target - value) < 1e-4f) value = target;
            return value;
        }
        // пружина без перелёта (ζ = 1) — для размеров и мест: продолжает движение с текущей скоростью, если цель сменилась на ходу
        struct Spring {
            float x = 0, v = 0;
            float Step(float target, float dt, float duration) {
                const float w = 4.6f / duration;
                for (float left = std::fmin(dt, 1.0f / 15.0f); left > 0; left -= 1.0f / 240.0f) {
                    const float h = std::fmin(left, 1.0f / 240.0f);
                    v += (w * w * (target - x) - 2.0f * w * v) * h;
                    x += v * h;
                }
                return x;
            }
        };
        inline float Out(float t) { t = std::fmin(std::fmax(t, 0.0f), 1.0f); return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }
    }
    inline float railWidth = 0.0f;  // ширина панели вкладок слева: страницы начинаются правее неё
    inline int pageDirection = 1;   // куда листаем вкладки: 1 — вправо, -1 — влево
    // Смещение страницы при переходе: новая въезжает со стороны своей вкладки, старая уезжает в другую
    // У каждой страницы своё направление (запоминается в момент открытия/закрытия) и движение продолжается с текущего места:
    // раньше направление было общим — при быстром листании уезжающая страница перепрыгивала на другую сторону
    struct PageSlide { float x = 0, from = 0, anim0 = 0; bool open = false; int dir = 1; };
    // его просьба 28.11 «переделать переходы»: страница сдвигается всего на 4,5 % ширины (раньше 28 % — ехала через полэкрана),
    // новая проявляется чуть позже и мягко (smoothstep), старая гаснет быстро — не наезжают друг на друга
    inline float PageAlpha(float anim, bool open) {
        anim = std::fmin(std::fmax(anim, 0.0f), 1.0f);
        if (!open) return anim * anim;
        const float t = std::fmin(std::fmax((anim - 0.15f) / 0.85f, 0.0f), 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    inline float PageShift(PageSlide& s, bool open, float anim, float width) {
        anim = std::fmin(std::fmax(anim, 0.0f), 1.0f);
        if (open != s.open) {
            s.open = open;
            s.dir = pageDirection;
            s.from = open && anim < 0.05f ? s.dir * width * 0.045f : s.x; // открыли заново посреди ухода — едем оттуда, где она сейчас
            s.anim0 = anim;
        }
        const float target = open ? 0.0f : -s.dir * width * 0.045f;
        const float p = open ? (s.anim0 >= 1.0f ? 1.0f : (anim - s.anim0) / (1.0f - s.anim0)) : (s.anim0 <= 0.0f ? 1.0f : (s.anim0 - anim) / s.anim0);
        const float e = 1.0f - std::pow(1.0f - std::fmin(std::fmax(p, 0.0f), 1.0f), 3.0f);
        s.x = s.from + (target - s.from) * e;
        return std::round(s.x);
    }

    // Плавно перетекающая палитра из трёх цветов
    void UpdatePalette(Mood mood, float dt);
    const Color& Palette(int index);

    // ---- внешний вид из настроек: тема, любимый цвет, стекло
    void Apply(const Settings& settings);  // каждый кадр: дёшево, меняет только цвета
    Color Accent();                               // любимый цвет — кнопки, переключатели, выбор
    // оттенки значков и живых фонов (токены темы): в тёмной — светлее, в светлой — насыщеннее и темнее
    enum class ToneId { Vio, Blu, Tea, Pea, Ros, Amb };
    Color Tone(ToneId tone);
    Color Background(int index);                  // 0 — верх фона, 1 — низ
    ImU32 Surface(float alpha = 1.0f);            // цвет панелей (со «стеклом» — прозрачнее)
    ImU32 SurfaceSolid();                          // то же, но всегда плотно — для всплывающих меню (стекло не просвечивает)
    ImU32 Overlay(int alpha);
    // подложка кнопок и полей: на тёмном — светлая дымка (как Overlay), на светлой теме — белая, как в Windows 11
    ImU32 Control(int level);                     // тонкая линия или подсветка: белая на тёмном, карандашная на бумаге

    // Шрифт и его размер (80–120%, 100% — как задумано)
    int FontCount();
    const char* FontName(int index);
    int FontIndex();
    void FontFiles(std::string& regular, std::string& bold); // полные пути к файлам текущего шрифта интерфейса (для островка — тот же шрифт)
    ImFont* FontPreview(int index);               // этот шрифт для примера в настройках
    int FontScale();
    void SetFont(int index, int scale);

    // Формат «Домашний уют»: бумага и рисунки от руки
    // форма плашек и кнопок: 0 обычная, 1 капли, 2 стикеры
    int Style();
    void SetStyle(int style);
    // нарисовать в выбранной форме; false — форма обычная, рисуй как всегда
    bool Panel(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 border, float rounding);
    bool Frame(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 border, float rounding);
    // плашка с текстом (виджеты, карточки, блоки): мягкая тень, заливка с переходом, свет по верхнему краю.
    // glow 0..1 — подсветка при наведении или выборе
    void Plate(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, float rounding, float glow = 0.0f);
    // выбранный пункт внутри плашки: мягкое пятно любимого цвета без жёсткой рамки
    void Pick(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float amount = 1.0f, bool horizontal = false);
    // островок внутри плашки (группа строк, как в настройках Telegram): ровная светлая подложка и тонкий край
    void Island(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding);
    // всё, что нарисовано с vtxStart, плавно растворяется к краям top/bottom (полоса band) — вместо резкого обреза при прокрутке
    void FadeEdges(ImDrawList* dl, int vtxStart, float top, float bottom, float band);
    void ReloadOptions();  // [look]/[cozy] поменяли снаружи (файл вида)
    int Mode();            // 0 тёмная, 1 светлая, 2 как в Windows
    bool Light();          // светлая прямо сейчас
    void SetMode(int mode);
    bool Cozy();
    int CozyPattern();
    void SetCozy(bool on, int pattern);
    bool CozyDark();                              // тёмный вариант: ночная тетрадь
    void SetCozyDark(bool on);
    int DoodleColor();                            // свой цвет рисунков (-1 — разноцветные)
    bool Paper();                                 // светлая бумага

    bool ButtonPlates();                          // подложка под кнопками окна

    struct LookColors { Color top, bottom, surface; };

    // Атмосферы (docs/atmospheres.md): своя палитра, у каждой — светлый и тёмный вариант
    constexpr int kAtmospheres = 6, kAtmosphereCustom = 4, kAtmosphereAurora = 5; // 0 системная, 1 Airy, 2 домашний уют, 3 Midnight, 4 свои цвета, 5 Аврора
    struct Atmo { Color top, bottom, surface, accent, ink, shadow; };
    Atmo AtmospherePalette(int atmosphere, bool light);
    const char* AtmosphereName(int atmosphere);
    int Atmosphere();
    int CozyAccent();            // «Домашний уют»: 0 карамель, 1 роза, 2 шалфей, 3 лаванда, 4 черника
    void SetCozyAccent(int index);
    bool CozyAtmosphere(); // «Домашний уют» включён как атмосфера (не тетрадь)
    void SetAtmosphere(int atmosphere);
    LookColors LookPreset(int look, int customRgb);
    constexpr int kAccentPresets = 6;
    Color AccentPreset(int index);
    Color FromRgb(int rgb);
    int ToRgb(const Color& color);

    // ---- «Аврора» (редизайн А1): токены и общие детали. Все цвета — отсюда, в экранах своих hex нет
    bool Aurora();                                  // атмосфера «Аврора» включена (новый вид главной, настроек и островка)
    inline float Mk(float v) { return Px(v * 1.15f); } // размер из мокапа А1 (окно 1280) → обычное окно (1536 логических px)
    ImU32 Line(float k = 1.0f);                     // тонкие края и разделители
    ImU32 AccentSoft(float k = 1.0f);               // мягкая подложка выбранного / плитки значка
    ImU32 GlowColor(float k = 1.0f);                // свечение под главными кнопками и именем
    ImU32 ShadowColor(float k = 1.0f);              // тень стеклянных плашек
    ImU32 InkSoft2();                               // второстепенный текст «Авроры» (ink 64–66 %)
    ImU32 InkFaint();                               // подписи и неактивное (ink 40 %)
    Color GradStop(int index);                      // градиент G (логотип): 0 светлый → 1 → 2 синеватый
    // перекрасить всё нарисованное с vtxStart линейным градиентом (угол как в CSS: 90 — слева направо, 180 — сверху вниз);
    // цвета со своей прозрачностью, прозрачность самих вершин (сглаживание краёв) сохраняется
    void Shade(ImDrawList* dl, int vtxStart, ImVec2 a, ImVec2 b, const ImU32* colors, const float* positions, int count, float angleDeg = 140.0f);
    void FillG(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float alpha = 1.0f, bool glow = true); // заливка G + свечение + блик сверху
    void SoftShadow(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float offsetY, float blur, ImU32 color);
    void Glass(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float hover = 0.0f); // стеклянная плашка: surface, тень, край с переходом
    void IconTile(ImDrawList* dl, ImVec2 a, float size, float rounding);                // плитка значка строки: accent soft → прозрачно, тонкий край
    void NameGradient(ImDrawList* dl, int vtxStart, ImVec2 a, ImVec2 b);                 // градиент имени помощницы
    void SoftBlob(ImDrawList* dl, ImVec2 center, ImVec2 radius, ImU32 color, int rings = 14); // размытое пятно (фон, свечение)
    void GroupCaption(ImDrawList* dl, ImVec2 pos, const char* text, ImU32 color = 0);         // подпись группы: 11 px, заглавные, разрядка
    float GroupCaptionWidth(const char* text);
    void TrackedText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* text, float tracking); // текст с разрядкой
    float TrackedWidth(ImFont* font, float size, const char* text, float tracking);
}
