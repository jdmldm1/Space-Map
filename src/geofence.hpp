#pragma once
// Geofences and alert rules for live traffic, and webhook delivery.
//
// A zone is a circle on the map. update() is called with the current aircraft and vessel lists and returns the new events
// as text. It only reports changes: whatever is already inside a zone when it is created (or loaded) is recorded silently.
//   * military aircraft and military vessels entering a zone      (rules.military)
//   * any aircraft / any vessel entering a zone                    (rules.anyAircraft / rules.anyVessel)
//   * a vessel inside a zone that stops reporting (AIS gap)       (rules.dark)
//   * an emergency squawk (7500 / 7600 / 7700) anywhere            (rules.emergency)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "adsb.hpp"
#include "ais.hpp"
#include "net.hpp"
#include "process.hpp"

struct Zone { std::string name; double lat = 0, lon = 0, radiusKm = 50; };

struct GeoRules { bool military = true, anyAircraft = false, anyVessel = false, dark = true, emergency = true; };

inline double greatCircleKm(double lat1, double lon1, double lat2, double lon2) {
    const double r = 3.14159265358979323846 / 180.0;
    const double dl = (lat2 - lat1) * r, dn = (lon2 - lon1) * r;
    const double a = std::sin(dl / 2) * std::sin(dl / 2) + std::cos(lat1 * r) * std::cos(lat2 * r) * std::sin(dn / 2) * std::sin(dn / 2);
    return 12742.0 * std::asin(std::min(1.0, std::sqrt(a)));
}

class Geofences {
public:
    std::vector<Zone> zones;
    GeoRules rules;

    // Forget what is inside the zones: the next update records the current traffic silently (also used when rules change).
    void reset() { inside_.clear(); primed_.clear(); alerted_.clear(); emergencyPrimed_ = false; }
    void add(const Zone& z) { zones.push_back(z); reset(); }
    void remove(size_t i) { if (i < zones.size()) { zones.erase(zones.begin() + (long)i); reset(); } }

    // vesselAgeS: seconds since a vessel was last heard, indexed like `vessels`.
    std::vector<std::string> update(const std::vector<Aircraft>& aircraft, const std::vector<Vessel>& vessels, const std::vector<double>& vesselAgeS, double now) {
        std::vector<std::string> events;
        auto seen = [&](const std::string& key, bool quiet, const std::string& text) {
            const bool fresh = !inside_.count(key);
            inside_[key] = now;
            if (fresh && !quiet) events.push_back(text);
        };
        for (size_t zi = 0; zi < zones.size(); ++zi) {
            const Zone& z = zones[zi];
            const bool quiet = !primed_.count((int)zi);
            for (const Aircraft& a : aircraft) {
                if (a.ground || (a.lat == 0 && a.lon == 0) || greatCircleKm(z.lat, z.lon, a.lat, a.lon) > z.radiusKm) continue;
                const bool mil = classifyMilitary(a);
                if (!((mil && rules.military) || rules.anyAircraft)) continue;
                char b[200];
                std::snprintf(b, sizeof b, "%s %s%s entered %s%s", mil ? "Military aircraft" : "Aircraft", a.call.empty() ? a.hex.c_str() : a.call.c_str(), a.type.empty() ? "" : (" (" + a.type + ")").c_str(), z.name.c_str(), a.hasAlt ? (" at " + std::to_string((int)(a.altFt)) + " ft").c_str() : "");
                seen(std::to_string(zi) + "|A|" + a.hex, quiet, b);
            }
            for (size_t vi = 0; vi < vessels.size(); ++vi) {
                const Vessel& v = vessels[vi];
                if (!v.hasPos || greatCircleKm(z.lat, z.lon, v.lat, v.lon) > z.radiusKm) continue;
                const double age = vi < vesselAgeS.size() ? vesselAgeS[vi] : 0.0;
                const std::string nm = v.name.empty() ? "MMSI " + std::to_string(v.mmsi) : v.name;
                if (rules.dark && age > 1200.0 && v.sog >= 2.0) {  // was moving, silent for 20+ minutes
                    const std::string key = std::to_string(zi) + "|D|" + std::to_string(v.mmsi);
                    if (!alerted_.count(key) && !quiet) {
                        char b[200];
                        std::snprintf(b, sizeof b, "Vessel %s went dark in %s: no AIS for %d min, last seen making %.0f kt", nm.c_str(), z.name.c_str(), (int)(age / 60.0), v.sog);
                        events.push_back(b);
                    }
                    alerted_[key] = now;
                    continue;
                }
                if (age > 1200.0) continue;
                const bool mil = ais::isMilitaryVessel(v);
                if (!((mil && rules.military) || rules.anyVessel)) continue;
                seen(std::to_string(zi) + "|V|" + std::to_string(v.mmsi), quiet, std::string(mil ? "Military vessel " : "Vessel ") + nm + " entered " + z.name);
            }
            primed_.insert((int)zi);
        }
        if (rules.emergency) {
            for (const Aircraft& a : aircraft) {
                if (a.squawk != "7500" && a.squawk != "7600" && a.squawk != "7700") continue;
                const std::string key = "E|" + a.hex + "|" + a.squawk;
                if (alerted_.count(key)) continue;
                alerted_[key] = now;
                if (!emergencyPrimed_) continue;  // what is squawking when the app starts is not news
                const char* what = a.squawk == "7500" ? "hijack" : a.squawk == "7600" ? "radio failure" : "general emergency";
                events.push_back("Squawk " + a.squawk + " (" + what + "): " + (a.call.empty() ? a.hex : a.call) + (a.type.empty() ? "" : " (" + a.type + ")"));
            }
            emergencyPrimed_ = emergencyPrimed_ || !aircraft.empty();
        }
        for (auto it = inside_.begin(); it != inside_.end();) it = now - it->second > 180.0 ? inside_.erase(it) : std::next(it);  // gone for 3 minutes: a return counts as a new entry
        for (auto it = alerted_.begin(); it != alerted_.end();) it = now - it->second > 6 * 3600.0 ? alerted_.erase(it) : std::next(it);
        return events;
    }

    void save(const std::string& path) const {
        std::ofstream f(path);
        f << "# name|lat|lon|radius_km\n";
        for (const Zone& z : zones) f << z.name << '|' << z.lat << '|' << z.lon << '|' << z.radiusKm << '\n';
        f << "@rules " << rules.military << rules.anyAircraft << rules.anyVessel << rules.dark << rules.emergency << '\n';
    }
    void load(const std::string& path) {
        std::ifstream f(path);
        std::string line;
        zones.clear();
        while (std::getline(f, line)) {
            if (line.rfind("@rules ", 0) == 0 && line.size() >= 12) {
                rules.military = line[7] == '1'; rules.anyAircraft = line[8] == '1'; rules.anyVessel = line[9] == '1'; rules.dark = line[10] == '1'; rules.emergency = line[11] == '1';
                continue;
            }
            if (line.empty() || line[0] == '#') continue;
            std::istringstream ls(line);
            std::string name, a, b, c;
            if (!std::getline(ls, name, '|') || !std::getline(ls, a, '|') || !std::getline(ls, b, '|') || !std::getline(ls, c, '|')) continue;
            Zone z; z.name = name; z.lat = std::atof(a.c_str()); z.lon = std::atof(b.c_str()); z.radiusKm = std::clamp(std::atof(c.c_str()), 1.0, 2000.0);
            zones.push_back(z);
        }
        reset();
    }

private:
    std::map<std::string, double> inside_, alerted_;
    std::set<int> primed_;
    bool emergencyPrimed_ = false;
};

inline std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n";
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

#ifdef _WIN32
constexpr const char* kNullDevice = "NUL";
#else
constexpr const char* kNullDevice = "/dev/null";
#endif

inline bool validWebhookUrl(const std::string& u) {
    if (u.rfind("https://", 0) != 0 || u.size() < 16 || u.size() > 400) return false;
    for (char c : u) if (c == '"' || c == ' ' || c == '\'' || c == '`' || c == '\\' || c == '\n' || c == '\r' || c == '^' || c == '|' || c == '<' || c == '>') return false;
    return true;
}

// POST {"content": text, "text": text}: Discord reads "content", Slack and most others read "text".
inline void postWebhook(const std::string& url, const std::string& text, const std::string& tmpDir) {
    if (!validWebhookUrl(url)) return;
    std::thread([url, text, tmpDir]() {
        const std::string file = tmpDir + "webhook_payload.json";
        { std::ofstream f(file, std::ios::binary); f << "{\"content\":\"" << jsonEscape(text) << "\",\"text\":\"" << jsonEscape(text) << "\"}"; }
        runCommandHidden("curl -s -m 15 -X POST -H \"Content-Type: application/json\" -A \"spacemap/1.0\" -d @\"" + file + "\" \"" + url + "\" -o " + std::string(kNullDevice));
    }).detach();
}
