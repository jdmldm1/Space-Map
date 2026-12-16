// Checks the overlay parsers against captured samples:  overlay_parsers <directory with the sample files>
// Samples (see scripts/overlay_samples.sh): metar.json sig.json isig.json nws.json gdacs.json ndbc.txt fire.json cables.json
#include <cstdio>
#include <cstdlib>
#include "overlays.hpp"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? std::string(argv[1]) + "/" : "";
    auto rd = [&](const char* f) { return readFile(dir + f); };
    { ov::J j; CHECK(ov::parseJson("{\"a\":[1,2.5,\"x\u00e9\"],\"b\":null,\"c\":{\"d\":true}}", j)); CHECK(j.get("a")->a.size() == 3); CHECK(j.get("a")->a[2].s == "x\xC3\xA9"); CHECK(j.get("c")->get("d")->n == 1); CHECK(!j.has("b")); CHECK(!ov::parseJson("{\"a\":", j)); }
    { ov::Data d; ov::parseMetar(rd("metar.json"), d); std::printf("metar %zu\n", d.pts.size()); CHECK(d.pts.size() > 10); CHECK(d.pts[0].label.find("K") != std::string::npos); }
    { ov::Data d; ov::parseSigmet(rd("isig.json"), d, 0); ov::parseSigmet(rd("sig.json"), d, 0); std::printf("sigmet %zu\n", d.lines.size()); CHECK(d.lines.size() > 3); CHECK(d.lines[0].closed); }
    { ov::Data d; ov::parseNws(rd("nws.json"), d); std::printf("nws %zu\n", d.lines.size()); CHECK(d.lines.size() > 5); CHECK(!d.lines[0].label.empty()); }
    { ov::Data d; ov::parseGdacs(rd("gdacs.json"), d); std::printf("gdacs %zu\n", d.pts.size()); CHECK(d.pts.size() > 5); }
    { ov::Data d; ov::parseFireballs(rd("fire.json"), d); std::printf("fireballs %zu\n", d.pts.size()); CHECK(d.pts.size() > 10); CHECK(d.pts[0].g.lat < -40 && d.pts[0].g.lon < -170); }  // first sample row: 41.8 S, 173.1 W
    { ov::Data d; ov::parseBuoys(rd("ndbc.txt"), d, utcToUnix(2026, 12, 17, 0, 0, 0)); std::printf("buoys %zu\n", d.pts.size()); CHECK(d.pts.size() > 100); }
    { ov::Data d; ov::parseCables(rd("cables.json"), d); size_t n = 0; for (auto& l : d.lines) n += l.v.size(); std::printf("cables %zu lines %zu points\n", d.lines.size(), n); CHECK(d.lines.size() > 300); }
    { ov::Data d; ov::parseNhc("{\"activeStorms\":[{\"name\":\"Test\",\"classification\":\"HU\",\"intensity\":\"85\",\"pressure\":\"975\",\"latitudeNumeric\":25.1,\"longitudeNumeric\":-70.2,\"movementDir\":290,\"movementSpeed\":12}]}", d); CHECK(d.pts.size() == 1); CHECK(d.pts[0].cls == 2); CHECK(d.pts[0].g.lon < -70); }
    { ov::Data d; ov::parseNhc("{\"activeStorms\": []}", d); CHECK(d.pts.empty()); }
    for (ov::Id id : { ov::BORDERS, ov::STATES, ov::TIMEZONES, ov::AIRPORTS, ov::PORTS, ov::SITES }) {
        ov::Data d; const bool ok = ov::loadBundled(id, d);
        std::printf("%-10s %s  %zu points, %zu lines\n", ov::defs()[id].key, ok ? "ok" : "MISSING", d.pts.size(), d.lines.size());
        CHECK(ok);
    }
    { const ov::Geo g = ov::makeGeo(0, 0); CHECK(std::fabs(g.u - 0.5f) < 1e-6 && std::fabs(g.v - 0.5f) < 1e-6 && std::fabs(g.x - 1.0f) < 1e-6); }
    { ov::TileSource t; CHECK(ov::tileSource(ov::SST, 1.7e9, t)); CHECK(t.url.find("{z}/{y}/{x}") != std::string::npos); CHECK(!ov::tileSource(ov::BUOYS, 0, t)); }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
