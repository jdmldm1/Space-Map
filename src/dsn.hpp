#pragma once
// Live NASA Deep Space Network (DSN Now) feed: https://eyes.nasa.gov/dsn/data/dsn.xml
// Polls active Goldstone, Madrid, and Canberra dishes and renders 3D uplink/downlink beams.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ais.hpp"
#include "missions.hpp"
#include "net.hpp"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

struct DsnLink {
    std::string station;   // gdscc, mdscc, cdscc
    std::string dish;      // e.g. DSS-14
    std::string target;    // e.g. VGR1, JWST
    std::string missionKey;
    std::string band;      // X, Ka, S
    double lat = 0, lon = 0;
    double dataRateBps = 0;
    bool up = false, down = false;
};

namespace dsn_detail {
inline std::string xmlAttr(const std::string& tag, const char* attr) {
    const std::string pat = std::string(attr) + "=\"";
    const size_t p = tag.find(pat);
    if (p == std::string::npos) return "";
    const size_t e = tag.find('"', p + pat.size());
    return e == std::string::npos ? "" : tag.substr(p + pat.size(), e - p - pat.size());
}

inline std::string mapTargetKey(const std::string& t) {
    if (t == "VGR1") return "voyager1";
    if (t == "VGR2") return "voyager2";
    if (t == "JWST") return "jwst";
    if (t == "JNO") return "juno";
    if (t == "NHPC") return "newhorizons";
    if (t == "ORX") return "osirisrex";
    if (t == "SPP") return "parker";
    if (t == "EUCP") return "europaclipper";
    if (t == "LUCY") return "lucy";
    if (t == "PSYC") return "psyche";
    if (t == "BEPI") return "bepicolombo";
    if (t == "JUIC") return "juice";
    if (t == "EUCL") return "euclid";
    if (t == "SOLO") return "solarorbiter";
    if (t == "ART2" || t == "ORION") return "artemis2";
    return "";
}

inline void stationCoords(const std::string& st, double& lat, double& lon) {
    if (st == "gdscc") { lat = 35.4267; lon = -116.8900; }       // Goldstone
    else if (st == "mdscc") { lat = 40.4314; lon = -4.2480; }    // Madrid
    else { lat = -35.4014; lon = 148.9817; }                     // Canberra
}
}  // namespace dsn_detail

class DsnFeed {
public:
    explicit DsnFeed(std::string tmpFile) : tmp_(std::move(tmpFile)) {}
    ~DsnFeed() { quit_ = true; if (th_.joinable()) th_.detach(); }
    void start() { th_ = std::thread([this] { loop(); }); }
    void setEnabled(bool on) { on_ = on; if (on && next_ > steadySeconds() + 5.0) next_ = 0.0; }
    bool enabled() const { return on_; }
    unsigned version() const { return version_; }
    std::vector<DsnLink> links() { std::lock_guard<std::mutex> lk(m_); return links_; }
    std::string status() { std::lock_guard<std::mutex> lk(m_); return status_; }

    static std::vector<DsnLink> parse(const std::string& xml) {
        using namespace dsn_detail;
        std::vector<DsnLink> out;
        std::string curStation = "gdscc";
        double stLat = 35.4267, stLon = -116.8900;

        size_t pos = 0;
        while (pos < xml.size()) {
            const size_t lt = xml.find('<', pos);
            if (lt == std::string::npos) break;
            const size_t gt = xml.find('>', lt);
            if (gt == std::string::npos) break;
            const std::string tag = xml.substr(lt + 1, gt - lt - 1);
            pos = gt + 1;

            if (tag.compare(0, 7, "station") == 0) {
                const std::string nm = xmlAttr(tag, "name");
                if (!nm.empty()) { curStation = nm; stationCoords(curStation, stLat, stLon); }
            } else if (tag.compare(0, 4, "dish") == 0 && tag.find("name=\"") != std::string::npos) {
                const size_t endDish = xml.find("</dish>", pos);
                if (endDish == std::string::npos) continue;
                const std::string body = xml.substr(pos, endDish - pos);
                pos = endDish + 7;

                const size_t tp = body.find("<target");
                if (tp == std::string::npos) continue;
                const size_t tEnd = body.find('>', tp);
                if (tEnd == std::string::npos) continue;
                const std::string tTag = body.substr(tp + 1, tEnd - tp - 1);
                const std::string target = xmlAttr(tTag, "name");
                if (target.empty() || target == "DSN" || target == "NONE") continue;

                DsnLink lk;
                lk.station = curStation;
                lk.dish = xmlAttr(tag, "name");
                lk.target = target;
                lk.missionKey = mapTargetKey(target);
                lk.lat = stLat;
                lk.lon = stLon;

                const size_t ds = body.find("<downSignal");
                if (ds != std::string::npos) {
                    const size_t dEnd = body.find('>', ds);
                    if (dEnd != std::string::npos) {
                        const std::string dTag = body.substr(ds + 1, dEnd - ds - 1);
                        const std::string active = xmlAttr(dTag, "active");
                        if (active != "false") {
                            lk.down = true;
                            lk.band = xmlAttr(dTag, "band");
                            lk.dataRateBps = std::atof(xmlAttr(dTag, "dataRate").c_str());
                        }
                    }
                }
                const size_t us = body.find("<upSignal");
                if (us != std::string::npos) {
                    const size_t uEnd = body.find('>', us);
                    if (uEnd != std::string::npos && xmlAttr(body.substr(us + 1, uEnd - us - 1), "active") != "false") {
                        lk.up = true;
                        if (lk.band.empty()) lk.band = xmlAttr(body.substr(us + 1, uEnd - us - 1), "band");
                    }
                }
                if (lk.down || lk.up) out.push_back(std::move(lk));
            }
        }
        return out;
    }

private:
    void loop() {
        while (!quit_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            const double now = steadySeconds();
            if (!on_ || now < next_) continue;
            if (curlGet("https://eyes.nasa.gov/dsn/data/dsn.xml", tmp_, 12)) {
                auto parsed = parse(readFile(tmp_));
                std::lock_guard<std::mutex> lk(m_);
                links_ = std::move(parsed);
                status_ = "DSN: " + std::to_string(links_.size()) + " active links";
                ++version_;
                next_ = now + 45.0;
            } else {
                std::lock_guard<std::mutex> lk(m_);
                status_ = "DSN: unavailable";
                next_ = now + 60.0;
            }
        }
    }
    std::string tmp_, status_ = "DSN: idle";
    std::vector<DsnLink> links_;
    std::mutex m_;
    std::thread th_;
    std::atomic<bool> on_{ false }, quit_{ false };
    std::atomic<unsigned> version_{ 0 };
    std::atomic<double> next_{ 0 };
};

namespace dsn_viz {

inline Vector3 latLonGlobe(double latDeg, double lonDeg, float r, double earthRotRad) {
    const double lat = latDeg * (PI / 180.0), lon = lonDeg * (PI / 180.0) + earthRotRad;
    return { (float)(r * std::cos(lat) * std::cos(lon)),
             (float)(r * std::sin(lat)),
             (float)(-r * std::cos(lat) * std::sin(lon)) };
}

inline void drawDsnBeams3D(const std::vector<DsnLink>& links, const std::vector<Mission>& missions, double simTime,
                           float earthR, double earthRotRad, float timeSec) {
    if (links.empty()) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlBegin(RL_LINES);
    for (size_t i = 0; i < links.size(); ++i) {
        const DsnLink& lk = links[i];
        const Vector3 pad = latLonGlobe(lk.lat, lk.lon, earthR * 1.002f, earthRotRad);
        const Vector3 N = Vector3Normalize(pad);

        // Aim toward the mission's direction if known, otherwise zenith
        Vector3 dir = N;
        for (const Mission& m : missions) {
            if (m.key == lk.missionKey && m.covers(simTime)) {
                const Vec3d p = m.at(simTime);
                const Vector3 mp = { (float)p.x, (float)p.z, (float)-p.y };
                if (Vector3LengthSqr(mp) > 1e-6f) {
                    const Vector3 cand = Vector3Normalize(mp);
                    if (Vector3DotProduct(cand, N) > 0.05f) dir = cand;
                }
                break;
            }
        }

        const float beamLen = earthR * 2.4f;
        const Vector3 tip = Vector3Add(pad, Vector3Scale(dir, beamLen));
        const Color col = lk.up ? Color{ 255, 165, 80, 255 } : Color{ 80, 225, 255, 255 };

        rlColor4ub(col.r, col.g, col.b, 95);
        rlVertex3f(pad.x, pad.y, pad.z);
        rlVertex3f(tip.x, tip.y, tip.z);

        // Animated RF carrier pulse packets along the beam
        for (int p = 0; p < 3; ++p) {
            const float f0 = std::fmod(timeSec * 0.65f + (float)p / 3.0f + i * 0.19f, 1.0f);
            const float f1 = std::min(1.0f, f0 + 0.09f);
            const float t0 = lk.up ? f0 : (1.0f - f0);
            const float t1 = lk.up ? f1 : (1.0f - f1);
            const Vector3 a = Vector3Lerp(pad, tip, t0);
            const Vector3 b = Vector3Lerp(pad, tip, t1);
            rlColor4ub(col.r, col.g, col.b, 220);
            rlVertex3f(a.x, a.y, a.z);
            rlVertex3f(b.x, b.y, b.z);
        }
    }
    rlEnd();
    EndBlendMode();
}

}  // namespace dsn_viz
