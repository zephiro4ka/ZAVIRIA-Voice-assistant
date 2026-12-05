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
