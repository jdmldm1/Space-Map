#pragma once
// Shareable view links and GeoJSON export.
//   spacemap://v1?m=map&lat=51.5&lon=-0.12&z=12.5&t=1797500000&ov=borders,airports&l=ab&base=1&sat=25544
// m = view (map, globe, sky, solar, galaxy), lat/lon/z = where the map or globe looks and how far in, t = the simulated
// time (only present when it is not "now"), ov = overlay keys, l = live layer letters (a aircraft, b ships, d radar,
// k clouds, w wind, x tactical), base = base map, sat = NORAD number of the selected satellite.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct Link {
    std::string mode = "map";
    double lat = 0, lon = 0, zoom = 1;
    bool hasView = false;
    double t = 0;
    bool hasTime = false;
    std::string overlays, layers;
    int base = -1, sat = 0;
};

inline std::string formatLink(const Link& l) {
    char b[160];
    std::string s = "spacemap://v1?m=" + l.mode;
    if (l.hasView) { std::snprintf(b, sizeof b, "&lat=%.4f&lon=%.4f&z=%.3f", l.lat, l.lon, l.zoom); s += b; }
    if (l.hasTime) { std::snprintf(b, sizeof b, "&t=%.0f", l.t); s += b; }
    if (!l.overlays.empty()) s += "&ov=" + l.overlays;
    if (!l.layers.empty()) s += "&l=" + l.layers;
    if (l.base >= 0) s += "&base=" + std::to_string(l.base);
    if (l.sat > 0) s += "&sat=" + std::to_string(l.sat);
    return s;
}

inline bool parseLink(std::string s, Link& out) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\n' || s.front() == '\r' || s.front() == '"')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n' || s.back() == '\r' || s.back() == '"')) s.pop_back();
    if (s.rfind("spacemap://v1?", 0) != 0) return false;
    std::map<std::string, std::string> kv;
    size_t p = s.find('?') + 1;
    while (p < s.size()) {
        size_t e = s.find('&', p); if (e == std::string::npos) e = s.size();
        const size_t q = s.find('=', p);
        if (q != std::string::npos && q < e) kv[s.substr(p, q - p)] = s.substr(q + 1, e - q - 1);
        p = e + 1;
    }
    Link l;
    if (kv.count("m")) l.mode = kv["m"];
    if (l.mode != "map" && l.mode != "globe" && l.mode != "sky" && l.mode != "solar" && l.mode != "galaxy") return false;
    if (kv.count("lat") && kv.count("lon")) {
        l.lat = std::atof(kv["lat"].c_str()); l.lon = std::atof(kv["lon"].c_str());
        if (!(l.lat >= -90 && l.lat <= 90 && l.lon >= -180 && l.lon <= 180)) return false;
        l.zoom = kv.count("z") ? std::atof(kv["z"].c_str()) : 1.0;
        if (!(l.zoom > 0 && l.zoom < 1e6)) return false;
        l.hasView = true;
    }
    if (kv.count("t")) { l.t = std::atof(kv["t"].c_str()); l.hasTime = l.t > 0; }
    if (kv.count("ov")) l.overlays = kv["ov"];
    if (kv.count("l")) l.layers = kv["l"];
    if (kv.count("base")) l.base = std::atoi(kv["base"].c_str());
    if (kv.count("sat")) l.sat = std::atoi(kv["sat"].c_str());
    out = l;
    return true;
}

// ---- GeoJSON ----------------------------------------------------------------------------------------------------------
inline std::string gjEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if ((unsigned char)c < 0x20) o += ' ';
        else o += c;
    }
    return o;
}

class GeoJsonWriter {
public:
    using Props = std::vector<std::pair<std::string, std::string>>;
    void point(double lat, double lon, const Props& p) {
        char b[96]; std::snprintf(b, sizeof b, "{\"type\":\"Point\",\"coordinates\":[%.5f,%.5f]}", lon, lat);
        feature(b, p);
    }
    void line(const std::vector<std::pair<double, double>>& latLon, const Props& p, bool closed = false) {
        if (latLon.size() < 2) return;
        std::string g = closed ? "{\"type\":\"Polygon\",\"coordinates\":[[" : "{\"type\":\"LineString\",\"coordinates\":[";
        char b[64];
        for (size_t i = 0; i < latLon.size(); ++i) { std::snprintf(b, sizeof b, "%s[%.5f,%.5f]", i ? "," : "", latLon[i].second, latLon[i].first); g += b; }
        if (closed) { std::snprintf(b, sizeof b, ",[%.5f,%.5f]", latLon[0].second, latLon[0].first); g += b; g += "]]"; }
        g += "}";
        feature(g, p);
    }
    size_t count() const { return n_; }
    std::string str() const { return "{\"type\":\"FeatureCollection\",\"features\":[" + body_ + "]}"; }
private:
    void feature(const std::string& geom, const Props& p) {
        if (n_++) body_ += ",";
        body_ += "{\"type\":\"Feature\",\"geometry\":" + geom + ",\"properties\":{";
        for (size_t i = 0; i < p.size(); ++i) body_ += (i ? "," : "") + std::string("\"") + gjEscape(p[i].first) + "\":\"" + gjEscape(p[i].second) + "\"";
        body_ += "}}";
    }
    std::string body_;
    size_t n_ = 0;
};
