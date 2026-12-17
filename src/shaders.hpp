#pragma once

inline const char* VS = R"(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal;
uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;
out vec2 uv; out vec3 nrm; out vec3 wpos;
void main(){
    uv = vertexTexCoord;
    nrm = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    wpos = vec3(matModel * vec4(vertexPosition, 1.0));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

inline const char* FS_EARTH = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform sampler2D texture0; uniform vec3 sunDir; uniform vec3 viewPos; uniform vec3 sunObj;
uniform float cloudT; uniform float cloudAmt; uniform float specAmt;
uniform sampler2D texture1; uniform float nightAmt;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p){ float a = 0.5, s = 0.0; for (int i = 0; i < 5; i++) { s += a * noise(p); p = p * 2.03 + vec3(1.7, 9.2, 3.1); a *= 0.5; } return s; }
float clouds(vec3 sp){ vec3 q = sp * 6.5 + vec3(cloudT * 2.0, 0.0, 0.0); float c = fbm(q + fbm(q * 0.7) * 0.7); return smoothstep(0.52, 0.80, c); }
void main(){
    vec3 N = normalize(nrm), V = normalize(viewPos - wpos);
    float d = dot(N, sunDir);
    float day = smoothstep(-0.12, 0.25, d);
    vec3 tex = texture(texture0, uv).rgb;
    float water = smoothstep(0.015, 0.07, tex.b - max(tex.r * 1.05, tex.g * 0.95));
    float lum = dot(tex, vec3(0.299, 0.587, 0.114));
    tex = mix(vec3(lum), tex, 1.18);
    float lon = (uv.x - 0.5) * 6.2831853, lat = (0.5 - uv.y) * 3.1415927;
    vec3 sp = vec3(cos(lat) * cos(lon), sin(lat), -cos(lat) * sin(lon));
    float cl = 0.0, shadow = 0.0;
    if (cloudAmt > 0.0) {
        cl = clouds(sp) * cloudAmt;
        shadow = clouds(normalize(sp + sunObj * 0.018)) * cloudAmt;
    }
    float diff = max(d, 0.0);
    vec3 lit = tex * (0.045 + diff * 1.30) * (1.0 - 0.38 * shadow);
    vec3 H = normalize(sunDir + V);
    float glint = pow(max(dot(N, H), 0.0), 260.0) * specAmt * water * (1.0 - cl);
    lit += vec3(1.0, 0.93, 0.80) * glint * 0.85 * day;
    float ll = dot(texture(texture1, uv).rgb, vec3(0.30, 0.59, 0.11));
    vec3 night = tex * vec3(0.075, 0.095, 0.16) + vec3(1.0, 0.74, 0.42) * pow(ll, 0.85) * 2.1 * nightAmt * (1.0 - cl * 0.9);
    vec3 col = mix(night, lit, day);
    vec3 cloudCol = mix(vec3(0.045, 0.055, 0.085), vec3(0.20 + diff * 0.95), day);
    col = mix(col, cloudCol, cl * 0.93);
    col += vec3(0.35, 0.12, 0.02) * exp(-pow(d / 0.12, 2.0)) * 0.25;
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    col += vec3(0.20, 0.45, 1.0) * rim * (0.15 + 0.85 * day) * 0.6;
    finalColor = vec4(col, 1.0);
})";

inline const char* FS_ATMO = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform vec3 sunDir; uniform vec3 viewPos;
out vec4 finalColor;
void main(){
    vec3 N = normalize(nrm), V = normalize(viewPos - wpos);
    float ndv = max(dot(N, V), 0.0);
    float rim = pow(1.0 - ndv, 2.2);
    float s = dot(N, sunDir);
    float lit = smoothstep(-0.35, 0.35, s);
    float sunset = exp(-pow(s / 0.20, 2.0));
    vec3 col = mix(vec3(0.25, 0.55, 1.0), vec3(1.0, 0.48, 0.20), sunset * 0.6) * rim * (0.08 + 0.92 * lit);
    col += vec3(0.55, 0.78, 1.0) * pow(1.0 - ndv, 6.0) * 0.40 * lit;
    float back = pow(max(-dot(V, sunDir), 0.0), 5.0);           // forward scattering: a glowing ring when the Sun is behind the planet
    col += vec3(1.0, 0.62, 0.30) * pow(1.0 - ndv, 3.0) * back * 1.15;
    finalColor = vec4(col, 1.0);
})";

inline const char* VS2DC = R"(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec4 vertexColor;
uniform mat4 mvp;
out vec2 uv; out vec4 fragColor;
void main(){ uv = vertexTexCoord; fragColor = vertexColor; gl_Position = mvp * vec4(vertexPosition, 1.0); })";

inline const char* FS_TILE = R"(#version 330
in vec2 uv; in vec4 fragColor;
uniform sampler2D texture0; uniform float dark;
out vec4 finalColor;
void main(){
    vec4 t = texture(texture0, uv);
    vec3 c = t.rgb;
    if (dark > 0.5) {
        float l = dot(c, vec3(0.299, 0.587, 0.114));
        vec3 chroma = c - vec3(l);
        float dl = 0.035 + 0.66 * pow(1.0 - l, 1.15);
        c = vec3(dl) * vec3(0.93, 0.98, 1.08) + chroma * 0.32;
    }
    finalColor = vec4(c, t.a) * fragColor;
})";

inline const char* FS_MOON = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform vec3 sunDir;
out vec4 finalColor;
void main(){
    vec3 N = normalize(nrm);
    float d = max(dot(N, sunDir), 0.0);
    float m = 0.5 + 0.5 * sin(uv.x * 23.0) * sin(uv.y * 13.0 + 1.3) * sin(uv.x * 7.0 + uv.y * 5.0);
    vec3 base = mix(vec3(0.40), vec3(0.66, 0.63, 0.60), m);
    finalColor = vec4(base * (0.015 + d * 1.25), 1.0);
})";

inline const char* VS2D = R"(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec4 vertexColor;
uniform mat4 mvp;
out vec2 uv;
void main(){ uv = vertexTexCoord; gl_Position = mvp * vec4(vertexPosition, 1.0); })";

inline const char* FS_MERC = R"(#version 330
in vec2 uv;
uniform sampler2D texture0; uniform sampler2D texture1; uniform float nightAmt; uniform vec3 sunEcef; uniform vec2 center; uniform vec2 span;
out vec4 finalColor;
void main(){
    float u = center.x + (uv.x - 0.5) * span.x;
    float v = center.y + (uv.y - 0.5) * span.y;
    if (v < 0.0 || v > 1.0) { finalColor = vec4(0.01, 0.012, 0.03, 1.0); return; }
    float lon = (u - 0.5) * 6.2831853;
    float lat = atan(sinh(3.1415927 * (1.0 - 2.0 * v)));
    vec2 g = vec2(u, 0.5 - lat / 3.1415927);
    vec3 tex = textureGrad(texture0, vec2(fract(u), g.y), dFdx(g), dFdy(g)).rgb;
    vec3 n = vec3(cos(lat) * cos(lon), cos(lat) * sin(lon), sin(lat));
    float d = dot(n, sunEcef);
    float day = smoothstep(-0.10, 0.10, d);
    vec3 lit = tex * (0.55 + 0.45 * clamp(d * 1.6, 0.0, 1.0));
    float ll = dot(textureGrad(texture1, vec2(fract(u), g.y), dFdx(g), dFdy(g)).rgb, vec3(0.30, 0.59, 0.11));
    vec3 night = tex * vec3(0.09, 0.11, 0.19) + vec3(1.0, 0.74, 0.42) * pow(ll, 0.85) * 1.9 * nightAmt;
    vec3 col = mix(night, lit, day);
    col += vec3(0.35, 0.12, 0.02) * exp(-pow(d / 0.08, 2.0)) * 0.20;
    finalColor = vec4(col, 1.0);
})";

inline const char* FS_NIGHT_OVERLAY = R"(#version 330
in vec2 uv;
uniform vec3 sunEcef; uniform vec2 center; uniform vec2 span;
out vec4 finalColor;
void main(){
    float u = center.x + (uv.x - 0.5) * span.x;
    float v = center.y + (uv.y - 0.5) * span.y;
    if (v < 0.0 || v > 1.0) { finalColor = vec4(0.0); return; }
    float lon = (u - 0.5) * 6.2831853;
    float lat = atan(sinh(3.1415927 * (1.0 - 2.0 * v)));
    vec3 n = vec3(cos(lat) * cos(lon), cos(lat) * sin(lon), sin(lat));
    float d = dot(n, sunEcef);
    float night = smoothstep(0.08, -0.08, d);
    float twilight = exp(-pow(d / 0.07, 2.0));
    vec4 col = vec4(0.01, 0.02, 0.04, night * 0.50);
    col += vec4(0.28, 0.36, 0.48, twilight * 0.12);  // a cool steel band along the terminator, not a sunset
    finalColor = col;
})";

// ---- post-processing: bloom, sun lens flare, FXAA, tone mapping and vignette -------------------------------------------------
// The default raylib vertex shader feeds these (fragTexCoord). Every texture here is stored the way raylib stores render textures,
// so all of them are sampled with the same coordinates and no flipping is needed inside the shaders.
inline const char* FS_BRIGHT = R"(#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0; uniform vec2 texel;
out vec4 finalColor;
void main(){
    vec3 c = texture(texture0, fragTexCoord + texel * vec2(-0.5, -0.5)).rgb + texture(texture0, fragTexCoord + texel * vec2(0.5, -0.5)).rgb
           + texture(texture0, fragTexCoord + texel * vec2(-0.5, 0.5)).rgb + texture(texture0, fragTexCoord + texel * vec2(0.5, 0.5)).rgb;
    c *= 0.25;
    float m = max(c.r, max(c.g, c.b));
    float k = smoothstep(0.74, 1.08, m);        // soft knee: only the brightest things glow
    finalColor = vec4(c * k, 1.0);
})";

inline const char* FS_BLUR = R"(#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0; uniform vec2 dir;
out vec4 finalColor;
void main(){
    vec3 c = texture(texture0, fragTexCoord).rgb * 0.2270270270;
    c += (texture(texture0, fragTexCoord + dir * 1.3846153846).rgb + texture(texture0, fragTexCoord - dir * 1.3846153846).rgb) * 0.3162162162;
    c += (texture(texture0, fragTexCoord + dir * 3.2307692308).rgb + texture(texture0, fragTexCoord - dir * 3.2307692308).rgb) * 0.0702702703;
    finalColor = vec4(c, 1.0);
})";

inline const char* FS_FX = R"(#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0; uniform sampler2D bloomA; uniform sampler2D bloomB;
uniform vec2 res; uniform float bloomAmt; uniform float vignette; uniform vec2 sunPos; uniform float sunAmt; uniform float aa;
out vec4 finalColor;
const vec3 LUMA = vec3(0.299, 0.587, 0.114);
vec3 fxaa(vec2 uv, vec2 px){
    vec3 nw = texture(texture0, uv + vec2(-1.0, -1.0) * px).rgb, ne = texture(texture0, uv + vec2(1.0, -1.0) * px).rgb;
    vec3 sw = texture(texture0, uv + vec2(-1.0, 1.0) * px).rgb, se = texture(texture0, uv + vec2(1.0, 1.0) * px).rgb;
    vec3 m = texture(texture0, uv).rgb;
    float lNW = dot(nw, LUMA), lNE = dot(ne, LUMA), lSW = dot(sw, LUMA), lSE = dot(se, LUMA), lM = dot(m, LUMA);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE))), lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    if (lMax - lMin < max(0.05, lMax * 0.2)) return m;       // flat areas and faint detail stay untouched
    vec2 d = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * 0.03125, 1.0 / 128.0);
    d = clamp(d / (min(abs(d.x), abs(d.y)) + reduce), vec2(-6.0), vec2(6.0)) * px;
    vec3 a = 0.5 * (texture(texture0, uv + d * (1.0 / 3.0 - 0.5)).rgb + texture(texture0, uv + d * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(texture0, uv + d * -0.5).rgb + texture(texture0, uv + d * 0.5).rgb);
    float lB = dot(b, LUMA);
    return (lB < lMin || lB > lMax) ? a : b;
}
vec3 aces(vec3 x){ return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main(){
    vec2 uv = fragTexCoord, px = 1.0 / res;
    vec3 c = aa > 0.5 ? fxaa(uv, px) : texture(texture0, uv).rgb;   // labels drawn inside the scene stay crisp when aa is off
    vec3 bl = texture(bloomA, uv).rgb * 0.75 + texture(bloomB, uv).rgb * 1.10;
    c += bl * bloomAmt;
    if (sunAmt > 0.001) {
        vec2 asp = vec2(res.x / res.y, 1.0), dd = (uv - sunPos) * asp;
        float r = length(dd);
        float glow = exp(-r * 4.5) * 0.30 + exp(-r * 16.0) * 0.55 + exp(-r * 60.0) * 0.9;
        float streak = exp(-abs(dd.y) * 70.0) * exp(-abs(dd.x) * 2.4) * 0.40;
        vec3 fl = vec3(1.0, 0.86, 0.62) * (glow + streak);
        vec2 axis = vec2(0.5) - sunPos;
        for (int i = 1; i <= 3; i++) {                        // ghosts along the line through the screen centre
            float k = 0.55 * float(i);
            vec2 gp = sunPos + axis * k;
            float gr = length((uv - gp) * asp);
            float ring = exp(-pow((gr - 0.045 * float(i)) * 38.0, 2.0)) * 0.10;
            float disc = exp(-gr * 22.0) * 0.07;
            fl += (i == 1 ? vec3(0.55, 0.75, 1.0) : i == 2 ? vec3(1.0, 0.7, 0.45) : vec3(0.6, 1.0, 0.8)) * (ring + disc);
        }
        c += fl * sunAmt;
    }
    vec3 tm = aces(c * 1.06);
    c = mix(c, tm, 0.55);                                      // a filmic shoulder without losing the app's colour balance
    float l = dot(c, LUMA);
    c = mix(vec3(l), c, 1.10);                                 // a touch more colour
    vec2 q = (uv - 0.5) * vec2(1.0, 0.92);
    c *= mix(1.0, smoothstep(0.95, 0.30, length(q)), vignette);
    finalColor = vec4(c, 1.0);
})";

// A procedural Milky Way for the background of the globe and solar-system views. Each pixel's view ray is converted to galactic
// coordinates, so the bright bulge sits toward Sagittarius, the band follows the galactic plane and the Great Rift runs along it.
inline const char* FS_MILKYWAY = R"(#version 330
uniform vec3 camFwd; uniform vec3 camRight; uniform vec3 camUp; uniform vec2 tanHalf; uniform vec2 res;
uniform vec3 galCentre; uniform vec3 galPole; uniform vec3 galE90; uniform float amt;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p){ float a = 0.5, s = 0.0; for (int i = 0; i < 5; i++) { s += a * noise(p); p = p * 2.07 + vec3(1.7, 9.2, 3.1); a *= 0.5; } return s; }
void main(){
    vec2 uv = gl_FragCoord.xy / res;
    vec3 d = normalize(camFwd + (uv.x - 0.5) * 2.0 * tanHalf.x * camRight + (uv.y - 0.5) * 2.0 * tanHalf.y * camUp);
    float b = asin(clamp(dot(d, galPole), -1.0, 1.0));
    float l = atan(dot(d, galE90), dot(d, galCentre));
    float bulge = pow(max(cos(l), 0.0), 3.0);
    float width = 0.13 + 0.13 * bulge;
    float band = exp(-pow(b / width, 2.0));
    float core = exp(-pow(b / 0.05, 2.0)) * (0.25 + 1.0 * bulge);
    float n1 = fbm(d * 4.0), n2 = fbm(d * 13.0 + 3.0), n3 = fbm(d * 40.0 + 7.0);
    float lane = exp(-pow((b - 0.012) / (0.035 + 0.03 * bulge), 2.0)) * smoothstep(0.38, 0.62, n1 + 0.25 * n2);  // the Great Rift and dust lanes
    float I = (band * 0.50 + core * 0.85) * (0.55 + 0.85 * n2) * (1.0 - 0.80 * lane);
    I += band * 0.35 * smoothstep(0.55, 0.85, n3) * (1.0 - lane);                                                 // unresolved star clouds
    vec3 tint = mix(vec3(0.50, 0.60, 0.95), vec3(1.0, 0.80, 0.52), clamp(bulge * 1.3, 0.0, 1.0));
    vec3 col = vec3(0.008, 0.012, 0.032) + tint * I * amt;
    finalColor = vec4(col, 1.0);
})";

// Aurora: drawn on thin additive shells just above the planet, sampling a texture built from the NOAA OVATION grid (one texel per
// degree). Streaky noise gives the curtains their structure, and the glow is strongest toward the limb where curtains are seen edge-on.
inline const char* FS_AURORA = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform sampler2D texture0; uniform vec3 sunDir; uniform vec3 viewPos; uniform float t; uniform float layer;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
void main(){
    float p = texture(texture0, uv).r;
    if (p < 0.02) discard;
    vec3 N = normalize(nrm), V = normalize(viewPos - wpos);
    float lon = (uv.x - 0.5) * 6.2831853, lat = (0.5 - uv.y) * 3.1415927;
    float ndv = max(dot(N, V), 0.0);
    float curtains = noise(vec3(lon * 38.0 + layer * 3.0, lat * 14.0, t * 0.35 + layer));            // slow ripples along the oval
    float rays = pow(noise(vec3(lon * 190.0, lat * 22.0, t * 0.9 + layer * 5.0)), 1.6);                // fine vertical rays
    float I = smoothstep(0.05, 0.85, p) * (0.35 + 1.00 * curtains) * (0.62 + 0.80 * rays);
    I *= 0.45 + 1.35 * pow(1.0 - ndv, 1.4);                                                            // brighter where seen edge-on
    float night = 1.0 - smoothstep(-0.08, 0.22, dot(N, sunDir));                                      // washed out by daylight
    vec3 green = vec3(0.12, 1.0, 0.42), violet = vec3(0.78, 0.22, 0.95);
    vec3 col = mix(green, violet, smoothstep(0.50, 1.0, p) * (0.35 + 0.35 * layer));
    finalColor = vec4(col * I * night * (layer > 0.5 ? 0.55 : 0.85), 1.0);
})";
