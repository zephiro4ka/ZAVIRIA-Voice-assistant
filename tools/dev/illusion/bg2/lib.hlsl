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
