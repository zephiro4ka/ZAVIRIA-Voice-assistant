// «Иллюзия» (его идея 28.11): скульптура — пересечение двух выдавленных силуэтов. Спереди (вдоль z) видна одна фигура,
// сбоку (вдоль x) — другая: d = max(F_перед(p.xy), F_бок(p.zy)) — точная геометрия теневых скульптур.
// Фигуры: Луна (его любимая — с неё всё начинается), чёрная дыра, тессеракт, треугольник Пенроуза, бесконечность, пентаграмма. Камера облетает скульптуру:
// на каждых 90° задерживается и уходит назад с сужением угла обзора (dolly zoom) — силуэт становится точным;
// между ними подлетает ближе, поднимается и чуть кренится, как кран в кино. Пока камера смотрит сбоку, передняя фигура
// незаметно меняется на следующую (и наоборот) — так фигуры идут по кругу. Камера никогда не входит в скульптуру
// (радиус облёта больше её размера), ничего не исчезает и не размывается у камеры; объект существует всегда.

static const float PI = 3.14159265;
static const float ACT = 11.0;          // секунд на поворот 90°
static const int FIGS = 6;

float h21(float2 p) { p = frac(p * float2(233.34, 851.73)); p += dot(p, p + 23.45); return frac(p.x * p.y); }
float h31(float3 p) { p = frac(p * float3(0.1031, 0.1030, 0.0973)); p += dot(p, p.yzx + 33.33); return frac((p.x + p.y) * p.z); }
float noise3(float3 p) {
    float3 i = floor(p); float3 f = frac(p); f = f * f * (3.0 - 2.0 * f);
    float a = h31(i), b = h31(i + float3(1.0, 0.0, 0.0)), c = h31(i + float3(0.0, 1.0, 0.0)), d = h31(i + float3(1.0, 1.0, 0.0));
    float e = h31(i + float3(0.0, 0.0, 1.0)), g = h31(i + float3(1.0, 0.0, 1.0)), h = h31(i + float3(0.0, 1.0, 1.0)), k = h31(i + float3(1.0, 1.0, 1.0));
    return lerp(lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y), lerp(lerp(e, g, f.x), lerp(h, k, f.x), f.y), f.z);
}
float fbm3(float3 p) { float s = 0.0, a = 0.5; UNROLL for (int i = 0; i < 5; ++i) { s += a * noise3(p); p = p * 2.03 + 17.1; a *= 0.5; } return s; }

// ---------------------------------------------------------------- 2D-силуэты в квадрате [-1, 1]
float sdSeg(float2 p, float2 a, float2 b) { float2 pa = p - a, ba = b - a; return length(pa - ba * saturate(dot(pa, ba) / dot(ba, ba))); }
float sdBox2(float2 p, float2 b) { float2 d = abs(p) - b; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0); }
float2 rot2(float2 p, float a) { float c = cos(a), s = sin(a); return float2(c * p.x - s * p.y, s * p.x + c * p.y); }

float figBlackHole(float2 p) {          // тень, фотонное кольцо, диск с ребра и линзированная дуга диска над тенью
    float shadow = length(p) - 0.36;
    float ring = abs(length(p) - 0.50) - 0.035;
    float disk = sdBox2(p, float2(1.0, 0.035 + 0.02 * saturate(1.0 - abs(p.x))));
    float arc = max(abs(length(p * float2(1.0, 1.25)) - 0.62) - 0.03, -p.y + 0.05);
    float lower = max(abs(length(p * float2(1.0, 1.6)) - 0.56) - 0.022, p.y + 0.05);
    float jets = sdBox2(p, float2(0.012 + 0.035 * saturate(abs(p.y) - 0.3), 0.86));   // полярные джеты: у скульптуры вся высота занята
    return min(min(min(shadow, ring), min(disk, min(arc, lower))), jets);
}
float figTesseract(float2 p) {          // проекция 4-куба: два квадрата и рёбра между вершинами
    float2 q = abs(p);
    float outer = abs(sdBox2(p, float2(0.80, 0.80))) - 0.045;
    float inner = abs(sdBox2(p, float2(0.36, 0.36))) - 0.045;
    float link = sdSeg(q, float2(0.36, 0.36), float2(0.80, 0.80)) - 0.04;
    float mid = abs(sdBox2(p, float2(0.58, 0.58))) - 0.012;              // тонкий «шлейф» между гипергранями
    return min(min(outer, inner), min(link, mid));
}
float sdTri(float2 p, float r) {        // равносторонний треугольник (iq)
    const float k = 1.7320508;
    p.x = abs(p.x) - r; p.y = p.y + r / k;
    if (p.x + k * p.y > 0.0) p = float2(p.x - k * p.y, -k * p.x - p.y) / 2.0;
    p.x -= clamp(p.x, -2.0 * r, 0.0);
    return -length(p) * sign(p.y);
}
float figPenrose(float2 p) {            // невозможный треугольник: толстый контур и три «перехлёста» балок
    p.y += 0.283;                                                         // по высоте ровно от −0.85 до 0.85, как остальные
    float band = max(sdTri(p, 0.98), -sdTri(p, 0.46));
    float cut = 1e3;
    UNROLL for (int i = 0; i < 3; ++i) {
        float2 q = rot2(p, float(i) * 2.0943951);
        cut = min(cut, sdSeg(q, float2(-0.23, -0.13), float2(-0.67, -0.57)) - 0.014);
    }
    return max(band, -cut);
}
float figInfinity(float2 p) {           // лемниската Бернулли толщиной 0.07: (x²+y²)² = a²(x²−y²); стоит вертикально — на всю высоту
    p = float2(p.y, p.x);
    float a = 0.80;
    float x2 = p.x * p.x, y2 = p.y * p.y;
    float f = (x2 + y2) * (x2 + y2) - a * a * (x2 - y2);
    float2 g = float2(4.0 * p.x * (x2 + y2) - 2.0 * a * a * p.x, 4.0 * p.y * (x2 + y2) + 2.0 * a * a * p.y);
    return abs(f) / max(length(g), 0.15) - 0.065;
}
float figStar(float2 p) {               // пентаграмма (iq sdStar5) в кольце
    const float2 k1 = float2(0.809016994, -0.587785252);
    const float2 k2 = float2(-k1.x, k1.y);
    float2 q = float2(abs(p.x), -p.y + 0.02);
    q -= 2.0 * max(dot(k1, q), 0.0) * k1;
    q -= 2.0 * max(dot(k2, q), 0.0) * k2;
    q.x = abs(q.x);
    q.y -= 0.82;
    float2 ba = 0.38 * float2(-k1.y, k1.x) - float2(0.0, 1.0);
    float h = clamp(dot(q, ba) / dot(ba, ba), 0.0, 0.82);
    float star = length(q - ba * h) * sign(q.y * ba.x - q.x * ba.y);
    return min(star, abs(length(p) - 0.94) - 0.03);
}
float figMoon(float2 p) {                // серп: диск минус смещённый диск, на серпе — кратеры насквозь
    float moon = max(length(p) - 0.84, -(length(p - float2(0.36, 0.14)) - 0.70));
    float craters = min(min(length(p - float2(-0.62, 0.18)) - 0.07, length(p - float2(-0.48, -0.42)) - 0.05),
                        min(length(p - float2(-0.70, -0.12)) - 0.035, length(p - float2(-0.30, 0.66)) - 0.04));
    return max(moon, -craters);
}
float fig(int i, float2 p) {
    if (i == 0) return figMoon(p);
    if (i == 1) return figBlackHole(p);
    if (i == 2) return figTesseract(p);
    if (i == 3) return figPenrose(p);
    if (i == 4) return figInfinity(p);
    return figStar(p);
}
int wrapFig(int k) { return k - (k / FIGS) * FIGS; }

// ---------------------------------------------------------------- сценарий: какие фигуры сейчас в скульптуре
static float g_act, g_u;                       // номер поворота и доля внутри него
static int g_front0, g_front1, g_side0, g_side1;
static float g_frontMix, g_sideMix, g_ang;

void setupStory(float t) {
    g_act = floor(t / ACT);
    g_u = frac(t / ACT);
    int k = int(g_act);
    // поворот k: камера идёт с угла k·90° на (k+1)·90°. Чётный угол — видна передняя (xy) фигура, нечётный — боковая (zy).
    // Пока камера ещё стоит на угле k (первые 30 %), фигура той оси, на которую она смотрит ребром, меняется
    // с прошлой (k−1) на следующую (k+1) — силуэт в кадре при этом не меняется.
    float m = smoothstep(0.02, 0.28, g_u);
    bool even = (k - (k / 2) * 2) == 0;
    int fixedFig = wrapFig(k + 6000), oldFig = wrapFig(k - 1 + 6000), newFig = wrapFig(k + 1 + 6000);
    if (even) { g_front0 = fixedFig; g_front1 = fixedFig; g_frontMix = 1.0; g_side0 = oldFig; g_side1 = newFig; g_sideMix = m; }
    else      { g_side0 = fixedFig;  g_side1 = fixedFig;  g_sideMix = 1.0;  g_front0 = oldFig; g_front1 = newFig; g_frontMix = m; }
}
// пока фигура меняется, на каждой высоте у скульптуры должна оставаться опора, иначе срежется фигура, на которую смотрят:
// тонкая пластина по центру оси, живёт только во время смены (её не видно — камера смотрит на неё ребром)
float morphFig(int a, int b, float m, float2 p) {
    float d = lerp(fig(a, p), fig(b, p), m);
    float core = sdBox2(p, float2(0.03 * saturate(m * (1.0 - m) * 6.0), 0.86));
    return m > 0.0 && m < 1.0 ? min(d, core) : d;
}
float frontFig(float2 p) { return morphFig(g_front0, g_front1, g_frontMix, p); }
float sideFig(float2 p) { return morphFig(g_side0, g_side1, g_sideMix, p); }

float sdf(float3 p) {
    float d = max(frontFig(p.xy), sideFig(float2(-p.z, p.y)));
    d = max(d, sdBox2(float2(length(p.xz), p.y), float2(1.45, 1.05)));      // ограничивающий цилиндр
    return d * 0.9;
}
float3 calcNormal(float3 p) {
    const float e = 0.0015;
    float3 k1 = float3(1.0, -1.0, -1.0), k2 = float3(-1.0, -1.0, 1.0), k3 = float3(-1.0, 1.0, -1.0), k4 = float3(1.0, 1.0, 1.0);
    return normalize(k1 * sdf(p + k1 * e) + k2 * sdf(p + k2 * e) + k3 * sdf(p + k3 * e) + k4 * sdf(p + k4 * e));
}

// ---------------------------------------------------------------- камера как в кино
void camera(float t, out float3 ro, out float3 fw, out float3 rt, out float3 up, out float focal) {
    float u = g_u;
    float turn = smoothstep(0.3, 0.82, u);                                // 30 % стоит, поворачивает, 18 % снова стоит
    turn = turn * turn * (3.0 - 2.0 * turn);
    float ang = (g_act + turn) * PI * 0.5;
    g_ang = ang;
    float swing = sin(turn * PI);                                         // середина поворота: ближе, выше, шире кадр
    float R = lerp(10.5, 4.6, swing) + 0.25 * sin(t * 0.21);
    float el = swing * (0.42 + 0.12 * sin(g_act * 1.7)) + 0.015 * sin(t * 0.37);
    ro = float3(sin(ang) * cos(el), sin(el), cos(ang) * cos(el)) * R;
    float3 target = float3(0.04 * sin(t * 0.3), -0.02 + 0.03 * sin(t * 0.23), 0.0);
    fw = normalize(target - ro);
    float roll = swing * 0.09 * sin(g_act * 2.3 + 1.0);
    float3 wup = float3(sin(roll), cos(roll), 0.0);
    rt = normalize(cross(wup, fw));
    up = cross(fw, rt);
    focal = R * 0.36;                                                     // dolly zoom: размер скульптуры в кадре постоянен
}

// ---------------------------------------------------------------- небо: звёзды, туманность, линза у чёрной дыры
float3 sky(float3 rd) {
    float3 col = bg * 0.22;
    float n = fbm3(rd * 2.2 + float3(0.0, time * 0.004, 0.0));
    float n2 = fbm3(rd * 5.1 - 3.7);
    col += lerp(c0, c1, n2) * pow(n, 3.0) * 0.28;
    col += c2 * pow(saturate(n2 - 0.35), 2.0) * 0.12;
    // звёзды: три слоя ячеек на сфере, у каждой своя яркость и мерцание
    UNROLL for (int L = 0; L < 3; ++L) {
        float sc = 90.0 + 110.0 * float(L);
        float3 q = rd * sc;
        float3 id = floor(q);
        float3 f = frac(q) - 0.5;
        float hsh = h31(id + float(L) * 13.0);
        float3 off = float3(h31(id + 1.3), h31(id + 2.7), h31(id + 5.1)) - 0.5;
        float d = length(f - off * 0.7);
        float b = step(0.86, hsh) * exp(-d * d * 900.0 / (1.0 + float(L))) * (0.6 + 0.4 * sin(time * (1.0 + hsh * 3.0) + hsh * 40.0));
        col += lerp(float3(1.0, 0.86, 0.72), float3(0.72, 0.84, 1.0), h31(id + 9.0)) * b * (1.1 - 0.3 * float(L));
    }
    // Луна вдали: диск ~3.4°, освещён «солнцем» сбоку (фаза), моря — крупный шум, кратеры — мелкий; лёгкое гало
    float3 moonDir = normalize(float3(0.55, 0.32, -0.77));
    float mc = dot(rd, moonDir), mr = 0.03;
    float md = sqrt(max(0.0, 1.0 - mc * mc));
    col += float3(0.75, 0.8, 0.9) * exp(-md * 18.0) * 0.12;
    if (mc > 0.0 && md < mr) {
        float3 mu = normalize(cross(float3(0.0, 1.0, 0.0), moonDir)), mv = cross(moonDir, mu);
        float2 q = float2(dot(rd, mu), dot(rd, mv)) / mr;
        float3 sn = float3(q, sqrt(max(0.0, 1.0 - dot(q, q))));
        float lit = saturate(dot(sn, normalize(float3(-0.8, 0.25, 0.55))));
        float maria = smoothstep(0.45, 0.62, fbm3(sn * 2.2 + 4.0));
        float crat = fbm3(sn * 9.0);
        float3 moonCol = float3(0.86, 0.87, 0.9) * (1.0 - 0.35 * maria) * (0.8 + 0.35 * crat);
        float edge = smoothstep(1.0, 0.96, length(q));
        col = lerp(col, moonCol * (0.04 + 1.15 * lit), edge);
    }
    return col;
}

float3 shadeSurface(float3 p, float3 n, float3 rd, float dist) {
    float dF = frontFig(p.xy), dS = sideFig(float2(-p.z, p.y));
    // какой грани принадлежит точка: передней/задней (|n.z|) или боковой (|n.x|) — рисунок фигуры на ней
    float onFront = smoothstep(0.35, 0.8, abs(n.z));
    float onSide = smoothstep(0.35, 0.8, abs(n.x));
    float3 L1 = normalize(float3(0.55, 0.32, -0.77) * -1.0 + float3(0.0, 0.9, 0.0)), L2 = normalize(float3(-0.7, 0.2, -0.5));
    float dif = saturate(dot(n, L1)) * 0.75 + saturate(dot(n, L2)) * 0.25;
    float fre = pow(1.0 - saturate(dot(n, -rd)), 4.0);
    float3 r = reflect(rd, n);
    float3 base = bg * 0.6 + lerp(c0, c1, 0.5 + 0.5 * n.y) * 0.05;          // тёмное стекло-обсидиан
    float3 col = base * (0.35 + 1.6 * dif * float3(0.92, 0.95, 1.05)) + sky(r) * (0.12 + 0.7 * fre) + float3(0.8, 0.85, 1.0) * pow(saturate(dot(r, L1)), 40.0) * 0.6;
    // ambient occlusion по пяти пробам вдоль нормали
    float ao = 0.0, w = 1.0;
    UNROLL for (int i = 1; i <= 5; ++i) { float h = 0.03 * float(i); ao += w * (h - sdf(p + n * h)); w *= 0.6; }
    col *= saturate(1.0 - 3.0 * ao);
    // гравировка: изолинии силуэта на гранях и светящиеся рёбра, по которым бегут импульсы
    float iso = lerp(dS, dF, onFront);
    float lines = smoothstep(0.012, 0.0, abs(frac(iso * 14.0 + 0.5) - 0.5) / 14.0) * (onFront + onSide) * 0.25;
    float edge = smoothstep(0.028, 0.0, max(abs(dF), abs(dS)));          // настоящие рёбра: где сходятся стенки обеих фигур
    float wall = smoothstep(0.01, 0.0, min(abs(dF), abs(dS))) * 0.18;
    float pulse = 0.55 + 0.45 * sin(p.y * 9.0 + p.x * 5.0 - p.z * 4.0 - time * 2.4);
    float3 glowCol = lerp(c0, c2, 0.5 + 0.5 * sin(time * 0.2 + p.y * 2.0));
    col += glowCol * (edge * (0.9 + 1.4 * pulse) + lines * 0.5 + wall * pulse);
    col += c1 * fre * 0.35;
    return col;
}

float3 render(float2 fragCoord) {
    float t = time;
    setupStory(t);
    float3 ro, fw, rt, up; float focal;
    camera(t, ro, fw, rt, up, focal);
    float2 uv = (fragCoord - 0.5 * res) / res.y;
    uv.y = -uv.y;
    float3 rd = normalize(fw * focal + rt * uv.x * 1.0 + up * uv.y * 1.0);
    // чёрная дыра на виду: свет звёзд вокруг гнётся (угол ∝ 1/b), за тенью — кольцо Эйнштейна
    // линза — только когда на чёрную дыру смотрят: спереди (cos²) или сбоку (sin²)
    float vf = cos(g_ang) * cos(g_ang), vs = 1.0 - vf;
    float bh = (g_front1 == 1 ? g_frontMix : 0.0) * vf + (g_side1 == 1 ? g_sideMix : 0.0) * vs;
    float tc = -dot(ro, rd);
    float3 closest = ro + rd * tc;
    float b = length(closest);
    float3 skyDir = rd;
    if (tc > 0.0) skyDir = normalize(rd - closest / max(b, 0.001) * bh * 0.16 / (b * b + 0.1));
    float3 col = sky(skyDir);
    col += lerp(c1, c3, 0.5) * bh * exp(-pow((b - 1.02) * 16.0, 2.0)) * 0.22 * step(0.0, tc); // тонкое кольцо Эйнштейна
    // марш по лучу: сначала пересечение с ограничивающей сферой
    float rs = 1.85;
    float bq = dot(ro, rd), cq = dot(ro, ro) - rs * rs, disc = bq * bq - cq;
    if (disc > 0.0) {
        float tt = max(-bq - sqrt(disc), 0.0), tmax = -bq + sqrt(disc);
        bool hit = false;
        float minD = 1e3;
        UNROLL for (int i = 0; i < 110; ++i) {
            float3 p = ro + rd * tt;
            float d = sdf(p);
            minD = min(minD, d);
            if (d < 0.0006 * tt) { hit = true; break; }
            tt += d;
            if (tt > tmax) break;
        }
        if (hit) {
            float3 p = ro + rd * tt;
            col = shadeSurface(p, calcNormal(p), rd, tt);
        } else {
            col += lerp(c0, c2, 0.5) * exp(-minD * 40.0) * 0.07;                       // мягкий ореол у краёв
        }
    }
    // плёночный тон: ACES-подобное сжатие, чуть холодные тени
    col = col * (2.51 * col + 0.03) / (col * (2.43 * col + 0.59) + 0.14);
    col = lerp(col, col * float3(0.92, 0.97, 1.06), 0.35);
    if (light > 0.5) col = lerp(float3(0.96, 0.955, 0.95), col, 0.72) * 0.98 + bg * 0.02;
    return col;
}
