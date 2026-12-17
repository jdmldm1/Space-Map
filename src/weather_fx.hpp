#pragma once
// Animated wind streamlines (Windy-style) and storm lightning flashes for Mode::Map.
#include <algorithm>
#include <cmath>
#include <vector>

#include "raylib.h"
#include "rlgl.h"
#include "weather.hpp"

namespace weather_fx {

class WindStreamlines {
public:
    WindStreamlines() {
        particles_.resize(280);
        for (size_t i = 0; i < particles_.size(); ++i) resetParticle(i, 1280.0f, 720.0f, true);
    }

    template <typename LatLonToScrFn>
    void updateAndDraw(const std::vector<WeatherPoint>& grid, float screenW, float screenH, float dt, LatLonToScrFn&& toScr) {
        if (grid.empty() || dt <= 0.0f || dt > 0.25f) return;

        // Pre-project grid points once per frame
        struct Sample { float sx, sy, vx, vy, spd; };
        static std::vector<Sample> samples;
        samples.clear();
        for (const WeatherPoint& wp : grid) {
            if (!wp.ok || wp.windKt <= 0.1) continue;
            const Vector2 p = toScr(wp.lat, wp.lon);
            if (p.x < -200 || p.x > screenW + 200 || p.y < -200 || p.y > screenH + 200) continue;
            // Meteorological windDir is direction FROM which wind blows; flow vector is +180 deg
            const double flowRad = (wp.windDir + 180.0) * (PI / 180.0);
            const float spd = (float)wp.windKt;
            // Screen Y is down, so north (+cos) is -sy, east (+sin) is +sx
            samples.push_back({ p.x, p.y, (float)std::sin(flowRad) * spd, (float)(-std::cos(flowRad)) * spd, spd });
        }
        if (samples.empty()) return;

        BeginBlendMode(BLEND_ADDITIVE);
        rlBegin(RL_LINES);
        for (size_t i = 0; i < particles_.size(); ++i) {
            Particle& pt = particles_[i];
            if (pt.age <= 0.0f || pt.x < 0 || pt.x > screenW || pt.y < 0 || pt.y > screenH) {
                resetParticle(i, screenW, screenH, false);
                continue;
            }
            // Inverse-distance weighted wind interpolation
            float wx = 0, wy = 0, wsum = 0, wspd = 0;
            for (const Sample& s : samples) {
                const float dx = pt.x - s.sx, dy = pt.y - s.sy;
                const float d2 = dx * dx + dy * dy + 2500.0f;
                const float w = 1.0f / d2;
                wx += s.vx * w; wy += s.vy * w; wspd += s.spd * w; wsum += w;
            }
            if (wsum > 1e-9f) { wx /= wsum; wy /= wsum; wspd /= wsum; }
            const float px = pt.x, py = pt.y;
            const float scale = 2.6f * dt;
            pt.x += wx * scale;
            pt.y += wy * scale;
            pt.age -= dt;

            const float life = std::sin(std::clamp(pt.age / pt.maxAge, 0.0f, 1.0f) * (float)PI);
            const float t = std::clamp(wspd / 45.0f, 0.0f, 1.0f);
            const unsigned char r = (unsigned char)(90 + 165 * t);
            const unsigned char g = (unsigned char)(215 - 35 * std::max(0.0f, t - 0.5f) * 2.0f);
            const unsigned char b = (unsigned char)(255 - 140 * t);
            const unsigned char a = (unsigned char)(life * 175.0f);

            rlColor4ub(r, g, b, a);
            rlVertex2f(px, py);
            rlVertex2f(pt.x, pt.y);
        }
        rlEnd();
        EndBlendMode();
    }

private:
    struct Particle { float x, y, age, maxAge; };
    std::vector<Particle> particles_;

    void resetParticle(size_t i, float w, float h, bool stagger) {
        const float h1 = std::fmod((float)((i * 73 + 19) % 997) / 997.0f + (float)GetTime() * 0.13f, 1.0f);
        const float h2 = std::fmod((float)((i * 137 + 41) % 991) / 991.0f + (float)GetTime() * 0.07f, 1.0f);
        particles_[i].x = h1 * w;
        particles_[i].y = h2 * h;
        particles_[i].maxAge = 1.6f + (float)(i % 5) * 0.35f;
        particles_[i].age = stagger ? particles_[i].maxAge * h1 : particles_[i].maxAge;
    }
};

}  // namespace weather_fx
