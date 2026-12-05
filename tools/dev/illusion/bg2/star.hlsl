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
