// Unit tests for close-approach screening, geofences, permalinks and GeoJSON export. No network or window needed.
#include <cmath>
#include <cstdio>

#include "adsb.hpp"
#include "api_server.hpp"
#include "apisnap.hpp"
#include "net.hpp"
#include "skytonight.hpp"
#include "process.hpp"
#include "conjunction.hpp"
#include "geofence.hpp"
#include "overlays.hpp"
#include "permalink.hpp"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static Aircraft plane(const char* hex, const char* call, double lat, double lon, bool mil, const char* squawk = "") {
    Aircraft a; a.hex = hex; a.call = call; a.lat = lat; a.lon = lon; a.mil = mil; a.squawk = squawk; a.hasAlt = true; a.altFt = 30000;
    return a;
}

int main() {
    // ---- conjunctions: an equatorial prograde orbit and a retrograde one of the same size start at the same point ----
    {
        Orbit a = Orbit::circular(7000.0, 0.0, 0.0, 0.0), b = Orbit::circular(7000.0, 180.0, 0.0, 0.0), far = Orbit::circular(9000.0, 0.0, 0.0, 0.0);
        a.epoch = b.epoch = far.epoch = 1.7e9;  // both start at the same point at the epoch
        std::vector<std::pair<int, Orbit>> others = { { 1, b }, { 2, far } };
        const auto r = findApproaches(a, others, 1.7e9, 3.0, 20.0);
        std::printf("conjunction: %zu approaches\n", r.size());
        CHECK(r.size() >= 2);
        for (const auto& x : r) { CHECK(x.index == 1); CHECK(x.missKm < 2.0); CHECK(std::fabs(x.relKms - 15.1) < 0.6); }  // the 9000 km orbit is outside the shell and never appears
        const double period = a.period();
        bool first = false, half = false;
        for (const auto& x : r) { if (std::fabs(x.t - 1.7e9) < 60.0) first = true; if (std::fabs(x.t - (1.7e9 + period / 2)) < 60.0) half = true; }
        CHECK(first && half);
        CHECK(!conj::shellsOverlap(a, far, 80.0));
        std::atomic<bool> cancel{ true };
        CHECK(findApproaches(a, others, 1.7e9, 3.0, 20.0, &cancel).empty());
        CHECK(findApproaches(a, others, 1.7e9, 3.0, 20.0, nullptr, nullptr, 40, true).size() == 1);  // one per object
        Orbit mate = a; mate.M0 += 0.0001;  // flies in formation with the target: not an encounter
        std::vector<std::pair<int, Orbit>> together = { { 7, mate } };
        CHECK(findApproaches(a, together, 1.7e9, 3.0, 50.0).empty());
    }
    // ---- geofences ----
    {
        Geofences g;
        g.add({ "Harbour", 60.0, 25.0, 50.0 });
        std::vector<Vessel> noVessels;
        std::vector<Aircraft> sky = { plane("ae1234", "RCH123", 60.0, 25.1, true), plane("abc123", "AAL1", 60.0, 25.1, false), plane("def456", "XYZ9", 10.0, 10.0, true) };
        auto ev = g.update(sky, noVessels, {}, 100.0);
        CHECK(ev.empty());  // everything already inside when the zone appears is silent
        sky.push_back(plane("ae9999", "RCH555", 60.2, 25.0, true));
        ev = g.update(sky, noVessels, {}, 102.0);
        CHECK(ev.size() == 1);
        CHECK(ev.size() == 1 && ev[0].find("RCH555") != std::string::npos && ev[0].find("Harbour") != std::string::npos);
        ev = g.update(sky, noVessels, {}, 104.0);
        CHECK(ev.empty());  // no repeat while it stays
        sky.push_back(plane("ccc111", "AAL2", 60.0, 25.0, false));
        ev = g.update(sky, noVessels, {}, 106.0);
        CHECK(ev.empty());  // civilian traffic is ignored by default
        g.rules.anyAircraft = true;
        g.reset();
        CHECK(g.update(sky, noVessels, {}, 107.0).empty());  // changing the rules does not announce what is already there
        sky.push_back(plane("ccc222", "AAL3", 60.0, 25.0, false));
        ev = g.update(sky, noVessels, {}, 108.0);
        CHECK(ev.size() == 1);
        sky.push_back(plane("sos001", "BAW9", 0.0, 100.0, false, "7700"));
        ev = g.update(sky, noVessels, {}, 110.0);
        CHECK(ev.size() == 1 && ev[0].find("7700") != std::string::npos);
        ev = g.update(sky, noVessels, {}, 112.0);
        CHECK(ev.empty());
        // vessels: entering, and going dark
        Vessel v; v.mmsi = 123456789; v.name = "TESTSHIP"; v.lat = 60.1; v.lon = 25.1; v.sog = 12; v.hasPos = true; v.shipType = 35;
        std::vector<Vessel> ships = { v };
        ev = g.update({}, ships, { 5.0 }, 114.0);
        CHECK(ev.size() == 1 && ev[0].find("TESTSHIP") != std::string::npos);
        ev = g.update({}, ships, { 1500.0 }, 116.0);
        CHECK(ev.size() == 1 && ev[0].find("dark") != std::string::npos);
        ev = g.update({}, ships, { 1600.0 }, 118.0);
        CHECK(ev.empty());
        // save and load
        g.rules.dark = false;
        g.save("geofence_test.txt");
        Geofences h; h.load("geofence_test.txt");
        CHECK(h.zones.size() == 1 && h.zones[0].name == "Harbour" && std::fabs(h.zones[0].radiusKm - 50.0) < 1e-9);
        CHECK(h.rules.military && h.rules.anyAircraft && !h.rules.dark && h.rules.emergency);
        std::remove("geofence_test.txt");
        CHECK(std::fabs(greatCircleKm(0, 0, 0, 1) - 111.19) < 0.5);
        CHECK(validWebhookUrl("https://discord.com/api/webhooks/1/abc"));
        CHECK(!validWebhookUrl("http://discord.com/api/webhooks/1/abc"));
        CHECK(!validWebhookUrl("https://x.example/a\" -o /etc/passwd"));
        CHECK(jsonEscape("a\"b\\c\nd") == "a\\\"b\\\\c\\nd");
    }
    // ---- permalinks ----
    {
        Link l; l.mode = "map"; l.lat = 51.5; l.lon = -0.12; l.zoom = 12.5; l.hasView = true; l.t = 1797500000; l.hasTime = true; l.overlays = "borders,airports"; l.layers = "ab"; l.base = 2; l.sat = 25544;
        const std::string s = formatLink(l);
        std::printf("%s\n", s.c_str());
        Link p;
        CHECK(parseLink(s, p));
        CHECK(p.mode == "map" && std::fabs(p.lat - 51.5) < 1e-3 && std::fabs(p.lon + 0.12) < 1e-3 && std::fabs(p.zoom - 12.5) < 1e-3);
        CHECK(p.hasTime && p.t == 1797500000 && p.overlays == "borders,airports" && p.layers == "ab" && p.base == 2 && p.sat == 25544);
        CHECK(parseLink("  \"" + s + "\"\n", p));
        CHECK(!parseLink("https://example.com", p));
        CHECK(!parseLink("spacemap://v1?m=map&lat=95&lon=0", p));
        CHECK(!parseLink("spacemap://v1?m=banana", p));
        CHECK(!parseLink("spacemap://v1?m=map&lat=1&lon=1&z=-3", p));
        Link q; q.mode = "sky";
        CHECK(parseLink(formatLink(q), p) && p.mode == "sky" && !p.hasView && !p.hasTime);
    }
    // ---- GeoJSON ----
    {
        GeoJsonWriter w;
        w.point(10.5, 20.25, { { "name", "A \"quoted\" name" } });
        w.line({ { 0, 0 }, { 1, 1 }, { 2, 0 } }, { { "k", "v" } }, true);
        const std::string s = w.str();
        CHECK(w.count() == 2);
        CHECK(s.find("\"coordinates\":[20.25000,10.50000]") != std::string::npos);  // GeoJSON is lon, lat
        CHECK(s.find("A \\\"quoted\\\" name") != std::string::npos);
        ov::J j; CHECK(ov::parseJson(s, j)); CHECK(j.get("features") && j.get("features")->a.size() == 2);
    }
    // ---- asteroid close approaches ----
    {
        ov::Data d;
        ov::parseNeo("{\"data\":[[\"2026 XY\",\"5\",\"2461390.7\",\"2026-Dec-16 05:17\",\"0.0198\",\"0.0197\",\"0.0199\",\"16.1\",\"16.0\",\"< 00:01\",\"24.9\"]]}", d);
        CHECK(d.rows.size() == 1);
        CHECK(d.rows.size() == 1 && d.rows[0].first.find("2026 XY") != std::string::npos && d.rows[0].second.find("7.7 LD") != std::string::npos);
    }
    // ---- own ADS-B receiver (dump1090 / readsb aircraft.json) ----
    {
        const std::string j = "{\"now\":1.7e9,\"aircraft\":[{\"hex\":\"4840d6\",\"flight\":\"KLM1023 \",\"alt_baro\":38000,\"gs\":450.2,\"track\":91.5,\"lat\":52.31,\"lon\":4.76,\"squawk\":\"7700\",\"seen_pos\":0.4},"
                              "{\"hex\":\"abcdef\",\"altitude\":12000,\"speed\":300,\"lat\":10.0,\"lon\":20.0},{\"hex\":\"nopos1\",\"flight\":\"X\"}]}";
        const auto v = AdsbFeed::parseAdsbLol(j, 1000.0);
        CHECK(v.size() == 2);
        CHECK(v.size() == 2 && v[0].call == "KLM1023" && v[0].altFt == 38000 && std::fabs(v[0].gs - 450.2) < 1e-9 && v[0].squawk == "7700");
        CHECK(v.size() == 2 && v[1].hasAlt && v[1].altFt == 12000 && v[1].gs == 300);  // the older field names
        CHECK(AdsbFeed::validReceiverUrl("http://192.168.1.20:8080/data/aircraft.json"));
        CHECK(!AdsbFeed::validReceiverUrl("ftp://host/x") && !AdsbFeed::validReceiverUrl("http://h/x\" & calc"));
    }
    // ---- sky tonight ----
    {
        Station hel; hel.set = true; hel.lat = 60.17; hel.lon = 24.94;
        const double R = 6378.137;
        const auto w = sky::compute(hel, 1797811200.0, R);  // 2026-12-21 00:00 UTC, the solstice
        std::printf("Helsinki solstice: sunrise +%.0f min, sunset +%.0f min, dark %.1f h, %s %.0f%%\n", (w.sunrise - 1797811200.0) / 60, (w.sunset - 1797811200.0) / 60, w.darkHours, w.phase.c_str(), w.illumination * 100);
        CHECK(std::fabs((w.sunrise - 1797811200.0) / 60.0 - (7 * 60 + 24)) < 10.0);   // 09:24 local, published 07:24 UTC
        CHECK(std::fabs((w.sunset - 1797811200.0) / 60.0 - (13 * 60 + 13)) < 10.0);   // 15:13 local, a 5 h 49 min day
        CHECK(w.sunset > 0 && w.civilDusk > w.sunset && w.nauticalDusk > w.civilDusk && w.astroDusk > w.nauticalDusk);
        CHECK(!w.sunUp);
        const auto s = sky::compute(hel, 1782000000.0, R);  // midsummer: the Sun never gets 18 degrees down at 60 N
        CHECK(s.astroDusk < 0 && s.darkHours == 0);
        double il; bool wax;
        sky::moonPhase(1798075680.0, il, wax); CHECK(il > 0.97);   // the full moon of 2026-12-24
        sky::moonPhase(1796860320.0, il, wax); CHECK(il < 0.03);   // the new moon of 2026-12-09
        sky::moonPhase(1797465600.0, il, wax); CHECK(wax && il > 0.35 && il < 0.75);  // a week after new: near first quarter
        CHECK(std::string(sky::phaseName(0.5, true)) == "First quarter");
        Station orl; orl.set = true; orl.lat = 28.54; orl.lon = -81.38;  // Orlando, 80 km from the Cape
        CHECK(sky::launchVisibility(orl, 28.5, -80.58, 1797822000.0, R) == "visible if clear");           // 2026-12-21 03:00 UTC, night
        CHECK(sky::launchVisibility(orl, 28.5, -80.58, 1797872400.0, R) == "visible by day if clear");   // 17:00 UTC, midday
        Station mia; mia.set = true; mia.lat = 25.76; mia.lon = -80.19;  // Miami, about 380 km from Cape Canaveral
        CHECK(sky::launchVisibility(mia, 28.5, -80.58, 1797822000.0, R) == "visible if clear");
        Station atl; atl.set = true; atl.lat = 33.75; atl.lon = -84.39;  // Atlanta, about 700 km away
        CHECK(sky::launchVisibility(atl, 28.5, -80.58, 1797822000.0, R) == "may be visible if clear");
        CHECK(sky::launchVisibility(atl, 28.5, -80.58, 1797872400.0, R).empty());  // too far to see by day
        CHECK(sky::launchVisibility(hel, 28.5, -80.58, 1797822000.0, R).empty());
    }
    // ---- local API: snapshots and the server itself ----
    {
        std::vector<Aircraft> sky = { plane("ae1234", "RCH\"1", 60.0, 25.1, true) };
        const std::string aj = apisnap::aircraftJson(sky, 100.0);
        CHECK(aj.find("\"count\":1") != std::string::npos && aj.find("RCH\\\"1") != std::string::npos && aj.find("\"military\":true") != std::string::npos);
        Vessel v; v.mmsi = 1; v.name = "A"; v.hasPos = true; Vessel nopos; nopos.mmsi = 2;
        CHECK(apisnap::vesselsJson({ v, nopos }, 0).find("\"count\":1") != std::string::npos);
        CHECK(apisnap::selectedJson(false, "", 0, 0, 0, 0, 0) == "{\"selected\":null}");
        CHECK(ApiServer::loopbackHost("localhost:8080") && ApiServer::loopbackHost("127.0.0.1") && ApiServer::loopbackHost(" [::1]:9 "));
        CHECK(!ApiServer::loopbackHost("evil.example") && !ApiServer::loopbackHost("127.0.0.1.evil.example") && !ApiServer::loopbackHost(""));
        ApiServer srv;
        const int port = srv.start(0, [&](const std::string& path) { ApiResponse r; if (path == "/api/aircraft") r.body = aj; else { r.status = 404; r.body = "{}"; } return r; });
        CHECK(port > 0);
        if (port > 0) {
            const std::string base = "http://127.0.0.1:" + std::to_string(port), out = "api_test_out.json";
            CHECK(curlGet(base + "/api/aircraft", out, 5) && readFile(out) == aj);
            CHECK(!curlGet(base + "/nothing", out, 5));  // 404 is a failure for curl -f
            std::remove(out.c_str());
            const std::string spoof = "curl -s -o api_spoof.txt -w %{http_code} -H \"Host: evil.example\" " + base + "/api/aircraft > api_code.txt";
            runCommandHidden("cmd /c " + spoof);
            const std::string code = readFile("api_code.txt");
            CHECK(code.find("403") != std::string::npos);  // a web page rebinding its own name to 127.0.0.1 is refused
            std::remove("api_code.txt"); std::remove("api_spoof.txt");
        }
        srv.stop();
        CHECK(!srv.running());
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
