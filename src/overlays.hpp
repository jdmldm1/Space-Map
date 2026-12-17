#pragma once
// Extra map / globe overlays, all from public sources that need no key:
//   map tiles          NASA GIBS sea-surface temperature and aerosol (smoke, dust), OpenSeaMap seamarks, OpenRailwayMap
//   live feeds         NOAA buoys, NWS severe-weather polygons, NHC tropical cyclones, GDACS disaster alerts, NASA/JPL
//                      fireballs, aviation SIGMETs, airport weather (METAR, follows the map view), submarine cables
//   bundled datasets   country borders, state lines, time zones, airports, ports (Natural Earth, public domain; see
//                      scripts/gen_overlays.py) and observatories / spaceports / ground stations (assets/overlays/sites.csv)
// A feed runs on one background thread and only while its overlay is switched on. Each overlay produces a Data block of
// points and polylines (with positions precomputed for both the flat map and the globe) that the renderer draws.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "net.hpp"
#include "paths.hpp"
#include "raylib.h"
#include "time_utils.hpp"
#include "ui.hpp"

namespace ov {

enum Id { SST, AOD, SEAMARKS, RAIL,                                      // tiles (map view)
          BUOYS, NWS, NHC, GDACS, FIREBALLS, SIGMET, METAR, CABLES,      // live feeds
          BORDERS, STATES, TIMEZONES, AIRPORTS, PORTS, SITES,            // bundled datasets
          NEO,                                                           // list feed: close-approach asteroids (a card, no map symbols)
          COUNT };
enum Kind { Tile, Feed, Bundled };

struct Def { const char* key; const char* name; const char* hint; Kind kind; };

inline const Def* defs() {
    static const Def d[COUNT] = {
        { "sst", "Sea surface temperature", "NASA GIBS (GHRSST MUR), about 2 days old. Map view", Tile },
        { "aod", "Smoke, dust and aerosol", "NASA GIBS MODIS aerosol optical depth, daily. Map view", Tile },
        { "seamarks", "Seamarks and harbours", "OpenSeaMap: buoys, lights, harbours. Map view, zoom in", Tile },
        { "rail", "Railways", "OpenRailwayMap. Map view, zoom in", Tile },
        { "buoys", "Ocean buoys: waves and wind", "NOAA National Data Buoy Center, latest observation per station", Feed },
        { "nws", "US severe weather warnings", "National Weather Service: severe and extreme alerts that have a warning polygon", Feed },
        { "nhc", "Tropical cyclones", "NOAA National Hurricane Center active storms (Atlantic and eastern Pacific)", Feed },
        { "gdacs", "Disaster alerts (GDACS)", "UN / EU Global Disaster Alert: orange and red cyclones, floods, volcanoes, droughts, wildfires", Feed },
        { "fireballs", "Fireballs (bolides)", "NASA / JPL CNEOS: the latest detected fireball impacts", Feed },
        { "sigmet", "Aviation SIGMETs", "Turbulence, icing, thunderstorms, volcanic ash and cyclone warnings for aircraft (aviationweather.gov)", Feed },
        { "metar", "Airport weather (METAR)", "Flight category by airport; loads for the area in view when zoomed in. Map view", Feed },
        { "cables", "Submarine cables", "TeleGeography submarine cable map", Feed },
        { "borders", "Country borders", "Natural Earth", Bundled },
        { "states", "State and province lines", "Natural Earth; appears when zoomed in", Bundled },
        { "timezones", "Time zones", "Natural Earth time zone boundaries", Bundled },
        { "airports", "Airports", "Natural Earth; larger airports first, more as you zoom in", Bundled },
        { "ports", "Ports", "Natural Earth; larger ports first, more as you zoom in", Bundled },
        { "sites", "Observatories, spaceports, ground stations", "Orange: spaceports. Cyan: observatories. Green: ground stations and control centres", Bundled },
        { "neo", "Asteroid close approaches", "NASA / JPL: near-Earth objects passing within about 20 lunar distances in the next 60 days (a card on the left)", Feed },
    };
    return d;
}

// ---- geometry --------------------------------------------------------------------------------------------------------
// A position with everything either view needs precomputed: lon/lat, Web-Mercator world coordinates (0..1) for the map and a
// unit vector for the globe.
struct Geo { float lat = 0, lon = 0, u = 0, v = 0, x = 0, y = 0, z = 0; };

inline Geo makeGeo(double lat, double lon) {
    Geo g;
    const double rad = 3.14159265358979323846 / 180.0;
    g.lat = (float)lat; g.lon = (float)lon;
    g.u = (float)((lon + 180.0) / 360.0);
    const double sn = std::sin(std::clamp(lat, -85.0511, 85.0511) * rad);
    g.v = (float)(0.5 - std::log((1.0 + sn) / (1.0 - sn)) / (4.0 * 3.14159265358979323846));
    const double la = lat * rad, lo = lon * rad;
    g.x = (float)(std::cos(la) * std::cos(lo)); g.y = (float)std::sin(la); g.z = (float)(-std::cos(la) * std::sin(lo));
    return g;
}

struct Pt { Geo g; int cls = 0; float val = 0; std::string label; };
struct Ln { std::vector<Geo> v; int cls = 0; unsigned rgb = 0; bool closed = false; float u0 = 1, u1 = 0, v0 = 1, v1 = 0; std::string label; };
struct Data { std::vector<Pt> pts; std::vector<Ln> lines; std::vector<std::pair<std::string, std::string>> rows; };

inline void addLine(Data& d, const std::vector<std::pair<double, double>>& latLon, int cls, bool closed, const std::string& label, unsigned rgb = 0) {
    if (latLon.size() < 2) return;
    Ln l; l.cls = cls; l.closed = closed; l.label = label; l.rgb = rgb;
    for (auto& p : latLon) {
        l.v.push_back(makeGeo(p.first, p.second));
        l.u0 = std::min(l.u0, l.v.back().u); l.u1 = std::max(l.u1, l.v.back().u);
        l.v0 = std::min(l.v0, l.v.back().v); l.v1 = std::max(l.v1, l.v.back().v);
    }
    d.lines.push_back(std::move(l));
}
inline void addPoint(Data& d, double lat, double lon, int cls, float val, const std::string& label) {
    if (!(lat >= -90 && lat <= 90 && lon >= -360 && lon <= 360)) return;
    if (lon > 180) lon -= 360;
    Pt p; p.g = makeGeo(lat, lon); p.cls = cls; p.val = val; p.label = label;
    d.pts.push_back(std::move(p));
}

// ---- minimal JSON ----------------------------------------------------------------------------------------------------
struct J {
    enum T : char { Null, Bool, Num, Str, Arr, Obj } t = Null;
    double n = 0;
    std::string s;
    std::vector<J> a;
    std::vector<std::pair<std::string, J>> o;

    const J* get(const char* k) const {
        if (t != Obj) return nullptr;
        for (const auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
    bool has(const char* k) const { const J* j = get(k); return j && j->t != Null; }
    double num(const char* k, double d = 0) const {
        const J* j = get(k);
        if (!j) return d;
        if (j->t == Num) return j->n;
        if (j->t == Str) { char* e = nullptr; const double v = std::strtod(j->s.c_str(), &e); return e == j->s.c_str() ? d : v; }
        return d;
    }
    std::string str(const char* k) const {
        const J* j = get(k);
        if (!j) return "";
        if (j->t == Str) return j->s;
        if (j->t == Num) { char b[40]; std::snprintf(b, sizeof b, "%g", j->n); return b; }
        return "";
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}
    bool parse(J& out) { ws(); const bool ok = value(out, 0); return ok; }
private:
    const std::string& s_;
    size_t p_ = 0;
    void ws() { while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\n' || s_[p_] == '\r' || s_[p_] == '\t' || (unsigned char)s_[p_] == 0xEF || (unsigned char)s_[p_] == 0xBB || (unsigned char)s_[p_] == 0xBF)) ++p_; }
    bool lit(const char* w) { const size_t n = std::strlen(w); if (s_.compare(p_, n, w) == 0) { p_ += n; return true; } return false; }
    static void utf8(std::string& o, unsigned c) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xE0 | (c >> 12)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    bool string(std::string& o) {
        if (p_ >= s_.size() || s_[p_] != '"') return false;
        ++p_;
        while (p_ < s_.size() && s_[p_] != '"') {
            char c = s_[p_++];
            if (c != '\\') { o += c; continue; }
            if (p_ >= s_.size()) return false;
            c = s_[p_++];
            switch (c) {
                case 'n': o += '\n'; break; case 't': o += ' '; break; case 'r': break; case 'b': case 'f': break;
                case 'u': { unsigned cp = 0; for (int i = 0; i < 4 && p_ < s_.size(); ++i) { const char h = s_[p_++]; cp = cp * 16 + (unsigned)(std::isdigit((unsigned char)h) ? h - '0' : (std::tolower(h) - 'a' + 10)); } if (cp >= 0xD800 && cp < 0xE000) cp = '?'; utf8(o, cp); break; }
                default: o += c;
            }
        }
        if (p_ >= s_.size()) return false;
        ++p_;
        return true;
    }
    bool value(J& v, int depth) {
        if (depth > 40 || p_ >= s_.size()) return false;
        const char c = s_[p_];
        if (c == '{') {
            ++p_; v.t = J::Obj; ws();
            if (p_ < s_.size() && s_[p_] == '}') { ++p_; return true; }
            for (;;) {
                ws(); std::string k;
                if (!string(k)) return false;
                ws(); if (p_ >= s_.size() || s_[p_] != ':') return false; ++p_; ws();
                J child; if (!value(child, depth + 1)) return false;
                v.o.emplace_back(std::move(k), std::move(child));
                ws(); if (p_ >= s_.size()) return false;
                if (s_[p_] == ',') { ++p_; continue; }
                if (s_[p_] == '}') { ++p_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++p_; v.t = J::Arr; ws();
            if (p_ < s_.size() && s_[p_] == ']') { ++p_; return true; }
            for (;;) {
                ws(); J child; if (!value(child, depth + 1)) return false;
                v.a.push_back(std::move(child));
                ws(); if (p_ >= s_.size()) return false;
                if (s_[p_] == ',') { ++p_; continue; }
                if (s_[p_] == ']') { ++p_; return true; }
                return false;
            }
        }
        if (c == '"') { v.t = J::Str; return string(v.s); }
        if (lit("true")) { v.t = J::Bool; v.n = 1; return true; }
        if (lit("false")) { v.t = J::Bool; return true; }
        if (lit("null")) { v.t = J::Null; return true; }
        char* e = nullptr;
        v.n = std::strtod(s_.c_str() + p_, &e);
        if (e == s_.c_str() + p_) return false;
        p_ = (size_t)(e - s_.c_str()); v.t = J::Num;
        return true;
    }
};

inline bool parseJson(const std::string& s, J& out) { return JsonParser(s).parse(out); }

// ---- parsers (static, no network) ------------------------------------------------------------------------------------
inline std::string fmt(const char* f, double a) { char b[96]; std::snprintf(b, sizeof b, f, a); return b; }

// GeoJSON ring / line: [[lon, lat], ...]
inline std::vector<std::pair<double, double>> ringOf(const J& arr) {
    std::vector<std::pair<double, double>> r;
    for (const J& c : arr.a) if (c.t == J::Arr && c.a.size() >= 2) r.emplace_back(c.a[1].n, c.a[0].n);
    return r;
}

inline void parseMetar(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root) || root.t != J::Arr) return;
    for (const J& m : root.a) {
        if (!m.has("lat") || !m.has("lon")) continue;
        const std::string cat = m.str("fltCat");
        const int cls = cat == "VFR" ? 0 : cat == "MVFR" ? 1 : cat == "IFR" ? 2 : cat == "LIFR" ? 3 : 4;
        std::string label = m.str("icaoId") + "  " + m.str("name") + "  ·  " + (cat.empty() ? "no category" : cat);
        if (m.has("temp")) label += "  ·  " + fmt("%.0f", m.num("temp")) + "\xC2\xB0""C";
        if (m.has("wspd")) { label += "  ·  wind " + fmt("%.0f", m.num("wdir")) + "\xC2\xB0 " + fmt("%.0f", m.num("wspd")) + " kt"; if (m.has("wgst")) label += " G" + fmt("%.0f", m.num("wgst")); }
        if (m.has("visib")) label += "  ·  vis " + fmt("%.0f", m.num("visib")) + " sm";
        const std::string wx = m.str("wxString");
        if (!wx.empty()) label += "  ·  " + wx;
        addPoint(d, m.num("lat"), m.num("lon"), cls, 0, label);
    }
}

inline void parseSigmet(const std::string& text, Data& d, double now) {
    J root; if (!parseJson(text, root) || root.t != J::Arr) return;
    for (const J& s : root.a) {
        const J* c = s.get("coords");
        if (!c || c->t != J::Arr || c->a.size() < 3) continue;
        const double until = s.num("validTimeTo");
        if (until > 0 && until < now) continue;
        const std::string h = s.str("hazard");
        const int cls = h == "TS" || h == "CONVECTIVE" ? 0 : h == "TURB" ? 1 : h == "ICE" ? 2 : h == "VA" || h == "ASH" ? 3 : h == "TC" ? 4 : h == "MTW" ? 5 : 6;
        static const char* names[] = { "Thunderstorms", "Turbulence", "Icing", "Volcanic ash", "Tropical cyclone", "Mountain waves", "IFR / other" };
        std::string label = std::string("SIGMET: ") + names[cls];
        std::string fir = s.str("firName"); if (fir.empty()) fir = s.str("icaoId");
        if (!fir.empty()) label += "  ·  " + fir;
        const std::string q = s.str("qualifier"); if (!q.empty()) label += "  ·  " + q;
        if (s.has("top")) label += "  ·  up to FL" + fmt("%.0f", s.num("top") / 100.0);
        if (until > 0) label += "  ·  until " + formatTime(until, "%H:%MZ");
        std::vector<std::pair<double, double>> r;
        for (const J& p : c->a) r.emplace_back(p.num("lat"), p.num("lon"));
        addLine(d, r, cls, true, label);
    }
}

inline void parseNws(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* fs = root.get("features"); if (!fs) return;
    for (const J& f : fs->a) {
        const J* g = f.get("geometry"); const J* pr = f.get("properties");
        if (!g || g->t != J::Obj || !pr) continue;
        const std::string ev = pr->str("event");
        int cls = pr->str("severity") == "Extreme" ? 1 : 0;
        auto has = [&](const char* w) { return ev.find(w) != std::string::npos; };
        if (has("Tornado")) cls = 2; else if (has("Flood") || has("Tsunami") || has("Storm Surge")) cls = 3; else if (has("Winter") || has("Blizzard") || has("Ice") || has("Snow") || has("Freez")) cls = 4;
        else if (has("Wind") || has("Thunderstorm") || has("Fire") || has("Heat") || has("Hurricane") || has("Tropical")) cls = 5;
        std::string label = ev + "  ·  " + pr->str("areaDesc");
        if (label.size() > 130) label = label.substr(0, 127) + "...";
        const J* co = g->get("coordinates"); if (!co) continue;
        if (g->str("type") == "Polygon") { for (const J& ring : co->a) addLine(d, ringOf(ring), cls, true, label); }
        else if (g->str("type") == "MultiPolygon") { for (const J& poly : co->a) for (const J& ring : poly.a) addLine(d, ringOf(ring), cls, true, label); }
    }
}

inline void parseNhc(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* st = root.get("activeStorms"); if (!st) return;
    for (const J& s : st->a) {
        if (!s.has("latitudeNumeric")) continue;
        const double kt = s.num("intensity");
        const int cls = kt < 34 ? 0 : kt < 64 ? 1 : kt < 96 ? 2 : 3;
        std::string label = s.str("classification") + " " + s.str("name") + "  ·  " + fmt("%.0f", kt) + " kt";
        if (s.has("pressure")) label += "  ·  " + fmt("%.0f", s.num("pressure")) + " mb";
        if (s.has("movementSpeed")) label += "  ·  moving " + fmt("%.0f", s.num("movementDir")) + "\xC2\xB0 at " + fmt("%.0f", s.num("movementSpeed")) + " mph";
        addPoint(d, s.num("latitudeNumeric"), s.num("longitudeNumeric"), cls, (float)kt, label);
    }
}

inline void parseGdacs(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* fs = root.get("features"); if (!fs) return;
    for (const J& f : fs->a) {
        const J* g = f.get("geometry"); const J* pr = f.get("properties");
        if (!g || !pr || g->str("type") != "Point") continue;
        const J* c = g->get("coordinates"); if (!c || c->a.size() < 2) continue;
        const std::string type = pr->str("eventtype"), lvl = pr->str("alertlevel");
        const int cls = type == "TC" ? 0 : type == "FL" ? 1 : type == "VO" ? 2 : type == "DR" ? 3 : type == "WF" ? 4 : 5;
        std::string name = pr->str("name"); if (name.size() > 110) name = name.substr(0, 107) + "...";
        addPoint(d, c->a[1].n, c->a[0].n, cls, lvl == "Red" ? 2.0f : 1.0f, "GDACS " + lvl + " " + type + ": " + name + (pr->has("country") ? "  ·  " + pr->str("country").substr(0, 60) : ""));
    }
}

inline void parseFireballs(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* rows = root.get("data"); if (!rows) return;
    for (const J& r : rows->a) {
        if (r.t != J::Arr || r.a.size() < 7 || r.a[3].t == J::Null || r.a[5].t == J::Null) continue;
        auto n = [&](size_t i) { return r.a[i].t == J::Str ? std::atof(r.a[i].s.c_str()) : r.a[i].n; };
        double lat = n(3), lon = n(5);
        if (r.a[4].s == "S") lat = -lat;
        if (r.a[6].s == "W") lon = -lon;
        const double e = r.a.size() > 2 && r.a[2].t != J::Null ? n(2) : 0;
        std::string label = "Fireball " + r.a[0].s + " UTC";
        if (e > 0) label += "  ·  impact energy " + fmt("%.2g", e) + " kt TNT";
        if (r.a.size() > 7 && r.a[7].t != J::Null) label += "  ·  altitude " + fmt("%.0f", n(7)) + " km";
        if (r.a.size() > 8 && r.a[8].t != J::Null) label += "  ·  " + fmt("%.1f", n(8)) + " km/s";
        addPoint(d, lat, lon, e < 0.1 ? 0 : e < 1.0 ? 1 : 2, (float)e, label);
    }
}

inline void parseCables(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* fs = root.get("features"); if (!fs) return;
    for (const J& f : fs->a) {
        const J* g = f.get("geometry"); const J* pr = f.get("properties");
        if (!g || !pr) continue;
        unsigned rgb = 0x8CA0C8;
        const std::string col = pr->str("color");
        if (col.size() == 7 && col[0] == '#') rgb = (unsigned)std::strtoul(col.c_str() + 1, nullptr, 16);
        const std::string name = "Submarine cable: " + pr->str("name");
        const J* co = g->get("coordinates"); if (!co) continue;
        auto addSimplified = [&](const J& line) {
            std::vector<std::pair<double, double>> r;
            double lastLat = 1e9, lastLon = 1e9;
            for (size_t i = 0; i < line.a.size(); ++i) {
                const J& c = line.a[i];
                if (c.t != J::Arr || c.a.size() < 2) continue;
                if (i + 1 < line.a.size() && std::fabs(c.a[1].n - lastLat) < 0.12 && std::fabs(c.a[0].n - lastLon) < 0.12) continue;
                r.emplace_back(c.a[1].n, c.a[0].n); lastLat = c.a[1].n; lastLon = c.a[0].n;
            }
            addLine(d, r, 0, false, name, rgb);
        };
        if (g->str("type") == "MultiLineString") { for (const J& l : co->a) addSimplified(l); }
        else if (g->str("type") == "LineString") addSimplified(*co);
    }
}

// JPL SBDB close-approach API: data rows [des, orbit_id, jd, cd, dist(au), dist_min, dist_max, v_rel, v_inf, t_sigma_f, h].
inline void parseNeo(const std::string& text, Data& d) {
    J root; if (!parseJson(text, root)) return;
    const J* rows = root.get("data"); if (!rows) return;
    for (const J& r : rows->a) {
        if (r.t != J::Arr || r.a.size() < 11) continue;
        auto n = [&](size_t i) { return r.a[i].t == J::Str ? std::atof(r.a[i].s.c_str()) : r.a[i].n; };
        const double au = n(4), ld = au * 389.17, h = n(10);
        const double diaM = 1329000.0 / std::sqrt(0.14) * std::pow(10.0, -h / 5.0);  // assumes a 14% albedo; real sizes vary by a factor of 2-3
        std::string date = r.a[3].s;  // "2026-Dec-16 05:17"
        if (date.size() > 5) date = date.substr(5);
        char b[120];
        std::snprintf(b, sizeof b, "%.1f LD  ·  %.1f km/s  ·  ~%.0f m", ld, n(7), diaM);
        d.rows.emplace_back(r.a[0].s + "   " + date, b);
    }
}

// NDBC latest_obs.txt: whitespace separated, "MM" = missing.
inline void parseBuoys(const std::string& text, Data& d, double now) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::vector<std::string> t; std::string w;
        while (ls >> w) t.push_back(w);
        if (t.size() < 19) continue;
        auto val = [&](size_t i, double& v) { if (t[i] == "MM") return false; v = std::atof(t[i].c_str()); return true; };
        double lat, lon, yy, mo, dd, hh, mi;
        if (!val(1, lat) || !val(2, lon) || !val(3, yy) || !val(4, mo) || !val(5, dd) || !val(6, hh) || !val(7, mi)) continue;
        if (now - utcToUnix((int)yy, (int)mo, (int)dd, (int)hh, (int)mi, 0) > 6 * 3600.0) continue;
        double wdir = 0, wspd = 0, wvht = 0, atmp = 0, wtmp = 0;
        const bool hWd = val(8, wdir), hWs = val(9, wspd), hWv = val(11, wvht), hAt = val(17, atmp), hWt = val(18, wtmp);
        if (!hWs && !hWv && !hAt && !hWt) continue;
        const int cls = !hWv ? 5 : wvht < 1.0 ? 0 : wvht < 2.5 ? 1 : wvht < 4.0 ? 2 : wvht < 6.0 ? 3 : 4;
        std::string label = "Buoy " + t[0];
        if (hWv) label += "  ·  waves " + fmt("%.1f", wvht) + " m";
        if (hWs) label += "  ·  wind " + fmt("%.0f", wspd * 1.94384) + " kt" + (hWd ? " from " + fmt("%.0f", wdir) + "\xC2\xB0" : "");
        if (hAt) label += "  ·  air " + fmt("%.1f", atmp) + "\xC2\xB0""C";
        if (hWt) label += "  ·  water " + fmt("%.1f", wtmp) + "\xC2\xB0""C";
        addPoint(d, lat, lon, cls, hWv ? (float)wvht : 0.0f, label);
    }
}

// ---- bundled datasets -------------------------------------------------------------------------------------------------
inline std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out; std::string cur;
    for (char c : line) { if (c == ',') { out.push_back(cur); cur.clear(); } else if (c != '\r') cur += c; }
    out.push_back(cur);
    return out;
}

// "class|lat lon lat lon ..." per line; classes in [lo, hi] are kept.
inline void loadLines(const std::string& path, int lo, int hi, Data& d) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        const size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        const int cls = std::atoi(line.c_str());
        if (cls < lo || cls > hi) continue;
        std::vector<std::pair<double, double>> r;
        const char* p = line.c_str() + bar + 1; char* e = nullptr;
        for (;;) {
            const double la = std::strtod(p, &e); if (e == p) break; p = e;
            const double lo2 = std::strtod(p, &e); if (e == p) break; p = e;
            r.emplace_back(la, lo2);
        }
        addLine(d, r, cls, false, "");
    }
}

inline void loadCsvPoints(const std::string& path, Id id, Data& d) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        const auto c = splitCsv(line);
        if (id == AIRPORTS && c.size() >= 6 && c[0] != "name") {
            std::string label = c[0] + (c[1].empty() ? "" : "  (" + c[1] + (c[2].empty() ? "" : " / " + c[2]) + ")");
            addPoint(d, std::atof(c[3].c_str()), std::atof(c[4].c_str()), std::atoi(c[5].c_str()), 0, label);
        } else if (id == PORTS && c.size() >= 4 && c[0] != "name") {
            addPoint(d, std::atof(c[1].c_str()), std::atof(c[2].c_str()), std::atoi(c[3].c_str()), 0, "Port: " + c[0]);
        } else if (id == SITES && c.size() >= 5 && c[0] != "name") {
            addPoint(d, std::atof(c[1].c_str()), std::atof(c[2].c_str()), std::atoi(c[3].c_str()), 0, c[0] + "  ·  " + c[4]);
        }
    }
    std::stable_sort(d.pts.begin(), d.pts.end(), [](const Pt& a, const Pt& b) { return a.cls < b.cls; });
}

inline bool loadBundled(Id id, Data& d) {
    switch (id) {
        case BORDERS: loadLines(paths::assetPath("assets/overlays/borders.txt"), 0, 1, d); break;
        case STATES: loadLines(paths::assetPath("assets/overlays/borders.txt"), 2, 2, d); break;
        case TIMEZONES: loadLines(paths::assetPath("assets/overlays/timezones.txt"), 3, 3, d); break;
        case AIRPORTS: loadCsvPoints(paths::assetPath("assets/overlays/airports.csv"), id, d); break;
        case PORTS: loadCsvPoints(paths::assetPath("assets/overlays/ports.csv"), id, d); break;
        case SITES: loadCsvPoints(paths::assetPath("assets/overlays/sites.csv"), id, d); break;
        default: return false;
    }
    return !d.pts.empty() || !d.lines.empty();
}

// ---- map tile sources ---------------------------------------------------------------------------------------------------
struct TileSource { std::string subdir, url, ext; int maxZoom = 7; };
inline bool tileSource(Id id, double now, TileSource& t) {
    const std::string gibs = "https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/";
    switch (id) {
        case SST: { const std::string day = formatTime(now - 2 * 86400.0, "%Y-%m-%d"); t = { "ov_sst/" + day, gibs + "GHRSST_L4_MUR_Sea_Surface_Temperature/default/" + day + "/GoogleMapsCompatible_Level7/{z}/{y}/{x}.png", ".png", 7 }; return true; }
        case AOD: { const std::string day = formatTime(now - 86400.0, "%Y-%m-%d"); t = { "ov_aod/" + day, gibs + "MODIS_Combined_Value_Added_AOD/default/" + day + "/GoogleMapsCompatible_Level6/{z}/{y}/{x}.png", ".png", 6 }; return true; }
        case SEAMARKS: t = { "ov_seamarks", "https://tiles.openseamap.org/seamark/{z}/{x}/{y}.png", ".png", 17 }; return true;
        case RAIL: t = { "ov_rail", "https://tiles.openrailwaymap.org/standard/{z}/{x}/{y}.png", ".png", 17 }; return true;
        default: return false;
    }
}

// ---- the feed thread --------------------------------------------------------------------------------------------------------
class OverlayFeed {
public:
    explicit OverlayFeed(std::string dir) : dir_(std::move(dir)) {}
    ~OverlayFeed() { quit_ = true; if (th_.joinable()) th_.detach(); }

    void start() { th_ = std::thread([this] { loop(); }); }
    void setEnabled(Id id, bool on) { if (on && !on_[id]) kick_[id] = true; on_[id] = on; }
    bool enabled(Id id) const { return on_[id]; }
    unsigned version(Id id) const { return ver_[id]; }
    std::shared_ptr<const Data> data(Id id) { std::lock_guard<std::mutex> lk(m_); return data_[id]; }
    std::string status(Id id) { std::lock_guard<std::mutex> lk(m_); return st_[id]; }

    // The area the map is showing (METAR is requested for it).
    void setView(double south, double west, double north, double east) {
        std::lock_guard<std::mutex> lk(m_);
        vs_ = south; vw_ = west; vn_ = north; ve_ = east;
    }

    std::string summary() {
        std::lock_guard<std::mutex> lk(m_);
        std::string s;
        for (int i = 0; i < COUNT; ++i) {
            if (!on_[i] || defs()[i].kind != Feed || st_[i].empty()) continue;
            if (!s.empty()) s += "   ·   ";
            s += st_[i];
        }
        return s;
    }

private:
    struct Spec { Id id; std::vector<std::string> urls; double refresh; int timeout; double cacheDays; };

    void publish(Id id, std::shared_ptr<Data> d, const std::string& status) {
        std::lock_guard<std::mutex> lk(m_);
        data_[id] = std::move(d); st_[id] = status; ++ver_[id];
    }
    void setStatus(Id id, const std::string& s) { std::lock_guard<std::mutex> lk(m_); st_[id] = s; }

    static std::string countText(const char* what, const Data& d) {
        const size_t n = d.pts.size() + (d.pts.empty() ? d.lines.size() : 0) + d.rows.size();
        return std::string(what) + ": " + std::to_string(n);
    }

    bool fetchSpec(const Spec& sp, std::shared_ptr<Data>& out) {
        auto d = std::make_shared<Data>();
        bool any = false;
        const double now = unixSeconds();
        for (size_t u = 0; u < sp.urls.size(); ++u) {
            const std::string file = dir_ + "ov_" + defs()[sp.id].key + std::to_string(u) + ".tmp";
            const std::string stamp = file + ".stamp";
            bool have = false;
            if (sp.cacheDays > 0) {
                std::error_code ec;
                if (std::filesystem::exists(file, ec) && std::filesystem::file_size(file, ec) > 0) {
                    const double t = std::atof(readFile(stamp).c_str());
                    if (t > 0 && now - t < sp.cacheDays * 86400.0) have = true;
                }
            }
            if (!have && curlGet(sp.urls[u], file, sp.timeout, true)) {
                have = true;
                if (sp.cacheDays > 0) { std::ofstream(stamp) << (long long)now; }
            } else if (!have && sp.cacheDays > 0) {
                std::error_code ec;
                have = std::filesystem::exists(file, ec) && std::filesystem::file_size(file, ec) > 0;  // stale cache beats nothing
            }
            if (!have) continue;
            const std::string text = readFile(file);
            switch (sp.id) {
                case BUOYS: parseBuoys(text, *d, now); break;
                case NWS: parseNws(text, *d); break;
                case NHC: parseNhc(text, *d); break;
                case GDACS: parseGdacs(text, *d); break;
                case FIREBALLS: parseFireballs(text, *d); break;
                case SIGMET: parseSigmet(text, *d, now); break;
                case CABLES: parseCables(text, *d); break;
                case NEO: parseNeo(text, *d); break;
                default: break;
            }
            any = true;
        }
        out = d;
        return any;
    }

    void loop() {
        const std::vector<Spec> specs = {
            { BUOYS, { "https://www.ndbc.noaa.gov/data/latest_obs/latest_obs.txt" }, 900, 30, 0 },
            { NWS, { "https://api.weather.gov/alerts/active?status=actual&severity=Severe,Extreme" }, 300, 30, 0 },
            { NHC, { "https://www.nhc.noaa.gov/CurrentStorms.json" }, 900, 20, 0 },
            { GDACS, { "https://www.gdacs.org/gdacsapi/api/events/geteventlist/SEARCH?alertlevel=Orange%3BRed&eventlist=TC%3BFL%3BVO%3BDR%3BWF" }, 1800, 40, 0 },
            { FIREBALLS, { "https://ssd-api.jpl.nasa.gov/fireball.api?limit=300&req-loc=true" }, 6 * 3600, 30, 0 },
            { SIGMET, { "https://aviationweather.gov/api/data/airsigmet?format=json", "https://aviationweather.gov/api/data/isigmet?format=json" }, 600, 30, 0 },
            { CABLES, { "https://www.submarinecablemap.com/api/v3/cable/cable-geo.json" }, 86400, 60, 14 },
            { NEO, { "https://ssd-api.jpl.nasa.gov/cad.api?dist-max=0.05&date-min=now&date-max=%2B60&sort=date&limit=12" }, 6 * 3600, 30, 0 },
        };
        double next[COUNT] = {};
        double metarNext = 0; double fs = 0, fw = 0, fn = 0, fe = 0;  // the box METAR was last fetched for
        while (!quit_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            const double now = steadySeconds();
            for (int i = 0; i < COUNT; ++i) {
                if (!on_[i]) continue;
                const Id id = (Id)i;
                const bool kick = kick_[i].exchange(false);
                if (defs()[i].kind == Bundled) {
                    if (kick && !data(id)) {
                        auto d = std::make_shared<Data>();
                        const bool ok = loadBundled(id, *d);
                        publish(id, d, ok ? "" : "missing assets/overlays data");
                    }
                    continue;
                }
                if (id == METAR) {
                    double s, w, n, e;
                    { std::lock_guard<std::mutex> lk(m_); s = vs_; w = vw_; n = vn_; e = ve_; }
                    if (n <= s) continue;
                    if (n - s > 30.0 || e - w > 60.0 || w < -180.0 || e > 180.0) { if (kick || now >= metarNext) setStatus(METAR, "airport weather: zoom in"); continue; }
                    const bool inside = s >= fs && w >= fw && n <= fn && e <= fe;
                    if (!kick && inside && now < metarNext) continue;
                    const double ps = (n - s) * 0.3, pw = (e - w) * 0.3;
                    fs = std::max(-90.0, s - ps); fn = std::min(90.0, n + ps); fw = std::max(-180.0, w - pw); fe = std::min(180.0, e + pw);
                    metarNext = now + 300.0;
                    char url[200];
                    std::snprintf(url, sizeof url, "https://aviationweather.gov/api/data/metar?bbox=%.2f,%.2f,%.2f,%.2f&format=json", fs, fw, fn, fe);
                    const std::string file = dir_ + "ov_metar.tmp";
                    if (curlGet(url, file, 30, true)) {
                        auto d = std::make_shared<Data>();
                        parseMetar(readFile(file), *d);
                        publish(METAR, d, countText("airport weather", *d));
                    } else { metarNext = now + 60.0; fs = fw = fn = fe = 0; setStatus(METAR, "airport weather: offline"); }
                    continue;
                }
                for (const Spec& sp : specs) {
                    if (sp.id != id || (!kick && now < next[i])) continue;
                    next[i] = now + sp.refresh;
                    setStatus(id, std::string(defs()[i].name) + ": loading");
                    std::shared_ptr<Data> d;
                    if (fetchSpec(sp, d)) {
                        publish(id, d, countText(id == BUOYS ? "buoys" : id == NWS ? "warnings" : id == NHC ? "cyclones" : id == GDACS ? "disaster alerts" : id == FIREBALLS ? "fireballs" : id == SIGMET ? "SIGMETs" : id == NEO ? "asteroid flybys" : "cables", *d));
                    } else { next[i] = now + 90.0; setStatus(id, std::string(defs()[i].name) + ": offline"); }
                }
            }
        }
    }

    std::string dir_;
    std::mutex m_;
    std::thread th_;
    std::atomic<bool> quit_{ false };
    std::atomic<bool> on_[COUNT] = {}, kick_[COUNT] = {};
    std::atomic<unsigned> ver_[COUNT] = {};
    std::shared_ptr<const Data> data_[COUNT];
    std::string st_[COUNT];
    double vs_ = 0, vw_ = 0, vn_ = 0, ve_ = 0;
};

// ---- drawing ---------------------------------------------------------------------------------------------------------------
struct View {
    bool map = true;
    float sw = 0, sh = 0, top = 0;     // screen size and the top edge below the toolbar
    double cu = 0.5, cv = 0.5, mapW = 1;  // map centre (world 0..1) and world width in pixels
    float pxPerDeg = 5;                // roughly how many pixels one degree spans where the user is looking
    Vector2 mouse{ -1000, -1000 };
    bool hoverOk = false;
    bool labels = true;
    float opacity = 1.0f;
    int milestone = 0;
};

struct Hover { float best = 1e9f; std::string text; };

inline Color rgbOf(unsigned c, float a = 1.0f) { return Fade(Color{ (unsigned char)((c >> 16) & 255), (unsigned char)((c >> 8) & 255), (unsigned char)(c & 255), 255 }, a); }

inline float segDist2(Vector2 p, Vector2 a, Vector2 b) {
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2 : 0;
    t = std::clamp(t, 0.0f, 1.0f);
    const float qx = a.x + t * dx - p.x, qy = a.y + t * dy - p.y;
    return qx * qx + qy * qy;
}

// Draw polylines. proj(const Geo&, Vector2&) returns false when the point is hidden (the far side of the globe).
template <class P>
inline void drawLines(const Data& d, const View& v, P&& proj, Hover& hov, float width, float alpha, bool colourFromClass, const Color* palette, int paletteSize, Color flat, bool hoverable, float maxLinePx = 1e9f) {
    const double halfU = v.sw * 0.5 / v.mapW, halfV = v.sh * 0.5 / v.mapW;
    for (const Ln& l : d.lines) {
        if (v.map) {
            bool overlap = false;
            for (int s = -1; s <= 1 && !overlap; ++s) {
                const double u0 = l.u0 + s, u1 = l.u1 + s;
                overlap = u1 >= v.cu - halfU && u0 <= v.cu + halfU && l.v1 >= v.cv - halfV && l.v0 <= v.cv + halfV;
            }
            if (!overlap) continue;
        }
        Color c = flat;
        if (l.rgb) c = rgbOf(l.rgb, 1.0f);
        else if (colourFromClass && palette) c = palette[std::clamp(l.cls, 0, paletteSize - 1)];
        c = Fade(c, alpha);
        Vector2 prev{}, first{}; bool havePrev = false, haveFirst = false;
        for (size_t i = 0; i < l.v.size(); ++i) {
            Vector2 s;
            const bool ok = proj(l.v[i], s);
            if (!haveFirst && ok) { first = s; haveFirst = true; }
            if (ok && havePrev && i + 1 < l.v.size() && (s.x - prev.x) * (s.x - prev.x) + (s.y - prev.y) * (s.y - prev.y) < 6.25f) continue;  // under 2.5 px from the last vertex: not worth a segment
            if (ok && havePrev) {
                const bool wrap = v.map && std::fabs(s.x - prev.x) > v.sw * 0.6f;
                const bool off = (s.x < 0 && prev.x < 0) || (s.x > v.sw && prev.x > v.sw) || (s.y < v.top && prev.y < v.top) || (s.y > v.sh && prev.y > v.sh);
                if (!wrap && !off) {
                    DrawLineEx(prev, s, width, c);
                    if (hoverable && v.hoverOk && !l.label.empty()) { const float d2 = segDist2(v.mouse, prev, s); if (d2 < 36.0f && d2 < hov.best) { hov.best = d2; hov.text = l.label; } }
                }
            }
            prev = s; havePrev = ok;
        }
        if (l.closed && havePrev && haveFirst && l.v.size() > 2) {
            Vector2 s; if (proj(l.v.front(), s) && std::fabs(s.x - prev.x) < v.sw * 0.6f) DrawLineEx(prev, s, width, c);
        }
        (void)maxLinePx;
    }
}

inline Color flightCatColour(int c) {
    static const Color t[] = { { 80, 225, 120, 255 }, { 90, 160, 255, 255 }, { 255, 90, 80, 255 }, { 225, 95, 255, 255 }, { 150, 158, 175, 255 } };
    return t[std::clamp(c, 0, 4)];
}

// One overlay, drawn with the current view.
template <class P>
inline void drawOverlay(Id id, const Data& d, const View& v, P&& proj, Hover& hov) {
    static const Color nwsCol[] = { { 255, 190, 60, 255 }, { 255, 70, 70, 255 }, { 255, 80, 220, 255 }, { 70, 205, 165, 255 }, { 170, 230, 255, 255 }, { 255, 140, 50, 255 } };
    static const Color sigCol[] = { { 255, 150, 50, 255 }, { 255, 225, 80, 255 }, { 120, 220, 255, 255 }, { 225, 110, 80, 255 }, { 255, 100, 200, 255 }, { 200, 170, 255, 255 }, { 170, 175, 190, 255 } };
    static const Color waveCol[] = { { 130, 200, 255, 255 }, { 90, 220, 160, 255 }, { 255, 220, 90, 255 }, { 255, 150, 60, 255 }, { 255, 70, 70, 255 }, { 140, 148, 165, 255 } };
    const float a = v.opacity;
    const double t = GetTime();
    switch (id) {
        case BORDERS: drawLines(d, v, proj, hov, 1.2f, 0.55f * a, false, nullptr, 0, Color{ 210, 220, 240, 255 }, false); return;
        case STATES: if (v.pxPerDeg < 14.0f) return; drawLines(d, v, proj, hov, 1.0f, 0.38f * a, false, nullptr, 0, Color{ 190, 205, 230, 255 }, false); return;
        case TIMEZONES: drawLines(d, v, proj, hov, 1.0f, 0.38f * a, false, nullptr, 0, Color{ 120, 170, 255, 255 }, false); return;
        case CABLES: drawLines(d, v, proj, hov, 1.5f, 0.85f * a, false, nullptr, 0, Color{ 140, 170, 220, 255 }, true); return;
        case NWS: drawLines(d, v, proj, hov, 2.4f, 0.9f * a, true, nwsCol, 6, WHITE, true); return;
        case SIGMET: drawLines(d, v, proj, hov, 2.0f, 0.9f * a, true, sigCol, 7, WHITE, true); return;
        default: break;
    }
    // ---- points ----
    std::unordered_set<int> used;  // label cells already taken, so crowded names are skipped
    auto cellFree = [&](Vector2 s, float w) { const int k = ((int)(s.x / w) << 16) ^ (int)(s.y / 17.0f); return used.insert(k).second; };
    auto hover = [&](Vector2 s, const Pt& p) {
        if (!v.hoverOk) return;
        const float dx = s.x - v.mouse.x, dy = s.y - v.mouse.y, d2 = dx * dx + dy * dy;
        if (d2 < 11.0f * 11.0f && d2 < hov.best) { hov.best = d2; hov.text = p.label; }
    };
    for (const Pt& p : d.pts) {
        Vector2 s;
        if (!proj(p.g, s)) continue;
        if (s.x < -20 || s.x > v.sw + 20 || s.y < v.top - 10 || s.y > v.sh + 20) continue;
        switch (id) {
            case METAR: {
                const Color c = flightCatColour(p.cls);
                DrawCircleV(s, 5.5f, Fade(BLACK, 0.55f * a));
                DrawCircleV(s, 4.0f, Fade(c, a));
                if (v.pxPerDeg > 45.0f && v.labels && cellFree(s, 44)) UiText(p.label.substr(0, 4).c_str(), (int)s.x + 7, (int)s.y - 7, 11, Fade(c, 0.95f * a));
                hover(s, p); break;
            }
            case AIRPORTS: {
                const float need = p.cls == 0 ? 12.0f : p.cls == 1 ? 30.0f : 70.0f;
                if (v.pxPerDeg < need) continue;
                const Color c{ 225, 232, 245, 255 };
                DrawCircleLines((int)s.x, (int)s.y, 4.0f, Fade(c, 0.9f * a));
                DrawLine((int)s.x - 3, (int)s.y, (int)s.x + 3, (int)s.y, Fade(c, 0.9f * a));
                DrawLine((int)s.x, (int)s.y - 3, (int)s.x, (int)s.y + 3, Fade(c, 0.9f * a));
                if (v.labels && v.pxPerDeg > need * 1.6f) { const size_t b = p.label.find('('); const std::string code = b != std::string::npos && p.label.size() > b + 4 ? p.label.substr(b + 1, 3) : ""; if (!code.empty() && code[2] != ')' && cellFree(s, 40)) UiText(code.c_str(), (int)s.x + 7, (int)s.y - 6, 11, Fade(c, 0.85f * a)); }
                hover(s, p); break;
            }
            case PORTS: {
                const float need = p.cls <= 3 ? 10.0f : p.cls <= 5 ? 25.0f : 60.0f;
                if (v.pxPerDeg < need) continue;
                const Color c{ 80, 215, 225, 255 };
                DrawPoly(s, 4, 4.5f, 0.0f, Fade(c, 0.9f * a));
                if (v.labels && v.pxPerDeg > need * 2.5f && cellFree(s, 90)) UiText(p.label.substr(6).c_str(), (int)s.x + 7, (int)s.y - 6, 11, Fade(c, 0.85f * a));
                hover(s, p); break;
            }
            case SITES: {
                const Color c = p.cls == 1 ? Color{ 255, 150, 60, 255 } : p.cls == 0 ? Color{ 110, 220, 255, 255 } : Color{ 120, 235, 150, 255 };
                if (p.cls == 1) { DrawPoly(s, 3, 6.5f, -90.0f, Fade(c, a)); DrawPolyLinesEx(s, 3, 8.0f, -90.0f, 1.2f, Fade(BLACK, 0.7f * a)); }
                else if (p.cls == 0) { DrawCircleV(s, 4.0f, Fade(c, a)); DrawCircleLines((int)s.x, (int)s.y, 6.5f, Fade(c, 0.7f * a)); }
                else { DrawRectangleV({ s.x - 4, s.y - 4 }, { 8, 8 }, Fade(c, a)); DrawRectangleLines((int)s.x - 6, (int)s.y - 6, 12, 12, Fade(c, 0.6f * a)); }
                if (v.labels && v.pxPerDeg > 12.0f) { const size_t e = p.label.find("  ·"); if (cellFree(s, 130)) UiText(p.label.substr(0, e).c_str(), (int)s.x + 9, (int)s.y - 6, 11, Fade(c, 0.9f * a)); }
                hover(s, p); break;
            }
            case BUOYS: {
                const Color c = waveCol[std::clamp(p.cls, 0, 5)];
                const float r = p.cls >= 3 ? 5.0f : p.cls == 5 ? 2.4f : 3.6f;  // stations without a wave sensor are drawn small and dim
                const float al = p.cls == 5 ? 0.55f : 1.0f;
                DrawCircleV(s, r + 1.5f, Fade(BLACK, 0.5f * a * al));
                DrawCircleV(s, r, Fade(c, a * al));
                if (v.labels && v.pxPerDeg > 30.0f && p.val > 0 && cellFree(s, 40)) UiText(TextFormat("%.1fm", p.val), (int)s.x + 7, (int)s.y - 6, 11, Fade(c, 0.95f * a));
                hover(s, p); break;
            }
            case NHC: {
                static const Color col[] = { { 120, 200, 255, 255 }, { 90, 235, 150, 255 }, { 255, 205, 70, 255 }, { 255, 80, 70, 255 } };
                const Color c = col[std::clamp(p.cls, 0, 3)];
                const float rot = (float)(t * 90.0);
                DrawCircleV(s, 4.0f, Fade(c, a));
                DrawRing(s, 8.0f, 10.5f, rot, rot + 250.0f, 24, Fade(c, 0.9f * a));
                DrawRing(s, 14.0f, 16.0f, rot + 180.0f, rot + 430.0f, 24, Fade(c, 0.6f * a));
                const size_t e = p.label.find("  ·");
                if (v.labels) UiText(p.label.substr(0, e).c_str(), (int)s.x + 20, (int)s.y - 7, 13, Fade(c, a));
                hover(s, p); break;
            }
            case GDACS: {
                const Color c = p.val > 1.5f ? Color{ 255, 70, 70, 255 } : Color{ 255, 160, 50, 255 };
                static const char* glyph[] = { "TC", "FL", "VO", "DR", "WF", "" };
                DrawPoly(s, 4, 9.0f, 0.0f, Fade(c, 0.9f * a));
                DrawPolyLinesEx(s, 4, 10.5f, 0.0f, 1.2f, Fade(BLACK, 0.7f * a));
                UiText(glyph[std::clamp(p.cls, 0, 5)], (int)s.x - 6, (int)s.y - 5, 10, Fade(BLACK, a));
                hover(s, p); break;
            }
            case FIREBALLS: {
                const float r = p.cls == 2 ? 6.0f : p.cls == 1 ? 4.5f : 3.2f;
                const float pulse = 0.65f + 0.35f * (float)std::sin(t * 3.0 + p.g.lon);
                DrawCircleV(s, r * 2.2f, Fade(Color{ 255, 190, 90, 255 }, 0.18f * pulse * a));
                DrawCircleV(s, r, Fade(Color{ 255, 245, 200, 255 }, a));
                DrawCircleLines((int)s.x, (int)s.y, r + 1.5f, Fade(Color{ 255, 150, 50, 255 }, 0.9f * a));
                hover(s, p); break;
            }
            default: break;
        }
    }
}

}  // namespace ov
