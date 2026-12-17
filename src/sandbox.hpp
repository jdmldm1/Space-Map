#pragma once
// Interactive Orbital Maneuver (Delta-v) Planner & Kessler Collision Sandbox.
#include <algorithm>
#include <cmath>
#include <vector>

#include "orbit.hpp"
#include "raylib.h"
#include "rlgl.h"

namespace sandbox {

struct OrbitalSandbox {
    bool open = false;
    int satIndex = -1;
    float dvProgradeMs = 0.0f;  // -500 .. +500 m/s
    float dvNormalMs = 0.0f;    // -500 .. +500 m/s
    bool kesslerActive = false;
    double kesslerT0 = 0.0;
    std::vector<Orbit> debris;

    void reset() {
        dvProgradeMs = 0.0f;
        dvNormalMs = 0.0f;
        kesslerActive = false;
        debris.clear();
    }

    // Compute a perturbed Keplerian orbit from state vector (r, v + dv) at time t.
    static Orbit perturbOrbit(const Orbit& src, double t, double dvProKms, double dvNormKms, double dvRadKms = 0.0) {
        const Vec3d r = src.positionAt(t);
        const Vec3d r2 = src.positionAt(t + 1.0);
        const double rMag = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
        Vec3d v{ r2.x - r.x, r2.y - r.y, r2.z - r.z };
        const double vMag = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (rMag < 100.0 || vMag < 0.01) return src;

        const Vec3d rHat{ r.x / rMag, r.y / rMag, r.z / rMag };
        // Orbit normal h = r x v
        const Vec3d h0{ r.y * v.z - r.z * v.y, r.z * v.x - r.x * v.z, r.x * v.y - r.y * v.x };
        const double h0Mag = std::sqrt(h0.x * h0.x + h0.y * h0.y + h0.z * h0.z);
        const Vec3d nHat = h0Mag > 1e-6 ? Vec3d{ h0.x / h0Mag, h0.y / h0Mag, h0.z / h0Mag } : Vec3d{ 0, 0, 1 };
        const Vec3d tHat{ nHat.y * rHat.z - nHat.z * rHat.y, nHat.z * rHat.x - nHat.x * rHat.z, nHat.x * rHat.y - nHat.y * rHat.x };

        v.x += tHat.x * dvProKms + nHat.x * dvNormKms + rHat.x * dvRadKms;
        v.y += tHat.y * dvProKms + nHat.y * dvNormKms + rHat.y * dvRadKms;
        v.z += tHat.z * dvProKms + nHat.z * dvNormKms + rHat.z * dvRadKms;

        const double v2 = v.x * v.x + v.y * v.y + v.z * v.z;
        const double mu = 398600.4418; // Earth GM km^3/s^2
        const double energy = v2 * 0.5 - mu / rMag;
        if (energy >= -1e-4) return src; // unbound escape

        const double a = -mu / (2.0 * energy);
        const Vec3d h{ r.y * v.z - r.z * v.y, r.z * v.x - r.x * v.z, r.x * v.y - r.y * v.x };
        const double hMag = std::sqrt(h.x * h.x + h.y * h.y + h.z * h.z);
        const double rdotv = r.x * v.x + r.y * v.y + r.z * v.z;

        // Eccentricity vector e = ((v^2 - mu/r)*r - (r.v)*v)/mu
        const double c1 = v2 - mu / rMag;
        const Vec3d ev{ (c1 * r.x - rdotv * v.x) / mu, (c1 * r.y - rdotv * v.y) / mu, (c1 * r.z - rdotv * v.z) / mu };
        const double e = std::clamp(std::sqrt(ev.x * ev.x + ev.y * ev.y + ev.z * ev.z), 0.0, 0.98);

        const double inc = std::acos(std::clamp(h.z / std::max(1e-6, hMag), -1.0, 1.0));
        const Vec3d node{ -h.y, h.x, 0.0 };
        const double nodeMag = std::sqrt(node.x * node.x + node.y * node.y);
        double raan = nodeMag > 1e-6 ? std::acos(std::clamp(node.x / nodeMag, -1.0, 1.0)) : 0.0;
        if (node.y < 0.0) raan = 2.0 * PI_D - raan;

        double argp = 0.0;
        if (nodeMag > 1e-6 && e > 1e-5) {
            argp = std::acos(std::clamp((node.x * ev.x + node.y * ev.y) / (nodeMag * e), -1.0, 1.0));
            if (ev.z < 0.0) argp = 2.0 * PI_D - argp;
        }
        double nu = 0.0;
        if (e > 1e-5) {
            nu = std::acos(std::clamp((ev.x * r.x + ev.y * r.y + ev.z * r.z) / (e * rMag), -1.0, 1.0));
            if (rdotv < 0.0) nu = 2.0 * PI_D - nu;
        } else if (nodeMag > 1e-6) {
            nu = std::acos(std::clamp((node.x * r.x + node.y * r.y) / (nodeMag * rMag), -1.0, 1.0));
            if (r.z < 0.0) nu = 2.0 * PI_D - nu;
        }
        const double E = 2.0 * std::atan2(std::sqrt(1.0 - e) * std::sin(nu * 0.5), std::sqrt(1.0 + e) * std::cos(nu * 0.5));
        const double M0 = E - e * std::sin(E);

        Orbit out = src;
        out.useSgp4 = false;
        out.a = a;
        out.e = e;
        out.inc = inc;
        out.raan = raan;
        out.argp = argp;
        out.M0 = M0;
        out.epoch = t;
        return out;
    }

    void triggerKessler(const Orbit& src, double t) {
        debris.clear();
        kesslerT0 = t;
        kesslerActive = true;
        for (int i = 0; i < 160; ++i) {
            const float s1 = std::sin(i * 12.9898f) * 43758.5453f;
            const float s2 = std::sin(i * 78.233f) * 19341.123f;
            const float s3 = std::sin(i * 39.425f) * 51234.678f;
            const double f1 = (s1 - std::floor(s1)) * 2.0 - 1.0;
            const double f2 = (s2 - std::floor(s2)) * 2.0 - 1.0;
            const double f3 = (s3 - std::floor(s3)) * 2.0 - 1.0;
            debris.push_back(perturbOrbit(src, t, f1 * 0.28, f2 * 0.14, f3 * 0.12));
        }
    }

    void draw3D(const Orbit* targetOrbit, double simTime, float kSceneUnitsPerKm) const {
        if (!targetOrbit) return;
        // Draw maneuver preview orbit
        if (std::fabs(dvProgradeMs) > 0.5f || std::fabs(dvNormalMs) > 0.5f) {
            const Orbit pOrb = perturbOrbit(*targetOrbit, simTime, dvProgradeMs * 0.001, dvNormalMs * 0.001);
            const int N = 128;
            rlBegin(RL_LINES);
            rlColor4ub(255, 110, 235, 220);
            Vec3d prev = pOrb.positionFromMean(0.0, 0.0);
            for (int i = 1; i <= N; ++i) {
                const Vec3d cur = pOrb.positionFromMean(2.0 * PI_D * i / N, 0.0);
                rlVertex3f((float)(prev.x * kSceneUnitsPerKm), (float)(prev.z * kSceneUnitsPerKm), (float)(-prev.y * kSceneUnitsPerKm));
                rlVertex3f((float)(cur.x * kSceneUnitsPerKm), (float)(cur.z * kSceneUnitsPerKm), (float)(-cur.y * kSceneUnitsPerKm));
                prev = cur;
            }
            rlEnd();
        }

        // Draw Kessler fragmentation debris streaks
        if (kesslerActive && !debris.empty()) {
            BeginBlendMode(BLEND_ADDITIVE);
            rlBegin(RL_LINES);
            for (const Orbit& dOrb : debris) {
                const Vec3d p0 = dOrb.positionAt(simTime);
                const Vec3d p1 = dOrb.positionAt(simTime - 4.0);
                rlColor4ub(255, 155, 85, 210);
                rlVertex3f((float)(p0.x * kSceneUnitsPerKm), (float)(p0.z * kSceneUnitsPerKm), (float)(-p0.y * kSceneUnitsPerKm));
                rlColor4ub(255, 80, 50, 90);
                rlVertex3f((float)(p1.x * kSceneUnitsPerKm), (float)(p1.z * kSceneUnitsPerKm), (float)(-p1.y * kSceneUnitsPerKm));
            }
            rlEnd();
            EndBlendMode();
        }
    }
};

}  // namespace sandbox
