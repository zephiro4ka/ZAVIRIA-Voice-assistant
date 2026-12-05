#version 440
// Фон «Графит»: тёмный графит (светлая тема — молочный), мягкий фиолетовый ореол сверху и линия Ави —
// светящаяся волна белый → фиолетовый внизу. Петля 48 с; середина за текстом спокойная.
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float aspect;
    float light;
    float level;
    vec4 topColor;
    vec4 bottomColor;
    float style; // 0 графит и линия Ави, 10 капли на стекле
};

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

// петля 48 с: движение по кругу, без начала и конца
vec2 loopOfs(float a, float r) { return vec2(cos(a), sin(a)) * r; }

// ---- «Капли на стекле»
// ночной город в размытых огнях за стеклом; sharp 0 — сквозь запотевшее стекло, 1 — чётко сквозь каплю или чистую дорожку
vec3 bokeh(vec2 q, float a, float sharp) {
    vec3 c = vec3(0.0);
    for (int i = 0; i < 18; ++i) {
        float fi = float(i);
        vec2 ctr = vec2((hash(vec2(fi, 2.3)) - 0.5) * 2.3, hash(vec2(fi, 5.1)) * 1.15 - 0.05) + loopOfs(a * (hash(vec2(fi, 1.1)) > 0.5 ? 1.0 : -1.0) + fi, 0.025);
        float r = mix(0.07, 0.2, hash(vec2(fi, 7.7))) * mix(1.0, 0.55, sharp);
        float d = length(q - ctr);
        float k = hash(vec2(fi, 9.9));
        vec3 tint = k < 0.42 ? vec3(0.58, 0.44, 1.0) : k < 0.66 ? vec3(0.95, 0.5, 0.8) : k < 0.86 ? vec3(1.0, 0.68, 0.38) : vec3(0.5, 0.85, 1.0);
        float flick = 0.85 + 0.15 * sin(a * 6.0 * (1.0 + k) + fi * 3.0);
        float soft = exp(-d * d / (r * r) * 1.4) * 0.55;
        float disc = smoothstep(r, r * 0.9, d) * (0.55 + 0.45 * smoothstep(r * 0.4, r, d)); // круг боке с яркой кромкой
        c += tint * mix(soft, disc, sharp) * (0.4 + 0.6 * hash(vec2(fi, 3.3))) * flick;
    }
    return c;
}
// одна сетка капель: xy — точка внутри капли (−1…1), z — маска капли, w — маска чистой дорожки за стекающей
vec4 drops(vec2 q, float t, float cols, float seed, float density) {
    vec4 o = vec4(0.0);
    vec2 g = q * cols;
    vec2 id = floor(g), f = fract(g) - 0.5;
    float h = hash(id + seed);
    if (h < density) {
        vec2 pos = (vec2(hash(id + seed + 1.3), hash(id + seed + 2.9)) - 0.5) * 0.5;
        float r = mix(0.1, 0.3, pow(hash(id + seed + 4.1), 2.0));
        vec2 dv = (f - pos) / r;
        dv.y *= dv.y > 0.0 ? 0.85 : 1.12; // тяжелее книзу
        float l = length(dv);
        float m = smoothstep(1.0, 0.86, l);
        o = vec4(dv, m, 0.0);
    }
    // стекающие: виляют, оставляют чистую дорожку и бисер мелких капель
    float lane = floor(q.x * cols * 0.5);
    float hs = hash(vec2(lane, seed + 11.0));
    if (hs > 0.5) {
        float speed = 0.035 + 0.06 * hash(vec2(lane, seed + 12.0));
        float ph = t * speed + hs * 7.0;
        float stutter = fract(ph) + 0.06 * sin(ph * 25.0); // рывками, как настоящие
        float head = stutter * 1.5 - 0.25;
        float lx = (fract(q.x * cols * 0.5) - 0.5) - sin(q.y * 8.0 + hs * 20.0) * 0.1;
        float w = mix(0.12, 0.2, hash(vec2(lane, seed + 13.0)));
        vec2 dv = vec2(lx, (q.y - head) * cols * 0.5 * 0.8) / w;
        dv.y *= dv.y > 0.0 ? 0.8 : 1.3;
        float m = smoothstep(1.0, 0.85, length(dv));
        if (m > o.z) o.xyz = vec3(dv, m);
        float above = step(q.y, head) * smoothstep(head - 0.45, head - 0.02, q.y);
        float trail = smoothstep(0.07, 0.02, abs(lx)) * above;
        o.w = max(o.w, trail);
        // бисер в дорожке
        float by = fract(q.y * cols * 1.6 + hs * 3.0) - 0.5;
        float bead = smoothstep(0.045, 0.02, length(vec2(lx, by * 0.18))) * above * step(0.5, hash(vec2(lane, floor(q.y * cols * 1.6))));
        if (bead > o.z) o.xyz = vec3(vec2(lx / 0.05, by / 0.25), bead);
    }
    return o;
}

float wave(float x, float a, float ph, float amp) {
    return amp * (sin(x * 5.3 + a + ph) * 0.55 + sin(x * 9.1 - a * 2.0 + ph * 1.7) * 0.28 + sin(x * 2.2 + a * 3.0) * 0.4);
}

void main() {
    vec2 uv = qt_TexCoord0;
    float a = time * 6.2831853 / 48.0;
    vec2 p = vec2((uv.x - 0.5) * aspect, uv.y);
    float r = length((uv - vec2(0.5, 0.38)) * vec2(aspect * 0.9, 1.4));
    vec3 col = mix(bottomColor.rgb, topColor.rgb, smoothstep(0.0, 1.1, r));

    vec3 vio = vec3(0.549, 0.424, 1.0);
    vec3 vioHi = vec3(0.647, 0.545, 1.0);
    float l = light > 0.5 ? 0.45 : 1.0;

    // ореол сверху по центру
    float h = length((uv - vec2(0.5, -0.06)) * vec2(aspect * 0.55, 2.2));
    col += vio * exp(-h * h * 2.2) * 0.16 * l;

    int st = int(style + 0.5);
    if (st == 0) {
        // линия Ави: три нити, ярче в середине, гаснут к краям
        float env = smoothstep(0.0, 0.35, uv.x) * smoothstep(1.0, 0.65, uv.x);
        float amp = 0.045 + 0.03 * level;
        vec3 glow = vec3(0.0);
        for (int i = 0; i < 3; ++i) {
            float fi = float(i);
            float y = 0.78 + fi * 0.018 + wave(p.x, a, fi * 1.9, amp) * env;
            float d = abs(uv.y - y);
            float core = exp(-d * d / (0.0000045 + fi * 0.000002));
            float halo = exp(-d * d / 0.0011) * 0.22;
            vec3 c = mix(vioHi, vec3(1.0), smoothstep(0.25, 0.5, uv.x) * smoothstep(0.75, 0.5, uv.x));
            glow += c * (core * (0.55 - fi * 0.14) + halo * (1.0 - fi * 0.3)) * env;
        }
        col += glow * 0.42 * l;
    } else if (st == 10) {
        // капли на стекле: стекло запотело, огни города расплылись; капли — маленькие линзы, стекающие оставляют чистый след
        vec2 q = vec2(p.x, uv.y);
        vec4 d1 = drops(q, time, 8.0, 0.0, 0.32);
        vec4 d2 = drops(q * 1.9 + vec2(3.1, 1.7), time * 1.15, 8.0, 5.0, 0.3);
        vec4 d = d1.z >= d2.z ? d1 : d2;
        float clearPath = max(d1.w, d2.w);
        float mist = step(0.97, hash(floor(q * 320.0))); // мелкая роса
        float breath = 0.9 + 0.1 * sin(a * 2.0);
        vec3 fog = bokeh(q, a, 0.0) * 0.7 * breath + vec3(0.055, 0.05, 0.075) + vec3(0.012) * (hash(q * 700.0) - 0.5);
        vec3 clear = bokeh(q, a, 0.85) * 1.05 + vec3(0.025, 0.022, 0.035);
        vec3 lens = bokeh(q - d.xy * 0.16 * vec2(1.0, -1.0) + vec2(0.0, 0.03), a, 0.12) * 1.45 + vec3(0.085, 0.078, 0.115); // перевёрнутая картинка: капля светлее тумана
        vec3 glass = mix(fog, clear, clearPath * 0.85);
        glass += vec3(0.6, 0.55, 0.8) * mist * 0.012;
        float l2 = dot(d.xy, d.xy);
        glass = mix(glass, lens, d.z);
        glass *= 1.0 - d.z * 0.3 * smoothstep(0.6, 1.0, l2) * smoothstep(-0.2, 0.9, d.y); // тёмная кромка снизу
        glass += vec3(1.0, 0.97, 1.0) * exp(-dot(d.xy - vec2(-0.32, -0.42), d.xy - vec2(-0.32, -0.42)) * 28.0) * d.z * 0.55; // блик
        glass += vec3(0.7, 0.6, 1.0) * smoothstep(0.75, 1.0, l2) * smoothstep(0.2, -0.6, d.y) * d.z * 0.12; // светлый край сверху
        col = mix(col, col * 0.2 + glass, l);
    }

    // виньетка и зерно против полос
    col *= mix(1.0, 0.82, smoothstep(0.55, 1.25, length((uv - 0.5) * vec2(aspect * 0.7, 1.0))) * (1.0 - light * 0.7));
    col += (hash(uv * 911.0 + fract(time)) - 0.5) / 255.0;
    fragColor = vec4(col, 1.0) * qt_Opacity;
}
