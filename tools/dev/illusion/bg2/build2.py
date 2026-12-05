"""Проверка HLSL (d3dcompiler_47) и WebGL-превью для фонов bg2."""
import ctypes, os, sys, json, subprocess
HERE = os.path.dirname(os.path.abspath(__file__))
lib = open(os.path.join(HERE, 'lib.hlsl'), encoding='utf-8').read()
NAMES = ['sakura', 'star', 'threads', 'veil']

HLSL_COMMON = r'''
cbuffer P : register(b0) {
    float2 res; float time; float light;
    float3 bg; float level;
    float3 c0; float opacity;
    float3 c1; float pad1;
    float3 c2; float pad2;
    float3 c3; float pad3;
};
float hash(float2 p) { p = frac(p * float2(123.34, 456.21)); p += dot(p, p + 45.32); return frac(p.x * p.y); }
float3 pastel(float3 c) { return lerp(c, float3(1, 1, 1), 0.55); }
float4 finish(float3 col, float4 pos) {
    float2 uv = pos.xy / res; float2 d = uv - 0.5;
    col *= 1.0 - (light > 0.5 ? 0.06 : 0.22) * dot(d, d) * 2.2;
    col += (hash(pos.xy + frac(time * 7.0) * 113.0) - 0.5) * 0.04;
    return float4(saturate(col), opacity);
}
'''


def body(name):
    return '#define UNROLL [loop]\n' + lib + open(os.path.join(HERE, name + '.hlsl'), encoding='utf-8').read() + \
        '\nfloat4 main(float4 pos : SV_Position) : SV_Target { return finish(render(pos.xy), pos); }\n'


def hlsl_check(src):
    d3d = ctypes.WinDLL('d3dcompiler_47.dll')
    s = src.encode('utf-8'); blob = ctypes.c_void_p(); err = ctypes.c_void_p()
    hr = d3d.D3DCompile(s, len(s), None, None, None, b'main', b'ps_5_0', 1 << 15, 0, ctypes.byref(blob), ctypes.byref(err))
    msg = ''
    if err.value:
        vt = ctypes.cast(ctypes.cast(err, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
        gp = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3]); gs = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])
        msg = ctypes.string_at(gp(err), gs(err)).decode('utf-8', 'replace')
    return hr & 0xffffffff, '\n'.join(l for l in msg.splitlines() if 'X3556' not in l and 'X3557' not in l)


GLSL_PRE = r'''#version 300 es
precision highp float;
uniform vec2 res; uniform float time; uniform float light; uniform vec3 bg; uniform float level;
uniform vec3 c0; uniform vec3 c1; uniform vec3 c2; uniform vec3 c3; uniform float opacity;
out vec4 outColor;
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define lerp mix
#define frac fract
#define saturate(x) clamp(x, 0.0, 1.0)
#define atan2(y, x) atan(y, x)
#define static
#define UNROLL
vec3 pastel(vec3 c) { return mix(c, vec3(1.0), 0.55); }
'''
GLSL_POST = r'''
float hash2(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
void main() {
    vec2 fc = vec2(gl_FragCoord.x, res.y - gl_FragCoord.y);
    vec3 col = render(fc);
    vec2 uv = fc / res; vec2 d = uv - 0.5;
    col *= 1.0 - (light > 0.5 ? 0.06 : 0.22) * dot(d, d) * 2.2;
    col += (hash2(fc + fract(time * 7.0) * 113.0) - 0.5) * 0.04;
    outColor = vec4(clamp(col, 0.0, 1.0), 1.0);
}
'''
PAGE = r'''<!doctype html><html><body style="margin:0;background:#000"><canvas id=c width=960 height=540></canvas><pre id=e style="color:#f66;position:absolute;top:0;left:0;white-space:pre-wrap;font:12px monospace;background:#000"></pre><script>
const q=new URLSearchParams(location.search);const T=parseFloat(q.get('t')||'0'),L=q.get('light')==='1';
const c=document.getElementById('c');const g=c.getContext('webgl2');
function sh(t,s){const o=g.createShader(t);g.shaderSource(o,s);g.compileShader(o);if(!g.getShaderParameter(o,g.COMPILE_STATUS))document.getElementById('e').textContent+=g.getShaderInfoLog(o);return o}
const vs=`#version 300 es
void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.0-1.0,0,1);}`;
const fs=%s;
const pr=g.createProgram();g.attachShader(pr,sh(g.VERTEX_SHADER,vs));g.attachShader(pr,sh(g.FRAGMENT_SHADER,fs));g.linkProgram(pr);g.useProgram(pr);
const u=n=>g.getUniformLocation(pr,n);
g.uniform2f(u('res'),960,540);g.uniform1f(u('time'),T);g.uniform1f(u('light'),L?1:0);
const bg=L?[0.95,0.95,0.94]:[0.07,0.07,0.085];g.uniform3f(u('bg'),...bg);g.uniform1f(u('level'),0);g.uniform1f(u('opacity'),1);
g.uniform3f(u('c0'),0.61,0.51,1.0);g.uniform3f(u('c1'),0.36,0.66,1.0);g.uniform3f(u('c2'),1.0,0.55,0.75);g.uniform3f(u('c3'),0.35,0.85,0.8);
g.drawArrays(g.TRIANGLES,0,3);
</script></body></html>'''

if __name__ == '__main__':
    for n in NAMES:
        hr, msg = hlsl_check(HLSL_COMMON + body(n))
        print(n, hex(hr), msg[:800])
        glsl = GLSL_PRE + lib + open(os.path.join(HERE, n + '.hlsl'), encoding='utf-8').read() + GLSL_POST
        open(os.path.join(HERE, n + '.html'), 'w', encoding='utf-8').write(PAGE % json.dumps(glsl))
