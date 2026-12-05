#include "ShaderBackdrop.h"
#include "Graphics.h"
#include "Log.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#pragma comment(lib, "d3dcompiler")

namespace {
    // ---------------------------------------------------------------- шейдеры: один полноэкранный треугольник
    const char* kVS = R"(
float4 main(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
})";

    // Общая часть: константы, шум, зерно ~4 % и виньетка. Все движения — по замкнутому кругу с периодом 24 с
    // (целые кратности фазы), поэтому через период картинка возвращается в начало без рывка.
    const char* kCommon = R"(
cbuffer P : register(b0) {
    float2 res; float time; float light;
    float3 bg; float level;
    float3 c0; float opacity;
    float3 c1; float pad1;
    float3 c2; float pad2;
    float3 c3; float pad3;
};
static const float TAU = 6.2831853;
float hash(float2 p) { p = frac(p * float2(123.34, 456.21)); p += dot(p, p + 45.32); return frac(p.x * p.y); }
float phase() { return frac(time / 24.0) * TAU; }
float3 pastel(float3 c) { return lerp(c, float3(1, 1, 1), 0.55); }
float4 finish(float3 col, float4 pos) {
    float2 uv = pos.xy / res;
    float2 d = uv - 0.5;
    col *= 1.0 - (light > 0.5 ? 0.06 : 0.22) * dot(d, d) * 2.2;                 // лёгкая виньетка
    col += (hash(pos.xy + frac(time * 7.0) * 113.0) - 0.5) * 0.04;            // зерно ~4 %
    return float4(saturate(col), opacity);
}
)";

    // «Дыхание»: четыре больших мягких пятна плывут по замкнутым траекториям и чуть меняют размер
    const char* kBreath = R"(
float4 main(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / res;
    float aspect = res.x / res.y;
    float2 p = float2(uv.x * aspect, uv.y);
    float ph = phase();
    float3 cols[4] = { c0, c1, c2, c3 };
    float3 col = bg;
    float3 screenAcc = float3(1, 1, 1);
    [unroll] for (int i = 0; i < 4; ++i) {
        float fi = i;
        float2 centre = float2(aspect * (0.5 + 0.34 * cos(ph * (1 + i % 2) + fi * 1.7)), 0.5 + 0.30 * sin(ph * (2 - i % 2) + fi * 2.3));
        float r = (0.42 + 0.06 * sin(ph + fi * 1.3)) * (0.9 + 0.1 * fi / 3.0);
        float w = exp(-dot(p - centre, p - centre) / (r * r));
        if (light > 0.5) col = lerp(col, pastel(cols[i]), w * 0.55);
        else screenAcc *= 1.0 - cols[i] * w * 0.55;
    }
    if (light < 0.5) col = 1.0 - (1.0 - bg) * screenAcc;                        // режим «экран»: пятна светятся, не пересвечивая
    return finish(col, pos);
})";

    // «Шёлк»: 3–4 широкие размытые ленты волной текут по горизонтали
    const char* kSilk = R"(
float4 main(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / res;
    float ph = phase();
    float3 cols[4] = { c0, c1, c2, c0 * 0.6 + c1 * 0.4 };
    float3 col = bg;
    float3 screenAcc = float3(1, 1, 1);
    [unroll] for (int i = 0; i < 4; ++i) {
        float fi = i;
        float y = 0.22 + 0.19 * fi
                + 0.09 * sin(uv.x * (2.1 + 0.4 * fi) + ph * (1 + i % 2) + fi * 1.9)
                + 0.035 * sin(uv.x * (5.3 - 0.6 * fi) - ph * 2 + fi * 0.7);
        float width = 0.07 + 0.025 * sin(ph + uv.x * 3.0 + fi);
        float band = exp(-pow((uv.y - y) / width, 2.0));
        band *= 0.75 + 0.25 * sin(uv.x * 4.0 - ph * 3 + fi);                  // лента то ярче, то тише вдоль
        if (light > 0.5) col = lerp(col, pastel(cols[i]), band * 0.5);
        else screenAcc *= 1.0 - cols[i] * band * 0.5;
    }
    if (light < 0.5) col = 1.0 - (1.0 - bg) * screenAcc;
    return finish(col, pos);
})";

    // «Голос»: ~34 тонкие горизонтальные линии, в середине изгибаются как звуковая волна; громкость раскачивает сильнее
    const char* kVoice = R"(
float4 main(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / res;
    float ph = phase();
    const float N = 34.0;
    float env = exp(-pow((uv.x - 0.5) / 0.23, 2.0));                          // волна только посередине
    float amp = (0.010 + 0.045 * saturate(level)) * env;
    float px = 1.0 / res.y;
    float lines = 0;
    float k0 = floor(uv.y * N);
    [unroll] for (int j = -3; j <= 3; ++j) {
        float k = k0 + j;
        if (k < 0 || k >= N) continue;
        float centreK = 1.0 - abs(k - (N - 1) * 0.5) / (N * 0.5);              // средние линии гнутся сильнее
        float wave = sin(uv.x * 26.0 - ph * 6 + k * 0.45) * 0.6 + sin(uv.x * 11.0 + ph * 3 - k * 0.3) * 0.4;
        float y = (k + 0.5) / N + wave * amp * (0.35 + 0.65 * centreK);
        float d = abs(uv.y - y) / px;
        lines = max(lines, saturate(1.2 - d) * (0.35 + 0.65 * centreK) * (0.25 + 0.75 * env)); // к краям линии тише
    }
    float glow = exp(-dot(uv - 0.5, (uv - 0.5) * float2(3.0, 9.0)) * 6.0) * (0.35 + 0.5 * saturate(level));
    float3 tone = lerp(c0, c1, uv.x);
    float3 col;
    if (light > 0.5) col = lerp(lerp(bg, pastel(tone), glow * 0.45), tone * 0.85, lines * 0.55);
    else col = bg + tone * (lines * 0.42 + glow * 0.35);
    return finish(col, pos);
})";

    // Новые фоны (его просьба 28.11, по мотивам React Bits «Threads» / «Dark Veil»): 25 Пенроуз, 26 Звезда — 3D, марш по лучу;
    // 27 Нити, 28 Вуаль — 2D. Всё по замкнутому кругу (LOOP = 48 с) — у анимации нет видимых начала и конца. Нужен ps_5_0.
    // Исходники и WebGL-превью — tools/dev/illusion/bg2.
    const char* kLib3D = R"HLSL(
#define UNROLL [loop]
// Общее для новых фонов (его просьба 28.11): всё движется по замкнутому кругу — у анимации нет начала и конца.
// Период LOOP секунд; шум «петляет» по окружности в своём пространстве, поэтому через период картинка та же.
static const float PI = 3.14159265;
static const float LOOP = 48.0;

float loopPh() { return frac(time / LOOP) * 6.2831853; }
float2 loopCircle(float r) { float a = loopPh(); return float2(cos(a), sin(a)) * r; }

float h31(float3 p) { p = frac(p * float3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yzx + 33.33); return frac((p.x + p.y) * p.z); }
float noise3(float3 p) {
    float3 i = floor(p); float3 f = frac(p); f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = h31(i), b = h31(i + float3(1.0, 0.0, 0.0)), c = h31(i + float3(0.0, 1.0, 0.0)), d = h31(i + float3(1.0, 1.0, 0.0));
    float e = h31(i + float3(0.0, 0.0, 1.0)), g = h31(i + float3(1.0, 0.0, 1.0)), h = h31(i + float3(0.0, 1.0, 1.0)), k = h31(i + float3(1.0, 1.0, 1.0));
    return lerp(lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y), lerp(lerp(e, g, f.x), lerp(h, k, f.x), f.y), f.z);
}
float fbm3(float3 p) { float s = 0.0, a = 0.5; UNROLL for (int i = 0; i < 5; ++i) { s += a * noise3(p); p = p * 2.03 + 17.1; a *= 0.5; } return s; }
float3 rotY(float3 p, float a) { float c = cos(a), s = sin(a); return float3(c * p.x + s * p.z, p.y, -s * p.x + c * p.z); }
float3 rotX(float3 p, float a) { float c = cos(a), s = sin(a); return float3(p.x, c * p.y - s * p.z, s * p.y + c * p.z); }
float3 rotZ(float3 p, float a) { float c = cos(a), s = sin(a); return float3(c * p.x - s * p.y, s * p.x + c * p.y, p.z); }
float sdRoundBox(float3 p, float3 b, float r) { float3 q = abs(p) - b + r; return length(max(q, 0.0)) + min(max(q.x, max(q.y, q.z)), 0.0) - r; }
float3 tonemap(float3 c) { c = max(c, 0.0); return c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14); }

// звёздное небо с туманностью; tilt — общий медленный поворот неба по кругу
float3 space(float3 rd) {
    float3 col = bg * 0.18;
    float2 lc = loopCircle(0.35);
    float n = fbm3(rd * 1.8 + float3(lc, 0.0));
    float n2 = fbm3(rd * 4.3 - 3.7 + float3(0.0, lc));
    col += lerp(c0, c1, n2) * pow(saturate(n), 3.2) * 0.22;
    UNROLL for (int L = 0; L < 3; ++L) {
        float sc = 110.0 + 120.0 * float(L);
        float3 q = rd * sc;
        float3 id = floor(q);
        float3 f = frac(q) - 0.5;
        float hsh = h31(id + float(L) * 13.0);
        float3 off = float3(h31(id + 1.3), h31(id + 2.7), h31(id + 5.1)) - 0.5;
        float d = length(f - off * 0.7);
        float tw = 0.65 + 0.35 * sin(loopPh() * (1.0 + floor(hsh * 4.0)) + hsh * 40.0);   // мерцание с целой частотой — тоже петля
        col += lerp(float3(1.0, 0.86, 0.74), float3(0.74, 0.84, 1.0), h31(id + 9.0)) * step(0.87, hsh) * exp(-d * d * 1000.0 / (1.0 + float(L))) * tw * (1.0 - 0.3 * float(L));
    }
    return col;
}

// освещение металла/стекла: GGX-блик от лунного света + отражение неба, Френель (Шлик)
float ggx(float3 n, float3 h, float rough) { float a = rough * rough; float d = dot(n, h); float k = d * d * (a * a - 1.0) + 1.0; return a * a / (PI * k * k); }
)HLSL";
    // «Сакура» (25) — исходник tools/dev/illusion/bg2/sakura.hlsl; два куска (у MSVC предел ~16 КБ на литерал)
    const char* kSakura = R"HLSL(
// «Сакура» (25), его просьба 28.11 (ориентир — кадр из NTE): ночное лилово-синее небо, большой пологий холм в голубых
// огоньках, на вершине — сакура: мягкая светящаяся крона (комья, свет сверху-слева, просветы с ветвями), толстый ствол
// с корнями; впереди поле светящихся цветов-чашечек уходит в дымку; редкие лепестки летят по ветру. Дерево справа от
// середины (место под поле ввода свободно). Всё по кругу LOOP — без начала и конца.
float n2(float2 p) { return noise3(float3(p, 0.37)); }
float fbm2(float2 p) { float s = 0.0, a = 0.5; UNROLL for (int i = 0; i < 4; ++i) { s += a * n2(p); p = p * 2.07 + float2(13.1, 7.7); a *= 0.5; } return s; }
float fbm6(float2 p) { float s = 0.0, a = 0.5; UNROLL for (int i = 0; i < 6; ++i) { s += a * n2(p); p = p * 2.03 + float2(5.3, 9.1); a *= 0.5; } return s; }
float h21(float2 p) { return h31(float3(p, 1.7)); }
float smin(float a, float b, float k) { float h = saturate(0.5 + 0.5 * (b - a) / k); return lerp(b, a, h) - k * h * (1.0 - h); }
float segD(float2 p, float2 a, float2 b, float ra, float rb) {
    float2 pa = p - a, ba = b - a; float h = saturate(dot(pa, ba) / dot(ba, ba));
    return length(pa - ba * h) - lerp(ra, rb, h);
}
static float SWAY;
static float2 BASE;
static const float SC = 0.82;

float hillY(float x) {
    float d = x - BASE.x;
    return -0.25 + (BASE.y + 0.252) * exp(-pow(d / 0.95, 2.0)) + 0.03 * exp(-pow(d / 0.25, 2.0)) + 0.008 * sin(x * 4.1 + 0.7) + 0.02 * exp(-pow((x + 0.9) / 0.5, 2.0));
}

float branches(float2 q) {                                   // q — от основания ствола, в единицах дерева
    q.x -= SWAY * max(q.y - 0.1, 0.0) * 2.0;
    float d = segD(q, float2(0.0, -0.01), float2(0.008, 0.07), 0.034, 0.025);
    d = smin(d, segD(q, float2(0.008, 0.07), float2(-0.012, 0.13), 0.025, 0.019), 0.01);
    d = min(d, segD(q, float2(0.0, 0.014), float2(-0.10, -0.008), 0.022, 0.003));       // корни
    d = min(d, segD(q, float2(0.0, 0.014), float2(0.11, -0.012), 0.022, 0.003));
    d = min(d, segD(q, float2(0.005, 0.004), float2(0.035, -0.022), 0.012, 0.002));
    d = min(d, segD(q, float2(-0.012, 0.125), float2(-0.13, 0.215), 0.017, 0.007));
    d = min(d, segD(q, float2(-0.012, 0.125), float2(0.125, 0.225), 0.017, 0.007));
    d = min(d, segD(q, float2(-0.012, 0.125), float2(0.012, 0.255), 0.013, 0.006));
    d = min(d, segD(q, float2(-0.02, 0.15), float2(-0.06, 0.245), 0.009, 0.004));
    d = min(d, segD(q, float2(-0.13, 0.215), float2(-0.245, 0.24), 0.007, 0.003));
    d = min(d, segD(q, float2(-0.13, 0.215), float2(-0.165, 0.295), 0.006, 0.003));
    d = min(d, segD(q, float2(0.125, 0.225), float2(0.255, 0.235), 0.007, 0.003));
    d = min(d, segD(q, float2(0.125, 0.225), float2(0.15, 0.305), 0.006, 0.003));
    d = min(d, segD(q, float2(0.012, 0.255), float2(0.04, 0.335), 0.006, 0.003));
    return d;
}
float blob(float2 q, float x, float y, float r) { return length(q - float2(x, y)) - r; }
float crownRaw(float2 q) {
    float d = blob(q, 0.0, 0.31, 0.12);
    d = smin(d, blob(q, -0.13, 0.30, 0.10), 0.05);
    d = smin(d, blob(q, 0.13, 0.30, 0.10), 0.05);
    d = smin(d, blob(q, -0.24, 0.255, 0.07), 0.04);
    d = smin(d, blob(q, 0.25, 0.26, 0.07), 0.04);
    d = smin(d, blob(q, -0.06, 0.375, 0.08), 0.04);
    d = smin(d, blob(q, 0.08, 0.38, 0.08), 0.04);
    d = smin(d, blob(q, -0.31, 0.22, 0.045), 0.03);
    d = smin(d, blob(q, 0.32, 0.225, 0.045), 0.03);
    d = smin(d, blob(q, 0.0, 0.23, 0.09), 0.05);
    d = smin(d, blob(q, -0.17, 0.36, 0.06), 0.03);
    d = smin(d, blob(q, 0.19, 0.355, 0.06), 0.03);
    return d;
}
// соцветия: шары в ячейках, центр — только внутри кроны; x — высота (z-буфер), y — свет, z — к краю шара
float4 clusters(float2 q, float sc, float seed, float grow) {
    float2 x = q * sc, id = floor(x), f = frac(x);
    float bestH = -1.0, bestL = 0.0, bestE = 0.0, bestK = 0.0;
    UNROLL for (int j = -1; j <= 1; ++j) UNROLL for (int i = -1; i <= 1; ++i) {
        float2 g = float2(float(i), float(j));
        float hh = h21(id + g + seed);
        float2 o = float2(hh, h21(id + g + seed + 7.3)) * 0.8 + 0.1;
        float2 cq = (id + g + o) / sc;
        float inside = crownRaw(cq) - grow;
        if (inside > 0.0 || hh < 0.16 * smoothstep(-0.06, 0.0, inside)) continue;   // у края — просветы
        float R = (0.62 + 0.25 * h21(id + g + seed + 2.1)) * saturate(-inside * sc * 0.9 + 0.35);
        float2 v = (g + o - f) / max(R, 1e-3);
        float ang = atan2(v.y, v.x);
        float frill = 1.0 + 0.16 * sin(ang * 7.0 + hh * 30.0) + 0.10 * sin(ang * 13.0 + hh * 11.0);   // кромка из мелких цветков
        float r2 = dot(v, v) * frill * frill;
        if (r2 >= 1.0) continue;
        float nz = sqrt(1.0 - r2);
        float hgt = nz * R / sc + (-inside) * 0.6 + hh * 0.004;
        if (hgt > bestH) {
            bestH = hgt;
            float3 n = float3(-v.x, -v.y, nz);
            bestL = saturate(dot(n, normalize(float3(-0.45, 0.75, 0.55))));
            bestE = sqrt(r2); bestK = h21(id + g + seed + 4.4);
        }
    }
    return float4(bestH, bestL, bestE, bestK);
}
// тонкие ветви: из середины кроны веером к краю, у каждой изгиб и боковая веточка
float twigs(float2 q) {
    float d = 1e3;
    UNROLL for (int i = 0; i < 15; ++i) {
        float fi = float(i);
        float a = 3.14159 * (-0.06 + 1.12 * (fi + 0.5) / 15.0) + (h21(float2(fi, 1.0)) - 0.5) * 0.25;
        float2 dir = float2(cos(a), sin(a));
        float2 s0 = float2(0.0, 0.17) + dir * float2(0.03, 0.02);
        float2 e = float2(0.0, 0.25) + dir * float2(0.32, 0.18) * (0.85 + 0.15 * h21(float2(fi, 2.0)));
        float2 m = lerp(s0, e, 0.5) + float2(-dir.y, dir.x) * (h21(float2(fi, 3.0)) - 0.5) * 0.06;
        d = min(d, segD(q, s0, m, 0.0045, 0.003));
        d = min(d, segD(q, m, e, 0.003, 0.0009));
        float2 sideE = m + normalize(e - m + float2(-dir.y, dir.x) * (h21(float2(fi, 4.0)) > 0.5 ? 0.6 : -0.6)) * 0.07;
        d = min(d, segD(q, lerp(m, e, 0.3), sideE, 0.0022, 0.0008));
    }
    return d;
}
float crownH(float2 q, float2 lc) { return fbm6(q * 11.0 + lc * 0.04) * 0.6 + fbm2(q * 30.0 + lc * 0.08) * 0.4; } // рельеф комьев

float3 sky(float2 p, float2 lc) {
    float t = saturate((p.y + 0.2) / 0.7);
    float3 col = lerp(float3(0.44, 0.42, 0.86), float3(0.06, 0.05, 0.19), pow(t, 0.75));
    col += float3(0.50, 0.30, 0.70) * 0.30 * exp(-dot(p - float2(-0.5, 0.25), (p - float2(-0.5, 0.25)) * float2(1.0, 3.0)) * 2.5);
    col += float3(0.85, 0.65, 1.0) * 0.16 * exp(-pow((p.y + 0.10) / 0.12, 2.0));                                   // дымка у горизонта
    float2 sp = float2(p.x * 1.2 + p.y * 0.9, p.y * 5.5 - p.x * 0.8);                                             // вытянутые облака по диагонали
    float cl = fbm3(float3(sp, 0.0) + float3(lc * 0.5, 0.0));
    float cl2 = fbm3(float3(sp * 2.6, 3.0) + float3(lc * 0.8, 0.0));
    float cloud = smoothstep(0.5, 0.85, cl * 0.75 + cl2 * 0.33) * smoothstep(-0.08, 0.15, p.y);
    col = lerp(col, float3(0.66, 0.60, 0.98), cloud * 0.35);
    col += float3(0.95, 0.75, 1.0) * pow(cloud, 3.0) * 0.14;
    float ph = loopPh();
    UNROLL for (int L = 0; L < 2; ++L) {
        float sc = 80.0 + 90.0 * float(L);
        float2 g = p * sc, id = floor(g), f = frac(g) - 0.5;
        float hs = h21(id + float(L) * 7.0);
        float2 off = float2(h21(id + 3.1), h21(id + 5.3)) - 0.5;
        float d = length(f - off * 0.7);
        float tw = 0.55 + 0.45 * sin(ph * (1.0 + floor(hs * 3.0)) + hs * 30.0);
        col += float3(0.88, 0.88, 1.0) * step(0.9, hs) * exp(-d * d * 300.0) * tw * smoothstep(0.0, 0.28, p.y) * (1.0 - cloud * 0.8) * (0.8 - 0.35 * float(L));
    }
    float2 s = p - float2(-0.62, 0.40);
    float trail = exp(-pow((s.y - 0.20 * s.x) / 0.0022, 2.0)) * smoothstep(-0.02, 0.15, s.x) * smoothstep(0.6, 0.18, s.x);
    col += float3(1.0, 0.62, 0.88) * trail * 0.28;
    return col;
}

float3 flowerRows(float2 p, float hz, float3 col, float ph, out float glowOut) {
    glowOut = 0.0;
    UNROLL for (int k = 0; k < 24; ++k) {                     // ряды чашечек от дальних к ближним
        float fk = float(k) / 23.0;
        float z = 4.5 * pow(0.02, fk);                         // глубина 4,5 → 0,09
        float rowY = hz - 0.06 / z;
        float r = 0.0075 / z;
        float sp = 0.020 / z;
        if (p.y > rowY + r * 2.5 || p.y < rowY - r * 4.0) continue;
        float shift = float(k) * 0.37;
        float cx = p.x / sp + shift;
        float id0 = floor(cx);
        UNROLL for (int j = -1; j <= 1; ++j) {
            float id = id0 + float(j);
            float hs = h21(float2(id, float(k)));
            float rr = r * (0.55 + 0.9 * h21(float2(id, float(k) + 3.0)));
            float2 c = float2((id + 0.5 + (hs - 0.5) * 0.9 - shift) * sp, rowY + (h21(float2(id, float(k) + 9.0)) - 0.5) * r * 1.5);
            if (fbm2(c * float2(6.0, 14.0) + 2.0) < 0.20 + 0.18 * h21(float2(id, float(k) + 5.0))) continue;   // пятна густоты
            c.x += rr * 0.16 * sin(ph * (1.0 + floor(hs * 2.0)) + hs * 6.28);
            float2 l = (p - c) / rr;
            l.x += l.y * 0.35 * (hs - 0.5);                    // наклон
            float blur = 0.06 + 0.55 * fk * fk * fk;            // ближние — не в фокусе
            float stem = smoothstep(0.10 + blur * 0.3, 0.0, abs(l.x + 0.1 * l.y)) * step(l.y, -0.6) * step(-3.2, l.y);
            col = lerp(col, float3(0.03, 0.06, 0.15), stem * 0.8);
            float top = 0.20 + 0.50 * pow(abs(cos(l.x * 4.5)), 1.4);                      // три кончика лепестков
            float body = length(float2(l.x / 0.82, min(l.y, 0.0) * 1.25));
            float m = smoothstep(1.0, 1.0 - blur, body) * smoothstep(blur * 0.6, -blur * 0.6, l.y - top);
            float inner = exp(-(pow(l.y - 0.25, 2.0) * 3.5 + l.x * l.x * 2.2));            // свет изнутри чашечки
            float3 fc = lerp(float3(0.07, 0.14, 0.62), float3(0.30, 0.55, 1.0), saturate(0.15 + 0.45 * (l.y + 1.0) * 0.5 + inner * 0.5));
            fc *= 0.86 + 0.14 * cos(l.x * 9.0);                                            // прожилки лепестков
            fc += float3(0.70, 0.90, 1.0) * inner * 0.45;
            float hv = h21(float2(id, float(k) + 7.0));
            if (hv > 0.90) fc = float3(dot(fc, float3(0.33, 0.33, 0.33)) * 0.9 + 0.08, fc.g * 0.8, fc.b * 1.05);   // кое-где лиловые
            else if (hv < 0.15) fc = fc * float3(0.8, 1.05, 1.0) + float3(0.0, 0.06, 0.04);   // и бирюзовые
            fc *= 0.6 + 0.4 * fk;
            fc = lerp(fc, float3(0.34, 0.40, 0.88), (1.0 - fk) * (1.0 - fk) * 0.55);          // вдали тонут в дымке
            col = lerp(col, fc, m * (0.6 + 0.4 * fk));
            glowOut += exp(-dot(l - float2(0.0, 0.2), l - float2(0.0, 0.2)) * 0.8) * 0.06 * (0.5 + 0.5 * fk);
        }
    }
    return col;
}

float petalLayer(float2 p, float sc, float2 wind, float sz, float blur, float ph, float keep, out float shade) {
    shade = 0.0;
    float2 g = p * sc + wind * (ph / 6.2831853);              // целое число клеток за круг — шов не виден
    float2 id = floor(g), f = frac(g);
    float hs = h21(id * 1.31 + sc);
    if (hs < keep) return 0.0;
    float k = 1.0 + floor(h21(id + 4.0) * 2.0);
    float2 c = float2(0.3, 0.3) + 0.4 * float2(h21(id + 1.0), h21(id + 2.0));
    c += float2(0.13 * sin(ph * k + hs * 9.0), 0.08 * cos(ph * k + hs * 5.0));
    float ang = hs * 6.28 + ph * k;
    float flip = cos(ph * k * 2.0 + hs * 11.0);
    float2 l = f - c;
    l = float2(cos(ang) * l.x - sin(ang) * l.y, sin(ang) * l.x + cos(ang) * l.y);
    l.x /= max(abs(flip), 0.25);
    l /= sz;
    float notch = 0.18 * exp(-pow(l.x / 0.18, 2.0)) * step(0.0, l.y);
    float d = length(l * float2(1.0, 0.62)) - (1.0 - notch * 2.2 * smoothstep(0.3, 1.2, l.y));
    shade = 0.5 + 0.5 * flip;
    return smoothstep(blur, -blur, d);
}

float calmP(float2 p) { return exp(-(pow(p.x / 0.55, 2.0) + pow((p.y + 0.02) / 0.32, 2.0))); }
float3 render(float2 fragCoord) {
    float2 p = (fragCoord - 0.5 * res) / res.y;
    p.y = -p.y;
    float aspect = res.x / res.y;
    float ph = loopPh();
    float2 lc = loopCircle(0.6);
    SWAY = 0.006 * sin(ph) + 0.003 * sin(ph * 2.0 + 1.3);
    BASE = float2(aspect * 0.5 - 0.29, -0.05);

    float3 col = sky(p, lc);
)HLSL" R"HLSL(    float2 q = (p - BASE) / SC;
    col += float3(0.85, 0.50, 1.0) * 0.16 * exp(-dot(q - float2(0.0, 0.28), (q - float2(0.0, 0.28)) * float2(0.8, 1.3)) * 4.0);   // свет за деревом

    float h1 = -0.12 + 0.05 * fbm2(float2(p.x * 2.0, 1.0)) - 0.02;            // дальние холмы в дымке
    if (p.y < h1 + 0.004) {                                    // дальние холмы: темнее книзу, в голубых огоньках
        float dd = h1 - p.y;
        float3 fh = lerp(float3(0.30, 0.30, 0.66), float3(0.13, 0.14, 0.38), saturate(dd * 9.0));
        fh += float3(0.35, 0.62, 1.0) * 0.30 * smoothstep(0.62, 0.86, fbm2(float2(p.x * 200.0, p.y * 420.0))) * saturate(dd * 20.0);
        col = lerp(col, fh, smoothstep(0.0, 0.004, dd) * 0.92);
    }

    float hy = hillY(p.x);
    if (p.y < hy + 0.004) {                                     // большой холм в голубых огоньках
        float depth = hy - p.y;
        float3 hc = lerp(float3(0.22, 0.22, 0.56), float3(0.08, 0.09, 0.26), saturate(depth * 4.5));
        hc += float3(0.60, 0.55, 1.0) * 0.12 * exp(-depth * 120.0);                       // мягкая кромка
        float tex = fbm6(float2(p.x * 70.0, p.y * 170.0));
        hc *= 0.82 + 0.3 * tex;
        float gl = smoothstep(0.6, 0.85, fbm2(float2(p.x * 160.0, p.y * 330.0)));          // россыпь цветов
        hc += float3(0.35, 0.62, 1.0) * gl * 0.45 * (0.6 + 0.4 * sin(ph + p.x * 40.0));
        float carpet = smoothstep(0.52, 0.72, fbm2(p * 60.0)) * exp(-pow((p.x - BASE.x) / 0.30, 2.0)) * exp(-depth * 10.0);
        hc = lerp(hc, float3(1.0, 0.55, 0.82), carpet * 0.55);                              // опавшие лепестки
        hc += float3(1.0, 0.45, 0.80) * 0.12 * exp(-dot(p - BASE, (p - BASE) * float2(3.0, 22.0)) * 6.0);   // розовый отсвет кроны
        col = lerp(col, hc, smoothstep(0.0, 0.004, depth));
    }

    {   // лучи света из-за кроны
        float2 L0 = BASE + float2(-0.03, 0.30) * SC;
        float2 dv = p - L0;
        float ra = atan2(dv.y, dv.x);
        float rays = n2(float2(ra * 7.0, 0.5) + float2(0.0, ph / 6.2831853 * 0.0)) * n2(float2(ra * 17.0 + 3.0, 1.5 + 0.35 * sin(ph)));
        col += float3(0.85, 0.70, 1.0) * 0.10 * smoothstep(0.2, 0.6, rays) * exp(-length(dv) * 2.6) * (0.9 + 0.1 * sin(ph)) * smoothstep(-0.25, 0.1, dv.y);
    }
    float bd = branches(q) * SC;                                // ствол и ветви
    float3 bark = lerp(float3(0.10, 0.06, 0.13), float3(0.34, 0.20, 0.33), saturate(q.x * 10.0 + 0.45));
    bark *= 0.7 + 0.45 * fbm2(float2(q.x * 220.0, q.y * 40.0));
    bark += float3(1.0, 0.45, 0.80) * 0.25 * smoothstep(0.0, -0.003, bd) * smoothstep(-0.008, 0.0, bd) * saturate(q.x * 25.0 + 0.2);
    bark *= lerp(0.6, 1.0, smoothstep(0.2, 0.08, q.y));
    float bm = smoothstep(0.0015, -0.001, bd);

    float2 qs = q; qs.x -= SWAY * max(q.y - 0.1, 0.0) * 2.0;
    float cr = max(crownRaw(qs), 0.17 - qs.y);
    col += float3(1.0, 0.45, 0.80) * 0.24 * exp(-max(cr, 0.0) * 8.0 / SC) * smoothstep(0.0, 0.25, qs.y);   // ореол
    col = lerp(col, bark, bm);
    if (cr < 0.06) {
        float4 A = clusters(qs, 17.0, 1.0, -0.01);             // крупные комья — задний слой
        float4 B = clusters(qs + 0.031, 29.0, 5.0, 0.0);        // средние
        float4 C = clusters(qs + 0.017, 48.0, 9.0, 0.014);      // мелкие — передний слой и край
        A.x -= 0.004; C.x += 0.003;
        float4 T = A; float layer = 0.0;
        if (B.x > T.x) { T = B; layer = 1.0; }
        if (C.x > T.x) { T = C; layer = 2.0; }
        float tw = twigs(qs) * SC;
        float twm = smoothstep(0.0012, -0.0004, tw);
        col = lerp(col, float3(0.24, 0.12, 0.26), twm * (T.x > -0.5 ? 0.0 : 0.75) * smoothstep(0.05, 0.0, cr));   // веточки в просветах и за краем
        if (T.x > -0.5) {
            float gx = crownRaw(qs + float2(0.006, 0.0)) - crownRaw(qs - float2(0.006, 0.0));
            float gy = crownRaw(qs + float2(0.0, 0.006)) - crownRaw(qs - float2(0.0, 0.006));
            float2 gn = normalize(float2(gx, gy) + 1e-5);
            float th = saturate(-crownRaw(qs) * 6.0);
            float big = saturate(dot(normalize(float3(gn * (1.0 - th), 0.35 + th)), normalize(float3(-0.5, 0.8, 0.55))));
            float second = max(min(A.x, B.x), min(max(A.x, B.x), C.x));
            float ao = smoothstep(0.0, 0.008, T.x - second) * 0.22 + 0.78;          // тень от соседнего соцветия
            float lit = saturate(T.y * 0.38 + big * 0.72 - 0.05) * ao;
            float3 mid = T.w < 0.33 ? float3(1.0, 0.46, 0.79) : (T.w < 0.7 ? float3(0.99, 0.58, 0.85) : float3(0.93, 0.40, 0.78));   // разные оттенки розового
            float3 shadow = lerp(float3(0.56, 0.13, 0.46), float3(0.42, 0.18, 0.55), 0.5 - 0.25 * layer);
            float3 hi = float3(1.0, 0.87, 0.96);
            float3 cc = lerp(shadow, mid, smoothstep(0.05, 0.62, lit));
            cc = lerp(cc, hi, pow(saturate(lit), 2.2) * 0.85);
            cc *= lerp(0.72, 1.0, saturate((qs.y - 0.17) * 4.0));                 // низ кроны глубже
            float fl = fbm2(qs * 85.0 + 4.0);                                         // мелкие цветки внутри соцветия
            cc *= 0.84 + 0.32 * smoothstep(0.3, 0.7, fl);
            cc = lerp(cc, hi, smoothstep(0.62, 0.78, fl) * 0.25 * lit);
            cc = lerp(cc, float3(0.85, 0.70, 1.0), smoothstep(0.7, 1.0, T.z) * 0.25 * (1.0 - th));   // контровой свет по краю шаров
            cc += float3(1.0, 0.42, 0.78) * 0.11;
            cc = lerp(cc, cc * float3(0.80, 0.74, 0.98), (2.0 - layer) * 0.12);        // задние слои — глубже и лиловее
            float spark = step(0.985, h21(floor(qs * 110.0) + floor(loopPh() * 0.0))) * pow(T.y, 3.0);
            cc += float3(1.0, 0.95, 0.98) * spark * 0.35;
            float soft = smoothstep(1.0, 0.8, T.z);                                 // мягкий край шара
            col = lerp(col, cc, soft);
            col = lerp(col, float3(0.30, 0.13, 0.30), twm * (1.0 - soft) * 0.9);
            float holes = (1.0 - soft) * smoothstep(0.32, 0.2, qs.y);
            col = lerp(col, bark * 0.8, bm * holes);
        }
    }

    float hz = -0.175 + 0.008 * sin(p.x * 5.0 + 1.0);          // поле чашечек впереди
    if (p.y < hz + 0.03) {
        float fd = saturate((hz - p.y) / 0.32);
        float3 ground = lerp(float3(0.20, 0.25, 0.62), float3(0.02, 0.04, 0.13), pow(fd, 0.45));
        ground += float3(0.30, 0.55, 1.0) * 0.22 * smoothstep(0.55, 0.85, fbm2(float2(p.x * 90.0, p.y * 220.0))) * (1.0 - fd);
        col = lerp(col, ground, smoothstep(0.0, 0.006, hz - p.y));
        float glow;
        col = flowerRows(p, hz, col, ph, glow);
        col += float3(0.30, 0.55, 1.0) * glow;
        col += float3(0.55, 0.55, 1.0) * 0.20 * exp(-pow((p.y - hz) / 0.035, 2.0));    // дымка между полем и холмом
    }

    {   // светлячки над полем
        float2 g = float2(p.x * 9.0, p.y * 9.0 - 3.0 * (ph / 6.2831853));
        float2 id = floor(g), f = frac(g);
        float hh = h21(id + 21.0);
        float2 c = float2(0.25 + 0.5 * hh, 0.25 + 0.5 * h21(id + 22.0)) + 0.12 * float2(sin(ph * 2.0 + hh * 20.0), cos(ph + hh * 9.0));
        float d = length(f - c);
        float tw = 0.5 + 0.5 * sin(ph * (2.0 + floor(hh * 3.0)) + hh * 30.0);
        float m = step(0.8, hh) * smoothstep(0.0, -0.3, p.y) * tw;
        col += float3(0.55, 0.78, 1.0) * (exp(-d * d * 900.0) * 0.8 + exp(-d * d * 60.0) * 0.10) * m;
    }

    // лепестки в воздухе — редкие, гуще у дерева
    float near = exp(-dot(p - BASE - float2(-0.12, 0.12), (p - BASE - float2(-0.12, 0.12)) * float2(1.4, 1.0)) * 2.5);
    float sh;
    float a1 = petalLayer(p, 30.0, float2(12.0, 14.0), 0.065, 0.25, ph, 0.62, sh);
    col = lerp(col, lerp(float3(0.85, 0.40, 0.72), float3(1.0, 0.72, 0.88), sh), a1 * (0.15 + 0.7 * near) * (1.0 - 0.6 * calmP(p)));
    float a2 = petalLayer(p + float2(0.37, 0.11), 16.0, float2(8.0, 9.0), 0.075, 0.18, ph, 0.74, sh);
    col = lerp(col, lerp(float3(0.92, 0.45, 0.76), float3(1.0, 0.76, 0.90), sh), a2 * (0.2 + 0.75 * near) * (1.0 - 0.6 * calmP(p)));
    float a3 = petalLayer(p + float2(0.71, 0.53), 8.0, float2(4.0, 5.0), 0.07, 0.2, ph, 0.9, sh);
    col = lerp(col, lerp(float3(0.95, 0.50, 0.78), float3(1.0, 0.80, 0.92), sh), a3 * 0.7 * (1.0 - 0.6 * calmP(p)));

    float calm = exp(-(pow(p.x / 0.55, 2.0) + pow((p.y + 0.02) / 0.32, 2.0)));      // за часами и полем ввода — тише
    col *= 1.0 - 0.12 * calm;
    col *= 1.0 - 0.25 * smoothstep(0.5, 1.15, length(p * float2(0.8, 1.2)));
    if (light > 0.5) col = lerp(col * 1.35 + float3(0.10, 0.08, 0.14), float3(0.97, 0.95, 0.98), 0.42);
    return col;
}
)HLSL";
    const char* kStar = R"HLSL(
// «Звезда» (26): гранёная пятиконечная звезда из тёмного кристалла. Высота над плоскостью пропорциональна расстоянию
// до края 2D-звезды, поэтому грани — точные плоскости, а по середине лучей идут рёбра. Медленно вращается (оборот за период —
// петля), внутри светится, на рёбрах — блики лунного света, вокруг — тонкое кольцо пыли.
float star2d(float2 p, float r, float rf) {             // iq sdStar5
    const float2 k1 = float2(0.809016994, -0.587785252);
    const float2 k2 = float2(-k1.x, k1.y);
    p.x = abs(p.x);
    p -= 2.0 * max(dot(k1, p), 0.0) * k1;
    p -= 2.0 * max(dot(k2, p), 0.0) * k2;
    p.x = abs(p.x);
    p.y -= r;
    float2 ba = rf * float2(-k1.y, k1.x) - float2(0.0, 1.0);
    float h = clamp(dot(p, ba) / dot(ba, ba), 0.0, r);
    return length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y);
}
float sdf(float3 p) {
    float d2 = star2d(p.xy, 1.45, 0.42);
    const float s = 0.55;                                               // крутизна граней
    float body = max(d2, (abs(p.z) + d2 * s) / sqrt(1.0 + s * s));
    return max(body, abs(p.z) - 0.42) - 0.006;
}
float3 calcNormal(float3 p) {
    const float e = 0.0012;
    float3 k1 = float3(1.0, -1.0, -1.0), k2 = float3(-1.0, -1.0, 1.0), k3 = float3(-1.0, 1.0, -1.0), k4 = float3(1.0, 1.0, 1.0);
    return normalize(k1 * sdf(p + k1 * e) + k2 * sdf(p + k2 * e) + k3 * sdf(p + k3 * e) + k4 * sdf(p + k4 * e));
}
float3 render(float2 fragCoord) {
    // кино-свет: звезда — тёмное стекло; за ней контровой свет (ореол и яркий контур по краю), сверху слева — мягкий ключевой,
    // тени глубокие, ambient почти нулевой. Камера медленно облетает (оборот за период — петля).
    float ph = loopPh();
    float yaw = ph, tilt = 0.22 * sin(ph * 2.0) + 0.1;
    float3 ro = float3(0.0, 0.0, 9.0);
    float2 uv = (fragCoord - 0.5 * res) / res.y;
    uv.y = -uv.y;
    float3 rd = normalize(float3(uv, -2.1));
    // фон: почти чёрный космос + контровой свет за звездой
    float3 col = space(rotY(rd, ph * 0.5)) * 0.55;
    float2 bl = uv - float2(0.03, 0.05);
    float halo = exp(-dot(bl, bl) * 9.0);
    float3 back = lerp(c0, float3(0.95, 0.9, 1.0), 0.35);
    col += back * halo * 0.55 + back * exp(-dot(bl, bl) * 60.0) * 0.25;
    // лучи из-за звезды (статичные «лучи бога»), медленно поворачиваются вместе с периодом
    float ang = atan2(bl.y, bl.x);
    float rays = pow(0.5 + 0.5 * sin(ang * 10.0 + ph), 6.0) * 0.5 + pow(0.5 + 0.5 * sin(ang * 23.0 - ph * 2.0), 10.0) * 0.4;
    col += back * rays * exp(-length(bl) * 3.6) * 0.12;

    float3 ro2 = rotX(rotY(ro, yaw), tilt), rd2 = rotX(rotY(rd, yaw), tilt);
    float t = 6.5, tmax = 11.5, minD = 1e3;
    bool hit = false;
    UNROLL for (int i = 0; i < 110; ++i) {
        float d = sdf(ro2 + rd2 * t);
        minD = min(minD, d);
        if (d < 0.0004 * t) { hit = true; break; }
        t += d * 0.8;
        if (t > tmax) break;
    }
    float3 key = normalize(rotX(rotY(float3(-0.6, 0.7, 0.5), yaw), tilt));      // ключевой свет — привязан к камере
    float3 rimDir = normalize(rotX(rotY(float3(0.1, 0.2, -1.0), yaw), tilt));  // контровой — за звездой
    if (hit) {
        float3 p = ro2 + rd2 * t;
        float3 n = calcNormal(p);
        float ndv = saturate(dot(n, -rd2));
        float dif = saturate(dot(n, key));
        float fre = 0.04 + 0.96 * pow(1.0 - ndv, 5.0);
        float rim = pow(1.0 - ndv, 3.0) * saturate(dot(n, rimDir) * 0.6 + 0.6);
        float3 h = normalize(key - rd2);
        float d2 = star2d(p.xy, 1.45, 0.42);
        float inner = exp(d2 * 3.0);
        float3 base = float3(0.018, 0.016, 0.026);
        col = base * (0.15 + dif * 1.4)
            + float3(1.0, 0.97, 0.94) * ggx(n, h, 0.1) * dif * 0.35                  // тонкий блик ключевого
            + back * rim * 1.2                                                        // контур от контрового
            + space(reflect(rd2, n)) * fre * 0.8
            + lerp(c0, c2, 0.5) * inner * 0.12;                                       // слабое свечение изнутри
        float3 n2 = calcNormal(p + float3(0.006, 0.0, 0.0) + rd2 * 0.004);
        col += back * smoothstep(0.02, 0.2, 1.0 - dot(n, n2)) * (0.25 + 0.6 * dif);    // рёбра ловят свет
    } else {
        col += back * exp(-minD * 22.0) * 0.18;                                       // свет огибает край
    }
    // кольцо пыли: тоньше, в контровом свете
    {
        float tp = -ro2.z / (abs(rd2.z) > 1e-4 ? rd2.z : 1e-4);
        if (tp > 0.0 && (!hit || tp < t)) {
            float3 q = ro2 + rd2 * tp;
            float r = length(q.xy), a = atan2(q.y, q.x);
            float band = exp(-pow((r - 2.3) * 10.0, 2.0));
            float grains = smoothstep(0.72, 1.0, noise3(float3(a * 9.549 + ph * 9.549, r * 24.0, 1.0)));
            col += back * band * (0.04 + 0.35 * grains);
        }
    }
    col *= 1.0 - 0.35 * smoothstep(0.35, 1.1, length(uv));                           // виньетка
    col = tonemap(col * 1.2);
    if (light > 0.5) col = lerp(float3(0.95, 0.948, 0.945), col, 0.78);
    return col;
}
)HLSL";
    const char* kThreads = R"HLSL(
// «Нити» (27), по его примеру 28.11: одна лента из ~42 тонких параллельных линий изгибается волной через весь экран
// и закручивается: где лента встаёт ребром — линии сходятся в пучок, где разворачивается — расходятся веером.
// Ширина ленты = ширина · cos(закрутка), закрутка медленно бежит вдоль ленты; передняя кромка — ярче, задние линии
// тише (глубина). Всё по кругу LOOP — без начала и конца.
float3 render(float2 fragCoord) {
    float2 uv = fragCoord / res;
    float aspect = res.x / res.y;
    float ph = loopPh();
    float px = 1.0 / res.y;
    float3 col = bg * 0.8 + float3(0.0, 0.004, 0.02);
    col = lerp(col, col * 1.35 + lerp(c0, c1, 0.5) * 0.03, exp(-pow((uv.y - 0.45) * 2.2, 2.0)));   // мягкий свет по центру
    float x = uv.x * aspect;
    // ось ленты: крупная волна + вторая гармоника, бегут по кругу
    float centre = 0.47 + 0.20 * sin(x * 1.55 - ph) + 0.07 * sin(x * 3.1 + ph * 2.0 + 1.3);
    float slope = 0.20 * 1.55 * cos(x * 1.55 - ph) + 0.07 * 3.1 * cos(x * 3.1 + ph * 2.0 + 1.3);
    float twist = x * 1.9 + ph;                                                  // закрутка вдоль ленты
    float spread = 0.36 * cos(twist);                                            // ширина ленты на экране (со знаком)
    float facing = abs(sin(twist));                                              // ребром к нам — ярче (свет скользит по краю)
    const int N = 36;
    float3 acc = float3(0.0, 0.0, 0.0);
    float thick = px * (0.75 + 0.35 * sqrt(1.0 + slope * slope));                   // на крутых участках линия чуть толще
    UNROLL for (int i = 0; i < N; ++i) {
        float fi = float(i) / float(N - 1);
        float y = centre + (fi - 0.5) * spread + (fi - 0.5) * 0.06 * sin(x * 2.3 - ph * 2.0 + 0.7) + 0.003 * sin(x * 6.0 + fi * 9.0 + ph); // веер: нити чуть расходятся   // лёгкая «живость» каждой нити
        float d = abs(uv.y - y);
        float ln = exp(-d * d / (thick * thick));
        float depth = spread > 0.0 ? fi : 1.0 - fi;                               // какая сторона ленты ближе
        float edge = (i == 0 || i == N - 1) ? 1.0 : 0.0;
        float bright = (0.10 + 0.30 * depth + 1.1 * edge * (0.4 + 0.6 * depth)) * (0.55 + 0.45 * facing);
        float3 tone = lerp(float3(0.82, 0.84, 0.92), lerp(c0, c1, fi), 0.28);
        acc += tone * ln * bright;
    }
    col += acc;
    // свечение ленты: мягкий ореол вокруг оси
    col += lerp(c0, c1, 0.5) * 0.03 * exp(-pow((uv.y - centre) / (abs(spread) * 0.6 + 0.03), 2.0)) * (0.6 + 0.4 * facing);
    col *= 1.0 - 0.35 * smoothstep(0.45, 1.0, length((uv - 0.5) * float2(1.0, 1.3)));
    col = tonemap(col * 1.15);
    if (light > 0.5) col = lerp(float3(0.955, 0.952, 0.948), float3(0.2, 0.2, 0.28), saturate(length(acc) * 0.9));
    return col;
}
)HLSL";
    const char* kVeil = R"HLSL(
// «Тёмная вуаль» (28): тёмная шёлковая завеса — шум, закрученный сам собой (domain warping), с бликами-складками
// и тонкими строками развёртки. Пространство шума движется по окружности — петля без швов.
float3 render(float2 fragCoord) {
    float2 uv = fragCoord / res;
    float2 p = (fragCoord - 0.5 * res) / res.y;
    float2 lc = loopCircle(0.6);
    float3 q3 = float3(p * 0.75, 0.0);
    float2 q = float2(fbm3(q3 + float3(lc, 0.0)), fbm3(q3 + float3(5.2, 1.3, 0.0) + float3(0.0, lc)));
    float2 r = float2(fbm3(q3 + float3(4.0 * q, 0.0) + float3(1.7, 9.2, lc.x)), fbm3(q3 + float3(4.0 * q, 0.0) + float3(8.3, 2.8, lc.y)));
    float f = fbm3(q3 + float3(4.0 * r, 0.0));
    float3 col = bg * 0.5;
    col = lerp(col, c0 * 0.42, saturate(f * f * 2.0));
    col = lerp(col, c2 * 0.32, saturate(length(q) * 0.55) * 0.5);
    col = lerp(col, c1 * 0.5, saturate(r.x * r.x * 1.2) * 0.45);
    float fold = pow(saturate(1.0 - abs(f - 0.55) * 5.0), 3.0);                 // складки ткани ловят свет
    col += lerp(c1, float3(1.0, 1.0, 1.0), 0.3) * fold * 0.22;
    col *= 0.94 + 0.06 * sin(fragCoord.y * 1.5);                               // тонкая развёртка
    col *= 1.0 - 0.45 * smoothstep(0.4, 1.0, length(p * float2(0.9, 1.2)));     // края темнее
    if (light > 0.5) col = lerp(float3(0.955, 0.952, 0.948), pastel(lerp(c0, c1, f)), saturate(f * 1.1) * 0.55);
    return col;
}
)HLSL";
    const char* kMain = "\nfloat4 main(float4 pos : SV_Position) : SV_Target { return finish(render(pos.xy), pos); }\n";

    std::string BodyFor(int style) {
        switch (style) {
        case 20: return kBreath;
        case 21: return kSilk;
        case 22: return kVoice;
        case 25: return std::string(kLib3D) + kSakura + kMain;
        case 26: return std::string(kLib3D) + kStar + kMain;
        case 27: return std::string(kLib3D) + kThreads + kMain;
        case 28: return std::string(kLib3D) + kVeil + kMain;
        default: return std::string();
        }
    }
    constexpr int kSlots = 7;
    int Slot(int style) { return style >= 25 ? std::clamp(style - 22, 3, kSlots - 1) : std::clamp(style - 20, 0, 2); }

    ID3D11VertexShader* g_vs = nullptr;
    ID3D11PixelShader* g_ps[kSlots] = {};
    bool g_failed[kSlots] = {};
    ID3D11Buffer* g_cb = nullptr;
    ID3D11Texture2D* g_tex = nullptr;
    ID3D11RenderTargetView* g_rtv = nullptr;
    ID3D11ShaderResourceView* g_srv = nullptr;
    int g_w = 0, g_h = 0;
    float g_gpuMs = 0;
    ID3D11Query *g_qStart = nullptr, *g_qEnd = nullptr, *g_qDis = nullptr;
    bool g_queryPending = false;

    struct CB { float res[2]; float time; float light; float bg[3]; float level; float c0[3]; float opacity; float c1[3]; float pad1; float c2[3]; float pad2; float c3[3]; float pad3; };

    ID3DBlob* Compile(const std::string& src, const char* profile) {
        ID3DBlob *blob = nullptr, *err = nullptr;
        if (FAILED(D3DCompile(src.data(), src.size(), nullptr, nullptr, nullptr, "main", profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &err))) {
            if (err) { Log::Write(std::string("Фон-шейдер не собрался: ") + static_cast<const char*>(err->GetBufferPointer())); err->Release(); }
            return nullptr;
        }
        if (err) err->Release();
        return blob;
    }

    bool Ensure(int style, int w, int h) {
        ID3D11Device* dev = Graphics::Device();
        if (!dev) return false;
        if (!g_vs) {
            ID3DBlob* b = Compile(kVS, "vs_4_0");
            if (!b) return false;
            dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_vs);
            b->Release();
            D3D11_BUFFER_DESC bd{ sizeof(CB), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
            dev->CreateBuffer(&bd, nullptr, &g_cb);
            D3D11_QUERY_DESC qd{ D3D11_QUERY_TIMESTAMP, 0 };
            dev->CreateQuery(&qd, &g_qStart); dev->CreateQuery(&qd, &g_qEnd);
            qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
            dev->CreateQuery(&qd, &g_qDis);
        }
        if (!g_vs || !g_cb) return false;
        const int slot = Slot(style);
        if (!g_ps[slot] && !g_failed[slot]) {
            const std::string src = std::string(kCommon) + BodyFor(style);
            ID3DBlob* b = Compile(src, slot >= 3 ? "ps_5_0" : "ps_4_0");
            if (b) { dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &g_ps[slot]); b->Release(); }
            if (!g_ps[slot]) g_failed[slot] = true;
        }
        if (!g_ps[slot]) return false;
        if (w != g_w || h != g_h || !g_tex) {
            if (g_srv) g_srv->Release(), g_srv = nullptr;
            if (g_rtv) g_rtv->Release(), g_rtv = nullptr;
            if (g_tex) g_tex->Release(), g_tex = nullptr;
            D3D11_TEXTURE2D_DESC td{};
            td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &g_tex))) return false;
            dev->CreateRenderTargetView(g_tex, nullptr, &g_rtv);
            dev->CreateShaderResourceView(g_tex, nullptr, &g_srv);
            g_w = w, g_h = h;
        }
        return g_rtv && g_srv;
    }

    void Show(ImDrawList* dl, ImVec2 size, float opacity) {
        dl->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(g_srv))), ImVec2(0, 0), size, ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, static_cast<int>(255 * std::clamp(opacity, 0.0f, 1.0f))));
    }
}

bool ShaderBackdrop::Supports(int style) { return ((style >= 20 && style <= 22) || (style >= 25 && style <= 28)) && !g_failed[Slot(style)]; }

bool ShaderBackdrop::ReducedMotion() { // Windows → Специальные возможности → «Эффекты анимации» выключены
    static ULONGLONG s_checkAt = 0;
    static bool s_reduced = false;
    if (GetTickCount64() > s_checkAt) {
        s_checkAt = GetTickCount64() + 2000;
        BOOL animate = TRUE;
        s_reduced = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate;
    }
    return s_reduced;
}

bool ShaderBackdrop::Draw(ImDrawList* dl, ImVec2 size, const Params& p) {
    if (!Supports(p.style)) return false;
    // фоны мягкие и размытые — считаем в половине разрешения, разница незаметна, видеокарте вчетверо легче
    const float div = (p.style == 25 || p.style == 26) ? 1.5f : 2.0f; // 3D — чётче (резкие края), 2D-фоны мягкие — хватает половины
    const int w = std::max(16, static_cast<int>(size.x / div)), h = std::max(16, static_cast<int>(size.y / div));
    if (!Ensure(p.style, w, h)) return false;
    ID3D11DeviceContext* ctx = Graphics::Context();
    if (g_queryPending) { // замер прошлого кадра — без ожидания
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 a = 0, b = 0;
        if (ctx->GetData(g_qDis, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
            ctx->GetData(g_qStart, &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
            ctx->GetData(g_qEnd, &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
            if (!dj.Disjoint && dj.Frequency) g_gpuMs = g_gpuMs * 0.9f + 0.1f * static_cast<float>((b - a) * 1000.0 / dj.Frequency);
            g_queryPending = false;
        }
    }
    // не чаще 30 раз в секунду; замерший фон (окно не в фокусе, «меньше движения») не пересчитывается вовсе
    static double s_lastAt = -1.0;
    static float s_lastTime = -1.0f, s_lastLevel = -1.0f;
    static int s_lastW = 0, s_lastStyle = -1;
    static bool s_lastLight = false;
    const double now = ImGui::GetTime();
    const bool same = p.time == s_lastTime && w == s_lastW && p.style == s_lastStyle && p.light == s_lastLight && std::fabs(p.level - s_lastLevel) < 0.01f;
    const bool due = now - s_lastAt >= 1.0 / 30.0 - 0.002;
    if (same || !due) { Show(dl, size, p.opacity); return true; }
    s_lastAt = now; s_lastTime = p.time; s_lastW = w; s_lastStyle = p.style; s_lastLight = p.light; s_lastLevel = p.level;

    ID3D11RenderTargetView* oldRtv = nullptr; ID3D11DepthStencilView* oldDsv = nullptr;
    ctx->OMGetRenderTargets(1, &oldRtv, &oldDsv);
    UINT nvp = 1; D3D11_VIEWPORT oldVp{};
    ctx->RSGetViewports(&nvp, &oldVp);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (SUCCEEDED(ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        CB cb{};
        cb.res[0] = static_cast<float>(w); cb.res[1] = static_cast<float>(h);
        cb.time = p.time; cb.light = p.light ? 1.0f : 0.0f; cb.opacity = 1.0f; cb.level = std::clamp(p.level, 0.0f, 1.0f);
        for (int i = 0; i < 3; ++i) { cb.bg[i] = p.bg[i]; cb.c0[i] = p.c[0][i]; cb.c1[i] = p.c[1][i]; cb.c2[i] = p.c[2][i]; cb.c3[i] = p.c[3][i]; }
        std::memcpy(m.pData, &cb, sizeof(cb));
        ctx->Unmap(g_cb, 0);
    }
    ID3D11ShaderResourceView* nullSrv = nullptr;
    ctx->PSSetShaderResources(0, 1, &nullSrv);
    if (!g_queryPending) { ctx->Begin(g_qDis); ctx->End(g_qStart); }
    ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
    ctx->RSSetViewports(1, &vp);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->RSSetState(nullptr);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(g_vs, nullptr, 0);
    ctx->PSSetShader(g_ps[Slot(p.style)], nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &g_cb);
    ctx->Draw(3, 0);
    if (!g_queryPending) { ctx->End(g_qEnd); ctx->End(g_qDis); g_queryPending = true; }
    ctx->OMSetRenderTargets(1, &oldRtv, oldDsv);
    if (nvp) ctx->RSSetViewports(1, &oldVp);
    if (oldRtv) oldRtv->Release();
    if (oldDsv) oldDsv->Release();
    Show(dl, size, p.opacity);
    return true;
}

float ShaderBackdrop::LastGpuMs() { return g_gpuMs; }

void ShaderBackdrop::Shutdown() {
    for (auto*& ps : g_ps) if (ps) ps->Release(), ps = nullptr;
    if (g_vs) g_vs->Release(), g_vs = nullptr;
    if (g_cb) g_cb->Release(), g_cb = nullptr;
    if (g_srv) g_srv->Release(), g_srv = nullptr;
    if (g_rtv) g_rtv->Release(), g_rtv = nullptr;
    if (g_tex) g_tex->Release(), g_tex = nullptr;
    if (g_qStart) g_qStart->Release(), g_qStart = nullptr;
    if (g_qEnd) g_qEnd->Release(), g_qEnd = nullptr;
    if (g_qDis) g_qDis->Release(), g_qDis = nullptr;
}
