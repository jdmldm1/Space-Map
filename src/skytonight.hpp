// "Sky tonight": twilight times, moonrise and moonset, moon phase and the dark window for the observer's station.
// Sun and Moon come from the low-precision theories in observer.hpp, which are good to a few minutes for rise and set times.
#pragma once

#include <cmath>
#include <functional>
#include <string>

#include "observer.hpp"

namespace sky {

constexpr double kAu = 1.495978707e8;

inline double sunAlt(const Station& g, double t, double R) {
    const Vec3d s = sunDirEci(t);
    return lookAngles(g, { s.x * kAu, s.y * kAu, s.z * kAu }, eraAt(t), R).el / DEG;
}

inline double moonAlt(const Station& g, double t, double R) {
    return lookAngles(g, moonPos(t / 86400.0 - 10957.5), eraAt(t), R).el / DEG;
}

// First time in [t0, t1] where f crosses `level` going up (rising = true) or down. Returns -1 when it does not happen.
inline double nextCrossing(const std::function<double(double)>& f, double level, bool rising, double t0, double t1, double step = 120.0) {
    double a = t0, fa = f(a) - level;
    for (double b = t0 + step; b <= t1 + step; b += step) {
        const double fb = f(b) - level;
        if (rising ? (fa < 0 && fb >= 0) : (fa >= 0 && fb < 0)) {
            double lo = a, hi = b;
            for (int k = 0; k < 12; ++k) { const double m = 0.5 * (lo + hi); const double fm = f(m) - level; if (rising ? fm < 0 : fm >= 0) lo = m; else hi = m; }
            return 0.5 * (lo + hi);
        }
        a = b; fa = fb;
    }
    return -1.0;
}

struct Tonight {
    double sunset = -1, civilDusk = -1, nauticalDusk = -1, astroDusk = -1, astroDawn = -1, sunrise = -1;
    double moonrise = -1, moonset = -1;
    double illumination = 0;  // 0 new .. 1 full
    bool waxing = true, sunUp = false;
    double darkHours = 0;     // hours between astronomical dusk and dawn with the Moon below the horizon (0 when it never gets that dark)
    std::string phase;
};

inline void moonPhase(double t, double& illum, bool& waxing) {
    const Vec3d s = sunDirEci(t), m = moonPos(t / 86400.0 - 10957.5);
    const double mn = std::sqrt(m.x * m.x + m.y * m.y + m.z * m.z);
    const double c = (s.x * m.x + s.y * m.y + s.z * m.z) / mn;  // cos of the sun-moon elongation
    illum = 0.5 * (1.0 - c);
    const double eps = (23.439 - 4e-7 * (t / 86400.0 - 10957.5)) * DEG;
    const Vec3d cr{ s.y * m.z - s.z * m.y, s.z * m.x - s.x * m.z, s.x * m.y - s.y * m.x };
    waxing = (-std::sin(eps) * cr.y + std::cos(eps) * cr.z) > 0.0;  // the Moon is east of the Sun along the ecliptic
}

inline const char* phaseName(double illum, bool waxing) {
    if (illum < 0.03) return "New moon";
    if (illum > 0.97) return "Full moon";
    if (illum > 0.45 && illum < 0.55) return waxing ? "First quarter" : "Last quarter";
    if (illum < 0.5) return waxing ? "Waxing crescent" : "Waning crescent";
    return waxing ? "Waxing gibbous" : "Waning gibbous";
}

// Everything that happens in the 30 hours after `now`.
inline Tonight compute(const Station& g, double now, double R) {
    Tonight n;
    auto sf = [&](double t) { return sunAlt(g, t, R); };
    auto mf = [&](double t) { return moonAlt(g, t, R); };
    const double end = now + 30.0 * 3600.0;
    n.sunUp = sf(now) > -0.833;
    n.sunset = nextCrossing(sf, -0.833, false, now, end);
    n.civilDusk = nextCrossing(sf, -6.0, false, now, end);
    n.nauticalDusk = nextCrossing(sf, -12.0, false, now, end);
    n.astroDusk = nextCrossing(sf, -18.0, false, now, end);
    n.astroDawn = nextCrossing(sf, -18.0, true, now, end);
    n.sunrise = nextCrossing(sf, -0.833, true, now, end);
    n.moonrise = nextCrossing(mf, 0.125, true, now, end);
    n.moonset = nextCrossing(mf, 0.125, false, now, end);
    moonPhase(now, n.illumination, n.waxing);
    n.phase = phaseName(n.illumination, n.waxing);
    // The dark window: minutes between the first astronomical dusk and the next astronomical dawn when the Moon is down.
    const double d0 = n.astroDusk > 0 ? n.astroDusk : (sf(now) < -18.0 ? now : -1.0);
    const double d1 = d0 > 0 ? nextCrossing(sf, -18.0, true, d0, d0 + 24.0 * 3600.0) : -1.0;  // the first dawn after that dusk, not this morning's
    if (d0 > 0 && d1 > d0) {
        int dark = 0, total = 0;
        for (double t = d0; t < d1; t += 300.0, ++total) if (mf(t) < 0.0) ++dark;
        n.darkHours = dark * 300.0 / 3600.0;
        (void)total;
    }
    return n;
}

// Can this launch be seen from the station? Distance and the Sun's height at the station at lift-off decide: a rocket and its plume are
// visible from about a thousand kilometres when the sky is dark or in twilight, and only from close by in daylight. Weather is unknown.
inline std::string launchVisibility(const Station& g, double padLat, double padLon, double net, double R) {
    const double la1 = g.lat * DEG, la2 = padLat * DEG, dl = (padLon - g.lon) * DEG;
    const double h = std::sin((la2 - la1) / 2) * std::sin((la2 - la1) / 2) + std::cos(la1) * std::cos(la2) * std::sin(dl / 2) * std::sin(dl / 2);
    const double km = 2.0 * R * std::asin(std::min(1.0, std::sqrt(h)));
    const double sun = sunAlt(g, net, R);
    if (km <= 400.0) return sun > -0.833 ? "visible by day if clear" : "visible if clear";
    if (km <= 1000.0 && sun < -3.0) return "may be visible if clear";
    return "";
}

}  // namespace sky
