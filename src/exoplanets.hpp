#pragma once
// Confirmed exoplanet systems for Mode::Galaxy zoom-in (real RA/Dec/Dist & planetary parameters).
#include <cmath>
#include <string>
#include <vector>

#include "galaxy.hpp"
#include "raylib.h"
#include "raymath.h"
#include "ui.hpp"

namespace exo {

struct ExoPlanet {
    const char* name;
    double aAu;        // semi-major axis (AU)
    double periodDays; // orbital period (days)
    float radiusRel;   // Earth radii
    bool habitable;
    Color col;
};

struct ExoSystem {
    const char* starName;
    double raDeg, decDeg, distPc;
    double hzInnerAu, hzOuterAu;
    Color starCol;
    std::vector<ExoPlanet> planets;

    Vector3 galPos() const {
        const double ra = raDeg * (PI / 180.0), dec = decDeg * (PI / 180.0);
        const double eqX = distPc * std::cos(dec) * std::cos(ra);
        const double eqY = distPc * std::cos(dec) * std::sin(ra);
        const double eqZ = distPc * std::sin(dec);
        double gx = 0, gy = 0, gz = 0;
        eqToGal(eqX, eqY, eqZ, gx, gy, gz);
        return { (float)(GAL_SUN_X + gx), (float)gy, (float)(GAL_SUN_Z + gz) };
    }
};

inline const std::vector<ExoSystem>& systems() {
    static const std::vector<ExoSystem> sys = {
        { "Proxima Centauri", 217.429, -62.679, 1.30, 0.042, 0.082, { 255, 130, 85, 255 }, {
            { "Proxima d", 0.0289, 5.122, 0.81f, false, { 195, 150, 130, 255 } },
            { "Proxima b", 0.0486, 11.186, 1.03f, true, { 95, 195, 240, 255 } },
        }},
        { "TRAPPIST-1", 346.622, -5.041, 12.43, 0.024, 0.049, { 255, 120, 75, 255 }, {
            { "TRAPPIST-1b", 0.0115, 1.511, 1.12f, false, { 225, 130, 90, 255 } },
            { "TRAPPIST-1c", 0.0158, 2.422, 1.10f, false, { 220, 165, 115, 255 } },
            { "TRAPPIST-1d", 0.0223, 4.049, 0.79f, false, { 190, 180, 165, 255 } },
            { "TRAPPIST-1e", 0.0293, 6.101, 0.92f, true,  { 95, 200, 255, 255 } },
            { "TRAPPIST-1f", 0.0385, 9.207, 1.05f, true,  { 115, 215, 235, 255 } },
            { "TRAPPIST-1g", 0.0468, 12.35, 1.13f, true,  { 150, 205, 225, 255 } },
            { "TRAPPIST-1h", 0.0619, 18.77, 0.76f, false, { 180, 195, 215, 255 } },
        }},
        { "Tau Ceti", 26.017, -15.937, 3.65, 0.55, 1.10, { 255, 225, 175, 255 }, {
            { "Tau Ceti g", 0.133, 20.0, 1.18f, false, { 215, 155, 110, 255 } },
            { "Tau Ceti h", 0.243, 49.4, 1.19f, false, { 205, 175, 140, 255 } },
            { "Tau Ceti e", 0.538, 162.9, 1.81f, true, { 105, 205, 245, 255 } },
            { "Tau Ceti f", 1.334, 636.1, 1.81f, true, { 135, 195, 225, 255 } },
        }},
        { "Epsilon Eridani", 53.233, -9.458, 3.22, 0.50, 1.00, { 255, 205, 140, 255 }, {
            { "AEgir (b)", 3.48, 2690.0, 11.2f, false, { 225, 190, 145, 255 } },
        }},
        { "55 Cancri", 133.149, 28.331, 12.59, 0.75, 1.45, { 255, 232, 180, 255 }, {
            { "Janssen (e)", 0.0154, 0.737, 1.88f, false, { 255, 115, 65, 255 } },
            { "Galileo (b)", 0.1134, 14.65, 10.5f, false, { 235, 190, 130, 255 } },
            { "Brahe (c)",   0.2373, 44.39, 6.2f,  false, { 200, 175, 155, 255 } },
            { "Harriot (f)", 0.7708, 259.9, 6.8f,  true,  { 130, 195, 235, 255 } },
            { "Lipperhey (d)", 5.957, 5574.0, 12.0f, false, { 195, 185, 165, 255 } },
        }},
        { "51 Pegasi", 344.367, 20.769, 15.46, 0.95, 1.70, { 255, 240, 200, 255 }, {
            { "Dimidium (b)", 0.0527, 4.231, 12.5f, false, { 255, 165, 105, 255 } },
        }},
        { "Kepler-186", 298.653, 43.955, 178.5, 0.22, 0.44, { 255, 165, 105, 255 }, {
            { "Kepler-186b", 0.0378, 3.887, 1.07f, false, { 210, 155, 120, 255 } },
            { "Kepler-186c", 0.0574, 7.267, 1.25f, false, { 215, 175, 140, 255 } },
            { "Kepler-186d", 0.0861, 13.34, 1.40f, false, { 200, 185, 160, 255 } },
            { "Kepler-186e", 0.1216, 22.41, 1.27f, false, { 185, 180, 170, 255 } },
            { "Kepler-186f", 0.4320, 129.9, 1.17f, true,  { 95, 215, 185, 255 } },
        }},
        { "TOI-700", 97.097, -65.579, 31.1, 0.13, 0.27, { 255, 155, 100, 255 }, {
            { "TOI-700b", 0.0677, 9.977, 0.91f, false, { 205, 160, 130, 255 } },
            { "TOI-700e", 0.1340, 27.81, 0.95f, true,  { 100, 210, 240, 255 } },
            { "TOI-700d", 0.1633, 37.42, 1.07f, true,  { 85, 195, 255, 255 } },
        }},
    };
    return sys;
}

template <typename GalToRenderFn, typename ProjFn>
inline void drawExoplanetSystems(const Vector3& camTarget, double camDistPc, double simTime, bool showLabels,
                                 GalToRenderFn&& galToRender, ProjFn&& proj) {
    if (camDistPc > 2500.0) return;
    const auto& sysList = systems();
    const double days = simTime / 86400.0;

    for (size_t si = 0; si < sysList.size(); ++si) {
        const ExoSystem& sys = sysList[si];
        const Vector3 gp = sys.galPos();
        const Vector3 rp = Vector3Subtract(galToRender(gp.x, gp.y, gp.z), camTarget);
        const float dCam = Vector3Length(rp);

        float w = 0;
        const Vector2 scr = proj(rp, &w);
        if (w <= 0) continue;

        // Show exoplanet host badge when in Milky Way neighbourhood
        if (dCam > 12.0f) {
            if (scr.x > -40 && scr.x < 4000 && scr.y > -40 && scr.y < 3000) {
                DrawCircleLines((int)scr.x, (int)scr.y, 7.0f, Fade({ 90, 245, 200, 255 }, 0.70f));
                if (showLabels && camDistPc < 900.0) {
                    UiText(TextFormat("%s (%zu planets)", sys.starName, sys.planets.size()), (int)scr.x + 10, (int)scr.y - 6, 11, Fade({ 110, 245, 205, 255 }, 0.85f));
                }
            }
            continue;
        }

        // Zoomed in (< 12 pc): render the orbiting exoplanet system!
        const float starR = std::clamp(26.0f / std::max(0.5f, dCam), 4.0f, 18.0f);
        DrawCircleGradient((int)scr.x, (int)scr.y, starR * 3.0f, Fade(sys.starCol, 0.45f), BLANK);
        DrawCircleV(scr, starR, sys.starCol);
        UiText(sys.starName, (int)scr.x + (int)starR + 5, (int)scr.y - 7, 13, sys.starCol);

        // Scale AU -> parsec-display units so the system fills the close-up view nicely
        const double maxA = sys.planets.empty() ? 1.0 : sys.planets.back().aAu;
        const float sysRadiusPc = 2.8f;
        const double auScale = sysRadiusPc / std::max(0.05, maxA);

        // Habitable zone emerald ring
        for (double hzR : { sys.hzInnerAu * auScale, sys.hzOuterAu * auScale }) {
            Vector2 prev{}; bool have = false;
            for (int k = 0; k <= 48; ++k) {
                const float a = k * 2.0f * (float)PI / 48.0f;
                const Vector3 p = Vector3Add(rp, { (float)(hzR * std::cos(a)), 0.0f, (float)(hzR * std::sin(a)) });
                float pw = 0; const Vector2 ps = proj(p, &pw);
                if (pw > 0 && have) DrawLineV(prev, ps, Fade({ 80, 235, 145, 255 }, 0.25f));
                prev = ps; have = pw > 0;
            }
        }

        // Orbiting planets
        for (size_t pi = 0; pi < sys.planets.size(); ++pi) {
            const ExoPlanet& pl = sys.planets[pi];
            const double rPc = pl.aAu * auScale;
            Vector2 prev{}; bool have = false;
            for (int k = 0; k <= 40; ++k) {
                const float a = k * 2.0f * (float)PI / 40.0f;
                const Vector3 p = Vector3Add(rp, { (float)(rPc * std::cos(a)), 0.0f, (float)(rPc * std::sin(a)) });
                float pw = 0; const Vector2 ps = proj(p, &pw);
                if (pw > 0 && have) DrawLineV(prev, ps, Fade(pl.col, 0.30f));
                prev = ps; have = pw > 0;
            }
            const double ang = 2.0 * PI_D * (days / pl.periodDays) + pi * 1.4;
            const Vector3 pp = Vector3Add(rp, { (float)(rPc * std::cos(ang)), 0.0f, (float)(rPc * std::sin(ang)) });
            float pw = 0; const Vector2 ps = proj(pp, &pw);
            if (pw > 0) {
                const float pr = std::clamp(2.5f + pl.radiusRel * 0.45f, 2.5f, 7.5f);
                DrawCircleV(ps, pr, pl.col);
                if (pl.habitable) DrawCircleLines((int)ps.x, (int)ps.y, pr + 3.0f, Fade({ 80, 255, 150, 255 }, 0.7f));
                if (showLabels) UiText(pl.name, (int)ps.x + (int)pr + 4, (int)ps.y - 6, 11, Fade(pl.col, 0.9f));
            }
        }
    }
}

}  // namespace exo
