// JSON for the local read-only API. Built on the main thread about once a second and handed to the server thread as finished text.
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "adsb.hpp"
#include "ais.hpp"
#include "geofence.hpp"

namespace apisnap {

inline std::string num(double v, int decimals = 5) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    return b;
}

inline std::string aircraftJson(const std::vector<Aircraft>& list, double now) {
    std::string s = "{\"count\":" + std::to_string(list.size()) + ",\"aircraft\":[";
    bool first = true;
    for (const Aircraft& a : list) {
        if (!first) s += ',';
        first = false;
        s += "{\"hex\":\"" + jsonEscape(a.hex) + "\",\"callsign\":\"" + jsonEscape(a.call) + "\",\"type\":\"" + jsonEscape(a.type) + "\",\"registration\":\"" + jsonEscape(a.reg) +
             "\",\"squawk\":\"" + jsonEscape(a.squawk) + "\",\"lat\":" + num(a.lat) + ",\"lon\":" + num(a.lon) + ",\"altitude_ft\":" + (a.hasAlt ? num(a.altFt, 0) : std::string("null")) +
             ",\"ground_speed_kt\":" + num(a.gs, 0) + ",\"track\":" + num(a.track, 0) + ",\"on_ground\":" + (a.ground ? "true" : "false") + ",\"military\":" + (a.mil ? "true" : "false") +
             ",\"age_s\":" + num(std::max(0.0, now - a.stamp), 0) + "}";
    }
    return s + "]}";
}

inline std::string vesselsJson(const std::vector<Vessel>& list, double now) {
    std::string s = "{\"vessels\":[";
    bool first = true;
    int n = 0;
    for (const Vessel& v : list) {
        if (!v.hasPos) continue;
        if (!first) s += ',';
        first = false; ++n;
        s += "{\"mmsi\":" + std::to_string(v.mmsi) + ",\"name\":\"" + jsonEscape(v.name) + "\",\"type_code\":" + std::to_string(v.shipType) + ",\"lat\":" + num(v.lat) + ",\"lon\":" + num(v.lon) +
             ",\"speed_kt\":" + num(v.sog, 1) + ",\"course\":" + num(v.cog, 0) + ",\"destination\":\"" + jsonEscape(v.dest) + "\",\"military\":" + (ais::isMilitaryVessel(v) ? "true" : "false") +
             ",\"age_s\":" + num(std::max(0.0, now - v.stamp), 0) + "}";
    }
    return "{\"count\":" + std::to_string(n) + "," + s.substr(1) + "]}";
}

inline std::string selectedJson(bool any, const std::string& name, int norad, double semiMajorKm, double periodMin, double altitudeKm, double speedKms) {
    if (!any) return "{\"selected\":null}";
    return "{\"selected\":{\"name\":\"" + jsonEscape(name) + "\",\"norad\":" + std::to_string(norad) + ",\"semi_major_axis_km\":" + num(semiMajorKm, 1) + ",\"period_min\":" + num(periodMin, 2) +
           ",\"altitude_km\":" + num(altitudeKm, 1) + ",\"speed_km_s\":" + num(speedKms, 3) + "}}";
}

inline std::string alertsJson(const std::vector<std::string>& log) {
    std::string s = "{\"alerts\":[";
    for (size_t i = 0; i < log.size(); ++i) s += (i ? ",\"" : "\"") + jsonEscape(log[i]) + "\"";
    return s + "]}";
}

}  // namespace apisnap
