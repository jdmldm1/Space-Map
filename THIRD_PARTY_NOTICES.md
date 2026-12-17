# Third-Party Notices

Space Map's own source code is licensed under the [MIT License](LICENSE). It uses the
libraries and data listed below, each under its own terms. This file does not change
the license of Space Map's own code; follow the upstream links for the exact terms.

## Libraries

| Component | License | Source |
|---|---|---|
| [raylib](https://www.raylib.com) (statically linked; includes GLFW and stb) | zlib/libpng | https://github.com/raysan5/raylib/blob/master/LICENSE |
| [curl](https://curl.se) (system binary, run as a separate process) | curl license | https://curl.se/docs/copyright.html |
| SGP4 propagator (`src/sgp4.hpp`) | Re-implementation of the published algorithm | Hoots & Roehrich, Spacetrack Report #3; Vallado et al., AIAA 2006-6753 |

## Bundled data (`assets/`)

| Data | Source / terms |
|---|---|
| Star catalogue (`stars.csv`) | [HYG database v4](https://github.com/astronexus/HYG-Database), CC BY-SA 4.0 |
| Constellation figures (`constellations.txt`) | [Stellarium](https://github.com/Stellarium/stellarium) "modern" sky culture line data, with star positions from HYG |
| Earth map (`earth.jpg`) | Blue Marble imagery, NASA Earth Observatory |
| Terrain relief (`relief.jpg`) | ASTER GDEM colour-relief image (NASA / METI), served by NASA GIBS; used as a coarse height map |
| City names (`cities.csv`) | [Natural Earth](https://www.naturalearthdata.com) populated places, public domain |
| Spacecraft trajectories and outer-planet tracks (`missions/`) | Generated from [NASA/JPL Horizons](https://ssd.jpl.nasa.gov/horizons/) (public data); regenerate with `scripts/gen_missions.py` |
| Borders, state lines, time zones, airports, ports (`overlays/`) | [Natural Earth](https://www.naturalearthdata.com), public domain; regenerate with `scripts/gen_overlays.py`. `sites.csv` (observatories, spaceports, ground stations) is a hand-made list of well-known public locations |
| Messier objects (`deepsky.csv`) | [OpenNGC](https://github.com/mattiaverga/OpenNGC) by Mattia Verga, CC BY-SA 4.0 |
| Orbital elements (`tle/`) | [CelesTrak](https://celestrak.org) (snapshot; refreshed at run time) |

## Fetched at run time (only while the layer is on)

| Service | Used for | Terms |
|---|---|---|
| [NASA GIBS](https://earthdata.nasa.gov/gibs) | Blue Marble, VIIRS city lights, MODIS, GOES / Himawari imagery | NASA open data policy |
| [OpenStreetMap](https://www.openstreetmap.org/copyright) tile server | Base map | ODbL, attribution required; [tile usage policy](https://operations.osmfoundation.org/policies/tiles/) |
| [adsb.lol](https://adsb.lol) | Aircraft | ODbL |
| [OpenSky Network](https://opensky-network.org) | Aircraft (zoomed out) | Non-commercial / research use |
| [Digitraffic](https://www.digitraffic.fi/en/) | Ship traffic (Baltic) | CC BY 4.0 |
| [RainViewer](https://www.rainviewer.com/api.html) | Rain radar | Attribution required; see their API terms |
| [Open-Meteo](https://open-meteo.com) | Weather and wind | CC BY 4.0, non-commercial free tier |
| [USGS Earthquake Hazards Program](https://earthquake.usgs.gov/earthquakes/feed/) | Earthquakes | Public domain |
| [NASA EONET](https://eonet.gsfc.nasa.gov) | Wildfires, volcanoes, storms and other natural events | NASA open data policy |
| [NOAA Space Weather Prediction Center](https://www.swpc.noaa.gov) | Kp index, solar X-rays, aurora forecast | Public domain |
| [Launch Library 2](https://thespacedevs.com/llapi) (The Space Devs) | Upcoming launches | Free tier is rate limited; attribution requested. Space Map polls every 20 minutes |
| [Wikipedia](https://www.wikipedia.org) / Wikimedia Commons | "Learn more" article summaries and photos for the selected object | Text CC BY-SA 4.0; images carry their own licences (see the page linked from each card) |
| [CelesTrak SATCAT](https://celestrak.org/satcat/) | Satellite owner, launch site, status and size | Public data |
| [SatNOGS DB](https://db.satnogs.org) | Satellite radio frequencies, alternate names, operator website and photos | CC BY-SA 4.0 |
| [adsbdb](https://www.adsbdb.com) | Aircraft owner, manufacturer, photo and flight route | Free public API; photos come from planespotters.net |
| [Wikidata](https://www.wikidata.org) | Ship builder, operator, tonnage and photo, found by IMO number | CC0 |
| [Planespotters.net](https://www.planespotters.net) | Aircraft photos in the "Learn more" card | Photographer credit and link shown on the card, as their API terms require |
| JPL approximate planetary positions | Solar System | NASA/JPL, public data |
| [NASA GIBS](https://earthdata.nasa.gov/gibs) (GHRSST MUR, MODIS aerosol) | Sea-surface temperature and smoke / dust overlays | NASA open data policy |
| [OpenSeaMap](https://www.openseamap.org) | Seamarks overlay | ODbL, attribution required |
| [OpenRailwayMap](https://www.openrailwaymap.org) | Railways overlay | ODbL (OpenStreetMap data); [tile usage policy](https://wiki.openstreetmap.org/wiki/OpenRailwayMap) |
| [NOAA National Data Buoy Center](https://www.ndbc.noaa.gov) | Ocean buoy observations | Public domain |
| [National Weather Service API](https://www.weather.gov/documentation/services-web-api) | US severe-weather warning polygons | Public domain |
| [NOAA National Hurricane Center](https://www.nhc.noaa.gov) | Active tropical cyclones | Public domain |
| [GDACS](https://www.gdacs.org) | Disaster alerts | Free for non-commercial use with attribution; see their terms |
| [NASA / JPL CNEOS](https://cneos.jpl.nasa.gov/fireballs/) | Fireball detections | NASA open data policy |
| [JPL Small-Body Database close-approach API](https://ssd-api.jpl.nasa.gov/doc/cad.html) | Asteroid close approaches | NASA open data policy |
| Discord / Slack incoming webhooks | Optional alert delivery, only to a URL you paste in | Your own channel; nothing is sent unless you set one |
| [Aviation Weather Center](https://aviationweather.gov/data/api/) | METAR airport weather and SIGMETs | Public domain |
| [TeleGeography Submarine Cable Map](https://www.submarinecablemap.com) | Submarine cable routes | CC BY-SA 4.0; attribution required. Cached for 14 days |

Check each service's terms before commercial use or heavy automated use.
