#!/bin/sh
# Capture one sample of each live overlay feed for tests/overlay_parsers.cpp:  scripts/overlay_samples.sh <out-dir>
out="${1:?usage: overlay_samples.sh <out-dir>}"; mkdir -p "$out"
get() { curl -s -m 60 --compressed -A "spacemap-samples/1.0" -o "$out/$1" "$2"; }
get metar.json "https://aviationweather.gov/api/data/metar?bbox=40,-80,45,-70&format=json"
get sig.json   "https://aviationweather.gov/api/data/airsigmet?format=json"
get isig.json  "https://aviationweather.gov/api/data/isigmet?format=json"
get nws.json   "https://api.weather.gov/alerts/active?status=actual&severity=Severe,Extreme"
get gdacs.json "https://www.gdacs.org/gdacsapi/api/events/geteventlist/SEARCH?alertlevel=Orange%3BRed&eventlist=TC%3BFL%3BVO%3BDR%3BWF"
get ndbc.txt   "https://www.ndbc.noaa.gov/data/latest_obs/latest_obs.txt"
get fire.json  "https://ssd-api.jpl.nasa.gov/fireball.api?limit=300&req-loc=true"
get cables.json "https://www.submarinecablemap.com/api/v3/cable/cable-geo.json"
