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
uniform float cloudT; uniform float cloudAmt; uniform float specAmt; uniform float tm;
uniform sampler2D texture2; uniform float reliefAmt; uniform float dayPx; uniform float nightPx;
uniform sampler2D texture1; uniform float nightAmt;
uniform vec3 moonPos; uniform float eclipseOn;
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
    float fwUv = fwidth(uv.x);
    float dDay = 1.0 - smoothstep(0.15, 1.0, fwUv * dayPx);          // how far the day map is magnified beyond its own pixels (0 = sharp, 1 = very blurry)
    float dNight = 1.0 - smoothstep(0.15, 1.0, fwUv * nightPx);
    float water = smoothstep(0.015, 0.07, tex.b - max(tex.r * 1.05, tex.g * 0.95));
    float lum = dot(tex, vec3(0.299, 0.587, 0.114));
    tex = mix(vec3(lum), tex, 1.18);
    float lon = (uv.x - 0.5) * 6.2831853, lat = (0.5 - uv.y) * 3.1415927;
    vec3 sp = vec3(cos(lat) * cos(lon), sin(lat), -cos(lat) * sin(lon));
    if (dDay > 0.01) {                                                 // fine procedural grain where the imagery has run out of pixels
        float f0 = dayPx * 0.25;
        float dn = 0.55 * noise(sp * f0) + 0.30 * noise(sp * f0 * 2.7 + 5.1) + 0.15 * noise(sp * f0 * 7.3 + 9.7);
        tex *= 1.0 + (dn - 0.5) * mix(0.40, 0.10, water) * dDay;
    }
    float cl = 0.0, shadow = 0.0;
    if (cloudAmt > 0.0) {
        cl = clouds(sp) * cloudAmt;
        shadow = clouds(normalize(sp + sunObj * 0.018)) * cloudAmt;
    }
    // Relief: the imagery's brightness stands in for height, so ridges and valleys pick up light and shade near the terminator
    vec3 dp1 = dFdx(wpos), dp2 = dFdy(wpos); vec2 du1 = dFdx(uv), du2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N), dp1perp = cross(N, dp1);
    vec3 Tg = dp2perp * du1.x + dp1perp * du2.x, Bt = dp2perp * du1.y + dp1perp * du2.y;
    float inv = inversesqrt(max(max(dot(Tg, Tg), dot(Bt, Bt)), 1e-20));
    float hE, hW, hN, hS, kRelief;
    float reliefShadow = 1.0;
    if (reliefAmt > 0.5) {                                     // real elevation (NASA ASTER GDEM), decoded and smoothed at start-up
        vec2 st = vec2(1.0 / 2048.0, 1.0 / 1024.0);
        hE = texture(texture2, uv + vec2(st.x, 0.0)).r; hW = texture(texture2, uv - vec2(st.x, 0.0)).r;
        hN = texture(texture2, uv - vec2(0.0, st.y)).r; hS = texture(texture2, uv + vec2(0.0, st.y)).r;
        kRelief = 26.0 * reliefAmt;
        // Directional terrain self-shadowing near the terminator
        if (d > -0.05 && d < 0.45) {
            float h0 = texture(texture2, uv).r;
            vec2 sunUv = vec2(dot(sunDir, normalize(Tg * inv)), dot(sunDir, normalize(Bt * inv)));
            float sunElev = max(d, 0.02);
            float occ = 0.0;
            for (int s = 1; s <= 2; s++) {
                float hs = texture(texture2, uv + sunUv * st * float(s) * 3.0).r;
                occ = max(occ, (hs - h0) * 6.5 - sunElev * float(s) * 0.7);
            }
            reliefShadow = 1.0 - clamp(occ, 0.0, 0.65) * (1.0 - water);
        }
    } else {                                                   // otherwise the imagery's own brightness stands in for height
        vec2 st = vec2(1.0 / 2600.0, 1.0 / 2600.0);
        hE = dot(texture(texture0, uv + vec2(st.x, 0.0)).rgb, vec3(0.33)); hW = dot(texture(texture0, uv - vec2(st.x, 0.0)).rgb, vec3(0.33));
        hN = dot(texture(texture0, uv - vec2(0.0, st.y)).rgb, vec3(0.33)); hS = dot(texture(texture0, uv + vec2(0.0, st.y)).rgb, vec3(0.33));
        kRelief = 5.0;
    }
    vec3 Np = normalize(N - (Tg * inv) * (hE - hW) * kRelief * (1.0 - water) - (Bt * inv) * (hS - hN) * kRelief * (1.0 - water));
    float diff = max(mix(d, dot(Np, sunDir), 0.85), 0.0) * reliefShadow;
    float eclipseFactor = 0.0;
    if (eclipseOn > 0.5) {
        vec3 toM = moonPos - wpos;
        float dM = length(toM);
        if (dot(toM, sunDir) > 0.0 && dM > 2.0) {
            float rM = 1.7374 / dM, rS = 0.00465;
            float sep = acos(clamp(dot(toM / dM, sunDir), -1.0, 1.0));
            if (sep < rM + rS) {
                eclipseFactor = 1.0 - smoothstep(abs(rM - rS), rM + rS, sep);
            }
        }
    }
    float ndvE = max(dot(N, V), 0.0);
    tex = mix(tex, tex * vec3(0.62, 0.80, 1.05), water * 0.55);                                  // deeper, richer ocean
    vec3 lit = tex * (0.045 + diff * 1.30 * (1.0 - 0.94 * eclipseFactor)) * (1.0 - 0.38 * shadow);
    lit += tex * vec3(0.18, 0.06, 0.02) * eclipseFactor * day * 0.45;                              // warm totality/penumbra scatter
    lit += vec3(0.20, 0.38, 0.75) * pow(1.0 - ndvE, 4.0) * water * (1.0 - cl) * day * (1.0 - 0.85 * eclipseFactor) * 0.55;       // sky reflected at grazing angles
    vec3 H = normalize(sunDir + V);
    vec3 q1 = sp * 320.0, q2 = sp * 1100.0;
    vec3 wv = 0.65 * (vec3(noise(q1 + vec3(tm * 0.5, 0.0, 0.0)), noise(q1 + vec3(7.7, tm * 0.45, 0.0)), noise(q1 + vec3(3.1, 0.0, tm * 0.4))) - 0.5)
            + 0.35 * (vec3(noise(q2 + vec3(tm * 0.9, 0.0, 0.0)), noise(q2 + vec3(5.3, tm * 0.8, 0.0)), noise(q2 + vec3(1.9, 0.0, tm * 0.7))) - 0.5);
    vec3 Nw = normalize(N + wv * 0.05);                                                           // wave facets break the sun glint into sparkles
    float glint = (pow(max(dot(Nw, H), 0.0), 220.0) * 0.9 + pow(max(dot(N, H), 0.0), 28.0) * 0.10) * specAmt * water * (1.0 - cl);
    lit += vec3(1.0, 0.93, 0.80) * glint * 0.85 * day * (1.0 - eclipseFactor);
    float ll = dot(texture(texture1, uv).rgb, vec3(0.30, 0.59, 0.11));
    ll *= 0.86 + 0.28 * noise(sp * 420.0 + vec3(tm * 1.5));
    if (dNight > 0.01) {                                               // magnified city lights break up into individual points instead of blocky blobs
        float fn = nightPx * 0.55;
        float sparkle = 0.25 + 1.5 * pow(noise(sp * fn), 1.6) * (0.6 + 0.8 * noise(sp * fn * 2.9 + 3.3));
        ll *= mix(1.0, sparkle, dNight * smoothstep(0.05, 0.5, ll));
    }                                        // city lights shimmer
    vec3 night = tex * vec3(0.075, 0.095, 0.16) + vec3(1.0, 0.74, 0.42) * pow(ll, 0.85) * 2.1 * nightAmt * (1.0 - cl * 0.9);
    float storm = smoothstep(0.62, 0.9, cl) * (1.0 - day);                                         // lightning flickering inside night-side storm clouds
    vec3 cell = floor(sp * 70.0); float tick = floor(tm * 4.0);
    night += vec3(0.85, 0.90, 1.0) * step(0.994, hash(cell + tick)) * step(0.5, hash(cell * 1.7 + tick)) * storm * (0.6 + 0.8 * noise(sp * 260.0)) * 2.2;
    vec3 col = mix(night, lit, day);
    vec3 warm = mix(vec3(1.0, 0.55, 0.38), vec3(1.0), smoothstep(0.02, 0.36, d));                  // clouds blush at sunrise and sunset
    float edge = cl - shadow;                                                                      // thicker than the sun-side neighbour: the far, shaded flank of a cloud
    float volume = 1.0 - 0.42 * clamp(edge * 2.2, 0.0, 1.0) + 0.30 * clamp(-edge * 2.2, 0.0, 1.0);   // and its sun-facing flank glows
    vec3 cloudCol = mix(vec3(0.045, 0.055, 0.085), vec3(0.20 + diff * 0.95) * warm * volume, day);
    cloudCol += vec3(1.0, 0.85, 0.65) * pow(1.0 - ndvE, 3.0) * 0.18 * cl * day * smoothstep(0.0, 0.5, d);   // sunlit silhouette edges at the limb
    col = mix(col, cloudCol, cl * 0.93);
    col += vec3(0.35, 0.12, 0.02) * exp(-pow(d / 0.12, 2.0)) * 0.25;
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    col += vec3(0.20, 0.45, 1.0) * rim * (0.15 + 0.85 * day) * 0.6;
    col += vec3(0.05, 0.28, 0.14) * pow(1.0 - max(dot(N, V), 0.0), 4.0) * (1.0 - day) * 0.5;      // faint airglow on the night limb
    finalColor = vec4(col, 1.0);
})";

inline const char* FS_ATMO = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform vec3 sunDir; uniform vec3 viewPos; uniform float planetR;
out vec4 finalColor;
// Ray-marched single scattering through a thin shell: Rayleigh (blue, and red where sunlight grazes the terminator) plus a forward Mie lobe.
vec2 sphereHit(vec3 ro, vec3 rd, float R){
    float b = dot(ro, rd), c = dot(ro, ro) - R * R, h = b * b - c;
    if (h < 0.0) return vec2(1e9, -1e9);
    h = sqrt(h); return vec2(-b - h, -b + h);
}
void main(){
    vec3 rd = normalize(wpos - viewPos);
    float Ro = planetR * 1.035, Ri = planetR;
    vec2 ho = sphereHit(viewPos, rd, Ro), hi = sphereHit(viewPos, rd, Ri);
    float t0 = max(ho.x, 0.0), t1 = ho.y;
    float overPlanet = 1.0;
    if (hi.y > 0.0 && hi.x > 0.0) { t1 = min(t1, hi.x); overPlanet = 0.16; }   // the ray ends on the planet: only a light veil over the surface
    if (t1 <= t0) discard;
    const int N = 10;
    float dt = (t1 - t0) / float(N);
    float cosT = dot(rd, sunDir);
    float rayleigh = 0.75 * (1.0 + cosT * cosT);
    float g = 0.78, mie = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * cosT, 1.5) * 0.06;
    vec3 acc = vec3(0.0); float depth = 0.0;
    for (int i = 0; i < N; i++) {
        vec3 p = viewPos + rd * (t0 + (float(i) + 0.5) * dt);
        float h = clamp((length(p) - Ri) / (Ro - Ri), 0.0, 1.0);
        float dens = exp(-h * 4.2);
        float mu = dot(normalize(p), sunDir);
        float sunUp = smoothstep(-0.22, 0.10, mu);                   // sunlight reaching this point
        vec3 sunCol = mix(vec3(1.0, 0.36, 0.12), vec3(1.0, 0.95, 0.88), smoothstep(-0.02, 0.45, mu));
        depth += dens * dt;
        vec3 scatter = vec3(0.16, 0.42, 1.0) * rayleigh + vec3(1.0, 0.85, 0.7) * mie;
        acc += scatter * sunCol * sunUp * dens * dt * exp(-depth * 3.0);
    }
    vec3 col = acc * 70.0 / planetR * overPlanet;
    col += vec3(0.01, 0.03, 0.08) * (1.0 - smoothstep(-0.3, 0.1, dot(normalize(wpos), sunDir)) * 0.0) * min(depth * 6.0 / planetR, 1.0) * 0.5;   // faint glow on the night limb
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
uniform vec3 sunDir; uniform vec3 earthPos; uniform float earthR;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p){ float a = 0.5, s = 0.0; for (int i = 0; i < 4; i++) { s += a * noise(p); p = p * 2.07 + vec3(1.7, 9.2, 3.1); a *= 0.5; } return s; }
float craterLayer(vec3 p, float scale){
    vec3 q = p * scale;
    vec3 cell = floor(q), f = fract(q);
    float dMin = 1.0;
    for (int z = -1; z <= 1; z++) for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec3 g = vec3(float(x), float(y), float(z));
        vec3 o = vec3(hash(cell + g), hash(cell + g + 17.3), hash(cell + g + 31.7));
        float d = length(g + o * 0.75 - f);
        dMin = min(dMin, d);
    }
    float bowl = smoothstep(0.0, 0.42, dMin);
    float rim = exp(-pow((dMin - 0.42) * 8.5, 2.0)) * 0.35;
    return (bowl - 0.6) * 0.5 + rim;
}
void main(){
    vec3 N = normalize(nrm);
    float lon = (uv.x - 0.5) * 6.2831853, lat = (0.5 - uv.y) * 3.1415927;
    vec3 sp = vec3(cos(lat) * cos(lon), sin(lat), -cos(lat) * sin(lon));
    float maria = smoothstep(0.46, 0.64, fbm(sp * 2.4 + vec3(2.1, 0.7, 4.3)));
    float detail = fbm(sp * 14.0);
    float cr = craterLayer(sp, 4.5) * 0.6 + craterLayer(sp, 12.0) * 0.4;
    vec3 T = normalize(cross(abs(N.y) < 0.9 ? vec3(0,1,0) : vec3(1,0,0), N));
    vec3 B = cross(N, T);
    float crX = craterLayer(sp + T * 0.015, 4.5) * 0.6 + craterLayer(sp + T * 0.015, 12.0) * 0.4;
    float crY = craterLayer(sp + B * 0.015, 4.5) * 0.6 + craterLayer(sp + B * 0.015, 12.0) * 0.4;
    vec3 Np = normalize(N - T * (crX - cr) * 1.8 - B * (crY - cr) * 1.8);
    float d = max(dot(Np, sunDir), 0.0);
    vec3 base = mix(vec3(0.68, 0.66, 0.63), vec3(0.26, 0.27, 0.30), maria) * (0.78 + 0.38 * detail);
    base *= (0.90 + 0.25 * cr);
    // Lunar eclipse: check if wpos is inside Earth's shadow cone
    float eclipse = 0.0;
    vec3 toE = earthPos - wpos;
    float proj = dot(toE, sunDir);
    if (proj > 0.0) {
        float perp = length(toE - sunDir * proj);
        float umbraR = max(0.5, earthR * 0.98 - proj * 0.00465);
        float penR = earthR * 1.04 + proj * 0.00465;
        eclipse = 1.0 - smoothstep(umbraR, penR, perp);
    }
    // Earthshine on the night side (cool blue-grey glow from sunlit Earth)
    vec3 earthDir = normalize(earthPos - wpos);
    float earthLit = max(dot(N, earthDir), 0.0) * clamp(0.5 - 0.5 * dot(earthDir, sunDir), 0.05, 1.0);
    vec3 col = base * (d * 1.25 * (1.0 - 0.94 * eclipse));
    col += base * vec3(0.45, 0.11, 0.03) * eclipse * max(dot(N, sunDir), 0.0) * 0.65;  // Blood-Moon copper glow
    col += base * vec3(0.14, 0.19, 0.28) * earthLit * 0.09 * (1.0 - 0.7 * eclipse);
    finalColor = vec4(col, 1.0);
})";

// Physically based twilight/day/night sky dome shader for Mode::Sky (horizontal E, N, U frame)
inline const char* FS_SKY = R"(#version 330
uniform vec3 camFwd; uniform vec3 camRight; uniform vec3 camUp; uniform vec2 tanHalf; uniform vec2 res;
uniform vec3 sunDir; uniform float skyExposure;
out vec4 finalColor;
void main(){
    vec2 uv = gl_FragCoord.xy / res;
    vec3 rd = normalize(camFwd + (uv.x - 0.5) * 2.0 * tanHalf.x * camRight + (uv.y - 0.5) * 2.0 * tanHalf.y * camUp);
    float elev = rd.z;
    if (elev < -0.02) { finalColor = vec4(0.02, 0.025, 0.035, 1.0); return; }
    float sunElev = sunDir.z;
    float day = smoothstep(-0.14, 0.22, sunElev);
    float twi = exp(-pow((sunElev + 0.04) / 0.10, 2.0));
    float mu = dot(rd, sunDir);
    float zen = clamp(elev, 0.0, 1.0);
    // Rayleigh sky gradient + Mie forward sun glow + Belt of Venus anti-solar twilight arch
    vec3 nightZen = vec3(0.006, 0.012, 0.032), nightHor = vec3(0.025, 0.040, 0.085);
    vec3 dayZen = vec3(0.09, 0.28, 0.68), dayHor = vec3(0.45, 0.68, 0.92);
    vec3 col = mix(mix(nightHor, nightZen, pow(zen, 0.45)), mix(dayHor, dayZen, pow(zen, 0.55)), day);
    // Twilight warm band toward sun and pink Belt of Venus opposite sun
    float sunSide = smoothstep(-0.3, 0.9, mu);
    float horBand = exp(-max(elev, 0.0) * 6.5);
    col += vec3(0.95, 0.38, 0.12) * twi * horBand * sunSide * 0.75;
    col += vec3(0.55, 0.22, 0.42) * twi * exp(-pow((elev - 0.06) / 0.09, 2.0)) * (1.0 - sunSide) * 0.45;
    // Mie solar aureole
    float mie = pow(max(mu, 0.0), 16.0) * 0.35 + pow(max(mu, 0.0), 180.0) * 0.85;
    col += mix(vec3(1.0, 0.55, 0.25), vec3(1.0, 0.95, 0.85), day) * mie * smoothstep(-0.12, 0.08, sunElev);
    finalColor = vec4(col * skyExposure, 1.0);
})";

// Long-exposure astrophotography trail accumulation shader
inline const char* FS_TRAIL_BLEND = R"(#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0; uniform sampler2D prevTex; uniform float decay;
out vec4 finalColor;
void main(){
    vec3 cur = texture(texture0, fragTexCoord).rgb;
    vec3 prev = texture(prevTex, fragTexCoord).rgb * decay;
    finalColor = vec4(max(cur, prev), 1.0);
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

// Sun and planets for the solar-system view: one shader draws a lit sphere (or the Sun with its corona, or Saturn with its rings) into a
// square quad around the body. kind: 0 Mercury .. 7 Neptune, 8 Sun. lightDir points toward the Sun in view space (y up).
inline const char* FS_BODY = R"(#version 330
uniform vec2 center; uniform float radius; uniform float scaleF; uniform float screenH;
uniform vec3 lightDir; uniform int kind; uniform float spin; uniform float t; uniform float ringOuter;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p){ float a = 0.5, s = 0.0; for (int i = 0; i < 5; i++) { s += a * noise(p); p = p * 2.03 + vec3(1.7, 9.2, 3.1); a *= 0.5; } return s; }
vec3 surface(int k, vec3 sp, float lat, float lon, out float rim, out vec3 rimCol){
    rim = 0.0; rimCol = vec3(0.4, 0.6, 1.0);
    if (k == 0) { float n = fbm(sp * 7.0); float c = smoothstep(0.62, 0.8, fbm(sp * 16.0)); return vec3(0.56, 0.53, 0.50) * (0.6 + 0.8 * n) * (1.0 - 0.35 * c); }
    if (k == 1) { float sw = fbm(sp * 3.0 + vec3(0.0, fbm(sp * 6.0 + t * 0.03) * 1.5, 0.0)); rim = 0.9; rimCol = vec3(1.0, 0.85, 0.5); return mix(vec3(0.95, 0.80, 0.50), vec3(0.98, 0.93, 0.72), sw); }
    if (k == 2) {
        float land = fbm(sp * 2.6 + 4.0);
        vec3 ocean = mix(vec3(0.02, 0.10, 0.34), vec3(0.05, 0.28, 0.62), fbm(sp * 9.0));
        vec3 ground = mix(vec3(0.16, 0.36, 0.14), vec3(0.50, 0.40, 0.24), smoothstep(0.55, 0.75, fbm(sp * 5.0)));
        vec3 c = mix(ocean, ground, smoothstep(0.52, 0.58, land));
        c = mix(c, vec3(0.92, 0.95, 1.0), smoothstep(1.05, 1.35, abs(lat)));
        float cl = smoothstep(0.50, 0.78, fbm(sp * 5.0 + vec3(t * 0.02, 0.0, 0.0) + fbm(sp * 2.0) * 0.8));
        rim = 1.0; rimCol = vec3(0.35, 0.60, 1.0);
        return mix(c, vec3(0.97), cl * 0.92);
    }
    if (k == 3) {
        float n = fbm(sp * 4.0); float maria = smoothstep(0.55, 0.70, fbm(sp * 2.4 + 7.0));
        vec3 c = mix(vec3(0.74, 0.40, 0.21), vec3(0.80, 0.52, 0.30), n); c = mix(c, vec3(0.34, 0.20, 0.15), maria * 0.8);
        c = mix(c, vec3(0.95, 0.97, 1.0), smoothstep(1.28, 1.42, abs(lat)));
        rim = 0.35; rimCol = vec3(0.9, 0.6, 0.45); return c;
    }
    if (k == 4) {
        float w = fbm(vec3(lon * 1.2, lat * 4.0, 0.0)) * 2.4;
        float b = sin(lat * 15.0 + w) * 0.5 + 0.5;
        vec3 c = mix(vec3(0.92, 0.85, 0.72), vec3(0.58, 0.36, 0.24), smoothstep(0.35, 0.8, b));
        c = mix(c, vec3(0.80, 0.62, 0.45), fbm(vec3(lon * 6.0, lat * 22.0, 3.0)) * 0.5);
        float dl = atan(sin(lon - 0.7), cos(lon - 0.7));
        float d = length(vec2(dl * cos(lat), (lat + 0.40) * 1.9));
        c = mix(c, vec3(0.78, 0.30, 0.18), smoothstep(0.30, 0.10, d) * 0.85);   // the Great Red Spot
        rim = 0.25; rimCol = vec3(0.9, 0.8, 0.65); return c;
    }
    if (k == 5) {
        float w = fbm(vec3(lon * 1.0, lat * 3.0, 5.0)) * 1.2;
        float b = sin(lat * 20.0 + w) * 0.5 + 0.5;
        rim = 0.25; rimCol = vec3(0.95, 0.85, 0.6);
        return mix(vec3(0.86, 0.76, 0.52), vec3(0.95, 0.88, 0.68), b) * (0.92 + 0.12 * fbm(vec3(lon * 5.0, lat * 18.0, 1.0)));
    }
    if (k == 6) { float b = sin(lat * 9.0 + fbm(sp * 3.0)) * 0.5 + 0.5; rim = 0.7; rimCol = vec3(0.5, 0.95, 1.0); return mix(vec3(0.55, 0.82, 0.88), vec3(0.64, 0.90, 0.93), b); }
    float w = fbm(vec3(lon * 1.5, lat * 5.0, 9.0)) * 1.6;
    vec3 c = mix(vec3(0.13, 0.24, 0.78), vec3(0.24, 0.42, 0.92), sin(lat * 12.0 + w) * 0.5 + 0.5);
    float dl = atan(sin(lon - 1.2), cos(lon - 1.2)); c = mix(c, vec3(0.05, 0.10, 0.45), smoothstep(0.32, 0.12, length(vec2(dl * cos(lat), (lat + 0.30) * 2.0))) * 0.8);
    c += vec3(0.6) * smoothstep(0.66, 0.85, fbm(vec3(lon * 3.0, lat * 26.0, 4.0))) * 0.35;
    rim = 0.8; rimCol = vec3(0.4, 0.6, 1.0); return c;
}
void main(){
    vec2 f = gl_FragCoord.xy / scaleF; f.y = screenH - f.y;
    vec2 p = (f - center) / radius; p.y = -p.y;
    float rho = length(p), aa = 1.5 / max(radius, 1.0);
    if (kind == 8) {                                                   // the Sun
        float ang = atan(p.y, p.x);
        if (rho >= 1.0) {
            float e = rho - 1.0;
            float fade = 1.0 - smoothstep(2.6, 4.3, rho);
            float glow = (exp(-e * 4.5) * 0.50 + exp(-e * 16.0) * 0.55) * fade;
            float streak = pow(noise(vec3(cos(ang) * 2.5, sin(ang) * 2.5, t * 0.04)), 2.0) * exp(-e * 2.6) * 0.75 * fade;
            float a = clamp(glow + streak, 0.0, 1.0);
            finalColor = vec4(vec3(1.0, 0.74, 0.40) * (glow + streak * 0.9), a);
            return;
        }
        vec3 n = vec3(p, sqrt(max(1.0 - rho * rho, 0.0)));
        float lat = asin(clamp(n.y, -1.0, 1.0)), lon = atan(n.x, n.z) + spin;
        vec3 sp = vec3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
        float mu = n.z;
        float gran = fbm(sp * 22.0 + t * 0.05);
        float cells = fbm(sp * 55.0 - t * 0.08);
        float spots = smoothstep(0.70, 0.78, fbm(sp * 3.2 + 11.0)) * smoothstep(0.65, 0.2, abs(lat));
        float fac = smoothstep(0.35, 0.0, mu) * fbm(sp * 12.0) * 0.5;
        vec3 col = mix(vec3(1.0, 0.36, 0.06), vec3(1.0, 0.93, 0.70), pow(mu, 0.55));
        col *= (0.80 + 0.30 * gran + 0.10 * cells) * (1.0 - 0.72 * spots) + fac;
        finalColor = vec4(col * 0.92, 1.0);
        return;
    }
    float extent = ringOuter > 0.0 ? ringOuter : 1.0;
    bool ring = false; float ringA = 0.0; vec3 ringC = vec3(0.85, 0.78, 0.62); bool front = p.y < 0.0;
    if (ringOuter > 0.0) {
        float R = length(vec2(p.x, p.y / 0.38));
        if (R > 1.25 && R < ringOuter) {
            ring = true;
            ringA = R < 1.5 ? 0.22 : R < 1.92 ? (0.72 + 0.22 * sin(R * 95.0)) : R < 2.02 ? 0.04 : R < 2.20 ? 0.55 : R < 2.23 ? 0.14 : 0.50;
            ringC *= 0.85 + 0.2 * noise(vec3(R * 60.0, 1.0, 2.0));
            ringC *= 0.55 + 0.45 * clamp(abs(lightDir.z) * 0.5 + 0.6, 0.0, 1.0);
        }
    }
    if (rho > 1.0 + aa) { if (ring && ringA > 0.0) finalColor = vec4(ringC, ringA); else discard; return; }
    vec3 n = vec3(p, sqrt(max(1.0 - rho * rho, 0.0)));
    float lat = asin(clamp(n.y, -1.0, 1.0)), lon = atan(n.x, n.z) + spin;
    vec3 sp = vec3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
    float rim; vec3 rimCol;
    vec3 base = surface(kind, sp, lat, lon, rim, rimCol);
    float d = dot(n, normalize(lightDir));
    float lit = smoothstep(-0.06, 0.28, d);
    vec3 col = base * (0.025 + max(d, 0.0) * 1.15);
    float r = pow(1.0 - n.z, 3.0);
    col += rimCol * r * rim * (0.15 + 0.85 * lit) * 0.7;
    col += vec3(0.5, 0.2, 0.08) * exp(-pow(d / 0.12, 2.0)) * 0.10 * rim;     // warm light at the terminator
    float cover = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, rho);
    if (ring && front && ringA > 0.0) { col = mix(col, ringC, ringA); cover = max(cover, ringA); }
    finalColor = vec4(col, cover);
})";

// A thin, high cirrus shell a little above the clouds: it parallaxes against them near the limb and picks up warm light at sunrise and sunset.
inline const char* FS_CIRRUS = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform vec3 sunDir; uniform vec3 viewPos; uniform float cloudT;
uniform vec3 moonPos; uniform float eclipseOn;
out vec4 finalColor;
float hash(vec3 p){ p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3)); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 x){
    vec3 i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float fbm(vec3 p){ float a = 0.5, s = 0.0; for (int i = 0; i < 4; i++) { s += a * noise(p); p = p * 2.07 + vec3(3.1, 1.3, 7.7); a *= 0.5; } return s; }
void main(){
    vec3 N = normalize(nrm), V = normalize(viewPos - wpos);
    float lon = (uv.x - 0.5) * 6.2831853, lat = (0.5 - uv.y) * 3.1415927;
    float w = fbm(vec3(lon * 3.0, lat * 9.0, 0.5));
    float streak = fbm(vec3(lon * 7.0 + cloudT * 2.6 + w * 1.6, lat * 38.0, 2.0));          // stretched east-west like jet-stream wisps
    float band = 0.45 + 0.55 * pow(abs(sin(lat * 2.6 + 0.4)), 1.2);
    float a = smoothstep(0.50, 0.80, streak) * band * 0.55;
    if (a < 0.01) discard;
    float d = dot(N, sunDir);
    float day = smoothstep(-0.10, 0.30, d);
    float eclipseFactor = 0.0;
    if (eclipseOn > 0.5) {
        vec3 toM = moonPos - wpos;
        float dM = length(toM);
        if (dot(toM, sunDir) > 0.0 && dM > 2.0) {
            float rM = 1.7374 / dM, rS = 0.00465;
            float sep = acos(clamp(dot(toM / dM, sunDir), -1.0, 1.0));
            if (sep < rM + rS) eclipseFactor = 1.0 - smoothstep(abs(rM - rS), rM + rS, sep);
        }
    }
    vec3 warm = mix(vec3(1.0, 0.58, 0.40), vec3(1.0), smoothstep(0.02, 0.40, d));
    vec3 col = mix(vec3(0.03, 0.04, 0.07), vec3(0.85 + 0.3 * max(d, 0.0)) * warm * (1.0 - 0.90 * eclipseFactor), day);
    float ndv = max(dot(N, V), 0.0);
    a *= (0.35 + 0.65 * day) * (0.7 + 0.6 * (1.0 - ndv));
    finalColor = vec4(col, a);
})";

// 3D curved slippy-map tile shader for seamless Globe-to-street zoom
inline const char* FS_GLOBE_TILE = R"(#version 330
in vec2 uv; in vec3 nrm; in vec3 wpos;
uniform sampler2D texture0; uniform vec3 sunDir; uniform float tileAlpha; uniform float darkMode;
out vec4 finalColor;
void main(){
    vec3 tex = texture(texture0, uv).rgb;
    if (darkMode > 0.5) {
        float l = dot(tex, vec3(0.299, 0.587, 0.114));
        tex = mix(vec3(0.06, 0.08, 0.12), vec3(0.18, 0.24, 0.32), l);
    }
    float d = dot(normalize(nrm), sunDir);
    float day = smoothstep(-0.15, 0.25, d);
    float shade = mix(0.22, 0.98 * max(d, 0.12) + 0.18, day);
    finalColor = vec4(tex * shade, tileAlpha);
})";
