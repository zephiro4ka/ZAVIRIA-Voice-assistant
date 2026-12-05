import os, re
D = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'ZAVIRIA', 'app'))
HERE = os.path.dirname(os.path.abspath(__file__))
def rd(n): return open(os.path.join(HERE, n), encoding='utf-8').read()
def load(n): return open(os.path.join(D, n), encoding='utf-8').read()
def save(n, s): open(os.path.join(D, n), 'w', encoding='utf-8').write(s)
def rep(s, a, b):
    assert s.count(a) == 1, (a[:90], s.count(a)); return s.replace(a, b)

parts = {'kLib3D': rd('lib.hlsl'), 'kSakura': rd('sakura.hlsl'), 'kStar': rd('star.hlsl'), 'kThreads': rd('threads.hlsl'), 'kVeil': rd('veil.hlsl')}
for v in parts.values(): assert ')HLSL"' not in v and len(v.encode('utf-8')) < 15000

s = load('ShaderBackdrop.cpp')
a = s.index('    // «Иллюзия» (25, его идея 28.11)')
b = s.index('    ID3D11VertexShader* g_vs = nullptr;')
block = '''    // Новые фоны (его просьба 28.11, по мотивам React Bits «Threads» / «Dark Veil»): 25 Пенроуз, 26 Звезда — 3D, марш по лучу;
    // 27 Нити, 28 Вуаль — 2D. Всё по замкнутому кругу (LOOP = 48 с) — у анимации нет видимых начала и конца. Нужен ps_5_0.
    // Исходники и WebGL-превью — tools/dev/illusion/bg2.
'''
for name, src in parts.items():
    block += '    const char* %s = R"HLSL(\n%s)HLSL";\n' % (name, ('#define UNROLL [loop]\n' if name == 'kLib3D' else '') + src)
block += '''    const char* kMain = "\\nfloat4 main(float4 pos : SV_Position) : SV_Target { return finish(render(pos.xy), pos); }\\n";

    std::string BodyFor(int style) {
        switch (style) {
        case 20: return kBreath;
        case 21: return kSilk;
        case 22: return kVoice;
        case 25: return std::string(kLib3D) + kPenrose + kMain;
        case 26: return std::string(kLib3D) + kStar + kMain;
        case 27: return std::string(kLib3D) + kThreads + kMain;
        case 28: return std::string(kLib3D) + kVeil + kMain;
        default: return std::string();
        }
    }
    constexpr int kSlots = 7;
    int Slot(int style) { return style >= 25 ? std::clamp(style - 22, 3, kSlots - 1) : std::clamp(style - 20, 0, 2); }

'''
s = s[:a] + block + s[b:]
s = rep(s, '''    ID3D11PixelShader* g_ps[4] = {};
    bool g_failed[4] = {};''', '''    ID3D11PixelShader* g_ps[kSlots] = {};
    bool g_failed[kSlots] = {};''')
s = rep(s, '''            ID3DBlob* b = Compile(src, slot == 3 ? "ps_5_0" : "ps_4_0");''', '''            ID3DBlob* b = Compile(src, slot >= 3 ? "ps_5_0" : "ps_4_0");''')
s = rep(s, 'bool ShaderBackdrop::Supports(int style) { return ((style >= 20 && style <= 22) || style == 25) && !g_failed[Slot(style)]; }',
        'bool ShaderBackdrop::Supports(int style) { return ((style >= 20 && style <= 22) || (style >= 25 && style <= 28)) && !g_failed[Slot(style)]; }')
save('ShaderBackdrop.cpp', s)

s = load('Settings.h')
s = rep(s, 'enum class Backdrop { Breath = 20, Silk = 21, Voice = 22, Doodles = 23, Glow = 24, Illusion = 25 }; // 23, 24 — на процессоре (Visuals), 25 — теневая скульптура (ShaderBackdrop)',
        'enum class Backdrop { Breath = 20, Silk = 21, Voice = 22, Doodles = 23, Glow = 24, Penrose = 25, Star = 26, Threads = 27, Veil = 28 }; // 23, 24 — на процессоре (Visuals), 25–28 — ShaderBackdrop')
save('Settings.h', s)
s = load('Settings.cpp')
s = rep(s, 's.backdrop = static_cast<Backdrop>(b >= 20 && b <= 25 ? b : 20);', 's.backdrop = static_cast<Backdrop>(b >= 20 && b <= 28 ? b : 20);')
save('Settings.cpp', s)
s = load('Theme.cpp')
s = rep(s, '''        if (Config::Value("look", "illusion_v1", "0") != "1") { // его идея 28.11: фон «Иллюзия» — скульптура, у которой с каждого ракурса своя фигура
            Config::SetValue("look", "illusion_v1", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Illusion; });
        }''', '''        if (Config::Value("look", "penrose_v1", "0") != "1") { // его выбор 28.11: фон — 3D треугольник Пенроуза
            Config::SetValue("look", "penrose_v1", "1");
            Config::SetValue("look", "backdrop_on", "1");
            Config::Update([](Settings& x) { x.backdrop = Backdrop::Penrose; });
        }''')
save('Theme.cpp', s)
s = load('SettingsPage.cpp')
s = rep(s, '''        static const char* kNames[] = { "Иллюзия", "Свечение", "Каракули", "Дыхание", "Шёлк", "Голос" };
        static const int kValues[] = { 25, 24, 23, 20, 21, 22 };''', '''        static const char* kNames[] = { "Пенроуз", "Звезда", "Нити", "Вуаль", "Свечение", "Каракули", "Дыхание", "Шёлк", "Голос" };
        static const int kValues[] = { 25, 26, 27, 28, 24, 23, 20, 21, 22 };''')
s = rep(s, '''          { static const char* kNames[] = { "Иллюзия", "Свечение", "Каракули", "Дыхание", "Шёлк", "Голос" };
            static const int kValues[] = { 25, 24, 23, 20, 21, 22 };
            const bool on = Config::Value("look", "backdrop_on", "1") == "1";
            int cur = 0;
            for (int i = 0; i < 6; ++i) if (kValues[i] == static_cast<int>(Config::Get().backdrop)) cur = i;
            const char* kWith[] = { "Нет", kNames[0], kNames[1], kNames[2], kNames[3], kNames[4], kNames[5] };
            const int ps = SegRow(g, Glyphs::Id::Wallpaper, Glyphs::Tone::Blu, "Фон", "Скульптура-иллюзия, свет, рисунки или живой фон", kWith, 7, on ? cur + 1 : 0);''',
        '''          { static const char* kNames[] = { "Пенроуз", "Звезда", "Нити", "Вуаль", "Каракули" }; // остальные фоны — в «Все настройки вида»
            static const int kValues[] = { 25, 26, 27, 28, 23 };
            const bool on = Config::Value("look", "backdrop_on", "1") == "1";
            int cur = -1;
            for (int i = 0; i < 5; ++i) if (kValues[i] == static_cast<int>(Config::Get().backdrop)) cur = i;
            const char* kWith[] = { "Нет", kNames[0], kNames[1], kNames[2], kNames[3], kNames[4] };
            const int ps = SegRow(g, Glyphs::Id::Wallpaper, Glyphs::Tone::Blu, "Фон", "Живой фон главного экрана", kWith, 6, on ? cur + 1 : 0);''')
save('SettingsPage.cpp', s)
s = load('LangEn.inc')
for ru, en in [('Пенроуз', 'Penrose'), ('Звезда', 'Star'), ('Нити', 'Threads'), ('Вуаль', 'Veil'), ('Живой фон главного экрана', 'Live background of the home screen')]:
    if '{ "%s",' % ru not in s: s = s.rstrip('\n') + '\n{ "%s", "%s" },\n' % (ru, en)
save('LangEn.inc', s)
print('ok')
