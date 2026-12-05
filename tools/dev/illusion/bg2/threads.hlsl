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
