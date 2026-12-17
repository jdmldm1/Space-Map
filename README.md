<p align="center"><img src="docs/banner.png" alt="Space Map" width="100%"></p>

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![Release](https://img.shields.io/github/v/release/jdmldm1/space-map)](../../releases)
[![Build](https://github.com/jdmldm1/space-map/actions/workflows/build.yml/badge.svg)](../../actions/workflows/build.yml)

A desktop app for exploring Earth, the sky and the solar system with live data: satellites, aircraft, ships, weather, hazards and spacecraft missions.

## Views

### Earth

A 3D globe with NASA imagery, clouds, city lights, orbits, ground tracks and pass predictions. Click any satellite for its catalogue details; follow one and zoom in to see a 3D model.

![Earth](docs/screenshots/earth.jpg)
![Earth at night](docs/screenshots/earth-night.jpg)

### Map

Zoom to street level with live aircraft, ships, rain radar, clouds, wind and weather. Vehicles are drawn as type-specific silhouettes.

![Map with radar, aircraft and weather](docs/screenshots/map-weather.jpg)
![Ships](docs/screenshots/map-ships.jpg)

### Sky

The sky from your location: stars, 88 constellations, planets, the Moon's phase, 107 Messier objects and every satellite overhead, with a pass planner and eclipse predictions (`F9`).

![Sky](docs/screenshots/sky.jpg)

### Solar System

The planets, Pluto, Halley's comet, the asteroid belt and the Kuiper belt, with time running up to 160 million times real speed. The Sun and planets are shaded per pixel when zoomed in.

![Solar System](docs/screenshots/solar-system.jpg)

### Spacecraft missions

Real JPL Horizons trajectories for 37 missions, from Voyager to Artemis II, shown on the Solar System view and the globe. Each has milestones, status, distance and light time, and a replay. Press `V` for the list. The Starship path is a modelled profile, not telemetry.

![Europa Clipper](docs/screenshots/missions.jpg)
![Artemis II](docs/screenshots/artemis.jpg)

### Milky Way

A spiral galaxy with 17,000 real stars, zoomable from megaparsecs down to the Sun's neighbourhood.

![Milky Way](docs/screenshots/milky-way.jpg)

> Screenshots use live data, so aircraft, ships and weather change continuously.

---

## Features

**Live data**
- Aircraft (ADS-B) and ships (AIS) with type, route, flag and emergency squawks; an optional military filter; history replay
- Earthquakes, wildfires, volcanoes, storms, aurora forecast, space weather, rocket launches and a satellite decay watch
- Overlays panel (`;`): borders, airports and METAR, SIGMETs, severe-weather warnings, buoys, cyclones, disaster alerts, fireballs, cables, ports, observatories, plus sea-temperature, aerosol, seamark and railway layers
- Your own ADS-B receiver: set `adsb_receiver=http://host:port/data/aircraft.json` (dump1090, readsb, tar1090)

**Analysis and alerts**
- **Close approaches:** screens a selected satellite against nearby orbits for 72 hours and lists the closest encounters. Uses element sets, so it is a heads-up, not a collision probability
- **Geofence alerts:** draw zones on the map and get notifications, with an optional Discord or Slack webhook, for military traffic entering, vessels going dark, or aircraft squawking 7500 / 7600 / 7700
- **Sky tonight:** sunset, twilight, moonrise, moon phase and dark window for your location, and a green dot on launches you could see
- **Passes:** 3 or 7 day planner, desktop notifications, `.ics` export and favourites
- **Asteroid flybys:** the next close approaches from NASA / JPL

**Sharing and automation**
- Copy a `spacemap://` link to the current view, or export what is on screen as GeoJSON
- **Local API** (off by default): start with `--api 8765` or set `api_port=8765` to read aircraft, vessels, alerts and status as JSON from `127.0.0.1`

**Look and feel**
- **Cinematic effects** (Settings): bloom, sun lens flare, filmic tone mapping and vignette on the 3D views
- A procedural Milky Way backdrop aligned to the real galactic plane, glowing aurora curtains on the globe, and a backlit atmosphere; on the globe, light-catching terrain relief from NASA ASTER elevation data, deeper oceans with sky reflection, sunset-tinted clouds with lit tops and shaded undersides, a floating cirrus layer, sparkling sun glint on the sea, a ray-marched atmosphere that turns red at the terminator, shimmering city lights, night-side lightning and airglow, and satellites that go dark in Earth's shadow, plus a glowing comet trail behind the selected satellite, and fine grain and glittering city lights when you zoom in past the imagery resolution
- **Cinematic tours** (`F10`): three directed sequences with captions, Esc to exit
- Presets, an ambient auto-tour (`F11`), a tactical map view (`'`) with NATO-style symbols, and a "Learn more" card with photos and links for any object
- Metric, imperial and nautical units, date jumping, and saved settings

---

## Install

Download from the [Releases](../../releases) page:

| Platform | File |
|---|---|
| Windows | `SpaceMap-<version>-windows-x64-setup.exe` (installer) or `-portable.zip` |
| Debian / Ubuntu | `SpaceMap-<version>-linux-x64.deb`: `sudo apt install ./SpaceMap-<version>-linux-x64.deb` |
| Other Linux | `SpaceMap-<version>-linux-x64.tar.gz` |

Network features use the system `curl`. Settings and caches live next to the executable when that folder is writable, otherwise in `%LOCALAPPDATA%\SpaceMap` (Windows) or `~/.local/share/spacemap` (Linux).

---

## Controls

Drag to rotate or pan, wheel to zoom, click for details, right-click to set your ground station. Press `F1` in the app for the full list.

| Key | Action |
|---|---|
| `Tab`, `E` `M` `S` `P` `W` | Earth, Map, Sky, Solar System, Milky Way |
| `/` | Search |
| `A` `B` `D` `K` `Z` `X` `I` | Map layers: aircraft, ships, radar, clouds, wind, weather, city names |
| `[` | Aircraft and ships: all / civilian / military |
| `'` | Tactical map view (hold Shift to measure) |
| `;` | Overlays panel |
| `F3` `F4` `F5` `F6` `F7` | Earthquakes, wildfires and storms, aurora and space weather, launches, decay watch |
| `V` | Mission list |
| `\` `F8` | Favourite a satellite, pass alerts on / off |
| Space, `,` `.` `T` `N` `J` | Pause, speed, reverse, now, jump to a date |
| `F10` `F11` | Presets and tours, auto-tour |
| `F1` `F2` `F12` | Help, settings, screenshot |

---

## Build

Needs CMake 3.16+ and a C++17 compiler; raylib is downloaded automatically.

```bash
# Debian / Ubuntu
sudo apt install build-essential cmake git curl libgl1-mesa-dev libx11-dev \
  libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/spacemap
```

On Windows use MinGW-w64 or Visual Studio with the same commands. Pushing a `v*` tag builds both platforms and publishes a release (see `.github/workflows/build.yml`).

### Tests

The parsers and feature logic are checked against captured feed samples:

```bash
scripts/overlay_samples.sh samples
cmake -S . -B build -DSPACEMAP_SAMPLES=$PWD/samples
cmake --build build --target overlay_parsers feature_tests && ctest --test-dir build
```

### Updating data

Borders, time zones, airports and ports (`assets/overlays/`) come from Natural Earth: `python3 scripts/gen_overlays.py`. Mission trajectories (`assets/missions/`) come from JPL Horizons and are bundled for offline use: `python3 scripts/gen_missions.py [mission]`. To add a mission, add a line to `MISSIONS` in that script and to the table in `src/missions.hpp`.

---

## Data sources

Satellites: CelesTrak. Stars: HYG. Constellations: Stellarium. Imagery, clouds, MODIS: NASA GIBS. Base map: OpenStreetMap contributors. Aircraft: adsb.lol, OpenSky. Ships: Digitraffic (add your own with `ais_nmea=host:port`). Radar: RainViewer. Weather: Open-Meteo. Planets and spacecraft: JPL Horizons. Earthquakes: USGS. Events: NASA EONET. Space weather and aurora: NOAA SWPC. Launches: Launch Library 2. Overlays: OpenSeaMap, OpenRailwayMap, NOAA NDBC / NWS / NHC / AWC, GDACS, NASA/JPL CNEOS, TeleGeography and Natural Earth. No key is needed.

Layers fetch data only while on, and only for the area in view. Aircraft and ship history is kept locally for three hours.

---

## License

MIT, see [LICENSE](LICENSE). Data sources and libraries keep their own licenses, see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
