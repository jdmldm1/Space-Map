#!/usr/bin/env python3
"""Build the bundled overlay datasets in assets/overlays/ from Natural Earth (public domain).

    python3 scripts/gen_overlays.py [directory-with-ne-geojson]

Without an argument the GeoJSON files are downloaded from the natural-earth-vector repository.
Outputs (all plain text so the app needs no extra parser):
    borders.txt    "class|lat lon lat lon ..." one polyline per line; class 0 land border, 1 maritime indicator, 2 state / province line
    timezones.txt  same format, class 3 = time zone boundary
    airports.csv   name,iata,icao,lat,lon,size   (size 0 major, 1 mid, 2 small)
    ports.csv      name,lat,lon,rank              (rank 0 = largest)
"""
import json, os, sys, urllib.request

BASE = "https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "overlays")


def load(name, src):
    path = os.path.join(src, name + ".geojson") if src else None
    if path and os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    with urllib.request.urlopen(BASE + name + ".geojson", timeout=120) as r:
        return json.loads(r.read().decode("utf-8"))


def simplify(pts, eps):
    """Drop points closer than eps degrees to the last kept one (keeps the end point)."""
    out = [pts[0]]
    for p in pts[1:-1]:
        if abs(p[0] - out[-1][0]) >= eps or abs(p[1] - out[-1][1]) >= eps:
            out.append(p)
    out.append(pts[-1])
    return out


def lines_of(geom):
    t, c = geom["type"], geom["coordinates"]
    if t == "LineString": return [c]
    if t == "MultiLineString": return c
    if t == "Polygon": return c
    if t == "MultiPolygon": return [r for poly in c for r in poly]
    return []


def write_lines(fh, geojson, cls, eps, digits):
    n = 0
    for f in geojson["features"]:
        for line in lines_of(f["geometry"]):
            pts = [(round(p[1], digits), round(p[0], digits)) for p in line]
            if len(pts) < 2: continue
            pts = simplify(pts, eps)
            if len(pts) < 2: continue
            fh.write(str(cls) + "|" + " ".join(f"{a:.{digits}f} {b:.{digits}f}" for a, b in pts) + "\n")
            n += 1
    return n


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else None
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "borders.txt"), "w", encoding="utf-8") as fh:
        a = write_lines(fh, load("ne_50m_admin_0_boundary_lines_land", src), 0, 0.03, 2)
        b = write_lines(fh, load("ne_50m_admin_0_boundary_lines_maritime_indicator", src), 1, 0.05, 2)
        c = write_lines(fh, load("ne_50m_admin_1_states_provinces_lines", src), 2, 0.04, 2)
    print("borders.txt", a, b, c)
    with open(os.path.join(OUT, "timezones.txt"), "w", encoding="utf-8") as fh:
        print("timezones.txt", write_lines(fh, load("ne_10m_time_zones", src), 3, 0.12, 1))
    size = {"major": 0, "mid": 1, "small": 2}
    with open(os.path.join(OUT, "airports.csv"), "w", encoding="utf-8") as fh:
        n = 0
        for f in load("ne_10m_airports", src)["features"]:
            p = f["properties"]; x, y = f["geometry"]["coordinates"][:2]
            if "major" not in (p.get("type") or "") and "mid" not in (p.get("type") or "") and "small" not in (p.get("type") or ""): continue
            nm = (p.get("name") or "").replace(",", " ")
            t = p.get("type") or "small"
            s = 0 if "major" in t else 1 if "mid" in t else 2
            fh.write(f"{nm},{p.get('iata_code') or ''},{p.get('gps_code') or ''},{y:.3f},{x:.3f},{s}\n"); n += 1
    print("airports.csv", n)
    with open(os.path.join(OUT, "ports.csv"), "w", encoding="utf-8") as fh:
        n = 0
        for f in load("ne_10m_ports", src)["features"]:
            p = f["properties"]; x, y = f["geometry"]["coordinates"][:2]
            nm = (p.get("name") or "").replace(",", " ")
            fh.write(f"{nm},{y:.3f},{x:.3f},{min(9, int(p.get('scalerank') or 9))}\n"); n += 1
    print("ports.csv", n)


if __name__ == "__main__":
    main()
