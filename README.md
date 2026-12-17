<p align="center"><img src="docs/banner.png" alt="Space Map" width="100%"></p>

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
[![Release](https://img.shields.io/github/v/release/jdmldm1/space-map)](../../releases)
[![Build](https://github.com/jdmldm1/space-map/actions/workflows/build.yml/badge.svg)](../../actions/workflows/build.yml)

### Earth

Satellites on a 3D globe: NASA imagery, drifting clouds, orbits, ground tracks and pass predictions, with full catalogue details for any object you click.

![Earth](docs/screenshots/earth.jpg)

The night side glows with city lights.

![Earth at night](docs/screenshots/earth-night.jpg)

### Live Map

Zoom to street level with live aircraft, rain radar, cloud imagery, wind and local weather.

![Map with radar, aircraft and weather](docs/screenshots/map-weather.jpg)

Live ship traffic (Baltic and Finnish waters) over a dark base map.

![Ships](docs/screenshots/map-ships.jpg)

Aircraft and ships are drawn as type-specific silhouettes, oriented by heading.

![Aircraft](docs/screenshots/map-aircraft.jpg)

Switch layers, base maps and filters from the toolbar.

![Layers](docs/screenshots/layers.jpg)

### Sky

The sky from your ground station: real stars, 88 constellations, planets, the Moon's phase and every satellite above your horizon, with a pass planner for the ISS, Tiangong and Hubble.

![Sky](docs/screenshots/sky.jpg)

Messier deep-sky objects are marked, and the Eclipses list (`F9`) predicts the next solar and lunar eclipses.

![Eclipses](docs/screenshots/eclipses.jpg)

### Solar System

The planets and Pluto, Halley's comet, the asteroid belt, Jupiter's Trojans and the Kuiper belt, with time running up to 160 million times real speed.

![Solar System](docs/screenshots/solar-system.jpg)

### Spacecraft missions

Real trajectories for 37 missions, drawn on the Solar System view and on the globe: Voyager and Pioneer, Galileo, Cassini at Saturn, Rosetta, MESSENGER, New Horizons, Parker, Lucy, Europa Clipper, JUICE, BepiColombo and more, plus the Apollo 11 Saturn V, Artemis I and II, JWST and a modelled Starship test flight. Missions are grouped as completed, active and planned; select one to see its status, distance, light time and speed at the simulated time, its milestones (launch, flybys, arrivals), and use **Replay** to watch the whole flight or **Previous / Next** to jump between milestones. Press `V` for the mission list.

![Europa Clipper](docs/screenshots/missions.jpg)

![Artemis II loop around the Moon](docs/screenshots/artemis.jpg)

The Starship path is a modelled test-flight profile, not flight telemetry.

![Starship](docs/screenshots/starship.jpg)

Paths come from NASA/JPL Horizons, so spacecraft line up with the planets they visit. Missions that have not launched appear only once JPL has published a predicted trajectory for them.

### Live layers

Earthquakes (USGS), wildfires, volcanoes and storms (NASA EONET), the aurora forecast with Kp index and solar X-ray flux (NOAA), upcoming rocket launches with countdowns and pads (Launch Library 2), and a decay watch for satellites in very low orbits. Available on the globe and the map.

![Live layers](docs/screenshots/live-layers.jpg)

Follow a satellite and zoom in, and it becomes a 3D model.

![ISS model](docs/screenshots/iss-model.jpg)

### Milky Way

A spiral galaxy with the Sun at its true position and 17,000 real stars, zoomable from megaparsecs down to the Sun's neighbourhood.

![Milky Way](docs/screenshots/milky-way.jpg)

> Screenshots were captured with live data; aircraft, ships and weather change continuously.

---

## Features

- City names on the globe and map, thinning out as you zoom out; zooming the globe all the way in hands over to the street-level map, and zooming the map all the way out returns to the globe
- Extra overlays from the **Overlays** panel (`;`), on the map and the globe: country borders, state lines and time zones; airports and live airport weather (METAR flight categories for the area in view); aviation SIGMETs; US severe-weather warning polygons; NOAA ocean buoys with wave height and wind; active tropical cyclones; GDACS disaster alerts; NASA fireballs; submarine cables; ports; and observatories, spaceports and ground stations. On the map there are also sea-surface-temperature, smoke / dust (aerosol), OpenSeaMap seamark and railway imagery layers. Hover any marker or line for details. Choices are remembered
- **Close approaches** (Approaches button, with a satellite selected): screens the satellite against every object in an overlapping orbital shell for the next 72 hours (about a second) and lists the closest encounters with time, miss distance and relative speed; click one to jump to it. Pairs that fly together, such as docked modules, are ignored. It uses element sets (good to a km or two near their epoch), so treat it as a heads-up rather than a collision probability
- **Geofence alerts** (Alerts button): draw circular zones on the map and get a banner, a desktop notification and optionally a Discord / Slack webhook when military aircraft or vessels (or any traffic) enter a zone, when a vessel inside a zone goes dark (no AIS for 20 minutes), or when any aircraft squawks 7500, 7600 or 7700. Zones and rules are saved in `geofences.txt`; the webhook URL is kept in `spacemap.cfg`
- **Share and export** (Overlays panel): copy a `spacemap://` link to the current view, time, layers and selected satellite and open it in another copy (or start with `--link <url>`); export the visible aircraft, ships, overlays and zones as GeoJSON
- **Cinematic effects** (Settings, on by default; Off / Cinematic / Intense): the globe, solar system, sky and galaxy views are post-processed with bloom (glowing city lights, sun glint and limb), a sun lens flare with an anamorphic streak and ghosts that fades as the Earth eclipses the Sun, edge smoothing, a filmic tone curve and a vignette. The flat map is left untouched. Independently of that setting, the globe and solar-system backdrops now show a procedural Milky Way (the bright bulge toward Sagittarius, the Great Rift dust lane, star clouds, aligned to the real galactic plane; brightness follows the Star brightness slider), bright stars get halos and diffraction spikes, and the atmosphere glows orange when the Sun is behind the planet. With the aurora forecast on (F5), the globe shows the NOAA OVATION oval as two glowing, rippling curtain layers above the night side, brighter toward the limb where curtains are seen edge-on and stronger when geomagnetic activity is high (the flat map keeps its coloured grid). In the solar-system view, the Sun and the eight planets are now shaded per pixel once they are big enough on screen: a granulated Sun with sunspots, limb darkening and a streaky corona; cloud-banded Jupiter with its Great Red Spot; Saturn with a ringed, Cassini-divided system; ice caps on Mars; ocean, land and clouds on Earth; and atmosphere rims, all lit from the real direction of the Sun
- **Cinematic tours** (Presets button, F10): three directed sequences with the interface hidden, letterbox bars and narrated captions. *Earth from orbit* (a day in twelve seconds, the night side, the ISS, Starlink, the geostationary belt), *Voyage through the solar system* (the Sun and each planet, then out to the galactic centre) and *The living planet* (live ships and aircraft over Dover, New York and Singapore, which needs a network connection). Esc exits, the right arrow skips ahead, and your view, time and layers are restored afterwards
- **Sky tonight** (Layers panel; right-click to set your ground station first): sunset, civil and astronomical dusk and dawn, sunrise, moonrise and moonset, moon phase and the moon-free dark window, computed locally (good to a few minutes). Upcoming launches also get a green dot when the pad is close enough to see from your station: within about 400 km, or about 1,000 km in twilight or darkness. It ignores weather
- **Local API** (off by default): set `api_port=8765` in `spacemap.cfg` or start with `--api 8765` and scripts can read `http://127.0.0.1:8765/api/status`, `/api/aircraft`, `/api/vessels`, `/api/selected` and `/api/alerts` as JSON, refreshed once a second. It listens on the loopback address only, answers GET only, and refuses requests whose Host header is not `localhost` / `127.0.0.1`
- **Your own ADS-B receiver**: set `adsb_receiver=http://host:port/data/aircraft.json` (dump1090, readsb, tar1090) and the aircraft layer reads it every 1.5 s instead of the public feeds
- **Asteroid close approaches** (Overlays panel): the next flybys within about 20 lunar distances, from NASA / JPL; the Decay watch card now shows a rough re-entry estimate per object
- Satellite tracking with SGP4 orbit propagation, orbit lines, ground tracks, sunlit/shadow status and visible-pass prediction from your own location
- Satellite constellation filter plus per-group toggles in the Layers panel (Space Stations & crewed, Starlink, GNSS/Navigation, Weather & Earth observation, Comms, Geostationary)
- 3D models for the selected satellite, including the ISS, Tiangong, Hubble, JWST, Soyuz, cargo craft, Starlink, Iridium, GPS, weather and geostationary satellites, rocket bodies and debris
- Curated presets and highlights (`F10`) and an ambient auto-tour (`F11`) that cycles through iconic perspectives, including deep-sky objects and meteor shower radiants
- Tactical map view (`'` or the Tactical button on the Map): the map with a labelled lat/lon graticule, UTM zones and latitude bands, a scale bar, a live DMS and UTM cursor readout, and NATO-style track symbols with velocity leaders and data blocks. Military tracks stand out and civilian traffic thins to dots when the screen is crowded. A military-contacts list shows the nearest first (click one to select it), the selected track gets a bearing and range line and 1, 5 and 10 minute position ticks, and holding Shift measures range and bearing to the cursor
- Military vs civilian filter for aircraft and ships: a toolbar button (or `[`) cycles All, Civilian and Military. Military traffic is ringed in orange; it comes from the ADS-B database flag, military hex blocks and callsigns, and AIS type 35 / 55
- A "Learn more" card beside the info panel for any satellite, aircraft, ship or mission: a photo, a short Wikipedia summary, a details list (satellite owner, launch site, status, radio frequencies; aircraft owner and airline; ship builder, operator and tonnage) and links to CelesTrak, N2YO, Heavens-Above, FlightAware, Flightradar24, MarineTraffic and more. Aircraft also get their route with distance remaining and an estimated arrival, drawn as a great-circle line on the map. Satellites get a rough orbit-lifetime estimate and current space weather. Mission cards link to the agency's official page. Results are cached on disk
- Live aircraft (ADS-B) with airline, aircraft type, registration country, climb state and emergency squawks
- Live ship traffic (AIS) with flag, type, destination, ETA and dimensions, plus a decoder for your own NMEA AIS feed
- Rain radar, GOES / Himawari cloud imagery, wind vectors and point weather
- Base maps: Blue Marble, OpenStreetMap (dark or standard) and NASA MODIS daily imagery
- Sky view with planets, the Moon with phase, constellations and twilight colours
- Solar System and Milky Way models with search, follow and scale bars
- Type-specific icons: airliners, regional props, business jets, light planes, helicopters and fighters by ICAO type; cargo, tanker, passenger, fishing, sailing and tug silhouettes; satellite icons by kind (station, telescope, navigation, weather, Starlink, crew vehicles). Drawn from vector shapes at start-up, so there are no image files
- 3D models of the ISS, Hubble, crew capsules and common satellite types when you follow or select one and zoom in (built in code, no model files)
- Spacecraft missions: past, active and planned, with real JPL trajectories, milestones and replay
- Live earthquakes, wildfires, volcanoes, storms, aurora forecast, space weather, rocket launches and a decay watch
- Pass planner with a 3 or 7 day window and minimum elevation, desktop notifications before visible passes, calendar (`.ics`) export, favourites and satellite group filters
- Sky view with 107 Messier deep-sky objects; eclipse predictions (`F9`); animated wind flow on the map; aircraft and ship history with a replay slider
- Jump to any date and time, run time forward or backward, metric / imperial / nautical units, saved settings

---

## Install

Download from the [Releases](../../releases) page:

| Platform | File |
|---|---|
| Windows | `SpaceMap-<version>-windows-x64-setup.exe` (installer) or `-portable.zip` |
| Debian / Ubuntu | `SpaceMap-<version>-linux-x64.deb` &mdash; `sudo apt install ./SpaceMap-<version>-linux-x64.deb` |
| Other Linux | `SpaceMap-<version>-linux-x64.tar.gz` |

Network features use the system `curl`. Settings and caches live next to the executable when that folder is writable, otherwise in `%LOCALAPPDATA%\SpaceMap` (Windows) or `~/.local/share/spacemap` (Linux).

---

## Controls

Drag to rotate, pan or look around; wheel to zoom; click an object for details; right-click to place your ground station. Press `F1` in the app for the full list.

| Key | Action |
|---|---|
| `Tab`, `E` `M` `S` `P` `W` | Switch view: Earth, Map, Sky, Solar System, Milky Way |
| `/` | Search |
| `A` `B` `D` `K` `Z` `X` `I` | Map layers: aircraft, ships, radar, clouds, wind, weather, city names |
| `[` | Aircraft and ships: all / civilian / military |
| `'`, hold Shift | Tactical map view; measure range and bearing while tactical |
| `;` | Overlays panel: borders, airports, weather, buoys, cables, imagery |
| `F3` `F4` `F5` `F6` `F7` | Earthquakes, wildfires / volcanoes / storms, aurora and space weather, launches, decay watch |
| `V` | Spacecraft mission list |
| `\` `F8` | Favourite the selected satellite, pass alerts on / off |
| Space, `,` `.` `T` `N` `J` | Pause, speed, reverse, now, jump to a date |
| `F10` `F11` | Presets and highlights, ambient auto-tour |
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

On Windows use MinGW-w64 or Visual Studio with the same `cmake` commands. Pushing a `v*` tag builds both platforms and publishes a release (see `.github/workflows/build.yml`).

---

## Data sources

Satellite elements: CelesTrak. Stars: HYG database. Constellations: Stellarium. Earth imagery, clouds and MODIS: NASA GIBS. Base map: OpenStreetMap contributors. Aircraft: adsb.lol and OpenSky Network. Ships: Digitraffic (set `ais_nmea=host:port` in `spacemap.cfg` to add your own AIS stream). Radar: RainViewer. Weather: Open-Meteo. Planet positions: JPL approximate elements, with high-precision JPL Horizons tracks for the outer planets (1970-2040). Spacecraft trajectories: NASA/JPL Horizons. Earthquakes: USGS. Natural events: NASA EONET. Space weather and aurora: NOAA SWPC. Launches: Launch Library 2 (The Space Devs).

Eclipse times come from the app's own Sun and Moon model and match published times to within minutes for recent eclipses. Aircraft and ship history is recorded locally while those layers are on, kept for three hours and saved in the data folder (`history_*.bin`).

Overlays: NASA GIBS, OpenSeaMap, OpenRailwayMap, NOAA NDBC / NWS / NHC / Aviation Weather Center, GDACS, NASA/JPL CNEOS, TeleGeography (submarine cables) and Natural Earth (bundled). None needs a key.

Layers fetch data only while switched on, and only for the area in view.

### Overlay data and tests

Borders, time zones, airports and ports in `assets/overlays/` come from Natural Earth; rebuild them with `python3 scripts/gen_overlays.py`. The overlay parsers are checked against captured feed samples:

```bash
scripts/overlay_samples.sh samples            # capture one sample of each live feed
cmake -S . -B build -DSPACEMAP_SAMPLES=$PWD/samples
cmake --build build --target overlay_parsers feature_tests && ctest --test-dir build
```

### Updating spacecraft data

The trajectories in `assets/missions/` are generated from JPL Horizons and bundled, so the app works offline. To refresh them or add a mission (add a line to `MISSIONS` in the script and the app's mission table in `src/missions.hpp`):

```bash
python3 scripts/gen_missions.py            # everything
python3 scripts/gen_missions.py voyager1   # one mission
```

---

## License

MIT &mdash; see [LICENSE](LICENSE). Data sources and libraries keep their own licenses &mdash; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
