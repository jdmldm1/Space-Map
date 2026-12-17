#pragma once
// Physically based Mode::Sky enhancements:
//   * 360-degree terrain ridge silhouette sampled from NASA ASTER GDEM (assets/relief.jpg)
//   * First-person overhead Aurora Borealis / Australis curtains from NOAA OVATION
//   * Live local ADS-B aircraft with contrails in the sky dome
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "adsb.hpp"
#include "hazards.hpp"
#include "observer.hpp"
#include "paths.hpp"
#include "raylib.h"

namespace sky_fx {

class TerrainHorizon {
public:
    void init() {
        if (initTried_) return;
        initTried_ = true;
        const std::string p = paths::assetPath("assets/relief.jpg");
        if (!FileExists(p.c_str())) return;
        Image img = LoadImage(p.c_str());
        if (!img.data) return;
        ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
        w_ = img.width; h_ = img.height;
        elev_.resize((size_t)w_ * h_, 0.0f);
        const unsigned char* px = (const unsigned char*)img.data;
        for (int i = 0; i < w_ * h_; ++i) {
            const float r = px[i * 3], g = px[i * 3 + 1], b = px[i * 3 + 2];
            const bool ocean = b > g + 12.0f && b > r + 25.0f;
            elev_[i] = ocean ? 0.0f : std::pow(std::clamp(((0.299f * r + 0.587f * g + 0.114f * b) - 95.0f) / 110.0f, 0.0f, 1.0f), 1.6f) * 5200.0f;
        }
        UnloadImage(img);
    }

    void updateForStation(double lat, double lon) {
        init();
        if (elev_.empty() || (std::fabs(lat - lastLat_) < 0.05 && std::fabs(lon - lastLon_) < 0.05)) return;
        lastLat_ = lat; lastLon_ = lon;
        const float obsH = sampleElev(lat, lon);
        const double cosLat = std::max(0.15, std::cos(lat * DEG));
        for (int a = 0; a < 360; ++a) {
            const double az = a * DEG;
            float maxElDeg = 0.0f;
            for (double distKm : { 8.0, 16.0, 28.0, 45.0, 70.0, 100.0 }) {
                const double dLat = (distKm / 111.32) * std::cos(az);
                const double dLon = (distKm / (111.32 * cosLat)) * std::sin(az);
                const float h = sampleElev(lat + dLat, lon + dLon);
                const double dropKm = (distKm * distKm) / (2.0 * 6371.0);
                const float elDeg = (float)(std::atan2((h - obsH) * 0.001 - dropKm, distKm) / DEG);
                if (elDeg > maxElDeg) maxElDeg = elDeg;
            }
            profile_[a] = std::clamp(maxElDeg, 0.0f, 22.0f);
        }
        ready_ = true;
    }

    template <typename ProjFn>
    void draw(ProjFn&& projectSky) const {
        if (!ready_) return;
        Vector2 prevTop{}, prevBot{};
        bool havePrev = false;
        const Color ridgeCol{ 8, 10, 14, 255 };
        for (int a = 0; a <= 360; a += 2) {
            const int idx = a % 360;
            const double az = idx * DEG;
            const double elTop = profile_[idx] * DEG;
            const double elBot = -8.0 * DEG;
            Vector2 pTop, pBot;
            const bool okT = projectSky(std::cos(elTop) * std::sin(az), std::cos(elTop) * std::cos(az), std::sin(elTop), pTop);
            const bool okB = projectSky(std::cos(elBot) * std::sin(az), std::cos(elBot) * std::cos(az), std::sin(elBot), pBot);
            if (okT && okB && havePrev) {
                DrawTriangle(prevBot, pTop, prevTop, ridgeCol);
                DrawTriangle(prevBot, prevTop, pTop, ridgeCol);
                DrawTriangle(prevBot, pBot, pTop, ridgeCol);
                DrawTriangle(prevBot, pTop, pBot, ridgeCol);
                DrawLineV(prevTop, pTop, Fade({ 90, 110, 145, 255 }, 0.35f));
            }
            prevTop = pTop; prevBot = pBot;
            havePrev = okT && okB;
        }
    }

private:
    float sampleElev(double lat, double lon) const {
        if (elev_.empty()) return 0.0f;
        const double u = std::fmod(lon + 180.0, 360.0) / 360.0;
        const double v = std::clamp((90.0 - lat) / 180.0, 0.0, 0.9999);
        const int x = std::clamp((int)((u < 0 ? u + 1.0 : u) * w_), 0, w_ - 1);
        const int y = std::clamp((int)(v * h_), 0, h_ - 1);
        return elev_[(size_t)y * w_ + x];
    }

    bool initTried_ = false, ready_ = false;
    int w_ = 0, h_ = 0;
    double lastLat_ = -999.0, lastLon_ = -999.0;
    std::vector<float> elev_;
    float profile_[360]{};
};

template <typename ProjFn>
inline void drawSkyAurora(const std::vector<AuroraPoint>& auroraList, double obsLat, double obsLon, float starVis, float timeSec, ProjFn&& projectSky) {
    if (auroraList.empty() || starVis <= 0.15f) return;
    const double cosLat = std::max(0.15, std::cos(obsLat * DEG));
    for (size_t i = 0; i < auroraList.size(); i += 3) {
        const AuroraPoint& a = auroraList[i];
        if (a.p < 12) continue;
        const double dLat = a.lat - obsLat, dLon = a.lon - obsLon;
        if (std::fabs(dLat) > 20.0 || std::fabs(dLon) > 35.0) continue;
        const double northKm = dLat * 111.32;
        const double eastKm = dLon * 111.32 * cosLat;
        const double horizKm = std::sqrt(northKm * northKm + eastKm * eastKm);
        if (horizKm > 2000.0 || horizKm < 10.0) continue;

        const double az = std::atan2(eastKm, northKm);
        const double dropKm = (horizKm * horizKm) / (2.0 * 6371.0);
        const double el0 = std::atan2(105.0 - dropKm, horizKm);
        const double el1 = std::atan2(230.0 - dropKm, horizKm);
        if (el1 < 0.02) continue;

        Vector2 p0, p1;
        if (!projectSky(std::cos(el0) * std::sin(az), std::cos(el0) * std::cos(az), std::sin(el0), p0)) continue;
        if (!projectSky(std::cos(el1) * std::sin(az), std::cos(el1) * std::cos(az), std::sin(el1), p1)) continue;

        const float shimmer = 0.55f + 0.45f * std::sin(timeSec * 1.4f + (float)a.lon * 0.3f);
        const float alpha = std::min(1.0f, (a.p / 80.0f) * starVis * shimmer * 0.45f);
        const Color cBot = { 40, 255, 130, 255 };
        const Color cTop = { 185, 70, 255, 255 };
        DrawLineEx(p0, Vector2Lerp(p0, p1, 0.5f), 4.0f, Fade(cBot, alpha));
        DrawLineEx(Vector2Lerp(p0, p1, 0.5f), p1, 3.0f, Fade(cTop, alpha * 0.65f));
    }
}

template <typename ProjFn>
inline void drawSkyAircraft(const std::vector<Aircraft>& acs, double obsLat, double obsLon, bool showLabels, ProjFn&& projectSky) {
    if (acs.empty()) return;
    const double cosLat = std::max(0.15, std::cos(obsLat * DEG));
    for (const Aircraft& a : acs) {
        if (a.ground || !a.hasAlt || a.altFt < 500.0) continue;
        const double dLat = a.lat - obsLat, dLon = a.lon - obsLon;
        if (std::fabs(dLat) > 2.8 || std::fabs(dLon) > 4.0) continue;
        const double northKm = dLat * 111.32;
        const double eastKm = dLon * 111.32 * cosLat;
        const double horizKm = std::sqrt(northKm * northKm + eastKm * eastKm);
        if (horizKm > 260.0 || horizKm < 0.3) continue;

        const double altKm = a.altFt * 0.0003048;
        const double dropKm = (horizKm * horizKm) / (2.0 * 6371.0);
        const double el = std::atan2(altKm - dropKm, horizKm);
        if (el < 0.01) continue;
        const double az = std::atan2(eastKm, northKm);

        Vector2 s;
        if (!projectSky(std::cos(el) * std::sin(az), std::cos(el) * std::cos(az), std::sin(el), s)) continue;

        // Contrail wake behind aircraft if above 22,000 ft
        if (a.altFt > 22000.0) {
            const double hdg = a.track * DEG;
            const double tNorth = northKm - 14.0 * std::cos(hdg), tEast = eastKm - 14.0 * std::sin(hdg);
            const double tHor = std::sqrt(tNorth * tNorth + tEast * tEast);
            const double tEl = std::atan2(altKm - (tHor * tHor) / (2.0 * 6371.0), tHor);
            const double tAz = std::atan2(tEast, tNorth);
            Vector2 ts;
            if (projectSky(std::cos(tEl) * std::sin(tAz), std::cos(tEl) * std::cos(tAz), std::sin(tEl), ts))
                DrawLineEx(s, ts, 1.5f, Fade({ 235, 245, 255, 255 }, 0.32f));
        }

        const Color col = a.mil ? Color{ 255, 110, 100, 255 } : Color{ 255, 220, 120, 255 };
        DrawCircleV(s, 2.5f, col);
        if (showLabels && !a.call.empty() && horizKm < 95.0)
            UiText(a.call.c_str(), (int)s.x + 6, (int)s.y - 6, 11, Fade(col, 0.85f));
    }
}

}  // namespace sky_fx
