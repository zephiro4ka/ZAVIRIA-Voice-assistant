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
    float2 q = (p - BASE) / SC;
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
