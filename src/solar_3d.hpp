#pragma once
// Major planetary moon systems for Solar System view and volumetric nebula clouds for Galaxy view.
#include <cmath>
#include <vector>

#include "raylib.h"
#include "raymath.h"
#include "solar.hpp"

namespace solar_3d {

struct MoonDef {
    int planetIdx; // 2=Earth, 3=Mars, 4=Jupiter, 5=Saturn, 6=Uranus, 7=Neptune
    const char* name;
    double orbitKm;
    double periodDays;
    double inclDeg;
    Color col;
};

static const MoonDef MOONS[] = {
    { 2, "Moon",      384400.0,   27.32166,  5.14, { 215, 215, 210, 255 } },
    { 3, "Phobos",      9376.0,    0.31891,  1.09, { 180, 165, 155, 255 } },
    { 3, "Deimos",     23463.0,    1.26300,  0.93, { 190, 180, 170, 255 } },
    { 4, "Io",        421700.0,    1.76914,  0.05, { 255, 230, 120, 255 } },
    { 4, "Europa",    671034.0,    3.55118,  0.47, { 225, 220, 210, 255 } },
    { 4, "Ganymede", 1070412.0,    7.15455,  0.20, { 185, 175, 165, 255 } },
    { 4, "Callisto", 1882709.0,   16.68902,  0.19, { 150, 145, 140, 255 } },
    { 5, "Enceladus", 237948.0,    1.37022,  0.02, { 235, 245, 255, 255 } },
    { 5, "Rhea",      527108.0,    4.51821,  0.35, { 200, 200, 205, 255 } },
    { 5, "Titan",    1221870.0,   15.94542,  0.35, { 240, 185, 95, 255 } },
    { 6, "Titania",   435910.0,    8.70623,  0.34, { 195, 205, 210, 255 } },
    { 6, "Oberon",    583520.0,   13.46324,  0.06, { 185, 180, 185, 255 } },
    { 7, "Triton",    354759.0,   -5.87685, 23.00, { 210, 200, 215, 255 } }, // retrograde
};
static const int NMOONS = (int)(sizeof(MOONS) / sizeof(MOONS[0]));

// Returns moon offset from parent planet in AU (visually scaled when zoomed into a planet so moons sit cleanly outside the planet disc)
inline Vec3d moonOffsetAU(int mIdx, double daysSinceJ2000, float visualScale) {
    const MoonDef& m = MOONS[mIdx];
    const double ang = 2.0 * PI_D * (daysSinceJ2000 / m.periodDays) + mIdx * 1.1;
    const double rAu = (m.orbitKm / AU_KM) * std::max(1.0f, visualScale);
    const double inc = m.inclDeg * DEG;
    const Vec3d ecl{ rAu * std::cos(ang), rAu * std::sin(ang) * std::cos(inc), rAu * std::sin(ang) * std::sin(inc) };
    return eclipticToEquatorial(ecl);
}

// 3D volumetric H-II / star-forming nebula puffs along the Milky Way spiral arms (coordinates in parsecs)
struct GalNebula { Vector3 pos; float radiusPc; Color col; };

inline const std::vector<GalNebula>& galaxyNebulae() {
    static const std::vector<GalNebula> nebs = [] {
        std::vector<GalNebula> out;
        // Major real & spiral-arm H-II regions around the galactic plane
        const Color cPink{ 255, 110, 165, 255 }, cCyan{ 100, 195, 255, 255 }, cGold{ 255, 195, 110, 255 };
        for (int i = 0; i < 64; ++i) {
            const int arm = i % 4;
            const double t = 0.25 + (double)(i / 4) * 0.22;
            const double phi = -2.52 + arm * 1.5707963 + t * 1.85;
            const double r = 3000.0 * std::exp(0.2126 * (t * 1.85));
            const float x = (float)(r * std::cos(phi));
            const float z = (float)(r * std::sin(phi));
            const float y = (float)(((i * 37) % 100 - 50) * 3.5);
            const Color c = (i % 3 == 0) ? cPink : (i % 3 == 1) ? cCyan : cGold;
            out.push_back({ { x, y, z }, 220.0f + (float)((i * 53) % 280), c });
        }
        return out;
    }();
    return nebs;
}

// Dual-tail comet renderer (straight blue ion tail + curved golden dust tail + glowing coma)
template <typename RelFn, typename ProjFn>
inline void drawDualTailComet(const Vec3d& posAu, const Vec3d& velDirAu, double pxPerAu, RelFn&& solarRel, ProjFn&& proj) {
    const double rSun = std::max(0.25, std::sqrt(posAu.x * posAu.x + posAu.y * posAu.y + posAu.z * posAu.z));
    float w0 = 0;
    const Vector2 head = proj(solarRel(posAu), &w0);
    if (w0 <= 0) return;

    const double activity = std::clamp(1.6 / std::pow(rSun, 1.3), 0.15, 2.5);
    const double tailLenAu = 0.28 * activity;

    // Anti-sunward unit vector (ion tail direction)
    const Vec3d antiSun{ posAu.x / rSun, posAu.y / rSun, posAu.z / rSun };
    const double vLen = std::max(1e-9, std::sqrt(velDirAu.x * velDirAu.x + velDirAu.y * velDirAu.y + velDirAu.z * velDirAu.z));
    const Vec3d backVel{ -velDirAu.x / vLen, -velDirAu.y / vLen, -velDirAu.z / vLen };

    // Ion tail (straight, electric cyan-blue)
    Vector2 prev = head;
    const int steps = 12;
    for (int k = 1; k <= steps; ++k) {
        const double f = (double)k / steps;
        const Vec3d p{ posAu.x + antiSun.x * tailLenAu * f, posAu.y + antiSun.y * tailLenAu * f, posAu.z + antiSun.z * tailLenAu * f };
        float w = 0;
        const Vector2 cur = proj(solarRel(p), &w);
        if (w > 0) DrawLineEx(prev, cur, std::max(1.0f, (float)(3.5 * (1.0 - f * 0.7))), Fade({ 110, 210, 255, 255 }, (float)(0.65 * (1.0 - f))));
        prev = cur;
    }

    // Dust tail (curved, golden-white, blending anti-sunward + backward orbital velocity)
    prev = head;
    for (int k = 1; k <= steps; ++k) {
        const double f = (double)k / steps;
        const double dLen = tailLenAu * 0.85 * f;
        const double curve = f * 0.55;
        const Vec3d dir{ antiSun.x * (1.0 - curve) + backVel.x * curve,
                         antiSun.y * (1.0 - curve) + backVel.y * curve,
                         antiSun.z * (1.0 - curve) + backVel.z * curve };
        const Vec3d p{ posAu.x + dir.x * dLen, posAu.y + dir.y * dLen, posAu.z + dir.z * dLen };
        float w = 0;
        const Vector2 cur = proj(solarRel(p), &w);
        if (w > 0) DrawLineEx(prev, cur, std::max(1.5f, (float)(6.0 * (0.3 + f * 0.7))), Fade({ 255, 225, 165, 255 }, (float)(0.42 * (1.0 - f))));
        prev = cur;
    }

    // Glowing coma & bright nucleus
    const float comaR = std::clamp((float)(0.015 * activity * pxPerAu), 5.0f, 22.0f);
    DrawCircleGradient((int)head.x, (int)head.y, comaR, Fade({ 155, 255, 225, 255 }, 0.65f), BLANK);
    DrawCircleV(head, 2.8f, { 235, 255, 250, 255 });
}

}  // namespace solar_3d
