#pragma once
// Close-approach screening for one satellite against the rest of the catalogue.
//
// Both orbits are propagated (SGP4 where available) on a 30 s grid. Objects whose orbital shell cannot reach the
// target's are dropped first. A pair that comes within 350 km on the grid (the worst case for a 15 km/s encounter sampled
// every 30 s is about 230 km) is refined: 1 s steps over +-30 s, then 0.05 s steps around the best, which resolves
// the miss distance to well under a kilometre of numerical error. What limits real accuracy is the element sets
// themselves: a TLE is typically good to a kilometre or two near its epoch and degrades with age, so results are a
// screening aid, not a collision probability.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <utility>
#include <vector>

#include "orbit.hpp"

struct Approach {
    int index = -1;       // caller's index for the other object
    double t = 0;         // time of closest approach (unix seconds)
    double missKm = 0;
    double relKms = 0;    // relative speed at closest approach
};

namespace conj {

inline double dist(const Vec3d& a, const Vec3d& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

// Closest approach of two orbits inside [t - span, t + span]. Returns the time and the miss distance.
inline void refine(const Orbit& a, const Orbit& b, double t, double span, double& tBest, double& dBest) {
    tBest = t; dBest = 1e18;
    for (double s = t - span; s <= t + span; s += 1.0) {
        const double d = dist(a.positionAt(s), b.positionAt(s));
        if (d < dBest) { dBest = d; tBest = s; }
    }
    const double c = tBest;
    for (double s = c - 1.0; s <= c + 1.0; s += 0.05) {
        const double d = dist(a.positionAt(s), b.positionAt(s));
        if (d < dBest) { dBest = d; tBest = s; }
    }
}

inline bool shellsOverlap(const Orbit& a, const Orbit& b, double marginKm) {
    const double ap = a.a * (1.0 - a.e), aa = a.a * (1.0 + a.e), bp = b.a * (1.0 - b.e), ba = b.a * (1.0 + b.e);
    return bp <= aa + marginKm && ba >= ap - marginKm;
}

}  // namespace conj

// others: (caller index, orbit). cancel and progress may be null. Results are sorted by miss distance.
inline std::vector<Approach> findApproaches(const Orbit& target, const std::vector<std::pair<int, Orbit>>& others, double t0, double hours,
                                            double reportKm, std::atomic<bool>* cancel = nullptr, std::atomic<int>* progressPct = nullptr, size_t maxResults = 40, bool bestPerObject = false) {
    const double step = 30.0, coarse = 350.0;
    const int n = (int)(hours * 3600.0 / step) + 1;
    std::vector<Vec3d> tp(n);
    for (int i = 0; i < n; ++i) tp[i] = target.positionAt(t0 + i * step);

    std::vector<const std::pair<int, Orbit>*> work;
    for (const auto& o : others) if (conj::shellsOverlap(target, o.second, 80.0)) work.push_back(&o);

    const unsigned hw = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::vector<Approach>> found(hw);
    std::atomic<size_t> nextItem{ 0 };
    std::atomic<size_t> doneItems{ 0 };
    auto worker = [&](unsigned w) {
        for (;;) {
            const size_t k = nextItem.fetch_add(1);
            if (k >= work.size() || (cancel && cancel->load())) return;
            const Orbit& o = work[k]->second;
            for (int i = 0; i < n; ++i) {
                const Vec3d p = o.positionAt(t0 + i * step);
                if (conj::dist(p, tp[i]) > coarse) continue;
                double tb, db;
                conj::refine(target, o, t0 + i * step, step, tb, db);
                if (db <= reportKm) {  // pairs that fly together (docked modules, shared launches) have no relative motion and are not encounters
                    const double h = 0.5;
                    const Vec3d a1 = target.positionAt(tb - h), a2 = target.positionAt(tb + h), b1 = o.positionAt(tb - h), b2 = o.positionAt(tb + h);
                    const double rx = ((b2.x - b1.x) - (a2.x - a1.x)) / (2 * h), ry = ((b2.y - b1.y) - (a2.y - a1.y)) / (2 * h), rz = ((b2.z - b1.z) - (a2.z - a1.z)) / (2 * h);
                    const double rel = std::sqrt(rx * rx + ry * ry + rz * rz);
                    if (rel > 0.2) found[w].push_back({ work[k]->first, tb, db, rel });
                }
                i += 3;  // the same encounter would otherwise be found again on the next grid points
            }
            const size_t d = doneItems.fetch_add(1) + 1;
            if (progressPct && !work.empty()) progressPct->store((int)(100 * d / work.size()));
        }
    };
    std::vector<std::thread> threads;
    for (unsigned w = 0; w < hw; ++w) threads.emplace_back(worker, w);
    for (auto& t : threads) t.join();

    std::vector<Approach> all;
    for (auto& f : found) all.insert(all.end(), f.begin(), f.end());
    std::sort(all.begin(), all.end(), [](const Approach& a, const Approach& b) { return a.missKm < b.missKm; });
    if (bestPerObject) {  // already sorted by miss distance, so the first hit for each object is its closest
        std::vector<Approach> best;
        for (const Approach& a : all) {
            bool seen = false;
            for (const Approach& b : best) if (b.index == a.index) { seen = true; break; }
            if (!seen) best.push_back(a);
        }
        all = std::move(best);
    }
    if (all.size() > maxResults) all.resize(maxResults);
    if (progressPct) progressPct->store(100);
    return all;
}
