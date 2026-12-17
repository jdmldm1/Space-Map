#pragma once
// Seamless 3D curved slippy-tile streaming on the Globe when zooming close to the surface.
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "tiles.hpp"

namespace globe_tiles {

inline double tileLon(int x, int z) { return (double)x / (double)(1 << z) * 360.0 - 180.0; }
inline double tileLat(int y, int z) {
    const double n = PI - 2.0 * PI * (double)y / (double)(1 << z);
    return 180.0 / PI * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}

inline Vector3 ecefPoint(double latDeg, double lonDeg, float r) {
    const double lat = latDeg * (PI / 180.0), lon = lonDeg * (PI / 180.0);
    return { (float)(r * std::cos(lat) * std::cos(lon)),
             (float)(r * std::sin(lat)),
             (float)(-r * std::cos(lat) * std::sin(lon)) };
}

class GlobeTileRenderer {
public:
    void draw(TileCache& tiles, int baseLayer, bool darkMode, Shader tileSh, int sunLoc, int alphaLoc, int darkLoc,
              Vector3 sunDir, Vector3 camPos, Vector3 camTarget, float earthR, double earthRotRad, float masterAlpha) {
        if (masterAlpha <= 0.01f || baseLayer < 0) return;

        // Determine look-at surface point in Earth-fixed coordinates
        Vector3 dir = Vector3Length(camTarget) > 0.1f ? Vector3Normalize(camTarget) : Vector3Normalize(camPos);
        const float alt = std::max(0.005f, Vector3Distance(camPos, Vector3Scale(dir, earthR)));
        if (alt > 1.5f) return;

        const float fade = std::clamp((1.5f - alt) / 0.7f, 0.0f, 1.0f) * masterAlpha;
        if (fade <= 0.01f) return;

        // Convert world dir -> Earth-fixed lat/lon
        const double c = std::cos(-earthRotRad), s = std::sin(-earthRotRad);
        const double ex = dir.x * c - dir.z * s;
        const double ez = dir.x * s + dir.z * c;
        const double ey = std::clamp((double)dir.y, -1.0, 1.0);
        const double lat = std::asin(ey) * (180.0 / PI);
        const double lon = std::atan2(-ez, ex) * (180.0 / PI);

        // Choose zoom level based on altitude (earthR = 6.371 -> 1 unit = 1000 km)
        int z = 4;
        if (alt < 1.4f) z = 5;
        if (alt < 0.75f) z = 6;
        if (alt < 0.38f) z = 7;
        if (alt < 0.18f) z = 8;
        if (alt < 0.09f) z = 9;
        if (alt < 0.045f) z = 10;
        if (alt < 0.022f) z = 11;
        if (alt < 0.011f) z = 12;

        const int n = 1 << z;
        const int cx = std::clamp((int)std::floor((lon + 180.0) / 360.0 * n), 0, n - 1);
        const double latRad = std::clamp(lat, -85.0, 85.0) * (PI / 180.0);
        const int cy = std::clamp((int)std::floor((1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / PI) / 2.0 * n), 0, n - 1);

        const int rad = 1;
        const float rPatch = earthR * 1.0005f;
        const float darkF = darkMode ? 1.0f : 0.0f;

        SetShaderValue(tileSh, sunLoc, &sunDir, SHADER_UNIFORM_VEC3);
        SetShaderValue(tileSh, darkLoc, &darkF, SHADER_UNIFORM_FLOAT);

        rlPushMatrix();
        rlRotatef((float)(earthRotRad * 180.0 / PI), 0.0f, 1.0f, 0.0f);
        BeginShaderMode(tileSh);
        rlDisableBackfaceCulling();

        for (int dy = -rad; dy <= rad; ++dy) {
            const int ty = cy + dy;
            if (ty < 0 || ty >= n) continue;
            for (int dx = -rad; dx <= rad; ++dx) {
                const int tx = ((cx + dx) % n + n) % n;
                float tAlpha = 1.0f;
                const Texture2D* tex = tiles.get(baseLayer, z, tx, ty, true, &tAlpha);
                if (!tex || !tex->id) continue;

                const float a = fade * tAlpha;
                SetShaderValue(tileSh, alphaLoc, &a, SHADER_UNIFORM_FLOAT);
                drawCurvedTile(*tex, z, tx, ty, rPatch);
            }
        }

        rlEnableBackfaceCulling();
        EndShaderMode();
        rlPopMatrix();
    }

private:
    void drawCurvedTile(const Texture2D& tex, int z, int tx, int ty, float r) {
        const double lon0 = tileLon(tx, z), lon1 = tileLon(tx + 1, z);
        const double lat0 = tileLat(ty, z), lat1 = tileLat(ty + 1, z);
        const int S = 6;

        rlSetTexture(tex.id);
        rlBegin(RL_TRIANGLES);
        rlColor4ub(255, 255, 255, 255);
        for (int iy = 0; iy < S; ++iy) {
            const float v0 = (float)iy / S, v1 = (float)(iy + 1) / S;
            const double la0 = lat0 + (lat1 - lat0) * v0;
            const double la1 = lat0 + (lat1 - lat0) * v1;
            for (int ix = 0; ix < S; ++ix) {
                const float u0 = (float)ix / S, u1 = (float)(ix + 1) / S;
                const double lo0 = lon0 + (lon1 - lon0) * u0;
                const double lo1 = lon0 + (lon1 - lon0) * u1;

                const Vector3 p00 = ecefPoint(la0, lo0, r);
                const Vector3 p10 = ecefPoint(la0, lo1, r);
                const Vector3 p01 = ecefPoint(la1, lo0, r);
                const Vector3 p11 = ecefPoint(la1, lo1, r);
                const Vector3 n00 = Vector3Normalize(p00), n10 = Vector3Normalize(p10);
                const Vector3 n01 = Vector3Normalize(p01), n11 = Vector3Normalize(p11);

                rlNormal3f(n00.x, n00.y, n00.z); rlTexCoord2f(u0, v0); rlVertex3f(p00.x, p00.y, p00.z);
                rlNormal3f(n01.x, n01.y, n01.z); rlTexCoord2f(u0, v1); rlVertex3f(p01.x, p01.y, p01.z);
                rlNormal3f(n10.x, n10.y, n10.z); rlTexCoord2f(u1, v0); rlVertex3f(p10.x, p10.y, p10.z);

                rlNormal3f(n10.x, n10.y, n10.z); rlTexCoord2f(u1, v0); rlVertex3f(p10.x, p10.y, p10.z);
                rlNormal3f(n01.x, n01.y, n01.z); rlTexCoord2f(u0, v1); rlVertex3f(p01.x, p01.y, p01.z);
                rlNormal3f(n11.x, n11.y, n11.z); rlTexCoord2f(u1, v1); rlVertex3f(p11.x, p11.y, p11.z);
            }
        }
        rlEnd();
        rlSetTexture(0);
    }
};

}  // namespace globe_tiles
