// Прототип Sakura Scene Engine (docs/sakura-engine.md, этап 1): настоящее 3D.
// Дерево — колонизация пространства; ствол/ветви — трубки; цветки — сетки из 5 лепестков инстансами;
// луна сзади (контровой свет), карта теней, HDR + MSAA 4x, bloom, ACES. Рендерит кадр в BMP и пишет замеры.
// Запуск: sakura-proto.exe out.bmp [t] [flowersK]
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <DirectXMath.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
#pragma comment(lib, "d3d11")
#pragma comment(lib, "d3dcompiler")
using namespace DirectX;

struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static V3 operator*(V3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static float Len(V3 a) { return std::sqrt(Dot(a, a)); }
static V3 Norm(V3 a) { float l = Len(a); return l > 1e-8f ? a * (1.0f / l) : V3{ 0, 1, 0 }; }

// ------------------------------------------------------------------ генерация дерева
struct Node { V3 p; int parent; V3 grow; int growN; float r; int kids; };
struct Tree { std::vector<Node> nodes; std::vector<V3> attractors; };

static const V3 kCrownC{ 0.0f, 6.6f, 0.0f };
static const V3 kCrownR{ 9.0f, 3.4f, 7.8f };

static bool InCrown(V3 p) {
    V3 d{ (p.x - kCrownC.x) / kCrownR.x, (p.y - kCrownC.y) / kCrownR.y, (p.z - kCrownC.z) / kCrownR.z };
    const float r2 = p.x * p.x + p.z * p.z;
    return Dot(d, d) < 1.0f && p.y > 4.4f - 0.028f * r2;      // зонтик: края кроны опускаются
}

static Tree GrowTree(unsigned seed) {
    Tree t;
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> U(-1, 1);
    std::normal_distribution<float> G(0, 1);
    // аттракторы комьями: кластеры цветущих масс, как у настоящей кроны
    std::vector<V3> clumps;
    while (clumps.size() < 150) { V3 c{ U(rng) * kCrownR.x, kCrownC.y + U(rng) * kCrownR.y, U(rng) * kCrownR.z }; if (InCrown(c)) clumps.push_back(c); }
    while (t.attractors.size() < 24000) {
        const V3& c = clumps[rng() % clumps.size()];
        V3 p = c + V3{ G(rng), G(rng) * 0.7f, G(rng) } * 0.85f;
        if (InCrown(p)) t.attractors.push_back(p);
    }
    // ствол: изогнутый, с наклоном, до развилки ~3,4 м
    // ствол: короткий, с наклоном, до развилки ~2,4 м; от развилки — 5 главных ветвей-скелета
    auto trunk = [](float s) { return V3{ 0.45f * std::sin(s * 1.9f) * s + 0.12f * std::sin(s * 7.0f) * s, s * 2.75f - 0.35f, -0.2f * s * s + 0.08f * std::cos(s * 6.0f) * s }; };
    for (int i = 0; i <= 14; ++i) t.nodes.push_back({ trunk(i / 14.0f), i - 1, {}, 0, 0, 0 });
    const float limbs[5][3] = { { -0.9f, 0.55f, 0.2f }, { 0.85f, 0.6f, -0.1f }, { 0.1f, 0.75f, 0.7f }, { -0.2f, 0.7f, -0.75f }, { 0.4f, 0.95f, 0.15f } };
    for (int l = 0; l < 5; ++l) {
        V3 d = Norm(V3{ limbs[l][0], limbs[l][1], limbs[l][2] });
        int prev = 14 - (l % 2);
        V3 p = t.nodes[prev].p;
        const int steps = 14 + (int)(rng() % 6);
        for (int k = 0; k < steps; ++k) {
            d = Norm(d + V3{ U(rng), U(rng) * 0.5f, U(rng) } * 0.12f + V3{ 0, 0.04f, 0 });
            p = p + d * 0.19f;
            t.nodes.push_back({ p, prev, {}, 0, 0, 0 }); prev = (int)t.nodes.size() - 1;
        }
    }
    // колонизация пространства
    const float di = 2.2f, dk = 0.26f, D = 0.13f, cell = di;
    std::vector<char> alive(t.attractors.size(), 1);
    auto key = [&](V3 p) { long long x = (long long)std::floor(p.x / cell) + 512, y = (long long)std::floor(p.y / cell) + 512, z = (long long)std::floor(p.z / cell) + 512; return (x << 40) | (y << 20) | z; };
    std::unordered_map<long long, std::vector<int>> grid;
    for (int i = 0; i < (int)t.nodes.size(); ++i) grid[key(t.nodes[i].p)].push_back(i);
    for (int iter = 0; iter < 400; ++iter) {
        for (auto& n : t.nodes) { n.grow = { 0, 0, 0 }; n.growN = 0; }
        int active = 0;
        for (size_t a = 0; a < t.attractors.size(); ++a) {
            if (!alive[a]) continue;
            const V3 p = t.attractors[a];
            int best = -1; float bd = di;
            const long long bx = (long long)std::floor(p.x / cell), by = (long long)std::floor(p.y / cell), bz = (long long)std::floor(p.z / cell);
            for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (int dz = -1; dz <= 1; ++dz) {
                auto it = grid.find(((bx + dx + 512) << 40) | ((by + dy + 512) << 20) | (bz + dz + 512));
                if (it == grid.end()) continue;
                for (int ni : it->second) { const float d = Len(t.nodes[ni].p - p); if (d < bd) { bd = d; best = ni; } }
            }
            if (best < 0) continue;
            if (bd < dk) { alive[a] = 0; continue; }
            ++active;
            t.nodes[best].grow = t.nodes[best].grow + Norm(p - t.nodes[best].p);
            t.nodes[best].growN++;
        }
        if (!active) break;
        const size_t count = t.nodes.size();
        int added = 0;
        for (size_t i = 0; i < count; ++i) {
            if (!t.nodes[i].growN) continue;
            V3 dir = Norm(t.nodes[i].grow);
            dir = Norm(dir + V3{ 0, 0.12f, 0 } + V3{ U(rng), U(rng), U(rng) } * 0.18f);   // тяга к свету + неровность
            Node n{ t.nodes[i].p + dir * D, (int)i, {}, 0, 0, 0 };
            t.nodes.push_back(n); grid[key(n.p)].push_back((int)t.nodes.size() - 1); ++added;
        }
        if (!added) break;
    }
    // сглаживание изгибов (2 прохода)
    for (auto& n : t.nodes) n.kids = 0;
    for (auto& n : t.nodes) if (n.parent >= 0) t.nodes[n.parent].kids++;
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<V3> np(t.nodes.size());
        std::vector<V3> childSum(t.nodes.size(), V3{ 0, 0, 0 }); std::vector<int> cn(t.nodes.size(), 0);
        for (size_t i = 0; i < t.nodes.size(); ++i) if (t.nodes[i].parent >= 0) { childSum[t.nodes[i].parent] = childSum[t.nodes[i].parent] + t.nodes[i].p; cn[t.nodes[i].parent]++; }
        for (size_t i = 0; i < t.nodes.size(); ++i) {
            const Node& n = t.nodes[i];
            if (n.parent < 0 || cn[i] != 1 || i < 15) { np[i] = n.p; continue; }
            np[i] = n.p * 0.5f + (t.nodes[n.parent].p + childSum[i] * (1.0f / cn[i])) * 0.25f;
        }
        for (size_t i = 0; i < t.nodes.size(); ++i) t.nodes[i].p = np[i];
    }
    // толщина: правило да Винчи, r^2.5 = сумма детей
    const float r0 = 0.0092f;
    std::vector<float> acc(t.nodes.size(), 0.0f);
    for (int i = (int)t.nodes.size() - 1; i >= 0; --i) {
        float r = t.nodes[i].kids == 0 ? r0 : std::pow(acc[i], 1.0f / 2.3f);
        t.nodes[i].r = r;
        if (t.nodes[i].parent >= 0) acc[t.nodes[i].parent] += std::pow(r, 2.3f);
    }
    for (int i = 0; i < 15; ++i) t.nodes[i].r *= 1.15f + 1.4f * std::exp(-(t.nodes[i].p.y + 0.35f) * 1.6f); // корневой наплыв
    return t;
}

// ------------------------------------------------------------------ сетки
struct BarkV { float p[3], n[3], axis[3], uv[2]; };
struct FlowerV { float p[3], n[3], uv[2]; };
struct FlowerI { float pos[3], scale, q[4], col[3], ao; };
struct GroundV { float p[3], n[3]; };

static void Tube(std::vector<BarkV>& v, std::vector<unsigned>& idx, V3 a, V3 b, float ra, float rb, float vStart) {
    V3 ax = Norm(b - a);
    a = a - ax * (ra * 0.6f);
    const V3 ref = std::fabs(ax.y) < 0.9f ? V3{ 0, 1, 0 } : V3{ 1, 0, 0 };
    const V3 t1 = Norm(Cross(ax, ref)), t2 = Cross(ax, t1);
    const int sides = ra > 0.12f ? 20 : ra > 0.04f ? 10 : 5;
    const unsigned base = (unsigned)v.size();
    const float len = Len(b - a);
    for (int ring = 0; ring < 2; ++ring) {
        const V3 c = ring ? b : a; const float r = ring ? rb : ra;
        for (int s = 0; s <= sides; ++s) {
            const float ang = s * 6.2831853f / sides;
            const V3 n = t1 * std::cos(ang) + t2 * std::sin(ang);
            const V3 p = c + n * r;
            v.push_back({ { p.x, p.y, p.z }, { n.x, n.y, n.z }, { ax.x, ax.y, ax.z }, { (float)s / sides, vStart + (ring ? len : 0.0f) } });
        }
    }
    for (int s = 0; s < sides; ++s) {
        const unsigned i0 = base + s, i1 = i0 + 1, j0 = base + sides + 1 + s, j1 = j0 + 1;
        idx.insert(idx.end(), { i0, j0, i1, i1, j0, j1 });
    }
}

static void FlowerMesh(std::vector<FlowerV>& v, std::vector<unsigned>& idx) {
    // 5 лепестков с выемкой на кончике, чашечкой; сетка 4×3 на лепесток
    const int nu = 3, nv = 2;
    for (int k = 0; k < 5; ++k) {
        const float a0 = k * 6.2831853f / 5.0f;
        const unsigned base = (unsigned)v.size();
        for (int i = 0; i <= nu; ++i) for (int j = 0; j <= nv; ++j) {
            const float u = i / (float)nu, s = j / (float)nv * 2.0f - 1.0f;
            const float width = 0.46f * std::pow(std::sin(3.14159f * std::pow(u, 0.75f) * 0.92f + 0.1f), 0.8f);
            float len = 0.12f + 0.88f * u;
            len -= 0.10f * std::exp(-s * s * 18.0f) * u * u;      // выемка
            const float x = len, y = s * width * (0.3f + 0.7f * u), z = 0.12f * u * u + 0.04f * s * s * u + 0.03f * std::sin(u * 9.0f) * u; // почти плоский, край волнистый
            const float c = std::cos(a0), sn = std::sin(a0);
            V3 p{ x * c - y * sn, z, x * sn + y * c };
            V3 n = Norm(V3{ -0.44f * u * c, 1.0f, -0.44f * u * sn });
            v.push_back({ { p.x, p.y, p.z }, { n.x, n.y, n.z }, { u, s } });
        }
        for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
            const unsigned a = base + i * (nv + 1) + j, b = a + 1, c2 = a + nv + 1, d = c2 + 1;
            idx.insert(idx.end(), { a, c2, b, b, c2, d });
        }
    }
}

static void Quat(V3 from, V3 to, float twist, float q[4]) {
    // поворот (0,1,0) → to, потом вокруг to на twist
    V3 axis = Cross(from, to); float d = Dot(from, to);
    float w = 1.0f + d; V3 xyz = axis;
    if (w < 1e-4f) { xyz = { 1, 0, 0 }; w = 0; }
    float l = std::sqrt(w * w + Dot(xyz, xyz));
    float q1[4] = { xyz.x / l, xyz.y / l, xyz.z / l, w / l };
    float s = std::sin(twist * 0.5f), c = std::cos(twist * 0.5f);
    float q2[4] = { to.x * s, to.y * s, to.z * s, c };
    // q = q2 * q1
    q[0] = q2[3] * q1[0] + q2[0] * q1[3] + q2[1] * q1[2] - q2[2] * q1[1];
    q[1] = q2[3] * q1[1] - q2[0] * q1[2] + q2[1] * q1[3] + q2[2] * q1[0];
    q[2] = q2[3] * q1[2] + q2[0] * q1[1] - q2[1] * q1[0] + q2[2] * q1[3];
    q[3] = q2[3] * q1[3] - q2[0] * q1[0] - q2[1] * q1[1] - q2[2] * q1[2];
}

static float Hash2(int x, int z) { unsigned h = (unsigned)x * 374761393u + (unsigned)z * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return ((h ^ (h >> 16)) & 0xffffff) / 16777215.0f; }
static float VNoise(float x, float z) {
    const int xi = (int)std::floor(x), zi = (int)std::floor(z); float fx = x - xi, fz = z - zi;
    fx = fx * fx * (3 - 2 * fx); fz = fz * fz * (3 - 2 * fz);
    const float a = Hash2(xi, zi), b = Hash2(xi + 1, zi), c = Hash2(xi, zi + 1), d = Hash2(xi + 1, zi + 1);
    return a + (b - a) * fx + (c - a) * fz + (a - b - c + d) * fx * fz;
}
static float Fbm(float x, float z) { float s = 0, a = 0.5f; for (int i = 0; i < 5; ++i) { s += a * VNoise(x, z); x = x * 2.03f + 17.0f; z = z * 2.03f + 5.0f; a *= 0.5f; } return s; }
static float Smooth(float a, float b, float x) { float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
static float HillRaw(float x, float z) {
    const float dx = x < 0 ? x / 30.0f : x / 17.0f, dz = z > 0 ? z / 12.0f : z / 22.0f;     // пологий склон влево, круче вправо и к камере
    float h = 3.6f * std::exp(-(dx * dx + dz * dz)) - 3.6f;
    const float dist = std::sqrt(x * x + z * z);
    h += (Fbm(x * 0.045f, z * 0.045f) - 0.5f) * 2.6f * Smooth(4.0f, 30.0f, dist);            // неровности поодаль
    h += (Fbm(x * 0.35f + 9.0f, z * 0.35f) - 0.5f) * 0.18f;                                  // мелкий рельеф
    const float ridge = Smooth(35.0f, 90.0f, -z);                                               // гряды дальних холмов
    h += ridge * (4.0f + 14.0f * Fbm(x * 0.011f + 3.0f, z * 0.018f)) + Smooth(120.0f, 220.0f, -z) * 10.0f * Fbm(x * 0.006f, 7.0f);
    h += 0.45f * std::exp(-(x * x + z * z) / 2.2f);                                           // бугор у комля
    return h;
}
static float HillY(float x, float z) { static const float h0 = HillRaw(0, 0); return HillRaw(x, z) - h0; }

// ------------------------------------------------------------------ шейдеры
static const char* kCommon = R"(
cbuffer Frame : register(b0) {
    float4x4 viewProj; float4x4 lightViewProj;
    float3 camPos; float time;
    float3 lightDir; float pad0;   // к луне
    float3 wind; float pad1;
};
Texture2D<float> shadowTex : register(t0);
SamplerComparisonState shadowSmp : register(s0);
float Shadow(float3 wp) {
    float4 lp = mul(float4(wp, 1), lightViewProj);
    float2 uv = lp.xy * float2(0.5, -0.5) + 0.5;
    float z = lp.z - 0.0015;
    float s = 0; float k = 1.0 / 2048.0;
    [unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x) s += shadowTex.SampleCmpLevelZero(shadowSmp, uv + float2(x, y) * k * 1.5, z);
    return s / 9.0;
}
float3 Sway(float3 p) {
    float h = saturate((p.y - 2.5) / 9.0);
    float w = sin(time * 1.1 + p.x * 0.35 + p.z * 0.2) * 0.6 + sin(time * 2.3 + p.x * 1.3) * 0.25;
    return p + wind * w * h * h * 0.35;
}
float hash13(float3 p) { p = frac(p * 0.1031); p += dot(p, p.zyx + 31.32); return frac((p.x + p.y) * p.z); }
float vnoise(float3 p) { float3 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(hash13(i), hash13(i + float3(1,0,0)), f.x), lerp(hash13(i + float3(0,1,0)), hash13(i + float3(1,1,0)), f.x), f.y),
                lerp(lerp(hash13(i + float3(0,0,1)), hash13(i + float3(1,0,1)), f.x), lerp(hash13(i + float3(0,1,1)), hash13(i + float3(1,1,1)), f.x), f.y), f.z); }
static const float3 kMoon = float3(0.80, 0.82, 1.0) * 2.0;
float3 SkyAmb(float3 n) { return lerp(float3(0.10, 0.10, 0.25), float3(0.30, 0.30, 0.62), saturate(n.y * 0.5 + 0.5)); }
)";

static const char* kBark = R"(
struct VI { float3 p : POSITION; float3 n : NORMAL; float3 ax : AXIS; float2 uv : TEXCOORD0; };
struct VO { float4 pos : SV_Position; float3 wp : WP; float3 n : NORMAL; float3 ax : AXIS; float2 uv : TEXCOORD0; };
VO vs(VI i) { VO o; float3 p = Sway(i.p); o.wp = p; o.pos = mul(float4(p, 1), viewProj); o.n = i.n; o.ax = i.ax; o.uv = i.uv; return o; }
float4 vsShadow(VI i) : SV_Position { return mul(float4(Sway(i.p), 1), lightViewProj); }
float4 ps(VO i) : SV_Target {
    float3 n = normalize(i.n);
    float3 ax = normalize(i.ax);
    float along = dot(i.wp, ax);
    float2 bp = float2(i.uv.x * 6.2831853 * 3.0, along);                                  // развёртка коры
    float cracks = vnoise(float3(bp.x * 4.0, bp.y * 1.3, 0.0)) * 0.6 + vnoise(float3(bp.x * 11.0, bp.y * 3.5, 1.0)) * 0.4;
    float groove = smoothstep(0.42, 0.18, cracks);
    float lent = smoothstep(0.78, 0.9, vnoise(float3(bp.x * 2.2, bp.y * 26.0, 2.0))) * smoothstep(0.3, 0.6, vnoise(float3(bp.x * 9.0, bp.y * 3.0, 3.0)));   // поперечные чечевички, как у вишни
    float3 bump = (vnoise(float3(bp.x * 11.0 + 0.3, bp.y * 3.5, 1.0)) - cracks) * cross(ax, n) * 2.5 + ax * (lent * 0.4);
    n = normalize(n + bump * 0.35 - n * groove * 0.2);
    float blot = vnoise(i.wp * 3.0) * 0.6 + vnoise(i.wp * 13.0) * 0.4;
    float3 albedo = lerp(float3(0.13, 0.08, 0.09), float3(0.32, 0.23, 0.25), blot);
    albedo = lerp(albedo, float3(0.42, 0.36, 0.38), lent * 0.6);
    albedo *= 1.0 - 0.65 * groove;
    float moss = smoothstep(0.55, 0.75, vnoise(i.wp * 4.0)) * smoothstep(1.4, 0.0, i.wp.y) * saturate(n.y * 0.5 + 0.7);   // мох и лишайник у комля
    albedo = lerp(albedo, float3(0.10, 0.16, 0.16), moss * 0.8);
    float sh = Shadow(i.wp);
    float ndl = saturate(dot(n, lightDir));
    float3 V = normalize(camPos - i.wp);
    float rim = pow(1.0 - saturate(dot(n, V)), 3.0) * saturate(dot(-V, lightDir) * 0.5 + 0.5);
    float3 pinkBounce = float3(1.0, 0.45, 0.7) * 0.25 * saturate(-n.y * 0.6 + 0.4) * saturate((i.wp.y - 2.0) / 4.0); // отсвет кроны снизу
    float3 c = albedo * (SkyAmb(n) * 0.9 + kMoon * ndl * sh * 0.8 + pinkBounce) + kMoon * rim * 0.35 * sh * float3(0.9, 0.8, 1.0) * (1.0 - groove * 0.7);
    return float4(c, 1);
}
)";

static const char* kFlower = R"(
struct VI { float3 p : POSITION; float3 n : NORMAL; float2 uv : TEXCOORD0;
            float3 ip : IPOS; float isc : ISCALE; float4 iq : IROT; float3 icol : ICOL; float iao : IAO; };
struct VO { float4 pos : SV_Position; float3 wp : WP; float3 n : NORMAL; float2 uv : TEXCOORD0; float3 col : COLOR; float ao : AO; };
float3 qrot(float4 q, float3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
float3 Place(VI i, out float3 n) {
    n = qrot(i.iq, i.n);
    float3 p = Sway(i.ip) + qrot(i.iq, i.p * i.isc);
    if (i.iao > 1.5) p += wind * (i.p.y * i.isc + 0.04) * 0.35 * sin(time * 1.6 + i.ip.x * 0.7 + i.ip.z * 0.4);   // поле колышется
    return p;
}
VO vs(VI i) { VO o; float3 n; float3 p = Place(i, n); o.wp = p; o.pos = mul(float4(p, 1), viewProj); o.n = n; o.uv = i.uv; o.col = i.icol; o.ao = i.iao; return o; }
float4 vsShadow(VI i) : SV_Position { float3 n; return mul(float4(Place(i, n), 1), lightViewProj); }
float3 Body(VO i, float3 n, float u, float s) {
    float3 V = normalize(camPos - i.wp);
    float sh = Shadow(i.wp);
    float dist = length(i.wp - camPos);
    float fog = saturate((dist - 30.0) / 200.0) * 0.85;
    if (i.ao > 2.5) {   // трава: тёмная сине-зелёная, светлее к кончику, контровой свет по краю
        float3 alb = lerp(float3(0.015, 0.035, 0.06), float3(0.05, 0.11, 0.17), u) * i.col;
        float rim = pow(saturate(dot(-V, lightDir)), 3.0) * u;
        float3 c = alb * (SkyAmb(n) * 0.8 + kMoon * saturate(dot(n, lightDir) * 0.5 + 0.5) * 0.4) + float3(0.25, 0.4, 0.9) * rim * 0.25;
        c *= lerp(0.45, 1.0, sh);
        return lerp(c, float3(0.10, 0.12, 0.32), fog);
    }
    if (i.ao > 1.5) {   // незабудка: белый глазок, голубые лепестки, тёмнее к краю, светится изнутри
        float3 petal = lerp(float3(0.28, 0.52, 1.0), float3(0.08, 0.20, 0.80), smoothstep(0.2, 1.0, u)) * i.col;
        petal = lerp(float3(0.80, 0.90, 1.0), petal, smoothstep(0.07, 0.17, u));
        if (u < 0.07) petal = float3(1.0, 0.85, 0.45);
        float trans = pow(saturate(dot(-V, lightDir)), 2.0) * 0.6 + 0.2;
        float3 c = petal * (SkyAmb(n) * 0.5 + kMoon * (saturate(dot(n, lightDir) * 0.5 + 0.5) * 0.22 + trans * 0.22)) + petal * 0.30;
        c *= lerp(0.38, 1.0, sh) * (0.8 + 0.4 * vnoise(i.wp * 0.6));                   // тень кроны и пятна света
        c += float3(0.45, 0.75, 1.0) * saturate(i.col.x - 1.3) * 2.2 * exp(-u * u * 3.0);   // редкие сияющие цветки
        return lerp(c, float3(0.12, 0.15, 0.40), fog);
    }
    bool loose = i.ao > 1.0;                                                             // опавший лепесток
    float ao = loose ? 1.0 : i.ao;
    float3 base = i.col;
    base = lerp(base * float3(0.96, 0.55, 0.70), base, smoothstep(0.04, 0.35, u));         // красноватая серединка
    base = lerp(base, float3(1.0, 0.95, 0.97), smoothstep(0.55, 1.0, u) * 0.45);         // края почти белые
    base *= 0.94 + 0.06 * cos(s * 26.0 + u * 3.0);                                      // тонкие прожилки
    float wrap = saturate((dot(n, lightDir) + 0.5) / 1.5);
    float trans = pow(saturate(dot(-V, lightDir)), 2.0) * 1.1 + 0.25;                    // свет сквозь тонкий лепесток (контровой)
    float3 c = base * (SkyAmb(n) * float3(1.2, 0.9, 1.1) * ao + kMoon * (wrap * 0.32 + trans * 0.55) * sh * lerp(0.35, 1.0, ao));
    c += base * float3(0.20, 0.07, 0.14) * (0.5 + 0.5 * ao);                            // крона светится изнутри розовым
    c += base * float3(0.95, 0.38, 0.68) * pow(ao, 4.0) * 0.42 * (0.6 + 0.4 * trans);    // внешние цветки сияют — ореол кроны
    if (!loose && u < 0.34) {                                                            // тычинки: тонкие нити, на концах пыльники
        float fil = smoothstep(0.16, 0.0, abs(frac(s * 2.5 + u * 0.6) - 0.5)) * step(0.06, u);
        float anther = exp(-pow((u - 0.30) / 0.035, 2.0)) * smoothstep(0.35, 0.0, abs(frac(s * 2.5 + u * 0.6) - 0.5));
        float3 filC = float3(1.0, 0.85, 0.9) * (0.25 + 0.75 * sh) * 0.9;
        c = lerp(c, filC, fil * 0.55 * (1.0 - smoothstep(0.26, 0.33, u)));
        c = lerp(c, float3(1.0, 0.82, 0.45) * (0.35 + 0.8 * sh), saturate(anther * 1.2));
    }
    return c;
}
float4 ps(VO i, bool front : SV_IsFrontFace) : SV_Target { return float4(Body(i, normalize(i.n) * (front ? 1 : -1), i.uv.x, i.uv.y), 1); }
// квадрат-«импостор»: цветок/лепесток в 2–3 пикселя — форма считается здесь, край сглаживает alpha-to-coverage
float4 psQuad(VO i, bool front : SV_IsFrontFace) : SV_Target {
    float2 q = i.uv; float r = length(q), th = atan2(q.y, q.x);
    float3 n = normalize(i.n) * (front ? 1 : -1);
    float a, u, s;
    if (i.ao > 1.0 && i.ao < 1.5) { float e = length(q * float2(1.0, 1.75)); a = smoothstep(1.0, 0.78, e); u = q.x * 0.5 + 0.5; s = q.y * 1.75; }
    else {
        float k = frac(th / 1.2566371 + 0.5) - 0.5;
        float R = 1.0 - 1.1 * k * k;
        if (i.ao < 1.0) R -= 0.16 * exp(-k * k * 160.0);
        a = smoothstep(R, R - 0.16, r);
        u = saturate(r / max(R, 0.2)); s = k * 2.6;
    }
    if (a < 0.02) discard;
    return float4(Body(i, n, u, s), a);
}
)";

static const char* kGround = R"(
struct VI { float3 p : POSITION; float3 n : NORMAL; };
struct VO { float4 pos : SV_Position; float3 wp : WP; float3 n : NORMAL; };
VO vs(VI i) { VO o; o.wp = i.p; o.pos = mul(float4(i.p, 1), viewProj); o.n = i.n; return o; }
float4 vsShadow(VI i) : SV_Position { return mul(float4(i.p, 1), lightViewProj); }
float4 ps(VO i) : SV_Target {
    float3 n = normalize(i.n);
    float sh = Shadow(i.wp);
    float g = vnoise(i.wp * 2.5) * 0.6 + vnoise(i.wp * 9.0) * 0.4;
    float3 albedo = lerp(float3(0.03, 0.05, 0.16), float3(0.08, 0.14, 0.38), g);
    float sp = step(0.82, vnoise(i.wp * 26.0));                                          // огоньки цветов (место под поле, этап 2)
    float3 c = albedo * 0.6 * (SkyAmb(n) + kMoon * saturate(dot(n, lightDir)) * sh * 0.5) + float3(0.25, 0.5, 1.0) * sp * 0.35 * saturate((length(i.wp - camPos) - 30.0) / 30.0);
    float dist = length(i.wp - camPos);
    c += float3(0.30, 0.50, 1.0) * step(0.86, vnoise(i.wp * 3.0)) * 0.25 * saturate((dist - 40.0) / 60.0);
    c = lerp(c, float3(0.11, 0.12, 0.33), saturate((dist - 45.0) / 260.0) * 0.85);             // атмосферная перспектива
    return float4(c, 1);
}
)";

static const char* kSky = R"(
float4 vs(uint id : SV_VertexID) : SV_Position { float2 p = float2((id << 1) & 2, id & 2); return float4(p * float2(2, -2) + float2(-1, 1), 1, 1); }
cbuffer S : register(b1) { float2 res; float2 pad; };
float4 ps(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / res;
    float t = uv.y;
    float3 c = lerp(float3(0.004, 0.005, 0.03), float3(0.13, 0.15, 0.52), pow(t, 2.6));
    c += float3(0.30, 0.12, 0.45) * 0.25 * exp(-pow((uv.x - 0.55) * 2.0, 2) - pow((uv.y - 0.35) * 2.5, 2));
    float2 cp = float2(uv.x * 2.2 + uv.y * 0.9, uv.y * 7.0 - uv.x * 0.6);
    float cl = vnoise(float3(cp * 2.0, 1.0)) * 0.55 + vnoise(float3(cp * 5.3, 2.0)) * 0.3 + vnoise(float3(cp * 13.0, 3.0)) * 0.15;
    float cloud = smoothstep(0.52, 0.85, cl) * smoothstep(0.15, 0.55, t) * smoothstep(0.95, 0.6, t);
    c = lerp(c, float3(0.20, 0.20, 0.50), cloud * 0.55);
    c += float3(0.40, 0.42, 0.85) * pow(cloud, 2.0) * 0.12;
    float band = exp(-pow((uv.y - 0.22 - (uv.x - 0.5) * 0.35) / 0.05, 2.0)) * (0.6 + 0.4 * vnoise(float3(uv * 30.0, 4.0)));   // светлая полоса
    c += float3(0.35, 0.30, 0.70) * band * 0.08 * (1.0 - cloud);
    [unroll] for (int L = 0; L < 2; ++L) {
        float sc = L ? 2.0 : 5.0;
        float2 g = pos.xy / sc; float h = hash13(float3(floor(g), 3.0 + L));
        float2 f = frac(g) - 0.5 - (float2(hash13(float3(floor(g), 7.0)), hash13(float3(floor(g), 8.0))) - 0.5) * 0.6;
        float bright = (L ? 0.35 : 1.0 * pow(hash13(float3(floor(g), 9.0)), 3.0) + 0.2) * 0.7;
        c += step(L ? 0.996 : 0.993, h) * exp(-dot(f, f) * (L ? 40.0 : 14.0)) * (1.0 - t * 0.7) * bright * (1.0 - cloud) * float3(0.9, 0.92, 1.0);
    }
    return float4(c, 1);
}
)";

static const char* kPost = R"(
Texture2D<float4> hdr : register(t0); Texture2D<float4> bloomT : register(t1); SamplerState ls : register(s1);
cbuffer P : register(b2) { float2 texel; float2 dir; float thr; float3 pp; };
float4 vs(uint id : SV_VertexID, out float2 uv : TEXCOORD0) : SV_Position { float2 p = float2((id << 1) & 2, id & 2); uv = p; return float4(p * float2(2, -2) + float2(-1, 1), 0, 1); }
float4 bright(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float3 c = 0; [unroll] for (int y = 0; y < 2; ++y) [unroll] for (int x = 0; x < 2; ++x) c += hdr.Sample(ls, uv + (float2(x, y) - 0.5) * texel).rgb;
    c *= 0.25; float l = max(c.r, max(c.g, c.b)); return float4(c * saturate((l - thr) / max(l, 1e-3)), 1); }
float4 blur(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    static const float w[5] = { 0.227, 0.194, 0.121, 0.054, 0.016 };
    float3 c = hdr.Sample(ls, uv).rgb * w[0];
    [unroll] for (int i = 1; i < 5; ++i) { c += hdr.Sample(ls, uv + dir * texel * i * 1.6).rgb * w[i]; c += hdr.Sample(ls, uv - dir * texel * i * 1.6).rgb * w[i]; }
    return float4(c, 1); }
float3 aces(float3 c) { return saturate(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14)); }
float4 tone(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float3 c = hdr.Sample(ls, uv).rgb + bloomT.Sample(ls, uv).rgb * 1.0;
    c = aces(c * 1.05);
    float2 d = uv - 0.5; c *= 1.0 - 0.25 * dot(d, d) * 2.0;
    return float4(pow(c, 1.0 / 2.2), 1); }
)";

// ------------------------------------------------------------------ D3D
static ID3D11Device* dev; static ID3D11DeviceContext* ctx;
static ID3DBlob* Compile(const std::string& src, const char* entry, const char* prof) {
    ID3DBlob *b = nullptr, *e = nullptr;
    if (FAILED(D3DCompile(src.data(), src.size(), nullptr, nullptr, nullptr, entry, prof, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &b, &e))) {
        printf("shader %s: %s\n", entry, e ? (const char*)e->GetBufferPointer() : "?"); exit(1);
    }
    return b;
}
template <class T> static ID3D11Buffer* Buf(const std::vector<T>& v, UINT bind) {
    D3D11_BUFFER_DESC d{ (UINT)(v.size() * sizeof(T)), D3D11_USAGE_IMMUTABLE, bind, 0, 0, 0 };
    D3D11_SUBRESOURCE_DATA s{ v.data() }; ID3D11Buffer* b; dev->CreateBuffer(&d, &s, &b); return b;
}
struct Pass { ID3D11VertexShader* vs; ID3D11VertexShader* vsShadow; ID3D11PixelShader* ps; ID3D11InputLayout* il; };
static Pass MakePass(const char* body, const D3D11_INPUT_ELEMENT_DESC* el, UINT n) {
    std::string src = std::string(kCommon) + body; Pass p{};
    ID3DBlob* v = Compile(src, "vs", "vs_5_0"); dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &p.vs);
    dev->CreateInputLayout(el, n, v->GetBufferPointer(), v->GetBufferSize(), &p.il);
    ID3DBlob* s = Compile(src, "vsShadow", "vs_5_0"); dev->CreateVertexShader(s->GetBufferPointer(), s->GetBufferSize(), nullptr, &p.vsShadow);
    ID3DBlob* f = Compile(src, "ps", "ps_5_0"); dev->CreatePixelShader(f->GetBufferPointer(), f->GetBufferSize(), nullptr, &p.ps);
    return p;
}
struct RT { ID3D11Texture2D* t; ID3D11RenderTargetView* rtv; ID3D11ShaderResourceView* srv; };
static RT MakeRT(int w, int h, DXGI_FORMAT f, int msaa = 1) {
    D3D11_TEXTURE2D_DESC d{}; d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = f; d.SampleDesc.Count = msaa;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | (msaa == 1 ? D3D11_BIND_SHADER_RESOURCE : 0);
    RT r{}; dev->CreateTexture2D(&d, nullptr, &r.t); dev->CreateRenderTargetView(r.t, nullptr, &r.rtv);
    if (msaa == 1) dev->CreateShaderResourceView(r.t, nullptr, &r.srv); return r;
}
struct FrameCB { XMFLOAT4X4 vp, lvp; XMFLOAT3 cam; float time; XMFLOAT3 light; float p0; XMFLOAT3 wind; float p1; };

static void SaveBmp(const char* path, ID3D11Texture2D* tex, int w, int h) {
    D3D11_TEXTURE2D_DESC d{}; tex->GetDesc(&d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* st; dev->CreateTexture2D(&d, nullptr, &st); ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE m; ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
    FILE* f = fopen(path, "wb"); const int row = w * 3, pad = (4 - row % 4) % 4, size = 54 + (row + pad) * h;
    unsigned char hd[54] = { 'B', 'M' }; *(int*)(hd + 2) = size; *(int*)(hd + 10) = 54; *(int*)(hd + 14) = 40; *(int*)(hd + 18) = w; *(int*)(hd + 22) = h; *(short*)(hd + 26) = 1; *(short*)(hd + 28) = 24;
    fwrite(hd, 1, 54, f);
    std::vector<unsigned char> line(row + pad, 0);
    for (int y = h - 1; y >= 0; --y) { const unsigned char* s = (const unsigned char*)m.pData + y * m.RowPitch; for (int x = 0; x < w; ++x) { line[x * 3] = s[x * 4 + 2]; line[x * 3 + 1] = s[x * 4 + 1]; line[x * 3 + 2] = s[x * 4]; } fwrite(line.data(), 1, line.size(), f); }
    fclose(f); ctx->Unmap(st, 0); st->Release();
}

int main(int argc, char** argv) {
    const char* out = argc > 1 ? argv[1] : "sakura.bmp";
    const float T = argc > 2 ? (float)atof(argv[2]) : 3.0f;
    const int flowersPerTwig = argc > 3 ? atoi(argv[3]) : 7;
    const int W = 1920, H = 1080;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    IDXGIFactory1* fac; CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac);
    IDXGIAdapter1* ad = nullptr; IDXGIAdapter1* best = nullptr; SIZE_T bestMem = 0;
    for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) { DXGI_ADAPTER_DESC1 d; ad->GetDesc1(&d); if (d.DedicatedVideoMemory > bestMem) { bestMem = d.DedicatedVideoMemory; best = ad; } }
    if (FAILED(D3D11CreateDevice(best, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) { printf("no device\n"); return 1; }

    auto t0 = std::chrono::steady_clock::now();
    Tree tree = GrowTree(7);
    auto t1 = std::chrono::steady_clock::now();
    // ствол и ветви
    std::vector<BarkV> bv; std::vector<unsigned> bi;
    std::vector<float> vAlong(tree.nodes.size(), 0);
    for (size_t i = 1; i < tree.nodes.size(); ++i) {
        const Node& n = tree.nodes[i]; if (n.parent < 0) continue;
        const Node& p = tree.nodes[n.parent];
        vAlong[i] = vAlong[n.parent] + Len(n.p - p.p);
        Tube(bv, bi, p.p, n.p, p.r, n.r, vAlong[n.parent]);
    }
    {   // корни-подпорки: от комля расходятся по земле и уходят в неё (переход ствол → земля)
        std::mt19937 rr(5); std::uniform_real_distribution<float> R01(0, 1);
        const float r0 = tree.nodes[0].r;
        for (int k = 0; k < 7; ++k) {
            const float ang = k * 6.2831853f / 7.0f + (R01(rr) - 0.5f) * 0.6f, len = 1.3f + 1.4f * R01(rr);
            V3 prev{}; float prevR = 0; float along = 0;
            for (int sgm = 0; sgm <= 10; ++sgm) {
                const float t = sgm / 10.0f;
                const float rad = r0 * 0.55f + t * len;
                const float x = std::cos(ang + 0.25f * std::sin(t * 4.0f + k)) * rad, z = std::sin(ang + 0.25f * std::sin(t * 4.0f + k)) * rad;
                const float rr0 = (0.55f * r0) * std::pow(1.0f - t, 1.3f) + 0.02f;
                V3 cur{ x, HillY(x, z) + 0.9f * (1 - t) * (1 - t) * r0 - rr0 * 0.55f * t, z };
                if (sgm) { Tube(bv, bi, prev, cur, prevR, rr0, along); along += Len(cur - prev); }
                prev = cur; prevR = rr0;
            }
        }
    }
    // цветки: на тонких веточках кластеры по 3–7, лицом наружу от середины кроны
    std::vector<FlowerI> fi; std::mt19937 rng(11); std::uniform_real_distribution<float> U(-1, 1), U01(0, 1);
    for (size_t i = 15; i < tree.nodes.size(); ++i) {
        const Node& n = tree.nodes[i];
        if (n.r > 0.028f) continue;
        const Node& par = tree.nodes[n.parent];
        const float tint = U01(rng);
        const int clusters = (int)(flowersPerTwig * (n.kids == 0 ? 1.1f : 0.6f) * (0.5f + U01(rng)));
        for (int cl = 0; cl < clusters; ++cl) {
            const V3 base = par.p + (n.p - par.p) * U01(rng) + V3{ U(rng), U(rng), U(rng) } * 0.16f;
            const V3 outward = Norm(V3{ (base.x - kCrownC.x) / kCrownR.x, (base.y - kCrownC.y + 1.0f) / kCrownR.y, (base.z - kCrownC.z) / kCrownR.z });
            const int nf = 2 + (int)(rng() % 4);                                                  // 2–5 цветков в соцветии
            const float ct = std::clamp(tint + U(rng) * 0.18f, 0.0f, 1.0f);
            for (int k = 0; k < nf; ++k) {
                const V3 ped = Norm(outward * 0.8f + V3{ U(rng), U(rng), U(rng) } * 0.75f + V3{ 0, -0.55f, 0 });   // цветоножка свисает
                const V3 p = base + ped * (0.025f + 0.03f * U01(rng));
                const V3 nrm = Norm(ped * 0.6f + outward * 0.55f + V3{ U(rng), U(rng), U(rng) } * 0.55f);
                const bool bud = U01(rng) < 0.07f;
                FlowerI f{}; f.pos[0] = p.x; f.pos[1] = p.y; f.pos[2] = p.z;
                f.scale = bud ? 0.010f + 0.006f * U01(rng) : 0.027f + 0.014f * U01(rng);
                Quat({ 0, 1, 0 }, nrm, U01(rng) * 6.28f, f.q);
                const float tt = std::clamp(ct + U(rng) * 0.08f, 0.0f, 1.0f);
                V3 c = tt < 0.5f ? V3{ 1.0f, 0.80f, 0.89f } * (1 - tt * 2) + V3{ 1.0f, 0.58f, 0.78f } * (tt * 2) : V3{ 1.0f, 0.58f, 0.78f } * (2 - tt * 2) + V3{ 0.92f, 0.40f, 0.68f } * (tt * 2 - 1);
                if (bud) c = V3{ 0.86f, 0.30f, 0.52f };
                f.col[0] = c.x; f.col[1] = c.y; f.col[2] = c.z;
                const V3 e{ (p.x - kCrownC.x) / kCrownR.x, (p.y - kCrownC.y) / kCrownR.y, (p.z - kCrownC.z) / kCrownR.z };
                f.ao = std::clamp(0.25f + 0.75f * std::pow(Len(e), 2.2f), 0.2f, 1.0f);
                fi.push_back(f);
            }
        }
    }
    const size_t crownFlowers = fi.size();
    // опавшие лепестки: физика по шагам — тяжесть, сопротивление (поперёк сильное, вдоль слабое — планируют и порхают),
    // крутящий момент от набегающего потока (кувырки), ветер с порывами; приземлились — лежат, сильный порыв поднимает снова
    struct PetalS { V3 x, v, n, w; float t0, twist, scale, tint; bool rest; };
    std::vector<PetalS> petals;
    std::mt19937 rp(41);
    auto windAt = [](V3 x, float t) {
        const float gust = 0.55f + 0.45f * std::sin(t * 0.31f) + 0.35f * std::sin(t * 1.07f + x.x * 0.15f) + 0.2f * std::sin(t * 2.3f + x.z * 0.3f);
        return V3{ 1.3f, 0.0f, 0.45f } * (std::max)(0.0f, gust) + V3{ std::sin(x.y * 1.3f + t * 0.9f) * 0.45f, std::sin(x.x * 0.9f + t * 1.7f) * 0.3f + 0.12f, std::cos(x.z * 1.1f + t * 1.3f) * 0.45f };
    };
    const float pdt = 1.0f / 90.0f;
    auto stepPetal = [&](PetalS& P, float t) {
        const V3 W = windAt(P.x, t);
        if (P.rest) { if (Len(W) > 2.3f && U01(rp) < 0.0015f) { P.rest = false; P.v = V3{ 0, 1.2f, 0 } + W * 0.3f; } return; }
        const V3 vr = P.v - W, vn = P.n * Dot(vr, P.n), vt = vr - vn;
        const V3 acc = V3{ 0, -9.81f, 0 } - vn * (7.0f * Len(vn)) - vt * (0.5f * Len(vt));
        P.v = P.v + acc * pdt; P.x = P.x + P.v * pdt;
        const float sp = Len(vr);
        const V3 tq = sp > 1e-3f ? Cross(P.n, vr * (1.0f / sp)) * (sp * sp * 1.8f) : V3{ 0, 0, 0 };
        P.w = P.w + (tq - P.w * 1.4f + V3{ U(rp), U(rp), U(rp) } * 3.0f) * pdt;
        P.n = Norm(P.n + Cross(P.w, P.n) * pdt);
        const float gy = HillY(P.x.x, P.x.z);
        if (P.x.y < gy + 0.012f) { P.x.y = gy + 0.012f; P.rest = true; P.v = { 0, 0, 0 }; P.n = Norm(P.n * 0.15f + V3{ 0, 1, 0 }); }
    };
    double simClock = T - 90.0;                                       // до какого момента посчитаны лепестки
    auto advance = [&](double tTo) {
        for (; simClock < tTo; simClock += pdt)
            for (auto& P : petals) if (simClock >= P.t0) stepPetal(P, (float)simClock);
    };
    {
        const int nP = argc > 6 ? atoi(argv[6]) : 12000;
        const float span = 90.0f + (argc > 7 ? atoi(argv[7]) : 1) / 30.0f;
        for (int k = 0; k < nP; ++k) {
            const FlowerI& src = fi[rp() % crownFlowers];
            PetalS P{ { src.pos[0], src.pos[1], src.pos[2] }, { 0, 0, 0 }, Norm(V3{ U(rp), U(rp), U(rp) }), { U(rp) * 2.0f, U(rp) * 2.0f, U(rp) * 2.0f },
                      T - 90.0f + span * U01(rp), U01(rp) * 6.28f, 0.06f + 0.025f * U01(rp), U01(rp), false };
            petals.push_back(P);
            fi.push_back(FlowerI{});
        }
    }
    auto writePetals = [&]() {
        for (size_t k = 0; k < petals.size(); ++k) {
            const PetalS& P = petals[k]; FlowerI& f = fi[crownFlowers + k];
            f.pos[0] = P.x.x; f.pos[1] = P.x.y; f.pos[2] = P.x.z;
            f.scale = simClock >= P.t0 ? P.scale * 0.55f : 0.0f;      // ещё не оторвался — не рисуем
            Quat({ 0, 1, 0 }, P.n, P.twist, f.q);
            f.col[0] = 1.0f; f.col[1] = 0.55f + 0.15f * P.tint; f.col[2] = 0.78f; f.ao = 1.2f;   // 1.0–1.5 — опавший лепесток
        }
    };
    advance(T); writePetals();
    // поле: мелкие цветы-незабудки и трава вокруг камеры; плотность в кадре ровная (расстояние — лог-равномерно), пятна — по шуму
    const float camX = -2.5f, camZ = 21.0f;
    std::vector<FlowerI> ff, fg;
    {
        std::mt19937 r2(29);
        const int nF = argc > 4 ? atoi(argv[4]) : 420000, nG = argc > 5 ? atoi(argv[5]) : 260000;
        auto spot = [&](float dmax, float& x, float& z, float& d) {
            d = 0.6f * std::pow(dmax / 0.6f, U01(r2));
            const float th = U(r2) * 0.9f;
            x = camX + std::sin(th) * d; z = camZ - std::cos(th) * d;
        };
        while ((int)ff.size() < nF) {
            float x, z, d; spot(90.0f, x, z, d);
            if (x * x + z * z < 1.0f) continue;
            if (U01(r2) > 0.45f + 0.55f * Smooth(0.30f, 0.62f, Fbm(x * 0.22f, z * 0.22f))) continue;          // пятна гуще/реже
            FlowerI f{}; f.pos[0] = x; f.pos[1] = HillY(x, z) + 0.06f + 0.10f * U01(r2); f.pos[2] = z;
            f.scale = (0.030f + 0.022f * U01(r2)) * (1.0f + d / 28.0f);                       // вдали чуть крупнее — не рябит
            V3 nrm = Norm(V3{ U(r2) * 0.45f, 1.0f, 0.3f + U(r2) * 0.45f });
            Quat({ 0, 1, 0 }, nrm, U01(r2) * 6.28f, f.q);
            const float hv = U01(r2);
            V3 c = hv < 0.72f ? V3{ 1.0f, 1.0f, 1.0f } : hv < 0.89f ? V3{ 0.85f, 1.05f, 1.0f } : hv < 0.965f ? V3{ 1.15f, 0.85f, 1.05f } : V3{ 2.2f, 2.2f, 2.2f };
            f.col[0] = c.x; f.col[1] = c.y; f.col[2] = c.z; f.ao = 2.0f;
            ff.push_back(f);
        }
        while ((int)fg.size() < nG) {
            float x, z, d; spot(35.0f, x, z, d);
            if (x * x + z * z < 0.6f) continue;
            FlowerI f{}; f.pos[0] = x; f.pos[1] = HillY(x, z) - 0.02f; f.pos[2] = z;
            f.scale = 0.14f + 0.22f * U01(r2) * U01(r2);
            V3 nrm = Norm(V3{ U(r2) * 0.25f, 1.0f, U(r2) * 0.25f });
            Quat({ 0, 1, 0 }, nrm, U01(r2) * 6.28f, f.q);
            f.col[0] = 0.8f + 0.4f * U01(r2); f.col[1] = f.col[0]; f.col[2] = f.col[0]; f.ao = 3.0f;
            fg.push_back(f);
        }
    }
    std::vector<FlowerI> ffFar;
    { std::vector<FlowerI> nearF; for (auto& f : ff) { const float dx = f.pos[0] - camX, dz = f.pos[2] - camZ; if (dx * dx + dz * dz < 64.0f) nearF.push_back(f); else { FlowerI g = f; g.scale *= 0.5f; ffFar.push_back(g); } } ff.swap(nearF); }
    std::vector<FlowerV> qv = { { { -1, 0, -1 }, { 0, 1, 0 }, { -1, -1 } }, { { 1, 0, -1 }, { 0, 1, 0 }, { 1, -1 } }, { { 1, 0, 1 }, { 0, 1, 0 }, { 1, 1 } }, { { -1, 0, 1 }, { 0, 1, 0 }, { -1, 1 } } };
    std::vector<unsigned> qi = { 0, 1, 2, 0, 2, 3 };
    std::vector<FlowerV> fmv, gmv; std::vector<unsigned> fmi, gmi;
    for (int k = 0; k < 5; ++k) {   // цветок поля: 5 круглых лепестков без выемки
        const float a0 = k * 6.2831853f / 5.0f, c = std::cos(a0), sn = std::sin(a0); const unsigned base = (unsigned)fmv.size();
        for (int i = 0; i <= 2; ++i) for (int j = 0; j <= 2; ++j) {
            const float u = i / 2.0f, sv = j / 2.0f * 2 - 1, w = 0.34f * std::sin(3.14159f * std::pow(u, 0.6f) * 0.95f + 0.05f);
            const float x = 0.08f + 0.42f * u, y = sv * w, h = 0.10f * u * u;
            fmv.push_back({ { x * c - y * sn, h, x * sn + y * c }, { -0.3f * u * c, 1.0f, -0.3f * u * sn }, { u, sv } });
        }
        for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) { unsigned a1 = base + i * 3 + j, b1 = a1 + 1, c1 = a1 + 3, d1 = c1 + 1; fmi.insert(fmi.end(), { a1, c1, b1, b1, c1, d1 }); }
    }
    for (int i = 0; i <= 4; ++i) {   // травинка: сужается и изгибается
        const float t = i / 4.0f, w = 0.022f * std::pow(1.0f - t, 0.8f) + 0.001f;
        for (int sd = 0; sd < 2; ++sd) gmv.push_back({ { sd ? w : -w, t, 0.35f * t * t }, { 0, 0.35f, 1 }, { t, sd ? 1.0f : -1.0f } });
        if (i) { unsigned a1 = (i - 1) * 2; gmi.insert(gmi.end(), { a1, a1 + 2, a1 + 1, a1 + 1, a1 + 2, a1 + 3 }); }
    }
    std::vector<FlowerV> fv; std::vector<unsigned> fiIdx; FlowerMesh(fv, fiIdx);
    // холм
    std::vector<GroundV> gv; std::vector<unsigned> gi; const int G = 360;
    for (int j = 0; j <= G; ++j) for (int i = 0; i <= G; ++i) {
        const float v = j / (float)G, z = 22.0f - 300.0f * std::pow(v, 1.9f), x = (i / (float)G - 0.5f) * (40.0f + (22.0f - z) * 2.2f); float y = HillY(x, z);
        float e = 0.1f; V3 n = Norm(V3{ HillY(x - e, z) - HillY(x + e, z), 2 * e, HillY(x, z - e) - HillY(x, z + e) });
        gv.push_back({ { x, y, z }, { n.x, n.y, n.z } });
    }
    for (int j = 0; j < G; ++j) for (int i = 0; i < G; ++i) { unsigned a = j * (G + 1) + i, b = a + 1, c = a + G + 1, d = c + 1; gi.insert(gi.end(), { a, c, b, b, c, d }); }
    auto t2 = std::chrono::steady_clock::now();
    printf("tree nodes %zu, bark tris %zu, flowers %zu (tris %zu), gen %.0f ms + mesh %.0f ms\n", tree.nodes.size(), bi.size() / 3, fi.size(), fi.size() * fiIdx.size() / 3,
           std::chrono::duration<double, std::milli>(t1 - t0).count(), std::chrono::duration<double, std::milli>(t2 - t1).count());

    D3D11_INPUT_ELEMENT_DESC barkEl[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                          { "AXIS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    D3D11_INPUT_ELEMENT_DESC flEl[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                        { "IPOS", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 }, { "ISCALE", 0, DXGI_FORMAT_R32_FLOAT, 1, 12, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
                                        { "IROT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 }, { "ICOL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
                                        { "IAO", 0, DXGI_FORMAT_R32_FLOAT, 1, 44, D3D11_INPUT_PER_INSTANCE_DATA, 1 } };
    D3D11_INPUT_ELEMENT_DESC gEl[] = { { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    Pass bark = MakePass(kBark, barkEl, 4), flower = MakePass(kFlower, flEl, 8), ground = MakePass(kGround, gEl, 2);
    ID3D11PixelShader* psQuad; { auto b = Compile(std::string(kCommon) + kFlower, "psQuad", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &psQuad); }
    ID3D11BlendState* a2c; { D3D11_BLEND_DESC d{}; d.AlphaToCoverageEnable = TRUE; d.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL; dev->CreateBlendState(&d, &a2c); }
    ID3D11Buffer *bVB = Buf(bv, D3D11_BIND_VERTEX_BUFFER), *bIB = Buf(bi, D3D11_BIND_INDEX_BUFFER), *fVB = Buf(fv, D3D11_BIND_VERTEX_BUFFER), *fIB = Buf(fiIdx, D3D11_BIND_INDEX_BUFFER),
                 *ffI = Buf(ff, D3D11_BIND_VERTEX_BUFFER), *ffFarI = Buf(ffFar, D3D11_BIND_VERTEX_BUFFER), *qVB = Buf(qv, D3D11_BIND_VERTEX_BUFFER), *qIB = Buf(qi, D3D11_BIND_INDEX_BUFFER), *fgI = Buf(fg, D3D11_BIND_VERTEX_BUFFER), *fmVB = Buf(fmv, D3D11_BIND_VERTEX_BUFFER), *fmIB = Buf(fmi, D3D11_BIND_INDEX_BUFFER), *gmVB = Buf(gmv, D3D11_BIND_VERTEX_BUFFER), *gmIB = Buf(gmi, D3D11_BIND_INDEX_BUFFER), *gVB = Buf(gv, D3D11_BIND_VERTEX_BUFFER), *gIB = Buf(gi, D3D11_BIND_INDEX_BUFFER);
    std::string skySrc = std::string(kCommon) + kSky, postSrc = kPost;
    ID3D11VertexShader *skyVS, *postVS; ID3D11PixelShader *skyPS, *brightPS, *blurPS, *tonePS;
    { auto b = Compile(skySrc, "vs", "vs_5_0"); dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &skyVS); b = Compile(skySrc, "ps", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &skyPS);
      b = Compile(postSrc, "vs", "vs_5_0"); dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &postVS);
      b = Compile(postSrc, "bright", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &brightPS);
      b = Compile(postSrc, "blur", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &blurPS);
      b = Compile(postSrc, "tone", "ps_5_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &tonePS); }

    // цели
    RT hdrMs = MakeRT(W, H, DXGI_FORMAT_R16G16B16A16_FLOAT, 4), hdr = MakeRT(W, H, DXGI_FORMAT_R16G16B16A16_FLOAT), b0 = MakeRT(W / 4, H / 4, DXGI_FORMAT_R16G16B16A16_FLOAT),
       b1 = MakeRT(W / 4, H / 4, DXGI_FORMAT_R16G16B16A16_FLOAT), ldr = MakeRT(W, H, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D11Texture2D* dsT; ID3D11DepthStencilView* dsv;
    { D3D11_TEXTURE2D_DESC d{}; d.Width = W; d.Height = H; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_D32_FLOAT; d.SampleDesc.Count = 4; d.BindFlags = D3D11_BIND_DEPTH_STENCIL; dev->CreateTexture2D(&d, nullptr, &dsT); dev->CreateDepthStencilView(dsT, nullptr, &dsv); }
    const int SM = 2048; ID3D11Texture2D* smT; ID3D11DepthStencilView* smDsv; ID3D11ShaderResourceView* smSrv;
    { D3D11_TEXTURE2D_DESC d{}; d.Width = SM; d.Height = SM; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R32_TYPELESS; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE; dev->CreateTexture2D(&d, nullptr, &smT);
      D3D11_DEPTH_STENCIL_VIEW_DESC dv{}; dv.Format = DXGI_FORMAT_D32_FLOAT; dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D; dev->CreateDepthStencilView(smT, &dv, &smDsv);
      D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format = DXGI_FORMAT_R32_FLOAT; sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1; dev->CreateShaderResourceView(smT, &sv, &smSrv); }
    ID3D11SamplerState *cmpS, *linS;
    { D3D11_SAMPLER_DESC s{}; s.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_BORDER; s.BorderColor[0] = 1; s.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; dev->CreateSamplerState(&s, &cmpS);
      s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.ComparisonFunc = D3D11_COMPARISON_NEVER; dev->CreateSamplerState(&s, &linS); }
    ID3D11RasterizerState *rsNoCull, *rsShadow; { D3D11_RASTERIZER_DESC r{}; r.FillMode = D3D11_FILL_SOLID; r.CullMode = D3D11_CULL_NONE; r.DepthClipEnable = TRUE; r.MultisampleEnable = TRUE; dev->CreateRasterizerState(&r, &rsNoCull);
      r.DepthBias = 200; r.SlopeScaledDepthBias = 2.0f; dev->CreateRasterizerState(&r, &rsShadow); }
    ID3D11DepthStencilState *dsOn, *dsSky; { D3D11_DEPTH_STENCIL_DESC d{}; d.DepthEnable = TRUE; d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; d.DepthFunc = D3D11_COMPARISON_LESS; dev->CreateDepthStencilState(&d, &dsOn);
      d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; d.DepthFunc = D3D11_COMPARISON_LESS_EQUAL; dev->CreateDepthStencilState(&d, &dsSky); }

    // камера и свет
    const XMVECTOR eye = XMVectorSet(camX, 1.9f + HillY(camX, camZ), camZ, 1), at = XMVectorSet(0.4f, 4.4f, 0, 1);
    XMMATRIX view = XMMatrixLookAtLH(eye, at, XMVectorSet(0, 1, 0, 0)), proj = XMMatrixPerspectiveFovLH(XMConvertToRadians(50.0f), (float)W / H, 0.3f, 600.0f);
    const XMVECTOR L = XMVector3Normalize(XMVectorSet(-0.35f, 0.55f, -0.75f, 0)); // к луне: сзади-слева-сверху
    XMMATRIX lview = XMMatrixLookAtLH(XMVectorScale(L, 40.0f) + XMVectorSet(0, 6, 0, 0), XMVectorSet(0, 6, 0, 1), XMVectorSet(0, 1, 0, 0));
    XMMATRIX lproj = XMMatrixOrthographicLH(26.0f, 26.0f, 1.0f, 90.0f);
    FrameCB fcb{}; XMStoreFloat4x4(&fcb.vp, XMMatrixTranspose(view * proj)); XMStoreFloat4x4(&fcb.lvp, XMMatrixTranspose(lview * lproj));
    XMStoreFloat3(&fcb.cam, eye); fcb.time = T; XMStoreFloat3(&fcb.light, L); fcb.wind = { 1.0f, 0.0f, 0.3f };
    ID3D11Buffer* fInst; { D3D11_BUFFER_DESC d{ (UINT)(fi.size() * sizeof(FlowerI)), D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 }; D3D11_SUBRESOURCE_DATA sd{ fi.data() }; dev->CreateBuffer(&d, &sd, &fInst); }
    ID3D11Buffer* cb; { D3D11_BUFFER_DESC d{ sizeof(FrameCB), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 }; dev->CreateBuffer(&d, nullptr, &cb); ctx->UpdateSubresource(cb, 0, nullptr, &fcb, 0, 0); }
    struct SkyCB { float res[2], pad[2]; } scb{ { (float)W, (float)H } }; ID3D11Buffer* scbB; { D3D11_BUFFER_DESC d{ 16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 }; dev->CreateBuffer(&d, nullptr, &scbB); ctx->UpdateSubresource(scbB, 0, nullptr, &scb, 0, 0); }
    struct PostCB { float texel[2], dir[2], thr, pp[3]; }; ID3D11Buffer* pcb; { D3D11_BUFFER_DESC d{ 32, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 }; dev->CreateBuffer(&d, nullptr, &pcb); }

    ID3D11Query *qd, *qa, *qb, *qc, *qe; { D3D11_QUERY_DESC q{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }; dev->CreateQuery(&q, &qd); q.Query = D3D11_QUERY_TIMESTAMP; dev->CreateQuery(&q, &qa); dev->CreateQuery(&q, &qb); dev->CreateQuery(&q, &qc); dev->CreateQuery(&q, &qe); }
    auto drawScene = [&](bool shadow) {
        UINT st, off = 0;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        if (!shadow) { ctx->IASetInputLayout(ground.il); st = sizeof(GroundV); ctx->IASetVertexBuffers(0, 1, &gVB, &st, &off); ctx->IASetIndexBuffer(gIB, DXGI_FORMAT_R32_UINT, 0);
            ctx->VSSetShader(ground.vs, nullptr, 0); ctx->PSSetShader(ground.ps, nullptr, 0); ctx->DrawIndexed((UINT)gi.size(), 0, 0); }
        ctx->IASetInputLayout(bark.il); st = sizeof(BarkV); ctx->IASetVertexBuffers(0, 1, &bVB, &st, &off); ctx->IASetIndexBuffer(bIB, DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(shadow ? bark.vsShadow : bark.vs, nullptr, 0); ctx->PSSetShader(shadow ? nullptr : bark.ps, nullptr, 0); ctx->DrawIndexed((UINT)bi.size(), 0, 0);
        ctx->IASetInputLayout(flower.il); ID3D11Buffer* vbs[2] = { fVB, fInst }; UINT sts[2] = { sizeof(FlowerV), sizeof(FlowerI) }, offs[2] = { 0, 0 };
        // крона и опавшие лепестки — квадраты-импосторы (alpha-to-coverage)
        ID3D11Buffer* vq[2] = { qVB, fInst }; ctx->IASetVertexBuffers(0, 2, vq, sts, offs); ctx->IASetIndexBuffer(qIB, DXGI_FORMAT_R32_UINT, 0);
        if (!shadow) ctx->OMSetBlendState(a2c, nullptr, 0xffffffff);
        ctx->VSSetShader(shadow ? flower.vsShadow : flower.vs, nullptr, 0); ctx->PSSetShader(shadow ? nullptr : psQuad, nullptr, 0);
        ctx->DrawIndexedInstanced(6, (UINT)fi.size(), 0, 0, 0);
        if (!shadow) {
            ID3D11Buffer* vf[2] = { qVB, ffFarI }; ctx->IASetVertexBuffers(0, 2, vf, sts, offs);
            ctx->DrawIndexedInstanced(6, (UINT)ffFar.size(), 0, 0, 0);
            ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff); ctx->PSSetShader(flower.ps, nullptr, 0);
            ID3D11Buffer* v2[2] = { fmVB, ffI }; ctx->IASetVertexBuffers(0, 2, v2, sts, offs); ctx->IASetIndexBuffer(fmIB, DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexedInstanced((UINT)fmi.size(), (UINT)ff.size(), 0, 0, 0);
            ID3D11Buffer* v3[2] = { gmVB, fgI }; ctx->IASetVertexBuffers(0, 2, v3, sts, offs); ctx->IASetIndexBuffer(gmIB, DXGI_FORMAT_R32_UINT, 0);
            ctx->DrawIndexedInstanced((UINT)gmi.size(), (UINT)fg.size(), 0, 0, 0);
        }
    };
    auto frame = [&]() {
        ctx->VSSetConstantBuffers(0, 1, &cb); ctx->PSSetConstantBuffers(0, 1, &cb);
        ID3D11ShaderResourceView* nullS[2] = {}; ctx->PSSetShaderResources(0, 2, nullS);
        // тени
        static int shadowFrames = 0;
        D3D11_VIEWPORT vp{ 0, 0, (float)SM, (float)SM, 0, 1 };
        if (shadowFrames++ % 15 == 0) {
            ctx->OMSetRenderTargets(0, nullptr, smDsv); ctx->ClearDepthStencilView(smDsv, D3D11_CLEAR_DEPTH, 1, 0);
            ctx->RSSetViewports(1, &vp); ctx->RSSetState(rsShadow); ctx->OMSetDepthStencilState(dsOn, 0);
            drawScene(true);
        }
        ctx->End(qb);
        // сцена
        float clr[4] = { 0, 0, 0, 1 }; ctx->OMSetRenderTargets(1, &hdrMs.rtv, dsv); ctx->ClearRenderTargetView(hdrMs.rtv, clr); ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1, 0);
        vp = { 0, 0, (float)W, (float)H, 0, 1 }; ctx->RSSetViewports(1, &vp); ctx->RSSetState(rsNoCull);
        ctx->PSSetShaderResources(0, 1, &smSrv); ctx->PSSetSamplers(0, 1, &cmpS);
        ctx->OMSetDepthStencilState(dsSky, 0); ctx->IASetInputLayout(nullptr); ctx->VSSetShader(skyVS, nullptr, 0); ctx->PSSetShader(skyPS, nullptr, 0); ctx->PSSetConstantBuffers(1, 1, &scbB); ctx->Draw(3, 0);
        ctx->OMSetDepthStencilState(dsOn, 0);
        drawScene(false);
        ctx->End(qc);
        ctx->ResolveSubresource(hdr.t, 0, hdrMs.t, 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
        // bloom
        ctx->PSSetShaderResources(0, 1, nullS); ctx->OMSetDepthStencilState(nullptr, 0); ctx->VSSetShader(postVS, nullptr, 0); ctx->PSSetSamplers(1, 1, &linS); ctx->PSSetConstantBuffers(2, 1, &pcb);
        PostCB p{ { 1.0f / W, 1.0f / H }, { 0, 0 }, 0.72f }; ctx->UpdateSubresource(pcb, 0, nullptr, &p, 0, 0);
        vp = { 0, 0, (float)(W / 4), (float)(H / 4), 0, 1 }; ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &b0.rtv, nullptr); ctx->PSSetShaderResources(0, 1, &hdr.srv); ctx->PSSetShader(brightPS, nullptr, 0); ctx->Draw(3, 0);
        for (int k = 0; k < 2; ++k) {
            p = { { 4.0f / W, 4.0f / H }, { 1, 0 }, 0 }; ctx->UpdateSubresource(pcb, 0, nullptr, &p, 0, 0);
            ctx->OMSetRenderTargets(1, &b1.rtv, nullptr); ctx->PSSetShaderResources(0, 1, &b0.srv); ctx->PSSetShader(blurPS, nullptr, 0); ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 1, nullS);
            p = { { 4.0f / W, 4.0f / H }, { 0, 1 }, 0 }; ctx->UpdateSubresource(pcb, 0, nullptr, &p, 0, 0);
            ctx->OMSetRenderTargets(1, &b0.rtv, nullptr); ctx->PSSetShaderResources(0, 1, &b1.srv); ctx->Draw(3, 0);
            ctx->PSSetShaderResources(0, 1, nullS);
        }
        vp = { 0, 0, (float)W, (float)H, 0, 1 }; ctx->RSSetViewports(1, &vp);
        ctx->OMSetRenderTargets(1, &ldr.rtv, nullptr); ID3D11ShaderResourceView* two[2] = { hdr.srv, b0.srv }; ctx->PSSetShaderResources(0, 2, two); ctx->PSSetShader(tonePS, nullptr, 0); ctx->Draw(3, 0);
    };
    for (int warm = 0; warm < 40; ++warm) { frame(); ctx->Flush(); }
    ctx->Begin(qd); ctx->End(qa); for (int k = 0; k < 30; ++k) frame(); ctx->End(qe); ctx->End(qd);
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; while (ctx->GetData(qd, &dj, sizeof(dj), 0) != S_OK) Sleep(1);
    UINT64 a, b, c, e; ctx->GetData(qa, &a, 8, 0); ctx->GetData(qb, &b, 8, 0); ctx->GetData(qc, &c, 8, 0); ctx->GetData(qe, &e, 8, 0);
    auto ms = [&](UINT64 x, UINT64 y) { return (double)(y - x) * 1000.0 / dj.Frequency; };
    printf("GPU: %.2f ms per frame (avg of 30, shadow map every 15th frame)\n", ms(a, e) / 30.0);
    const int frames = argc > 7 ? atoi(argv[7]) : 1;
    if (frames <= 1) SaveBmp(out, ldr.t, W, H);
    else for (int fr = 0; fr < frames; ++fr) {                                     // ролик: время идёт, лепестки летят
        const double t = T + fr / 30.0;
        advance(t); writePetals();
        D3D11_BOX box{ (UINT)(crownFlowers * sizeof(FlowerI)), 0, 0, (UINT)(fi.size() * sizeof(FlowerI)), 1, 1 };
        ctx->UpdateSubresource(fInst, 0, &box, fi.data() + crownFlowers, 0, 0);
        fcb.time = (float)t; ctx->UpdateSubresource(cb, 0, nullptr, &fcb, 0, 0);
        frame();
        char name[512]; snprintf(name, sizeof(name), "%s%04d.bmp", out, fr); SaveBmp(name, ldr.t, W, H);
        if (fr % 30 == 0) printf("frame %d\n", fr);
    }
    printf("saved %s\n", out);
    return 0;
}
