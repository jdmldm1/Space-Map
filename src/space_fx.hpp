#pragma once
// 3D visual effects for Globe mode: magnetosphere & solar wind, cyclone vortexes,
// satellite sensor swaths & ISL mesh, 3D flight corridors, jet-stream particles, and rocket ascents.
// All line geometry is batched with rlBegin(RL_LINES) for high frame rates.
#include <algorithm>
#include <cmath>
#include <vector>

#include "adsb.hpp"
#include "catalog.hpp"
#include "hazards.hpp"
#include "launches.hpp"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

namespace space_fx {

inline Vector3 latLonToGlobe(double latDeg, double lonDeg, float r, double earthRotRad) {
    const double lat = latDeg * (PI / 180.0);
    const double lon = lonDeg * (PI / 180.0) + earthRotRad;
    return { (float)(r * std::cos(lat) * std::cos(lon)),
             (float)(r * std::sin(lat)),
             (float)(-r * std::cos(lat) * std::sin(lon)) };
}

inline void emitLine(Vector3 a, Vector3 b, Color c, float alpha) {
    rlColor4ub(c.r, c.g, c.b, (unsigned char)std::clamp(alpha * 255.0f, 0.0f, 255.0f));
    rlVertex3f(a.x, a.y, a.z);
    rlVertex3f(b.x, b.y, b.z);
}

// 1. 3D Magnetosphere, Van Allen Belts & Solar Wind Particles (single batched RL_LINES pass)
inline void drawMagnetosphere(Vector3 sunDir, float earthR, float kpIndex, float timeSec, float camDist) {
    const float kpNorm = std::clamp(kpIndex / 9.0f, 0.0f, 1.0f);
    const Vector3 sunN = Vector3Normalize(sunDir);
    Vector3 magAxis = Vector3Normalize({ 0.12f, 0.98f, 0.15f });
    Vector3 side = Vector3Normalize(Vector3CrossProduct(magAxis, sunN));
    if (Vector3LengthSqr(side) < 0.01f) side = { 0, 0, 1 };
    Vector3 up = Vector3Normalize(Vector3CrossProduct(sunN, side));

    const Color fieldCol = Color{
        (unsigned char)(70 + 160 * kpNorm),
        (unsigned char)(175 - 55 * kpNorm),
        (unsigned char)(255 - 80 * kpNorm),
        255
    };

    BeginBlendMode(BLEND_ADDITIVE);
    rlBegin(RL_LINES);

    // Dipole field lines at 8 longitudes and 2 L-shells
    const int nAz = 8;
    const float shells[2] = { 2.2f, 3.6f };
    for (float L : shells) {
        const float alpha = (L < 3.0f ? 0.14f : 0.09f) * (0.6f + 0.6f * kpNorm);
        for (int a = 0; a < nAz; ++a) {
            const float phi = a * 2.0f * (float)PI / nAz;
            const Vector3 radialDir = Vector3Add(Vector3Scale(sunN, std::cos(phi)), Vector3Scale(side, std::sin(phi)));
            const float sunAlignment = Vector3DotProduct(radialDir, sunN);
            const float stretch = sunAlignment > 0.0f ? (1.0f - 0.25f * sunAlignment) : (1.0f + 0.85f * (-sunAlignment));

            Vector3 prev{};
            const int steps = 18;
            for (int i = 0; i <= steps; ++i) {
                const float lam = -1.25f + 2.50f * (float)i / steps;
                const float cl = std::cos(lam);
                const float r = earthR * L * cl * cl * (1.0f + (stretch - 1.0f) * cl * cl);
                if (r < earthR * 1.01f && i > 0 && i < steps) continue;
                const Vector3 p = Vector3Add(Vector3Scale(radialDir, r * cl), Vector3Scale(up, r * std::sin(lam)));
                if (i > 0) emitLine(prev, p, fieldCol, alpha);
                prev = p;
            }
        }
    }

    // Glowing Van Allen radiation belt rings (inner & outer)
    const float beltR[2] = { earthR * 1.55f, earthR * 2.65f };
    const Color beltCol[2] = { { 100, 195, 255, 255 }, { 190, 110, 255, 255 } };
    for (int b = 0; b < 2; ++b) {
        const float R = beltR[b];
        const int segs = 36;
        for (int ring = -1; ring <= 1; ++ring) {
            const float zOff = ring * earthR * 0.14f;
            const float rr = R * std::cos(ring * 0.22f);
            Vector3 prev{};
            for (int k = 0; k <= segs; ++k) {
                const float ang = k * 2.0f * (float)PI / segs + timeSec * (b == 0 ? 0.12f : -0.08f);
                const Vector3 p = Vector3Add(
                    Vector3Add(Vector3Scale(sunN, rr * std::cos(ang)), Vector3Scale(side, rr * std::sin(ang))),
                    Vector3Scale(up, zOff));
                if (k > 0) {
                    const float pulse = 0.7f + 0.3f * std::sin(ang * 3.0f - timeSec * 1.8f);
                    emitLine(prev, p, beltCol[b], (0.07f + 0.08f * kpNorm) * pulse);
                }
                prev = p;
            }
        }
    }

    // Animated solar wind particles streaming from sunN and deflecting around the bow shock
    if (camDist > earthR * 1.6f) {
        const int nParticles = 70;
        const float speed = 1.6f + 2.4f * kpNorm;
        for (int i = 0; i < nParticles; ++i) {
            const float seed1 = std::fmod(i * 0.6180339f, 1.0f);
            const float seed2 = std::fmod(i * 0.3819660f + 0.23f, 1.0f);
            const float phase = std::fmod(timeSec * speed * 0.18f + seed1 * 7.13f, 1.0f);
            const float x = (1.0f - phase * 2.2f) * earthR * 4.5f;
            const float impactR = earthR * (0.6f + 2.8f * seed2);
            const float ang = seed1 * 6.2831853f;
            const float deflect = x < earthR * 2.2f ? std::max(0.0f, (earthR * 2.2f - x) * 0.28f) : 0.0f;
            const float rOut = impactR + deflect * (earthR * 1.6f / std::max(impactR, earthR * 0.5f));
            const Vector3 p0 = Vector3Add(Vector3Scale(sunN, x),
                Vector3Add(Vector3Scale(side, rOut * std::cos(ang)), Vector3Scale(up, rOut * std::sin(ang))));
            const Vector3 p1 = Vector3Add(p0, Vector3Scale(sunN, earthR * 0.22f));
            const float fade = std::sin(phase * (float)PI);
            emitLine(p0, p1, { 255, 210, 120, 255 }, 0.28f * fade * (0.6f + 0.6f * kpNorm));
        }
    }

    rlEnd();
    EndBlendMode();
}

// 2. 3D Volumetric Cyclone / Tropical Storm Vortexes
inline void drawCycloneVortexes(const std::vector<NaturalEvent>& events, float earthR, double earthRotRad, float timeSec, float camDist) {
    if (events.empty() || camDist > earthR * 4.5f) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlBegin(RL_LINES);
    for (const auto& ev : events) {
        if (ev.category.find("Storm") == std::string::npos && ev.category.find("Cyclone") == std::string::npos) continue;
        const Vector3 center = latLonToGlobe(ev.lat, ev.lon, earthR * 1.012f, earthRotRad);
        const Vector3 N = Vector3Normalize(center);
        Vector3 east = Vector3Normalize(Vector3CrossProduct({ 0, 1, 0 }, N));
        if (Vector3LengthSqr(east) < 0.01f) east = { 1, 0, 0 };
        const Vector3 north = Vector3CrossProduct(N, east);

        const float hemiSpin = ev.lat >= 0.0 ? 1.0f : -1.0f;
        const float maxR = earthR * 0.048f;
        for (int arm = 0; arm < 3; ++arm) {
            Vector3 prev{};
            const int pts = 18;
            for (int k = 0; k <= pts; ++k) {
                const float f = (float)k / pts;
                const float rad = maxR * (0.12f + 0.88f * f);
                const float ang = arm * 2.094395f + hemiSpin * (f * 5.2f - timeSec * 1.6f);
                const float h = earthR * 0.008f * (1.0f - f * 0.6f);
                const Vector3 pt = Vector3Add(center,
                    Vector3Add(Vector3Scale(N, h),
                    Vector3Add(Vector3Scale(east, rad * std::cos(ang)), Vector3Scale(north, rad * std::sin(ang)))));
                if (k > 0) emitLine(prev, pt, { 210, 235, 255, 255 }, 0.55f * (1.0f - f * 0.7f));
                prev = pt;
            }
        }
    }
    rlEnd();
    EndBlendMode();
}

// 3. Satellite Sensor Swath Cone & Constellation ISL Mesh (O(1) bounded for smooth 60fps)
inline void drawSatelliteSwathsAndISL(const std::vector<Entity>& entities, int selected, float earthR, float timeSec) {
    BeginBlendMode(BLEND_ADDITIVE);

    if (selected >= 0 && selected < (int)entities.size()) {
        const Entity& e = entities[selected];
        const float satDist = Vector3Length(e.pos);
        if (satDist > earthR * 1.005f) {
            const float cosTheta = earthR / satDist;
            const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
            const Vector3 u = Vector3Normalize(e.pos);
            Vector3 v1 = std::fabs(u.y) < 0.9f ? Vector3CrossProduct(u, { 0, 1, 0 }) : Vector3CrossProduct(u, { 1, 0, 0 });
            v1 = Vector3Normalize(v1);
            const Vector3 v2 = Vector3CrossProduct(u, v1);
            const Vector3 centerPt = Vector3Scale(u, earthR * cosTheta);
            const float ringR = earthR * sinTheta;

            rlBegin(RL_LINES);
            const int ribs = 16;
            const Color beamCol = { 90, 220, 255, 255 };
            for (int k = 0; k < ribs; ++k) {
                const float a = k * 2.0f * (float)PI / ribs + timeSec * 0.08f;
                const Vector3 rimPt = Vector3Add(centerPt, Vector3Add(Vector3Scale(v1, ringR * std::cos(a)), Vector3Scale(v2, ringR * std::sin(a))));
                emitLine(e.pos, rimPt, beamCol, 0.16f);
            }
            rlEnd();

            const Vector3 nadir = Vector3Scale(u, earthR * 1.001f);
            DrawCylinderEx(e.pos, nadir, 0.002f, earthR * 0.018f, 10, Fade({ 120, 255, 210, 255 }, 0.12f));
        }
    }

    // Bounded ISL mesh: collect at most 140 LEO comms satellites so the pair check is at most ~9,800 comparisons
    static std::vector<size_t> islNodes;
    islNodes.clear();
    for (size_t i = 0; i < entities.size() && islNodes.size() < 140; ++i) {
        if (entities[i].oclass == 0 && entities[i].cat == 0) islNodes.push_back(i);
    }
    if (!islNodes.empty()) {
        rlBegin(RL_LINES);
        const float maxLinkSq = 2.6f * 2.6f;
        int linksDrawn = 0;
        for (size_t aIdx = 0; aIdx < islNodes.size() && linksDrawn < 180; ++aIdx) {
            const Vector3& pa = entities[islNodes[aIdx]].pos;
            int neighborCount = 0;
            for (size_t bIdx = aIdx + 1; bIdx < islNodes.size() && neighborCount < 2 && linksDrawn < 180; ++bIdx) {
                const Vector3& pb = entities[islNodes[bIdx]].pos;
                const Vector3 d = Vector3Subtract(pa, pb);
                const float d2 = Vector3LengthSqr(d);
                if (d2 > 0.04f && d2 < maxLinkSq) {
                    emitLine(pa, pb, { 80, 225, 255, 255 }, 0.15f);
                    ++neighborCount;
                    ++linksDrawn;
                }
            }
        }
        rlEnd();
    }

    EndBlendMode();
}

// 4. 3D Flight Corridors & Global Jet-Stream Particle Flow on the Globe (batched RL_LINES)
inline void draw3DFlightCorridors(const std::vector<Aircraft>& acs, float earthR, double earthRotRad, float camDist) {
    if (acs.empty() || camDist > earthR * 3.2f) return;
    const float altExaggeration = camDist > earthR * 1.5f ? 2.8f : 1.5f;
    rlBegin(RL_LINES);
    const size_t step = acs.size() > 1500 ? (acs.size() / 1500 + 1) : 1;
    for (size_t i = 0; i < acs.size(); i += step) {
        const auto& a = acs[i];
        const float altScene = (float)(std::max(0.0, a.altFt * 0.0003048) * 0.001) * altExaggeration;
        const Vector3 ground = latLonToGlobe(a.lat, a.lon, earthR * 1.001f, earthRotRad);
        const Vector3 pos = latLonToGlobe(a.lat, a.lon, earthR * 1.001f + altScene, earthRotRad);

        Color c = { 255, 210, 90, 255 };
        if (a.mil) c = { 255, 95, 95, 255 };
        else if (a.vrate > 300.0) c = { 90, 235, 255, 255 };
        else if (a.vrate < -300.0) c = { 100, 255, 160, 255 };

        emitLine(ground, pos, c, 0.25f);
        const double hdgRad = a.track * (PI / 180.0);
        const double lat2 = a.lat + 0.30 * std::cos(hdgRad);
        const double lon2 = a.lon + 0.30 * std::sin(hdgRad) / std::max(0.2, std::cos(a.lat * (PI / 180.0)));
        const Vector3 ahead = latLonToGlobe(lat2, lon2, earthR * 1.001f + altScene, earthRotRad);
        emitLine(pos, ahead, c, 0.80f);
    }
    rlEnd();
}

inline void drawJetStreamParticles(float earthR, double earthRotRad, float timeSec) {
    BeginBlendMode(BLEND_ADDITIVE);
    rlBegin(RL_LINES);
    const int N = 140;
    const float r = earthR * 1.015f;
    for (int i = 0; i < N; ++i) {
        const float u = std::fmod(i * 0.6180339f, 1.0f);
        const float v = std::fmod(i * 0.3819660f + 0.17f, 1.0f);
        const int band = i % 3;
        const double baseLat = band == 0 ? (35.0 + 22.0 * v) : band == 1 ? (-35.0 - 22.0 * v) : (-15.0 + 30.0 * v);
        const double dir = (band == 2) ? -1.0 : 1.0;
        const double speed = (band == 2) ? 6.0 : 14.0;
        const double lon0 = std::fmod(u * 360.0 + dir * timeSec * speed, 360.0) - 180.0;
        const double wave0 = 5.5 * std::sin((lon0 + timeSec * 2.0) * 4.0 * (PI / 180.0));
        const double lon1 = lon0 + dir * 4.5;
        const double wave1 = 5.5 * std::sin((lon1 + timeSec * 2.0) * 4.0 * (PI / 180.0));

        const Vector3 p0 = latLonToGlobe(baseLat + wave0, lon0, r, earthRotRad);
        const Vector3 p1 = latLonToGlobe(baseLat + wave1, lon1, r, earthRotRad);
        const Color col = (band == 2) ? Color{ 100, 210, 255, 255 } : Color{ 160, 235, 255, 255 };
        emitLine(p0, p1, col, 0.24f);
    }
    rlEnd();
    EndBlendMode();
}

// 5. 3D Rocket Launch Ascent Arcs, Visibility Cones & Twilight "Space Jellyfish" Plumes
inline void drawLaunchAscents3D(const std::vector<Launch>& launches, float earthR, double earthRotRad, double simTime, Vector3 sunDir, float timeSec) {
    if (launches.empty()) return;
    BeginBlendMode(BLEND_ADDITIVE);
    for (const auto& l : launches) {
        if (!l.hasPad) continue;
        const double dt = l.net - simTime;
        if (dt < -7200.0 || dt > 14 * 86400.0) continue;

        const Vector3 pad = latLonToGlobe(l.lat, l.lon, earthR * 1.002f, earthRotRad);
        const Vector3 N = Vector3Normalize(pad);
        Vector3 east = Vector3Normalize(Vector3CrossProduct({ 0, 1, 0 }, N));
        if (Vector3LengthSqr(east) < 0.01f) east = { 1, 0, 0 };
        const Vector3 north = Vector3CrossProduct(N, east);

        const double az = (l.lat > 35.0) ? 0.35 : -0.25;
        const Vector3 downrange = Vector3Normalize(Vector3Add(Vector3Scale(east, (float)std::cos(az)), Vector3Scale(north, (float)std::sin(az))));

        const bool activeWindow = std::fabs(dt) < 3600.0;
        const Color arcCol = activeWindow ? Color{ 255, 190, 80, 255 } : Color{ 120, 220, 255, 255 };

        rlBegin(RL_LINES);
        Vector3 prev = pad;
        const int steps = 20;
        for (int k = 1; k <= steps; ++k) {
            const float f = (float)k / steps;
            const float alt = earthR * 0.068f * std::pow(f, 0.72f);
            const float arcAng = 0.24f * f * f;
            const Vector3 dir = Vector3Normalize(Vector3Add(Vector3Scale(N, std::cos(arcAng)), Vector3Scale(downrange, std::sin(arcAng))));
            const Vector3 cur = Vector3Scale(dir, earthR + alt);
            emitLine(prev, cur, arcCol, activeWindow ? 0.75f : 0.35f);
            prev = cur;
        }

        const float visAngle = 0.28f;
        Vector3 visPrev{};
        for (int k = 0; k <= 28; ++k) {
            const float a = k * 2.0f * (float)PI / 28.0f;
            const Vector3 tang = Vector3Add(Vector3Scale(east, std::cos(a)), Vector3Scale(north, std::sin(a)));
            const Vector3 pt = Vector3Scale(Vector3Normalize(Vector3Add(Vector3Scale(N, std::cos(visAngle)), Vector3Scale(tang, std::sin(visAngle)))), earthR * 1.002f);
            if (k > 0) emitLine(visPrev, pt, { 100, 255, 160, 255 }, activeWindow ? 0.38f : 0.16f);
            visPrev = pt;
        }
        rlEnd();

        const float sunDot = Vector3DotProduct(N, Vector3Normalize(sunDir));
        const bool twilight = sunDot > -0.25f && sunDot < 0.20f;
        if (activeWindow || twilight) {
            const float pulse = 0.8f + 0.2f * std::sin(timeSec * 3.0f);
            const float fRocket = activeWindow ? std::clamp((float)((-dt + 180.0) / 540.0), 0.15f, 0.95f) : 0.45f;
            const float arcAng = 0.24f * fRocket * fRocket;
            const float alt = earthR * 0.068f * std::pow(fRocket, 0.72f);
            const Vector3 dir = Vector3Normalize(Vector3Add(Vector3Scale(N, std::cos(arcAng)), Vector3Scale(downrange, std::sin(arcAng))));
            const Vector3 rocketPos = Vector3Scale(dir, earthR + alt);
            const Vector3 plumeTail = Vector3Scale(Vector3Normalize(Vector3Add(Vector3Scale(N, std::cos(arcAng * 0.65f)), Vector3Scale(downrange, std::sin(arcAng * 0.65f)))), earthR + alt * 0.55f);

            DrawCylinderEx(rocketPos, plumeTail, earthR * 0.002f, earthR * (twilight ? 0.028f : 0.012f) * pulse, 10,
                           Fade(twilight ? Color{ 160, 225, 255, 255 } : Color{ 255, 175, 85, 255 }, twilight ? 0.22f : 0.35f));
        }
    }
    EndBlendMode();
}

}  // namespace space_fx
