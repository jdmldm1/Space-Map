#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "adsb.hpp"
#include "api_server.hpp"
#include "audio_fx.hpp"
#include "skytonight.hpp"
#include "apisnap.hpp"
#include "catalog.hpp"
#include "decay.hpp"
#include "cities.hpp"
#include "earthhd.hpp"
#include "formatting.hpp"
#include "alerts.hpp"
#include "deepsky.hpp"
#include "dsn.hpp"
#include "eclipses.hpp"
#include "exoplanets.hpp"
#include "galaxy.hpp"
#include "globe_tiles.hpp"
#include "hazards.hpp"
#include "overlays.hpp"
#include "conjunction.hpp"
#include "geofence.hpp"
#include "permalink.hpp"
#include "history.hpp"
#include "icons.hpp"
#include "launches.hpp"
#include "lookup.hpp"
#include "icon_png.hpp"
#include "meta.hpp"
#include "missions.hpp"
#include "models.hpp"
#include "observer.hpp"
#include "orbit.hpp"
#include "paths.hpp"
#include "render.hpp"
#include "sandbox.hpp"
#include "shaders.hpp"
#include "sky_fx.hpp"
#include "solar.hpp"
#include "solar_3d.hpp"
#include "space_fx.hpp"
#include "thread_pool.hpp"
#include "tiles.hpp"
#include "tle_update.hpp"
#include "ui.hpp"
#include "views.hpp"
#include "weather.hpp"
#include "weather_fx.hpp"
#include "world_data.hpp"

static void traceFilter(int level, const char* text, va_list args) {
    char buf[1200];
    vsnprintf(buf, sizeof buf, text, args);
    if (level == LOG_INFO && (std::strstr(buf, "FILEIO") || std::strstr(buf, "TEXTURE:") || std::strstr(buf, "FONT:") || std::strstr(buf, "SHADER:"))) return;
    std::printf("%s\n", buf);
}

int main(int argc, char** argv) {
    std::string shotPrefix, scenario, scenarioPrefix = "scn_", startLink;
    int apiPortArg = -1;
    bool benchMode = false;
    for (int i = 1; i < argc; ++i) {
        if (i + 1 < argc && std::string(argv[i]) == "--shot") shotPrefix = argv[i + 1];
        if (i + 1 < argc && std::string(argv[i]) == "--scenario") scenario = argv[i + 1];
        if (i + 1 < argc && std::string(argv[i]) == "--scenario-prefix") scenarioPrefix = argv[i + 1];
        if (i + 1 < argc && std::string(argv[i]) == "--link") startLink = argv[i + 1];
        if (i + 1 < argc && std::string(argv[i]) == "--api") apiPortArg = std::atoi(argv[i + 1]);
        if (std::string(argv[i]) == "--bench") benchMode = true;
    }

    if (!scenario.empty()) std::setvbuf(stdout, nullptr, _IONBF, 0);
    SetTraceLogCallback(traceFilter);
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
    InitWindow(1280, 720, "Space Map");
    {
        Image icon = LoadImageFromMemory(".png", kIconPng, (int)sizeof(kIconPng));
        if (icon.data) { SetWindowIcon(icon); UnloadImage(icon); }
    }
    SetExitKey(KEY_NULL);
    SetTargetFPS(0);
    Options opts;
    opts.load();
    uiLoadFont();
    IconAtlas icons;
    icons.build();
    bool iconSheet = false, selectedModelShown = false;
    static double profAcc[10] = {};  // per-section draw time (ms), reported by the "perf2" scenario
    auto profAdd = [&](int i, double t0) { profAcc[i] += (GetTime() - t0) * 1000.0; };
    if (!opts.vsync) ClearWindowState(FLAG_VSYNC_HINT);
    Ui ui;

    std::vector<Body> bodies;
    bodies.push_back({ "Earth", 6371.0, 398600.4418, 7.2921159e-5, { 0, 0, 0 }, { 60, 130, 255, 255 } });
    const Body& earth = bodies[0];
    const float earthR = (float)(earth.radiusKm * kSceneUnitsPerKm);

    TleUpdater tleUpdater;
    tleUpdater.start(paths::dataPath("tle/"));

    std::vector<Entity> entities = loadSatelliteCatalog(earth);

    Shader earthSh = LoadShaderFromMemory(VS, FS_EARTH);
    Shader atmoSh = LoadShaderFromMemory(VS, FS_ATMO);
    Shader moonSh = LoadShaderFromMemory(VS, FS_MOON);
    Shader mapSh = LoadShaderFromMemory(VS2D, FS_MERC);
    Shader brightSh = LoadShaderFromMemory(nullptr, FS_BRIGHT), blurSh = LoadShaderFromMemory(nullptr, FS_BLUR), fxSh = LoadShaderFromMemory(nullptr, FS_FX);
    const int brightTexelLoc = GetShaderLocation(brightSh, "texel"), blurDirLoc = GetShaderLocation(blurSh, "dir");
    const int fxBloomALoc = GetShaderLocation(fxSh, "bloomA"), fxBloomBLoc = GetShaderLocation(fxSh, "bloomB"), fxResLoc = GetShaderLocation(fxSh, "res"), fxBloomAmtLoc = GetShaderLocation(fxSh, "bloomAmt");
    const int fxVignetteLoc = GetShaderLocation(fxSh, "vignette"), fxSunPosLoc = GetShaderLocation(fxSh, "sunPos"), fxSunAmtLoc = GetShaderLocation(fxSh, "sunAmt"), fxAaLoc = GetShaderLocation(fxSh, "aa");
    Shader bodySh = LoadShaderFromMemory(nullptr, FS_BODY);
    const int bodyCenterLoc = GetShaderLocation(bodySh, "center"), bodyRadiusLoc = GetShaderLocation(bodySh, "radius"), bodyScaleLoc = GetShaderLocation(bodySh, "scaleF"), bodyScreenHLoc = GetShaderLocation(bodySh, "screenH");
    const int bodyLightLoc = GetShaderLocation(bodySh, "lightDir"), bodyKindLoc = GetShaderLocation(bodySh, "kind"), bodySpinLoc = GetShaderLocation(bodySh, "spin"), bodyTimeLoc = GetShaderLocation(bodySh, "t"), bodyRingLoc = GetShaderLocation(bodySh, "ringOuter");
    Shader mwSh = LoadShaderFromMemory(nullptr, FS_MILKYWAY);
    const int mwFwdLoc = GetShaderLocation(mwSh, "camFwd"), mwRightLoc = GetShaderLocation(mwSh, "camRight"), mwUpLoc = GetShaderLocation(mwSh, "camUp"), mwTanLoc = GetShaderLocation(mwSh, "tanHalf");
    const int mwResLoc = GetShaderLocation(mwSh, "res"), mwCentreLoc = GetShaderLocation(mwSh, "galCentre"), mwPoleLoc = GetShaderLocation(mwSh, "galPole"), mwE90Loc = GetShaderLocation(mwSh, "galE90"), mwAmtLoc = GetShaderLocation(mwSh, "amt");
    RenderTexture2D fxScene{}, fxA{}, fxB{}, fxC{}, fxD{};  // scene, then half-resolution and quarter-resolution glow buffers
    Shader mapNightSh = LoadShaderFromMemory(VS2D, FS_NIGHT_OVERLAY);
    const int mapNightSunLoc = GetShaderLocation(mapNightSh, "sunEcef"), mapNightCenterLoc = GetShaderLocation(mapNightSh, "center"), mapNightSpanLoc = GetShaderLocation(mapNightSh, "span");
    RenderTexture2D miniGlobeTex = LoadRenderTexture(140, 140);
    RenderTexture2D earthCamTex = LoadRenderTexture(320, 200);
    int earthCamMode = 0; // 0 = Nadir EarthCam, 1 = 3D Chase Cam
    Shader skySh = LoadShaderFromMemory(nullptr, FS_SKY);
    const int skyFwdLoc = GetShaderLocation(skySh, "camFwd"), skyRightLoc = GetShaderLocation(skySh, "camRight"), skyUpLoc = GetShaderLocation(skySh, "camUp");
    const int skyTanLoc = GetShaderLocation(skySh, "tanHalf"), skyResLoc = GetShaderLocation(skySh, "res"), skySunLoc = GetShaderLocation(skySh, "sunDir"), skyExpLoc = GetShaderLocation(skySh, "skyExposure");
    Shader trailSh = LoadShaderFromMemory(nullptr, FS_TRAIL_BLEND);
    const int trailPrevLoc = GetShaderLocation(trailSh, "prevTex"), trailDecayLoc = GetShaderLocation(trailSh, "decay");
    RenderTexture2D trailA{}, trailB{};
    Mode lastTrailMode = Mode::Globe;
    sky_fx::TerrainHorizon terrainHorizon;
    weather_fx::WindStreamlines windStreams;
    sandbox::OrbitalSandbox orbSandbox;
    audio_fx::SpatialAudio spatialAudio;
    spatialAudio.setEnabled(opts.audioOn);
    struct CamKeyframe { Mode m; float yaw, pitch, dist; double u, v, w, t; };
    std::vector<CamKeyframe> camKeyframes;
    bool kfPlaying = false;
    float kfTime = 0.0f;
    Shader tileSh = LoadShaderFromMemory(VS2DC, FS_TILE);
    const int tileDarkLoc = GetShaderLocation(tileSh, "dark");
    const int mapSunDirLoc = GetShaderLocation(mapSh, "sunEcef"), mapCenterLoc = GetShaderLocation(mapSh, "center"), mapSpanLoc = GetShaderLocation(mapSh, "span");
    int earthSunDirLoc = GetShaderLocation(earthSh, "sunDir"), earthViewPosLoc = GetShaderLocation(earthSh, "viewPos");
    const int earthSunObjectLoc = GetShaderLocation(earthSh, "sunObj"), earthCloudTimeLoc = GetShaderLocation(earthSh, "cloudT"), earthTmLoc = GetShaderLocation(earthSh, "tm"), earthCloudAmountLoc = GetShaderLocation(earthSh, "cloudAmt"), earthSpecularLoc = GetShaderLocation(earthSh, "specAmt");
    const int earthMoonPosLoc = GetShaderLocation(earthSh, "moonPos"), earthEclipseOnLoc = GetShaderLocation(earthSh, "eclipseOn");
    Shader globeTileSh = LoadShaderFromMemory(VS, FS_GLOBE_TILE);
    const int globeTileSunLoc = GetShaderLocation(globeTileSh, "sunDir"), globeTileAlphaLoc = GetShaderLocation(globeTileSh, "tileAlpha"), globeTileDarkLoc = GetShaderLocation(globeTileSh, "darkMode");
    globe_tiles::GlobeTileRenderer globeTileRenderer;
    int atmosphereSunDirLoc = GetShaderLocation(atmoSh, "sunDir"), atmosphereViewPosLoc = GetShaderLocation(atmoSh, "viewPos"), atmospherePlanetRLoc = GetShaderLocation(atmoSh, "planetR");
    int moonSunDirLoc = GetShaderLocation(moonSh, "sunDir"), moonEarthPosLoc = GetShaderLocation(moonSh, "earthPos"), moonEarthRLoc = GetShaderLocation(moonSh, "earthR");

    Texture2D earthTex = loadEarthTexture();
    GenTextureMipmaps(&earthTex);
    SetTextureFilter(earthTex, TEXTURE_FILTER_TRILINEAR);

    Model earthModel = LoadModelFromMesh(makeSphere(earthR, 96, 192));
    earthModel.materials[0].shader = earthSh;
    SetMaterialTexture(&earthModel.materials[0], MATERIAL_MAP_DIFFUSE, earthTex);
    Texture2D nightTex;
    {
        Image bi = GenImageColor(1, 1, BLACK);
        nightTex = LoadTextureFromImage(bi);
        UnloadImage(bi);
    }
    SetMaterialTexture(&earthModel.materials[0], MATERIAL_MAP_SPECULAR, nightTex);
    {
        const Texture2D reliefTex = loadReliefTexture();
        if (reliefTex.id) SetMaterialTexture(&earthModel.materials[0], MATERIAL_MAP_NORMAL, reliefTex);
        const float reliefOn = reliefTex.id ? 1.0f : 0.0f;
        SetShaderValue(earthSh, GetShaderLocation(earthSh, "reliefAmt"), &reliefOn, SHADER_UNIFORM_FLOAT);
    }
    const int earthNightLightsLoc = GetShaderLocation(earthSh, "nightAmt");
    const int mapNightLightsLoc = GetShaderLocation(mapSh, "nightAmt"), mapNightTextureLoc = GetShaderLocation(mapSh, "texture1");
    bool hdDay = false, hdNight = false;
    EarthImagery imagery;
    imagery.start(paths::dataDirectory());

    const ConstellationFigures constellationFigures = buildConstellationFigures();
    const std::vector<ConstellationSegment>& consSegs = constellationFigures.segments;
    const std::vector<ConstellationLabel>& consLabels = constellationFigures.labels;
    Model atmoModel = LoadModelFromMesh(makeSphere(earthR * 1.035f, 64, 128));
    atmoModel.materials[0].shader = atmoSh;
    // Aurora shells: two thin additive spheres sampling a 1-degree texture built from the OVATION forecast
    Shader auroraSh = LoadShaderFromMemory(VS, FS_AURORA);
    const int auroraSunLoc = GetShaderLocation(auroraSh, "sunDir"), auroraViewLoc = GetShaderLocation(auroraSh, "viewPos"), auroraTimeLoc = GetShaderLocation(auroraSh, "t"), auroraLayerLoc = GetShaderLocation(auroraSh, "layer");
    std::vector<unsigned char> auroraPix(360 * 181, 0);
    Texture2D auroraTex = LoadTextureFromImage(Image{ auroraPix.data(), 360, 181, 1, PIXELFORMAT_UNCOMPRESSED_GRAYSCALE });
    SetTextureFilter(auroraTex, TEXTURE_FILTER_BILINEAR); SetTextureWrap(auroraTex, TEXTURE_WRAP_REPEAT);
    Model auroraLow = LoadModelFromMesh(makeSphere(earthR * 1.010f, 48, 96)), auroraHigh = LoadModelFromMesh(makeSphere(earthR * 1.030f, 48, 96));
    for (Model* m : { &auroraLow, &auroraHigh }) { m->materials[0].shader = auroraSh; SetMaterialTexture(&m->materials[0], MATERIAL_MAP_DIFFUSE, auroraTex); }
    Shader cirrusSh = LoadShaderFromMemory(VS, FS_CIRRUS);
    const int cirrusSunLoc = GetShaderLocation(cirrusSh, "sunDir"), cirrusViewLoc = GetShaderLocation(cirrusSh, "viewPos"), cirrusTimeLoc = GetShaderLocation(cirrusSh, "cloudT");
    const int cirrusMoonPosLoc = GetShaderLocation(cirrusSh, "moonPos"), cirrusEclipseOnLoc = GetShaderLocation(cirrusSh, "eclipseOn");
    Model cirrusModel = LoadModelFromMesh(makeSphere(earthR * 1.013f, 64, 128));
    cirrusModel.materials[0].shader = cirrusSh;
    Model moonModel = LoadModelFromMesh(makeSphere(1.7374f, 32, 64));
    moonModel.materials[0].shader = moonSh;

    const std::vector<StarRec> catalog = loadStars(paths::assetPath("assets/stars.csv"));
    TraceLog(LOG_INFO, "Star catalogue: %zu stars", catalog.size());
    const std::vector<City> cities = loadCities(paths::assetPath("assets/cities.csv"));
    const StarSky starSky = buildStarSky(catalog);
    const std::vector<SkyStar>& sky = starSky.stars;
    const std::vector<std::pair<Vector3, Color>>& band = starSky.milkyWayBand;
    const GalaxyScene galaxyScene = buildGalaxyScene(catalog);
    const std::vector<GalPoint>& galaxy = galaxyScene.points;
    const std::vector<Vector3>& catPos = galaxyScene.starPositions;
    const std::vector<Color>& catCol = galaxyScene.starColors;
    const std::vector<unsigned char>& catSz = galaxyScene.starSizes;
    const std::vector<GalObj>& gal = galaxyScene.objects;
    const Vector3 sunGal = galaxyScene.sunPosition;
    const int galSunIdx = galaxyScene.sunIndex, galGcIdx = galaxyScene.centreIndex;
    const std::vector<Rock> rocks = buildSmallBodyField();
    const SmallBody halleyBody = halley();
    const std::vector<DeepSkyObject> deepSky = loadDeepSky();

    std::vector<Mission> missions = loadMissions();
    const PlanetTracks planetTracks = loadPlanetTracks();
    std::vector<int> helioMissions, earthMissions, missionBody(missions.size(), -1);
    for (size_t i = 0; i < missions.size(); ++i) {
        if (missions[i].frame == MFrame::Sun) { missionBody[i] = NPLANETS + 2 + (int)helioMissions.size(); helioMissions.push_back((int)i); }
        else earthMissions.push_back((int)i);
    }
    const int BODY_HALLEY = NPLANETS, BODY_SUN = NPLANETS + 1, BODY_MISSION0 = NPLANETS + 2;
    std::vector<Vec3d> bodyPos(NPLANETS + 2 + helioMissions.size());

    TileCache tiles(paths::dataPath("tiles"));
    bool tilesStarted = false;
    AdsbFeed adsb(paths::dataPath("adsb_tmp.json"));
    adsb.setReceiver(opts.adsbReceiver);
    adsb.start();
    const std::string appDir = paths::dataDirectory();
    AisFeed ais(appDir, opts.aisNmea);
    ais.start();
    RadarFeed radarFeed(appDir + "radar_tmp.json");
    radarFeed.start();
    WeatherFeed wx(appDir);
    wx.start();
    HazardFeed hazards(appDir);
    DsnFeed dsnFeed(paths::dataPath("dsn_tmp.xml"));
    dsnFeed.start();
    dsnFeed.setEnabled(opts.showDsn);
    std::vector<DsnLink> dsnLinks;
    unsigned dsnVer = ~0u;
    InfoLookup infoLookup(paths::dataPath("info/"));
    std::map<std::string, Texture2D> infoTextures;
    InfoCard routeCard;  // the selected aircraft's route, when it plausibly fits; drawn as a line on the map
    bool routeShown = false, routeForced = false;  // routeForced: only the dev scenarios set it
    hazards.start();
    // Extra overlays (overlays.hpp): switched on from the Overlays panel, remembered in spacemap.cfg.
    ov::OverlayFeed ovFeed(appDir);
    ovFeed.start();
    bool ovOn[ov::COUNT] = {};
    std::shared_ptr<const ov::Data> ovData[ov::COUNT];
    unsigned ovVer[ov::COUNT];
    int ovTileLayer[ov::COUNT], ovTileMax[ov::COUNT];
    for (int i = 0; i < ov::COUNT; ++i) { ovVer[i] = ~0u; ovTileLayer[i] = -1; ovTileMax[i] = 7; }
    bool overlaysOpen = false, alertsOpen = false, approachOpen = false;
    float overlaysX = 8.0f, alertsX = 8.0f, approachX = 8.0f;
    Geofences fences;
    fences.load(paths::dataPath("geofences.txt"));
    bool zonesDirty = true;
    ov::Data zoneData;
    int zoneRadiusIdx = 1;
    double geoNext = 0, webhookWindow = 0;
    int webhookSent = 0;
    std::vector<std::string> alertLog;
    ApiServer api;  // optional read-only JSON on 127.0.0.1 (api_port in spacemap.cfg, or --api <port>)
    struct ApiSnap { std::mutex m; std::string status = "{}", aircraft = "{\"count\":0,\"aircraft\":[]}", vessels = "{\"count\":0,\"vessels\":[]}", selected = "{\"selected\":null}", alerts = "{\"alerts\":[]}"; };
    auto apiSnap = std::make_shared<ApiSnap>();
    double apiNext = 0;
    {
        const int want = apiPortArg >= 0 ? apiPortArg : opts.apiPort;
        if (want > 0) {
            auto snap = apiSnap;
            const int got = api.start(want, [snap](const std::string& path) {
                ApiResponse r;
                std::lock_guard<std::mutex> lk(snap->m);
                if (path == "/api/status" || path == "/api/status/") r.body = snap->status;
                else if (path == "/api/aircraft") r.body = snap->aircraft;
                else if (path == "/api/vessels") r.body = snap->vessels;
                else if (path == "/api/selected") r.body = snap->selected;
                else if (path == "/api/alerts") r.body = snap->alerts;
                else { r.status = 404; r.body = "{\"error\":\"unknown path\",\"paths\":[\"/api/status\",\"/api/aircraft\",\"/api/vessels\",\"/api/selected\",\"/api/alerts\"]}"; }
                return r;
            });
            if (got > 0) TraceLog(LOG_INFO, "API: http://127.0.0.1:%d/api/status", got); else TraceLog(LOG_WARNING, "API: could not listen on port %d", want);
        }
    }
    // Close-approach screening runs on a worker thread; the state is shared so the thread can outlive a closed popup.
    struct ApState { std::mutex m; std::vector<Approach> results; std::vector<std::string> names; std::string target; std::atomic<bool> busy{ false }, cancel{ false }; std::atomic<int> pct{ 0 }; double from = 0; };
    auto ap = std::make_shared<ApState>();
    std::function<void(const Link&)> applyLink;
    std::function<std::string()> makeLink;
    std::function<void()> startApproach, saveFences;  // assigned with the popups below; the dev scenarios above them call these
    auto rebuildZones = [&]() {  // geofence circles as polylines, in the same form the overlays use
        zoneData = ov::Data();
        for (const Zone& z : fences.zones) {
            std::vector<std::pair<double, double>> ring;
            const double d = z.radiusKm / 6371.0, la = z.lat * DEG, lo = z.lon * DEG;
            for (int k = 0; k <= 64; ++k) {
                const double b = k * 2.0 * PI_D / 64.0;
                const double la2 = std::asin(std::sin(la) * std::cos(d) + std::cos(la) * std::sin(d) * std::cos(b));
                const double lo2 = lo + std::atan2(std::sin(b) * std::sin(d) * std::cos(la), std::cos(d) - std::sin(la) * std::sin(la2));
                double deg = lo2 / DEG; deg = std::fmod(std::fmod(deg + 180.0, 360.0) + 360.0, 360.0) - 180.0;
                ring.emplace_back(la2 / DEG, deg);
            }
            ov::addLine(zoneData, ring, 0, false, std::string("Geofence: ") + z.name + "  ·  " + std::to_string((int)z.radiusKm) + " km");
        }
        zonesDirty = false;
    };
    LaunchFeed launchFeed(appDir + "launch_tmp.json");
    launchFeed.start();
    bool quakesOn = false, eventsOn = false, auroraOn = false, launchesOn = false, decayOn = false, skyOn = false;
    sky::Tonight skyCache; double skyCacheAt = -1e18; double skyCacheLat = 999, skyCacheLon = 999;
    std::vector<Quake> quakeList;
    std::vector<NaturalEvent> eventList;
    std::vector<AuroraPoint> auroraList;
    std::vector<Launch> launchList;
    SpaceWeather spaceWx;
    unsigned hazardVer = ~0u, launchVer = ~0u;
    std::string hazardTip;
    std::vector<Vessel> ships;
    unsigned shipVer = 0;
    std::vector<Vector2> shipScreen;
    std::vector<std::pair<double, double>> shipLatLon;
    int selectedShip = 0, hoveredShip = -1;
    bool shipsOn = false, wxProbe = false;
    std::vector<RadarFrame> radarFrames;
    std::vector<int> radarLayers;
    unsigned radarVer = 0;
    int radarIdx = 0, radarShown = 0;
    bool radarPlay = true;
    double radarNext = 0;
    const int osmLayer = tiles.addLayer("osm", "https://tile.openstreetmap.org/{z}/{x}/{y}.png", ".png");
    int modisLayer = -1, irLayer = -1;
    std::string irKey;
    double layerCheck = -1000;
    auto setOverlay = [&](ov::Id id, bool on) {
        ovOn[id] = on; ovFeed.setEnabled(id, on); layerCheck = -1000;
        std::string list;
        for (int i = 0; i < ov::COUNT; ++i) if (ovOn[i]) list += (list.empty() ? "" : ",") + std::string(ov::defs()[i].key);
        opts.overlays = list; opts.save();
    };
    for (int i = 0; i < ov::COUNT; ++i) {  // restore what was on last time
        const std::string key = std::string(",") + ov::defs()[i].key + ",", all = "," + opts.overlays + ",";
        if (all.find(key) != std::string::npos) { ovOn[i] = true; ovFeed.setEnabled((ov::Id)i, true); }
    }
    bool settingsOpen = false, helpOpen = false, layersOpen = false, presetsOpen = false;
    bool tourActive = false;
    double tourTimer = 0.0;
    int tourIndex = 0;
    std::string pendingShot;
    auto toggleShips = [&]() { shipsOn = !shipsOn; ais.setEnabled(shipsOn); };
    std::function<void(bool)> setTactical;  // assigned with the tactical view helpers, before the map scene
    auto toggleRadar = [&]() { opts.radarOn = !opts.radarOn; radarFeed.setEnabled(opts.radarOn); };
    std::vector<Aircraft> aircraftList;
    unsigned acVer = 0;
    std::vector<Vector2> aircraftScreen;
    std::vector<std::pair<double, double>> aircraftLatLon;
    std::string selectedAc;
    int hoveredAc = -1;

    float yaw = 0.8f, pitch = 0.45f, yawV = 0.0f, pitchV = 0.0f;
    float dist = 22.0f, distGoal = 22.0f;
    Vector3 camTarget{ 0, 0, 0 }, lastGoal{ 0, 0, 0 };
    float followBlend = 0.0f;
    bool follow = false;
    Cam solarCam, galCam;
    PointCanvas canvas;
    solarCam.dist = solarCam.goal = 11.0; solarCam.pitch = 0.55f;
    galCam.dist = galCam.goal = 32000.0; galCam.pitch = 0.95f; galCam.yaw = 0.3f;
    double mapCentreU = 0.5, mapCentreV = 0.42, mapWidthPx = 1280.0;
    bool mapInit = false;
    Mode mode = Mode::Globe;

    double simTime = nowUnix(), timeScale = 1.0;
    bool paused = false, showLabels = true, showOrbits = false, showConstellation = true, showTrack = true;
    int selected = -1, hovered = -1, selBody = -1, hovBody = -1, selGal = -1, hovGal = -1;
    int selMission = -1, hovMission = -1, missionFilter = 0;
    bool missionsOpen = false, eclipsesOpen = false;
    float eclipsesX = 8.0f;
    std::vector<Eclipse> eclipseList;
    double eclipseFrom = -1e18;
    float missionScroll = 0.0f, missionsX = 8.0f;
    float dragDist = 0.0f;
    bool followBody = false, followGal = false;

    Station station;
    int stationVer = 0;
    const std::string stationFile = paths::dataPath("spacemap_station.txt");
    {
        std::ifstream f(stationFile);
        double la, lo;
        if (f >> la >> lo) { station = { true, la, lo }; stationVer = 1; }
    }
    auto setStation = [&](double lat, double lon) {
        station = { true, lat, lon }; ++stationVer;
        std::ofstream f(stationFile);
        f << lat << " " << lon << "\n";
    };
    std::vector<Pass> passes;
    int passSel = -2, passVer = -1;
    double passT = 0;
    const unsigned nThreads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    ThreadPool workerPool(nThreads);

    bool searching = false;
    std::string query;
    std::vector<int> matches;
    int matchSel = 0;
    auto candCount = [&]() -> size_t { return mode == Mode::Solar ? (size_t)BODY_MISSION0 + helioMissions.size() : mode == Mode::Galaxy ? gal.size() : entities.size(); };
    auto candName = [&](size_t i) -> std::string {
        if (mode == Mode::Solar && i >= (size_t)BODY_MISSION0) return missions[helioMissions[i - BODY_MISSION0]].name;
        if (mode == Mode::Solar) return i < (size_t)NPLANETS ? PLANETS[i].name : i == (size_t)BODY_HALLEY ? "Halley" : "Sun";
        if (mode == Mode::Galaxy) return gal[i].name;
        return entities[i].name;
    };
    auto candColor = [&](size_t i) -> Color {
        if (mode == Mode::Solar && i >= (size_t)BODY_MISSION0) return missions[helioMissions[i - BODY_MISSION0]].color;
        if (mode == Mode::Solar) return i < (size_t)NPLANETS ? Color{ PLANETS[i].r, PLANETS[i].g, PLANETS[i].b, 255 } : Color{ 255, 230, 150, 255 };
        if (mode == Mode::Galaxy) return gal[i].col;
        return entities[i].color;
    };
    auto recompute = [&]() {
        matches.clear(); matchSel = 0;
        const std::string q = lowerStr(query);
        if (q.empty()) return;
        std::vector<int> prefix, other;
        const size_t n = candCount();
        for (size_t i = 0; i < n; ++i) {
            const std::string nm = lowerStr(candName(i));
            size_t pos = nm.find(q);
            if (pos == std::string::npos && mode != Mode::Solar && mode != Mode::Galaxy && entities[i].norad) pos = std::to_string(entities[i].norad).find(q);
            if (pos == 0) prefix.push_back((int)i); else if (pos != std::string::npos) other.push_back((int)i);
        }
        matches = prefix;
        matches.insert(matches.end(), other.begin(), other.end());
    };
    double daysSinceJ2000 = 0.0, earthRotationAngle = 0.0, steadyNow = 0.0;
    auto mercatorWorldY = [](double latDeg) { const double s = std::sin(std::min(std::max(latDeg, -85.0511), 85.0511) * DEG); return 0.5 - std::log((1.0 + s) / (1.0 - s)) / (4.0 * PI_D); };
    auto greatCircleKm = [](double lat1, double lon1, double lat2, double lon2, double R = 6371.0) -> double {
        const double p1 = lat1 * DEG, p2 = lat2 * DEG;
        const double dp = (lat2 - lat1) * DEG, dl = (lon2 - lon1) * DEG;
        const double a = std::sin(dp * 0.5) * std::sin(dp * 0.5) + std::cos(p1) * std::cos(p2) * std::sin(dl * 0.5) * std::sin(dl * 0.5);
        return 2.0 * R * std::asin(std::min(1.0, std::sqrt(std::max(0.0, a))));
    };
    auto fmtCountdown = [](double seconds) -> std::string {
        if (seconds < 0) return "now";
        int s = (int)seconds;
        int h = s / 3600, m = (s % 3600) / 60, sec = s % 60;
        if (h > 0) return TextFormat("%dh %02dm", h, m);
        if (m > 0) return TextFormat("%dm %02ds", m, sec);
        return TextFormat("%ds", sec);
    };
    float skyAz = (float)PI, skyEl = 0.6f, skyFov = 110.0f;
    bool skyInit = false;
    auto setMode = [&](Mode m) {
        if (m == mode) return;
        Mode prev = mode;
        mode = m; follow = false; followBody = false; followGal = false; searching = false;
        yawV = pitchV = 0; solarCam.yawV = solarCam.pitchV = galCam.yawV = galCam.pitchV = 0;
        if (m == Mode::Map) {
            const double continentZoomWidth = (double)GetScreenWidth() * 4.5;
            if (!mapInit) {
                mapInit = true;
                if (station.set) {
                    mapCentreU = (station.lon + 180.0) / 360.0;
                    mapCentreV = mercatorWorldY(station.lat);
                }
                mapWidthPx = continentZoomWidth;
            } else if (mapWidthPx < (double)GetScreenWidth() * 2.5) {
                mapWidthPx = continentZoomWidth;
            }
            if (prev == Mode::Globe && !station.set) {
                const Vector3 dir{ std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw) };
                const double lat = std::asin(dir.y) / DEG;
                double lon = (std::atan2(-dir.z, dir.x) - earthRotationAngle) / DEG;
                lon = std::fmod(std::fmod(lon + 180.0, 360.0) + 360.0, 360.0) - 180.0;
                mapCentreU = (lon + 180.0) / 360.0;
                mapCentreV = mercatorWorldY(lat);
            }
        }
        if (m == Mode::Sky && !skyInit) { skyInit = true; skyAz = (float)PI; skyEl = 0.6f; skyFov = 110.0f; }
    };
    setMode(Mode::Map);
    auto focus = [&](int idx) {
        if (mode == Mode::Solar) {
            selBody = idx; followBody = true;
            if (idx >= BODY_MISSION0) {
                const Vec3d mp = bodyPos[idx];
                solarCam.goal = std::clamp(std::sqrt(mp.x * mp.x + mp.y * mp.y + mp.z * mp.z) * 0.25, 0.02, 40.0);
            } else
            solarCam.goal = idx == BODY_SUN ? 0.08 : idx == BODY_HALLEY ? 0.5 : std::max(0.01, PLANETS[idx].radiusKm / AU_KM * 40.0);
        } else if (mode == Mode::Galaxy) {
            selGal = idx; followGal = true; galCam.tgoal = gal[idx].pos;
            galCam.goal = gal[idx].kind == 2 ? gal[idx].sizePc * 4.0 : idx == galSunIdx ? 40.0 : idx == galGcIdx ? 6000.0 : 12.0;
        } else { selected = idx; follow = true; distGoal = 0.6f; yawV = pitchV = 0; }
    };

    std::vector<Vector2> screenPositions(entities.size());
    std::vector<char> vis(entities.size());
    std::vector<char> skyLit(entities.size(), 1);
    struct SkyPass { int ent; Pass ps; };
    std::vector<SkyPass> skyPasses;
    int skyPassVer = -1;
    double skyPassT = 0;
    bool skyVisOnly = false;
    std::vector<int> notable;
    for (size_t i = 0; i < entities.size(); ++i) if (entities[i].labeled && entities[i].name.find("ZVEZDA") == std::string::npos) notable.push_back((int)i);

    // ---- Favourites, pass alerts and live catalogue refresh ------------------------------------------------------
    const double kPassHours[3] = { 24.0, 72.0, 168.0 }, kMinElDeg[4] = { 0.0, 10.0, 20.0, 30.0 }, kLeadMinutes[3] = { 5.0, 10.0, 30.0 };
    const char* kPassHoursName[3] = { "24 hours", "3 days", "7 days" };
    const std::string favFile = paths::dataPath("spacemap_favs.txt");
    std::set<int> favourites;
    { std::ifstream f(favFile); int id; while (f >> id) favourites.insert(id); }
    std::vector<char> origLabeled;
    double newestEpoch = 0;
    int passCfg = -1, skyPassCfg = -1;
    double lastPropT = -1e18;                  // sim time of the last full satellite propagation
    std::vector<double> satEciLon, satMercY;   // cached per satellite at propagation time (used by the map projection)
    struct WatchPass { int ent; Pass ps; };
    std::vector<WatchPass> watchPasses;
    double watchAt = -1e9;
    int watchVer = -1;
    std::set<std::string> notifiedPasses;
    struct Banner { std::string text; double until; Color accent; };
    std::vector<Banner> banners;
    auto pushBanner = [&](const std::string& text, Color accent) {
        banners.push_back({ text, steadySeconds() + 14.0, accent });
        if (banners.size() > 4) banners.erase(banners.begin());
    };
    // Favourites are always labelled and feed the pass planner and alerts.
    auto applyFavourites = [&]() {
        for (size_t i = 0; i < entities.size(); ++i) {
            Entity& e = entities[i];
            e.labeled = origLabeled[i] || favourites.count(e.norad) > 0;
            if (e.kind == Kind::Satellite) e.dot = !e.labeled;
        }
        notable.clear();
        for (size_t i = 0; i < entities.size(); ++i) if (entities[i].labeled && entities[i].name.find("ZVEZDA") == std::string::npos) notable.push_back((int)i);
    };
    // Rebuilds everything that is sized per satellite after the catalogue changes.
    auto adoptCatalog = [&]() {
        origLabeled.assign(entities.size(), 0);
        newestEpoch = 0;
        for (size_t i = 0; i < entities.size(); ++i) { origLabeled[i] = entities[i].labeled; newestEpoch = std::max(newestEpoch, entities[i].orbit.epoch); }
        screenPositions.assign(entities.size(), Vector2{});
        satEciLon.assign(entities.size(), 0.0); satMercY.assign(entities.size(), 0.0); lastPropT = -1e18;
        vis.assign(entities.size(), 0);
        skyLit.assign(entities.size(), 1);
        applyFavourites();
    };
    adoptCatalog();
    auto reloadCatalog = [&]() {
        const int selNorad = selected >= 0 && selected < (int)entities.size() ? entities[selected].norad : 0;
        std::vector<Entity> fresh = loadSatelliteCatalog(earth);
        if (fresh.size() < 100) return;
        entities.swap(fresh);
        adoptCatalog();
        selected = -1; hovered = -1;
        if (selNorad) for (size_t i = 0; i < entities.size(); ++i) if (entities[i].norad == selNorad) { selected = (int)i; break; }
        passSel = -2; skyPassVer = -1; watchVer = -1; matches.clear(); matchSel = 0;
        pushBanner("Satellite orbital elements updated", { 90, 200, 255, 255 });
    };
    auto toggleFavourite = [&](int ei) {
        const int id = entities[ei].norad;
        if (!id) return;
        if (!favourites.erase(id)) favourites.insert(id);
        applyFavourites();
        watchVer = -1; skyPassVer = -1;
        std::ofstream f(favFile);
        for (int v : favourites) f << v << "\n";
    };
    // Looks for visible passes of the watched satellites (the labelled ones plus favourites) and warns shortly before each.
    auto updateAlerts = [&]() {
        if (!opts.passAlerts || !station.set || entities.empty()) return;
        const double now = nowUnix(), sNow = steadySeconds();
        if (watchVer != stationVer || sNow - watchAt > 600.0) {
            watchPasses.clear();
            for (int ei : notable) for (const Pass& ps : computePasses(entities[ei], station, now, earth.radiusKm, 24.0, 6, std::max(10.0, kMinElDeg[opts.passMinEl]) * DEG)) if (ps.vis) watchPasses.push_back({ ei, ps });
            watchAt = sNow; watchVer = stationVer;
        }
        for (const WatchPass& w : watchPasses) {
            const std::string key = std::to_string(entities[w.ent].norad) + ":" + std::to_string((long long)(w.ps.peak / 600.0));  // peak time in 10 min buckets, stable across recomputation
            const double ahead = w.ps.aos - now;
            if (notifiedPasses.count(key) || ahead > kLeadMinutes[opts.alertLead] * 60.0 || w.ps.los < now) continue;
            notifiedPasses.insert(key);
            const int minutes = (int)std::ceil(std::max(0.0, ahead) / 60.0);
            const std::string name = entities[w.ent].name;
            const std::string when = ahead > 30.0 ? "rises in " + std::to_string(minutes) + " min" : "is rising now";
            const std::string text = name + " " + when + ": max " + std::to_string((int)(w.ps.maxEl / DEG)) + " deg, " + compassPoint(w.ps.aosAz) + " to " + compassPoint(w.ps.losAz) + ", visible";
            pushBanner(text, { 120, 255, 160, 255 });
            if (opts.osNotify) osNotify("Satellite pass: " + name, text);
        }
    };
    // Writes the next week of passes for the watched satellites to a calendar file.
    auto exportPassCalendar = [&]() {
        if (!station.set) { pushBanner("Right-click the globe or map to set your ground station first", { 255, 200, 90, 255 }); return; }
        const double now = nowUnix();
        std::vector<IcsEvent> events;
        for (int ei : notable) {
            const Entity& e = entities[ei];
            for (const Pass& ps : computePasses(e, station, now, earth.radiusKm, 168.0, 40, kMinElDeg[opts.passMinEl] * DEG)) {
                if (skyVisOnly && !ps.vis) continue;
                IcsEvent ev;
                ev.uid = std::to_string(e.norad) + "-" + std::to_string((long long)ps.aos) + "@spacemap";
                ev.summary = e.name + " pass" + (ps.vis ? " (visible)" : "") + ", max " + std::to_string((int)(ps.maxEl / DEG)) + " deg";
                ev.description = std::string("Rises ") + compassPoint(ps.aosAz) + ", peaks " + std::to_string((int)(ps.maxEl / DEG)) + " deg in the " + compassPoint(ps.peakAz) + ", sets " + compassPoint(ps.losAz) +
                                 (ps.vis ? ". Sunlit satellite against a dark sky: visible to the naked eye." : ". Not a naked-eye pass (satellite in shadow or sky too bright).");
                ev.location = std::string(TextFormat("%.4f, %.4f", station.lat, station.lon));
                ev.start = ps.aos; ev.end = ps.los;
                events.push_back(std::move(ev));
            }
        }
        const std::string path = paths::dataPath("spacemap_passes.ics");
        if (writeIcs(path, events, now)) pushBanner(std::string(TextFormat("Saved %zu passes to ", events.size())) + path, { 90, 200, 255, 255 });
        else pushBanner("Could not write " + path, { 255, 110, 90, 255 });
    };

    bool timeOpen = false;
    std::string timeText;
    int frame = 0;
    int scriptStep = 0;
    double scriptT = 0;
    auto orbitOn = [&](const Entity& e) { if (!opts.satCat[e.cat < 6 ? e.cat : 5]) return false; return e.oclass == 0 ? opts.satLEO : e.oclass == 1 ? opts.satMEO : e.oclass == 2 ? opts.satGEO : opts.satHEO; };

    float frameSeconds = 0.0f, screenWidth = 0.0f, screenHeight = 0.0f, wheelDelta = 0.0f, nightAmt = 0.0f, nearP = 0.01f;
    bool satMode = false, dragging = false, pickOk = false, showQuickToggles = false;
    Vec3d sunDirection{}, sunDirectionEarthFixed{};
    Vector3 sunSceneDirection{}, moonScenePosition{}, fwd{ 0, 0, -1 };
    Vector2 mouse{};
    Camera3D cam{};
    Matrix vp = MatrixIdentity();
    Station skyObs;
    Vec3d skyE{ 1, 0, 0 }, skyN{ 0, 1, 0 }, skyU{ 0, 0, 1 }, obsPos{ 0, 0, 0 };
    double sunAltDeg = 0.0, skyK = 1.0, skyP[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
    double fx = 0, fy = 1, fz = 0, rxv = 1, ryv = 0, ux = 0, uy = 0, uz = 1;
    std::vector<Vector2> bodyScr, galScr;
    float bx = 8.0f, rx = 0.0f, layersX = 8.0f, presetsX = 8.0f;
    int readoutBottomY = 0;
    std::string hoverTitle, hoverDetail;
    const Color mutedColor{ 150, 158, 175, 255 }, positiveColor{ 90, 255, 140, 255 }, textColor{ 235, 238, 245, 255 };
    const float toolbarHeight = 34.0f;

    // ---- Aircraft and ship history with replay ---------------------------------------------------------------
    TrackHistory acHist, shipHist;
    const std::string acHistFile = paths::dataPath("history_aircraft.bin"), shipHistFile = paths::dataPath("history_ships.bin");
    acHist.load(acHistFile); shipHist.load(shipHistFile);
    acHist.prune(nowUnix(), 3.0 * 3600.0); shipHist.prune(nowUnix(), 3.0 * 3600.0);
    unsigned histAcVer = 0, histShipVer = 0;
    double histPruneAt = 0, histSaveAt = 0;
    bool replayOn = false, replayPlay = false;
    float replayBackMin = 30.0f;
    auto recordHistory = [&]() {
        const double nowT = nowUnix(), sNow = steadySeconds();
        if (adsb.enabled() && adsb.version() != histAcVer) {
            histAcVer = adsb.version();
            for (const Aircraft& a : adsb.snapshot())
                acHist.add(a.hex, a.call, a.type, 0, { nowT - std::max(0.0, sNow - a.stamp), (float)a.lat, (float)a.lon, a.hasAlt ? (float)a.altFt : -1.0f, (float)a.track, a.ground }, 25.0);
        }
        if (shipsOn && ais.version() != histShipVer) {
            histShipVer = ais.version();
            for (const Vessel& v : ais.snapshot())
                shipHist.add(std::to_string(v.mmsi), v.name, "", v.shipType, { nowT - std::max(0.0, sNow - v.stamp), (float)v.lat, (float)v.lon, -1.0f, (float)v.cog, false }, 60.0);
        }
        if (sNow - histPruneAt > 60.0) { histPruneAt = sNow; acHist.prune(nowT, 3.0 * 3600.0); shipHist.prune(nowT, 3.0 * 3600.0); }
        if (sNow - histSaveAt > 300.0) { histSaveAt = sNow; if (histSaveAt > 1.0 && (acHist.sampleCount() || shipHist.sampleCount())) { acHist.save(acHistFile); shipHist.save(shipHistFile); } }
        if (replayOn && replayPlay) { replayBackMin -= frameSeconds * 2.0f; if (replayBackMin <= 0.0f) { replayBackMin = 0.0f; replayOn = false; replayPlay = false; } }
    };
    auto aircraftAtReplay = [&]() {
        std::vector<Aircraft> out;
        const double t = nowUnix() - replayBackMin * 60.0;
        HistSample st; std::vector<std::pair<float, float>> trail;
        for (const auto& kv : acHist.tracks) {
            if (!TrackHistory::stateAt(kv.second, t, 120.0, st, &trail, 1800.0)) continue;
            Aircraft a;
            a.hex = kv.first; a.call = kv.second.label; a.type = kv.second.type;
            a.lat = st.lat; a.lon = st.lon; a.altFt = std::max(0.0f, st.alt); a.hasAlt = st.alt >= 0; a.ground = st.ground; a.track = st.heading;
            a.stamp = steadyNow; a.trail = trail;
            out.push_back(std::move(a));
        }
        return out;
    };
    auto shipsAtReplay = [&]() {
        std::vector<Vessel> out;
        const double t = nowUnix() - replayBackMin * 60.0;
        HistSample st; std::vector<std::pair<float, float>> trail;
        for (const auto& kv : shipHist.tracks) {
            if (!TrackHistory::stateAt(kv.second, t, 600.0, st, &trail, 3600.0)) continue;
            Vessel v;
            v.mmsi = std::atoi(kv.first.c_str()); v.name = kv.second.label; v.shipType = kv.second.shipType;
            v.lat = st.lat; v.lon = st.lon; v.cog = st.heading; v.sog = 1.0; v.hasPos = true; v.stamp = steadyNow; v.trail = trail;
            out.push_back(std::move(v));
        }
        return out;
    };

    // ---- Spacecraft missions ------------------------------------------------------------------------------------
    auto missionPasses = [&](const Mission& m) {
        const MStatus st = m.status(nowUnix());
        return missionFilter == 0 || (missionFilter == 1 && st == MStatus::Past) || (missionFilter == 2 && st == MStatus::Active) || (missionFilter == 3 && st == MStatus::Planned);
    };
    auto missionEndEff = [&](const Mission& m) { return m.end != 0 ? std::min(m.end, m.tEnd()) : m.tEnd(); };
    // Marker/path visible at the current simulation time (selected missions always show).
    auto missionShown = [&](int mi) -> bool {
        const Mission& m = missions[mi];
        const bool sel = m.frame == MFrame::Sun ? (missionBody[mi] >= 0 && selBody == missionBody[mi]) : selMission == mi;
        if (sel) return true;
        if (m.frame != MFrame::Sun && m.status(nowUnix()) == MStatus::Planned) return false;  // unconfirmed Earth-orbit paths only show when selected
        return opts.showMissions && missionPasses(m) && m.covers(simTime) && simTime <= missionEndEff(m);
    };
    auto currentMission = [&]() -> int {
        if (mode == Mode::Solar && selBody >= BODY_MISSION0) return helioMissions[selBody - BODY_MISSION0];
        if (mode == Mode::Globe && selMission >= 0) return selMission;
        return -1;
    };
    // Position of a geocentric mission in render units. Earth-fixed paths turn with the Earth.
    auto missionScenePos = [&](const Mission& m, double t) -> Vector3 {
        Vec3d p = m.at(t);
        if (m.frame == MFrame::EarthFixed) {
            const double c = std::cos(earthRotationAngle), s = std::sin(earthRotationAngle);
            p = { p.x * c - p.y * s, p.x * s + p.y * c, p.z };
        }
        return toRender(p);
    };
    auto selectMission = [&](int mi, bool jump) {
        const Mission& m = missions[mi];
        if (jump && !m.covers(simTime)) simTime = m.tStart() + 0.5 * (m.tEnd() - m.tStart());
        if (m.frame == MFrame::Sun) {
            if (mode != Mode::Solar) setMode(Mode::Solar);
            selBody = missionBody[mi]; followBody = true;
            const Vec3d p = m.at(simTime);
            solarCam.goal = std::clamp(std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z) * 0.25, 0.02, 40.0);
        } else {
            if (mode != Mode::Globe) setMode(Mode::Globe);
            selMission = mi; selected = -1; follow = false;
            double far = 0.0;
            for (const auto& smp : m.s) far = std::max(far, std::sqrt(smp[0] * smp[0] + smp[1] * smp[1] + smp[2] * smp[2]));
            distGoal = m.frame == MFrame::EarthFixed ? 22.0f : (float)std::clamp(far * kSceneUnitsPerKm * 2.4, 12.0, 1150.0);
        }
    };
    auto replayMission = [&](int mi) {
        const Mission& m = missions[mi];
        simTime = std::max(m.launch, m.tStart());
        timeScale = std::clamp((missionEndEff(m) - simTime) / 45.0, 1.0, 1.6e8);
        paused = false;
    };

    auto applyOrbitDrag = [&](float& y, float& p, float& yv, float& pv) {
        if (dragging) {
            const Vector2 d = GetMouseDelta();
            y -= d.x * 0.005f;
            p = Clamp(p + d.y * 0.005f, -1.5f, 1.5f);
            if (frameSeconds > 0.0f) { yv = Lerp(yv, -d.x * 0.005f / frameSeconds, 0.5f); pv = Lerp(pv, d.y * 0.005f / frameSeconds, 0.5f); }
        } else {
            y += yv * frameSeconds;
            p = Clamp(p + pv * frameSeconds, -1.5f, 1.5f);
            const float k = std::exp(-3.5f * frameSeconds);
            yv *= k; pv *= k;
        }
    };

    auto projectToScreen = [&](Vector3 p, float* wOut = nullptr) -> Vector2 {
        const float x = vp.m0 * p.x + vp.m4 * p.y + vp.m8 * p.z + vp.m12;
        const float y = vp.m1 * p.x + vp.m5 * p.y + vp.m9 * p.z + vp.m13;
        const float w = vp.m3 * p.x + vp.m7 * p.y + vp.m11 * p.z + vp.m15;
        if (wOut) *wOut = w;
        return { (x / w + 1.0f) * 0.5f * screenWidth, (-y / w + 1.0f) * 0.5f * screenHeight };
    };

    auto applyCamera = [&](Vector3 position, Vector3 target, double nearP, double farP) {
        cam.position = position; cam.target = target; cam.up = { 0, 1, 0 }; cam.fovy = 45.0f; cam.projection = CAMERA_PERSPECTIVE;
        vp = MatrixMultiply(MatrixLookAt(position, target, cam.up), MatrixPerspective((double)cam.fovy * DEG, (double)screenWidth / screenHeight, nearP, farP));
    };

    auto projectSkyDirection = [&](double e, double n, double u, Vector2& out) -> bool {
        const double z = e * fx + n * fy + u * fz;
        if (z <= -0.96) return false;
        const double x = e * rxv + n * ryv, y = e * ux + n * uy + u * uz;
        out = { (float)(screenWidth * 0.5 + 2.0 * x / (1.0 + z) * skyK), (float)(screenHeight * 0.5 - 2.0 * y / (1.0 + z) * skyK) };
        return true;
    };

    auto precessToDate = [&](const Vec3d& v) { return Vec3d{ skyP[0][0] * v.x + skyP[0][1] * v.y + skyP[0][2] * v.z, skyP[1][0] * v.x + skyP[1][1] * v.y + skyP[1][2] * v.z, skyP[2][0] * v.x + skyP[2][1] * v.y + skyP[2][2] * v.z }; };

    auto toHorizontalFrame = [&](const Vec3d& v, double& e, double& n, double& u) {
        e = v.x * skyE.x + v.y * skyE.y + v.z * skyE.z; n = v.x * skyN.x + v.y * skyN.y + v.z * skyN.z; u = v.x * skyU.x + v.y * skyU.y + v.z * skyU.z;
    };

    auto latLonToScreen = [&](double latDeg, double lonDeg) -> Vector2 {
        double du2 = (lonDeg + 180.0) / 360.0 - mapCentreU; du2 -= std::floor(du2 + 0.5);
        return { (float)(screenWidth * 0.5 + du2 * mapWidthPx), (float)(screenHeight * 0.5 + (mercatorWorldY(latDeg) - mapCentreV) * mapWidthPx) };
    };

    auto screenToLatLon = [&](double px, double py, double& lat, double& lon) {
        const double u = mapCentreU + (px - screenWidth * 0.5) / mapWidthPx, v = mapCentreV + (py - screenHeight * 0.5) / mapWidthPx;
        lon = (u - std::floor(u)) * 360.0 - 180.0;
        lat = std::atan(std::sinh(PI_D * (1.0 - 2.0 * v))) / DEG;
    };

    struct MeteorShower {
        const char* name;
        const char* peak;
        double raHours;
        double decDeg;
    };
    static const MeteorShower kShowers[] = {
        { "Perseids", "Peak Aug 12-13", 3.067, 58.0 },
        { "Geminids", "Peak Dec 13-14", 7.467, 33.0 },
        { "Quadrantids", "Peak Jan 3-4", 15.300, 49.0 },
        { "Leonids", "Peak Nov 17-18", 10.133, 22.0 },
        { "Lyrids", "Peak Apr 22-23", 18.067, 34.0 },
        { "Orionids", "Peak Oct 21-22", 6.333, 16.0 },
    };
    const int kNumShowers = (int)(sizeof(kShowers) / sizeof(kShowers[0]));

    struct Highlight {
        const char* name;
        const char* desc;
        int targetType;
        const char* searchName;
        int bodyIndex;
        int satFilter;
        float dist;
    };
    static const Highlight kHighlights[] = {
        { "ISS (Space Station)", "Crewed laboratory in low Earth orbit", 0, "ISS (ZARYA)", -1, 1, 0.6f },
        { "Tiangong Space Station", "China's orbital space station", 0, "TIANHE", -1, 1, 0.6f },
        { "Hubble Space Telescope", "Legendary optical observatory (HST)", 0, "HST", -1, 0, 0.6f },
        { "Starlink Constellation", "SpaceX global broadband constellation", 1, "", -1, 2, 18.0f },
        { "GPS Navigation Shell", "Medium Earth orbit positioning shell", 1, "", -1, 3, 38.0f },
        { "Geostationary Ring", "Equatorial 24h orbit belt at 35,786 km", 1, "", -1, 6, 52.0f },
        { "Local Ground Station", "Observation sky dome from home coordinates", 2, "", -1, 0, 0.0f },
        { "Mars & Polar Cap", "The Red Planet and terrestrial orbits", 3, "", 3, 0, 0.05f },
        { "Jupiter & Trojans", "Gas giant with cloud bands and Trojans", 3, "", 4, 0, 0.12f },
        { "Saturn & Rings", "The ringed planet in the outer solar system", 3, "", 5, 0, 0.15f },
        { "M31 Andromeda Galaxy", "Nearest major spiral galaxy to Milky Way", 5, "M31", -1, 0, 0.0f },
        { "M42 Orion Nebula", "Stellar nursery in the sword of Orion", 5, "M42", -1, 0, 0.0f },
        { "M45 Pleiades (Seven Sisters)", "Naked-eye open cluster in Taurus", 5, "M45", -1, 0, 0.0f },
        { "Sagittarius A* (Milky Way)", "Supermassive black hole at galactic center", 4, "", -1, 0, 3000.0f },
        { "Sun's Neighbourhood", "Local solar vicinity in the Orion Arm", 4, "", -1, 0, 35.0f },
    };
    const int kNumHighlights = (int)(sizeof(kHighlights) / sizeof(kHighlights[0]));

    auto applyHighlight = [&](int idx) {
        if (idx < 0 || idx >= kNumHighlights) return;
        const auto& h = kHighlights[idx];
        if (h.targetType == 0) {
            setMode(Mode::Globe);
            opts.satCategory = h.satFilter;
            for (size_t i = 0; i < entities.size(); ++i) {
                if (entities[i].name.find(h.searchName) != std::string::npos || (std::string(h.searchName) == "HST" && entities[i].name == "HST")) {
                    focus((int)i);
                    break;
                }
            }
        } else if (h.targetType == 1) {
            setMode(Mode::Globe);
            selected = -1; follow = false;
            opts.satCategory = h.satFilter;
            if (h.satFilter == 2) showConstellation = true;
            distGoal = h.dist;
        } else if (h.targetType == 2) {
            setMode(Mode::Sky);
        } else if (h.targetType == 3) {
            setMode(Mode::Solar);
            selBody = h.bodyIndex; followBody = true;
            solarCam.goal = h.dist;
        } else if (h.targetType == 4) {
            setMode(Mode::Galaxy);
            if (idx == 13) {
                selGal = galGcIdx; followGal = true; galCam.goal = h.dist;
            } else {
                selGal = galSunIdx; followGal = true; galCam.goal = h.dist;
            }
        } else if (h.targetType == 5) {
            setMode(Mode::Sky);
            for (const DeepSkyObject& dso : deepSky) {
                if (dso.name == h.searchName) {
                    double e, n, u;
                    toHorizontalFrame(precessToDate(dso.direction), e, n, u);
                    skyAz = (float)std::atan2(e, n);
                    skyEl = (float)std::asin(std::clamp(u / std::sqrt(e * e + n * n + u * u), -1.0, 1.0));
                    skyFov = 65.0f;
                    break;
                }
            }
        }
    };

    auto passesAircraftFilter = [&](const Aircraft& a) {
        static const double minAlt[] = { 0, 10000, 20000, 30000 };
        if ((opts.milFilter == 1 && a.mil) || (opts.milFilter == 2 && !a.mil)) return false;
        if (a.ground) return opts.acGround;
        return !(a.hasAlt && a.altFt < minAlt[opts.acMinAlt]);
    };

    auto passesShipFilter = [&](const Vessel& v) {
        const int c = ais::category(v.shipType);
        const bool mil = ais::isMilitaryVessel(v);
        if (opts.milFilter == 2) return mil && !(opts.shipMoving && v.sog < 0.5);  // military-only ignores the category toggles
        if (opts.milFilter == 1 && mil) return false;
        const bool catOn = c == 0 ? opts.shipCargo : c == 1 ? opts.shipTanker : c == 2 ? opts.shipPass : c == 3 ? opts.shipFish : opts.shipOther;
        return catOn && !(opts.shipMoving && v.sog < 0.5);
    };

    auto solarRelativePosition = [&](const Vec3d& p) { return Vector3Subtract(Vector3{ (float)p.x, (float)p.z, (float)-p.y }, solarCam.target); };

    // Galactic axes in the scene's coordinates: the centre (RA 266.405, Dec -28.936), the north pole (RA 192.859, Dec 27.128) and the l = 90 direction.
    const auto galAxes = []() {
        auto eq = [](double raDeg, double decDeg) { const double ra = raDeg * DEG, dec = decDeg * DEG; return Vec3d{ std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec) }; };
        const Vec3d gc = eq(266.40499, -28.93617), np = eq(192.85948, 27.12825);
        const Vec3d e90{ np.y * gc.z - np.z * gc.y, np.z * gc.x - np.x * gc.z, np.x * gc.y - np.y * gc.x };
        auto scene = [](const Vec3d& v) { return std::array<float, 3>{ (float)v.x, (float)v.z, (float)-v.y }; };
        return std::array<std::array<float, 3>, 3>{ scene(gc), scene(np), scene(e90) };
    }();
    auto drawStarBackdrop = [&](const Vector3& centre) {
        {   // the Milky Way, painted per pixel behind everything else
            const Vector3 right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up)), up = Vector3CrossProduct(right, fwd);
            const float tanY = std::tan(cam.fovy * 0.5f * (float)DEG), tanX = tanY * screenWidth / screenHeight, amt = 0.40f * opts.starBright;
            const bool inTarget = opts.fx > 0 && mode != Mode::Map;
            const float res[2] = { inTarget ? screenWidth : (float)GetRenderWidth(), inTarget ? screenHeight : (float)GetRenderHeight() }, tan2[2] = { tanX, tanY };
            SetShaderValue(mwSh, mwFwdLoc, &fwd, SHADER_UNIFORM_VEC3); SetShaderValue(mwSh, mwRightLoc, &right, SHADER_UNIFORM_VEC3); SetShaderValue(mwSh, mwUpLoc, &up, SHADER_UNIFORM_VEC3);
            SetShaderValue(mwSh, mwTanLoc, tan2, SHADER_UNIFORM_VEC2); SetShaderValue(mwSh, mwResLoc, res, SHADER_UNIFORM_VEC2); SetShaderValue(mwSh, mwAmtLoc, &amt, SHADER_UNIFORM_FLOAT);
            SetShaderValue(mwSh, mwCentreLoc, galAxes[0].data(), SHADER_UNIFORM_VEC3); SetShaderValue(mwSh, mwPoleLoc, galAxes[1].data(), SHADER_UNIFORM_VEC3); SetShaderValue(mwSh, mwE90Loc, galAxes[2].data(), SHADER_UNIFORM_VEC3);
            BeginShaderMode(mwSh);
            DrawRectangle(0, 0, (int)screenWidth, (int)screenHeight, WHITE);
            EndShaderMode();
        }
        if (opts.showConst)
            for (const ConstellationSegment& g : consSegs) {
                const Vector3 a{ (float)g.from.x, (float)g.from.z, (float)-g.from.y }, b{ (float)g.to.x, (float)g.to.z, (float)-g.to.y };
                if (Vector3DotProduct(a, fwd) <= 0.0f || Vector3DotProduct(b, fwd) <= 0.0f) continue;
                DrawLineV(projectToScreen(Vector3Add(centre, Vector3Scale(a, 100.0f))), projectToScreen(Vector3Add(centre, Vector3Scale(b, 100.0f))), Fade({ 95, 140, 225, 255 }, 0.30f));
            }
        for (const auto& s : sky) {
            if (Vector3DotProduct(s.direction, fwd) <= 0.0f) continue;
            const Vector2 p = projectToScreen(Vector3Add(centre, Vector3Scale(s.direction, 100.0f)));
            const Color sc{ (unsigned char)std::min(255, (int)(s.color.r * opts.starBright)), (unsigned char)std::min(255, (int)(s.color.g * opts.starBright)), (unsigned char)std::min(255, (int)(s.color.b * opts.starBright)), 255 };
            if (s.pixelSize == 1) DrawPixelV(p, sc);
            else {
                DrawRectangle((int)p.x - s.pixelSize / 2, (int)p.y - s.pixelSize / 2, s.pixelSize, s.pixelSize, sc);
                DrawCircleGradient((int)p.x, (int)p.y, 5.0f * s.pixelSize, Fade(sc, 0.16f), BLANK);                       // a soft halo on the brighter stars
                if (s.pixelSize >= 3) {                                                                                       // and diffraction spikes on the brightest
                    const float len = 13.0f * opts.starBright;
                    DrawLineV({ p.x - len, p.y }, { p.x + len, p.y }, Fade(sc, 0.28f)); DrawLineV({ p.x, p.y - len }, { p.x, p.y + len }, Fade(sc, 0.28f));
                }
            }
        }
    };

    auto addLeftToolbarButton = [&](const char* label, bool active, const char* tip) -> bool {
        const float w = (float)UiMeasure(label, 13) + 22.0f;
        const bool c = ui.button({ bx, 5, w, 24 }, label, active, tip);
        bx += w + 4.0f;
        return c;
    };

    auto addRightToolbarButton = [&](const char* label, bool active, const char* tip) -> bool {
        const float w = (float)UiMeasure(label, 13) + 22.0f;
        rx -= w;
        const bool c = ui.button({ rx, 5, w, 24 }, label, active, tip);
        rx -= 4.0f;
        return c;
    };

    auto drawPopupSectionTitle = [&](float x, float& y, const char* title) {
        UiText(title, (int)x + 12, (int)y, 11, { 120, 130, 150, 255 });
        DrawLine((int)x + 20 + UiMeasure(title, 11), (int)y + 7, (int)x + 276, (int)y + 7, Fade(WHITE, 0.09f));
        y += 19;
    };

    float viewFade = 0.0f;
    auto faceGlobeTowards = [&](double latitudeDeg, double longitudeDeg) {
        const double lat = latitudeDeg * DEG, inertialLongitude = longitudeDeg * DEG + earthRotationAngle;
        const double x = std::cos(lat) * std::cos(inertialLongitude), y = std::cos(lat) * std::sin(inertialLongitude), z = std::sin(lat);
        pitch = (float)std::asin(z);
        yaw = (float)std::atan2(x, -y);
        yawV = pitchV = 0.0f;
    };
    auto switchGlobeToMap = [&]() {
        const Vector3 direction{ std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw) };
        const double latitude = std::asin(direction.y) / DEG;
        double longitude = (std::atan2(-direction.z, direction.x) - earthRotationAngle) / DEG;
        longitude = std::fmod(std::fmod(longitude + 180.0, 360.0) + 360.0, 360.0) - 180.0;
        const double altitudeKm = std::max(0.05, (double)dist - earthR) * 1000.0;
        const double visibleWidthKm = 2.0 * altitudeKm * std::tan(22.5 * DEG) * screenWidth / screenHeight;
        const double spanDegrees = visibleWidthKm / (111.32 * std::max(0.1, std::cos(latitude * DEG)));
        setMode(Mode::Map);
        mapCentreU = (longitude + 180.0) / 360.0;
        mapCentreV = mercatorWorldY(latitude);
        mapWidthPx = std::min(std::max(screenWidth * 360.0 / std::max(spanDegrees, 0.01), (double)screenWidth), 256.0 * std::pow(2.0, 19));
        viewFade = 0.85f;
    };
    auto switchMapToGlobe = [&]() {
        double latitude, longitude;
        screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, latitude, longitude);
        faceGlobeTowards(latitude, longitude);
        setMode(Mode::Globe);
        dist = earthR + 0.6f;
        distGoal = 14.0f;
        viewFade = 0.85f;
    };

    auto beginFrame = [&]() {
        frameSeconds = std::min(GetFrameTime(), 0.1f);
        ++frame;
        screenWidth = (float)GetScreenWidth(); screenHeight = (float)GetScreenHeight();
        satMode = (mode == Mode::Globe || mode == Mode::Map || mode == Mode::Sky);
        ui.begin();
    };

    auto reportBenchmark = [&]() -> bool {
        if (benchMode) { static int lastSec = -1; const int sec = (int)GetTime(); if (sec != lastSec) { lastSec = sec; std::printf("t=%ds fps=%d frametime=%.1fms hdDay=%d hdNight=%d clouds=%d\n", sec, GetFPS(), GetFrameTime() * 1000.0f, hdDay, hdNight, opts.showClouds); std::fflush(stdout); } if (sec == 22) opts.showClouds = false; if (sec == 26) { opts.showClouds = true; opts.showConst = false; } if (sec == 30) return true; }
        return false;
    };

    auto setEarthTexelSizes = [&]() {
        const float dpx = (float)earthTex.width, npx = (float)std::max(1, nightTex.width <= 1 ? earthTex.width : nightTex.width);
        SetShaderValue(earthSh, GetShaderLocation(earthSh, "dayPx"), &dpx, SHADER_UNIFORM_FLOAT);
        SetShaderValue(earthSh, GetShaderLocation(earthSh, "nightPx"), &npx, SHADER_UNIFORM_FLOAT);
    };
    setEarthTexelSizes();
    auto swapInHighResolutionEarth = [&]() {
        if (imagery.dayReady() && !hdDay) {
            hdDay = true;
            Texture2D t = LoadTexture(imagery.dayPath().c_str());
            if (t.id) {
                GenTextureMipmaps(&t);
                SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
                UnloadTexture(earthTex);
                earthTex = t;
                SetMaterialTexture(&earthModel.materials[0], MATERIAL_MAP_DIFFUSE, earthTex);
                TraceLog(LOG_INFO, "Earth: HD day map %dx%d", t.width, t.height);
                setEarthTexelSizes();
            }
        }
        if (imagery.nightReady() && !hdNight) {
            hdNight = true;
            Texture2D t = LoadTexture(imagery.nightPath().c_str());
            if (t.id) {
                GenTextureMipmaps(&t);
                SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
                UnloadTexture(nightTex);
                nightTex = t;
                SetMaterialTexture(&earthModel.materials[0], MATERIAL_MAP_SPECULAR, nightTex);
                TraceLog(LOG_INFO, "Earth: city-lights map %dx%d", t.width, t.height);
                setEarthTexelSizes();
            }
        }
        nightAmt = (hdNight && opts.showNightLights) ? 1.0f : 0.0f;

    };

    // Developer aid: `--scenario <name>` drives the UI through a feature and saves screenshots, then exits.
    // Helpers used by scenario steps. They live outside runScenario because the steps run after it has returned.
    auto idx = [&](const char* key) { for (size_t i = 0; i < missions.size(); ++i) if (missions[i].key == key) return (int)i; return 0; };
    auto pick = [&](const char* needle, float d) {
        for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.find(needle) != std::string::npos) { selected = (int)i; follow = true; distGoal = dist = d; return; }
    };
    auto faceSun = [&](bool night) {
        const Vector3 sr = Vector3Normalize(toRender(sunDirEci(simTime)));
        if (!night) { yaw = std::atan2(sr.x, sr.z) + 0.35f; pitch = std::asin(sr.y) * 0.5f + 0.12f; }
        else { yaw = std::atan2(sr.x, sr.z) + 3.14159f - 0.3f; pitch = -std::asin(sr.y) * 0.5f + 0.2f; }
        yawV = pitchV = 0;
    };
    // ---- cinematic tours: directed camera moves with captions, the interface hidden and letterbox bars ----------------------
    struct CineStep { double secs; const char* title; const char* sub; std::function<void()> enter; std::function<void(double)> tick; };
    struct CineTour { const char* name; const char* blurb; std::vector<CineStep> steps; };
    std::vector<CineTour> cineTours;
    bool cineOn = false;
    int cineTour = -1, cineStep = 0;
    double cineStepStart = 0, cineStartAt = 0;
    struct CineSave { Mode mode = Mode::Globe; bool paused = false, constellation = true, adsbOn = false, ships = false, missions = true; double timeScale = 1, simTime = 0; int satCategory = 0; } cineSave;
    struct CineMap { double fu = 0, fv = 0, fz = 0, tu = 0, tv = 0, tz = 0; } cm;
    auto mapFly = [&](double lat, double lon, double zoom) {
        cm.fu = mapCentreU; cm.fv = mapCentreV; cm.fz = std::log(std::max(0.5, (double)mapWidthPx / screenWidth));
        cm.tu = (lon + 180.0) / 360.0; cm.tv = mercatorWorldY(lat); cm.tz = std::log(zoom);
    };
    auto mapFlyTick = [&](double u) {
        const double e = std::clamp(u / 0.75, 0.0, 1.0), s = e * e * (3.0 - 2.0 * e);  // smoothstep over the first three quarters of the step
        mapCentreU = cm.fu + (cm.tu - cm.fu) * s; mapCentreV = cm.fv + (cm.tv - cm.fv) * s;
        mapWidthPx = (float)(screenWidth * std::exp(cm.fz + (cm.tz - cm.fz) * s));
    };
    auto buildCineTours = [&]() {
        const char* bodyFact[8] = {
            "The closest planet to the Sun: a year here lasts just 88 days",
            "The hottest planet, around 465 C under a runaway greenhouse",
            "Home: seven tenths of the surface is ocean",
            "Olympus Mons, the tallest known volcano, rises about 22 km",
            "The Great Red Spot is a storm wider than Earth",
            "The rings span some 280,000 km yet are mostly tens of metres thick",
            "Tipped on its side by about 98 degrees, it rolls around the Sun",
            "Winds here top 2,000 km/h, the fastest in the solar system" };
        // 1. Earth from orbit
        CineTour earthTour{ "Earth from orbit", "Day and night, the station, mega-constellations and the geostationary belt", {} };
        earthTour.steps = {
            { 9.0, "Planet Earth", "Every point you see is a real object, placed from live orbital data",
              [&]() { setMode(Mode::Globe); selected = -1; follow = false; paused = false; timeScale = 1.0; faceSun(false); dist = distGoal = 20.0f; },
              [&](double u) { dist = distGoal = (float)(20.0 - 6.0 * u); } },
            { 12.0, "A day in twelve seconds", "The planet turns under the Sun and the city lights wake on the night side",
              [&]() { timeScale = 1800.0; dist = distGoal = 14.0f; },
              [&](double u) { dist = distGoal = (float)(14.0 - 1.5 * u); } },
            { 8.0, "The night side", "Light is the clearest trace of where people live",
              [&]() { timeScale = 1.0; faceSun(true); dist = distGoal = 12.5f; },
              [&](double u) { dist = distGoal = (float)(12.5 - 1.0 * u); } },
            { 11.0, "International Space Station", "About 420 km up, circling the Earth every 92 minutes",
              [&]() { timeScale = 1.0; opts.satCategory = 1; pick("ISS (ZARYA)", 1.4f); },
              [&](double u) { distGoal = (float)(1.4 - 0.8 * u); dist = distGoal; } },
            { 10.0, "Starlink", "Thousands of satellites in low orbit make up the largest constellation ever flown",
              [&]() { selected = -1; follow = false; opts.satCategory = 2; showConstellation = true; timeScale = 60.0; dist = distGoal = 18.0f; },
              [&](double u) { dist = distGoal = (float)(18.0 + 3.0 * u); } },
            { 10.0, "The geostationary belt", "At 35,786 km a satellite takes exactly a day to orbit and hangs over one spot",
              [&]() { opts.satCategory = 6; timeScale = 1.0; pitch = 0.25f; dist = distGoal = 52.0f; },
              [&](double u) { dist = distGoal = (float)(52.0 - 6.0 * u); } },
            { 7.0, "Space Map", "Real orbits, live",
              [&]() { opts.satCategory = cineSave.satCategory; faceSun(false); dist = distGoal = 22.0f; },
              [&](double u) { dist = distGoal = (float)(22.0 + 6.0 * u); } } };
        cineTours.push_back(earthTour);
        // 2. Solar system and beyond
        CineTour solarTour{ "Voyage through the solar system", "The Sun and each planet in turn, then out to the heart of the galaxy", {} };
        auto spin = [&](double) { solarCam.yaw += 0.10f * frameSeconds; };
        solarTour.steps.push_back({ 7.0, "The Sun", "It holds 99.8 percent of all the mass in the solar system",
            [&]() { setMode(Mode::Solar); paused = false; timeScale = 2.0 * 86400.0; selBody = BODY_SUN; focus(BODY_SUN); }, spin });
        const char* names[8] = { "Mercury", "Venus", "Earth", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune" };
        for (int i = 0; i < 8; ++i) solarTour.steps.push_back({ 6.0, names[i], bodyFact[i], [&, i]() { focus(i); }, spin });
        solarTour.steps.push_back({ 10.0, "The whole system", "Planets on real orbits, with time running thirty days a second",
            [&]() { timeScale = 30.0 * 86400.0; focus(BODY_SUN); solarCam.goal = 40.0; }, spin });
        solarTour.steps.push_back({ 8.0, "Our neighbourhood", "The Sun sits in the Orion Arm, some 26,000 light-years from the centre",
            [&]() { setMode(Mode::Galaxy); timeScale = 1.0; selGal = galSunIdx; followGal = true; galCam.goal = 35.0; },
            [&](double) { galCam.yaw += 0.08f * frameSeconds; } });
        solarTour.steps.push_back({ 9.0, "The galactic centre", "Sagittarius A*, a black hole of about four million solar masses",
            [&]() { selGal = galGcIdx; followGal = true; galCam.goal = 3000.0; },
            [&](double) { galCam.yaw += 0.08f * frameSeconds; } });
        cineTours.push_back(solarTour);
        // 3. Live traffic on the map
        CineTour mapTour{ "The living planet", "Ships and aircraft in real time: Dover, New York and Singapore", {} };
        mapTour.steps = {
            { 6.0, "The living planet", "Ships and aircraft, plotted as they move",
              [&]() { setMode(Mode::Map); adsb.setEnabled(true); if (!shipsOn) toggleShips(); mapFly(25.0, 10.0, 1.2); mapFlyTick(1.0); }, nullptr },
            { 10.0, "Dover Strait", "One of the busiest shipping lanes in the world", [&]() { mapFly(51.0, 1.5, 30.0); }, mapFlyTick },
            { 10.0, "New York", "Aircraft stack up over the whole metropolitan area", [&]() { mapFly(40.7, -74.0, 25.0); }, mapFlyTick },
            { 10.0, "Singapore Strait", "A chokepoint for container shipping between two oceans", [&]() { mapFly(1.2, 103.8, 30.0); }, mapFlyTick },
            { 6.0, "Back to the big picture", "", [&]() { mapFly(25.0, 10.0, 1.2); }, mapFlyTick } };
        cineTours.push_back(mapTour);
    };
    auto cineGoto = [&](int i) {
        cineStep = i; cineStepStart = steadySeconds();
        if (cineTours[cineTour].steps[i].enter) cineTours[cineTour].steps[i].enter();
    };
    auto cineStop = [&]() {
        if (!cineOn) return;
        cineOn = false;
        opts.satCategory = cineSave.satCategory; showConstellation = cineSave.constellation; opts.showMissions = cineSave.missions;
        adsb.setEnabled(cineSave.adsbOn); if (shipsOn != cineSave.ships) toggleShips();
        selected = -1; follow = followBody = followGal = false;
        setMode(cineSave.mode);
        paused = cineSave.paused; timeScale = cineSave.timeScale;
        simTime = std::fabs(cineSave.simTime - nowUnix()) < 10.0 ? nowUnix() : cineSave.simTime;  // back to live if it was live
    };
    auto cineStartTour = [&](int t) {
        if (cineTours.empty()) buildCineTours();
        if (t < 0 || t >= (int)cineTours.size()) return;
        if (cineOn) cineStop();
        cineSave = { mode, paused, showConstellation, adsb.enabled(), shipsOn, opts.showMissions, timeScale, simTime, opts.satCategory };
        opts.showMissions = false;  // spacecraft paths and labels would clutter the shot
        tourActive = false;
        layersOpen = settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = overlaysOpen = alertsOpen = approachOpen = helpOpen = false;
        cineOn = true; cineTour = t; cineStartAt = steadySeconds();
        cineGoto(0);
    };
    auto cineTick = [&]() {
        if (!cineOn) return;
        const double now = steadySeconds();
        if (IsKeyPressed(KEY_ESCAPE) || (now - cineStartAt > 0.6 && (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)))) { cineStop(); return; }
        const auto& steps = cineTours[cineTour].steps;
        double u = (now - cineStepStart) / steps[cineStep].secs;
        if (u >= 1.0 || IsKeyPressed(KEY_RIGHT)) {
            if (cineStep + 1 >= (int)steps.size()) { cineStop(); return; }
            cineGoto(cineStep + 1); u = 0.0;
        }
        if (steps[cineStep].tick) steps[cineStep].tick(std::clamp(u, 0.0, 1.0));
    };
    auto drawCine = [&]() {
        if (!cineOn) return;
        const double now = steadySeconds();
        const CineStep& s = cineTours[cineTour].steps[cineStep];
        const double inStep = now - cineStepStart, sinceStart = now - cineStartAt;
        const float barH = screenHeight * 0.09f * (float)std::min(1.0, sinceStart / 1.0);
        DrawRectangle(0, 0, (int)screenWidth, (int)barH, BLACK);
        DrawRectangle(0, (int)(screenHeight - barH), (int)screenWidth, (int)barH + 1, BLACK);
        const float a = (float)std::clamp(std::min(inStep / 0.8, (s.secs - inStep) / 0.8), 0.0, 1.0);
        const int tw = UiMeasure(s.title, 30), sw = UiMeasure(s.sub, 15);
        const int baseY = (int)(screenHeight - barH) - 92;
        DrawRectangle(0, baseY - 14, (int)screenWidth, 96, Fade(BLACK, 0.35f * a));
        UiText(s.title, (int)(screenWidth - tw) / 2, baseY, 30, Fade(WHITE, a));
        UiText(s.sub, (int)(screenWidth - sw) / 2, baseY + 42, 15, Fade(Color{ 190, 210, 240, 255 }, a));
        if (sinceStart < 4.5) {  // the tour title card
            const float ta = (float)std::clamp(std::min(sinceStart / 0.8, (4.5 - sinceStart) / 0.8), 0.0, 1.0);
            const char* nm = cineTours[cineTour].name;
            UiText(nm, (int)(screenWidth - UiMeasure(nm, 44)) / 2, (int)(screenHeight * 0.38f), 44, Fade(WHITE, ta));
        }
        const char* hint = "Esc exit   -   Right arrow next";
        UiText(hint, (int)(screenWidth - UiMeasure(hint, 11)) - 12, (int)(screenHeight - barH * 0.5f - 6), 11, Fade(WHITE, 0.45f));
        const double total = [&]() { double t = 0; for (const auto& st : cineTours[cineTour].steps) t += st.secs; return t; }();
        double done = 0; for (int i = 0; i < cineStep; ++i) done += cineTours[cineTour].steps[i].secs;
        DrawRectangle(0, (int)(screenHeight - 3), (int)(screenWidth * (done + inStep) / total), 3, Fade(Color{ 120, 190, 255, 255 }, 0.8f));
    };

    auto runScenario = [&]() -> bool {
        if (scenario.empty()) return false;
        struct Step { int frame; double sec; std::function<void()> fn; };
        static std::vector<Step> steps;
        static size_t next = 0;
        static int last = 0, doneFrame = -1;
        static double t0 = -1.0;
        if (t0 < 0) t0 = GetTime();
        auto at = [&](int f, std::function<void()> fn) { steps.push_back({ f, -1.0, std::move(fn) }); last = std::max(last, f); };
        auto atT = [&](double sec, std::function<void()> fn) { steps.push_back({ 0, sec, std::move(fn) }); };
        auto shot = [&](int f, const char* name) { at(f, [&, name]() { pendingShot = scenarioPrefix + name + ".png"; }); };
        auto shotT = [&](double sec, const char* name) { atT(sec, [&, name]() { pendingShot = scenarioPrefix + name + ".png"; }); };
        if (steps.empty()) {
            if (scenario == "readme") {
                auto J = [&](double sec, const char* name) { atT(sec, [&, name]() { pendingShot = scenarioPrefix + name + ".jpg"; }); };
                atT(1.0, [&]() { opts.showHints = false; opts.osNotify = false; setMode(Mode::Solar); opts.missionTrails = 0; solarCam.goal = solarCam.dist = 6.0; selBody = -1; });
                J(5.0, "solar-system");
                atT(5.5, [&]() { selectMission(idx("europaclipper"), true); solarCam.goal = solarCam.dist = 6.0; });
                J(12.0, "missions");
                atT(12.5, [&]() { selectMission(idx("artemis2"), true); });
                J(20.0, "artemis");
                atT(20.5, [&]() { opts.satLEO = opts.satMEO = opts.satGEO = opts.satHEO = false; selectMission(idx("starship"), false); simTime = missions[idx("starship")].launch + 1500.0; paused = true; distGoal = dist = 26.0f; faceGlobeTowards(0.0, -10.0); });
                J(27.0, "starship");
                atT(27.5, [&]() { opts.satLEO = opts.satMEO = opts.satGEO = opts.satHEO = true; selMission = -1; paused = false; simTime = nowUnix(); station = { true, 40.7, -74.0 }; ++stationVer; setMode(Mode::Sky);
                                  simTime = utcToUnix(2026, 12, 20, 3, 0, 0); paused = true; skyAz = 3.14159f; skyEl = 0.9f; skyFov = 75.0f; });
                J(32.0, "sky");
                atT(32.5, [&]() { eclipsesOpen = true; });
                J(35.0, "eclipses");
                atT(35.5, [&]() { eclipsesOpen = false; paused = false; simTime = nowUnix(); setMode(Mode::Galaxy); });
                J(40.0, "milky-way");
                atT(40.5, [&]() { setMode(Mode::Globe); selected = -1; follow = false; distGoal = dist = 16.0f; faceSun(false); });
                J(46.0, "earth");
                atT(46.5, [&]() { faceSun(true); });
                J(52.0, "earth-night");
                atT(52.5, [&]() { faceGlobeTowards(25.0, -105.0); distGoal = dist = 20.0f;
                                  quakesOn = eventsOn = auroraOn = launchesOn = true; hazards.setQuakes(true); hazards.setEvents(true); hazards.setAurora(true); launchFeed.setEnabled(true); });
                J(68.0, "live-layers");
                atT(68.5, [&]() { layersOpen = true; });
                J(71.0, "layers");
                atT(71.5, [&]() { layersOpen = false; quakesOn = eventsOn = auroraOn = launchesOn = false; hazards.setQuakes(false); hazards.setEvents(false); hazards.setAurora(false); launchFeed.setEnabled(false);
                                  setMode(Mode::Map); adsb.setEnabled(true); mapWidthPx = screenWidth * 70.0; mapCentreU = (-73.95 + 180.0) / 360.0;
                                  const double sn = std::sin(40.72 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                J(92.0, "map-aircraft");
                atT(92.5, [&]() { adsb.setEnabled(false); shipsOn = true; ais.setEnabled(true); mapWidthPx = screenWidth * 60.0; mapCentreU = (24.94 + 180.0) / 360.0;
                                  const double sn = std::sin(60.12 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                J(112.0, "map-ships");
                atT(112.5, [&]() { shipsOn = false; ais.setEnabled(false); adsb.setEnabled(true); opts.radarOn = true; radarFeed.setEnabled(true); opts.cloudsOn = true; opts.windOn = true; wxProbe = true;
                                   mapWidthPx = screenWidth * 14.0; mapCentreU = (-74.0 + 180.0) / 360.0; const double sn = std::sin(40.7 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                J(140.0, "map-weather");
                atT(140.5, [&]() { adsb.setEnabled(false); opts.radarOn = false; opts.cloudsOn = false; opts.windOn = false; wxProbe = false; setMode(Mode::Globe);
                                   for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.find("ISS (ZARYA)") != std::string::npos) { selected = (int)i; break; }
                                   for (int k = 0; k < 600 && selected >= 0; ++k) { const double t = simTime + k * 60.0; if (sunlit(entities[selected].orbit.positionAt(t), sunDirEci(t), earth.radiusKm)) { simTime = t; break; } }
                                   paused = true; follow = true; distGoal = dist = 0.35f; });
                J(147.0, "iss-model");
                atT(148.0, [&]() {});
            }
            if (scenario == "defaults") {  // a normal launch, to check what the app opens on
                shotT(14.0, "defaults");
                atT(15.0, [&]() {});
            }
            if (scenario == "galveston") {  // live aisstream.io check: a long look at one area
                atT(1.0, [&]() { opts.showHints = false; setMode(Mode::Map); adsb.setEnabled(false); if (!shipsOn) toggleShips(); mapWidthPx = screenWidth * 70.0; mapCentreU = (-94.8 + 180.0) / 360.0; const double sn = std::sin(29.3 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                for (int t : { 20, 45, 70, 95 }) atT((double)t, [&]() {
                    int inView = 0;
                    for (const Vessel& v : ships) if (v.src == "aisstream.io" && v.lat > 27.5 && v.lat < 31 && v.lon > -97.5 && v.lon < -92) ++inView;
                    std::puts((std::string("AISSTREAM STATUS: ") + ais.streamStatus() + " | vessels from the stream in the Gulf coast box: " + std::to_string(inView)).c_str());
                });
                shotT(96.0, "galveston");
                atT(97.0, [&]() {});
            }
            if (scenario == "tactical") {
                atT(1.0, [&]() { opts.showHints = false; station = { true, 38.9, -77.04 }; ++stationVer; setTactical(true); mapWidthPx = screenWidth * 16.0; mapCentreU = (-77.04 + 180.0) / 360.0; const double sn = std::sin(38.9 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(25.0, "tac-1");
                atT(25.5, [&]() { for (const Aircraft& a : aircraftList) if (a.mil && !a.ground) { selectedAc = a.hex; break; } });
                shotT(30.0, "tac-2");
                atT(30.5, [&]() { selectedAc.clear(); mapWidthPx = screenWidth * 4.0; });
                shotT(34.0, "tac-3");
                atT(34.5, [&]() { opts.milFilter = 2; mapWidthPx = screenWidth * 10.0; });
                shotT(38.0, "tac-4");
                atT(38.5, [&]() { opts.milFilter = 0; selectedAc.clear(); station = { false, 0, 0 }; ++stationVer; mapWidthPx = screenWidth * 25.0; mapCentreU = (24.94 + 180.0) / 360.0; const double sn = std::sin(60.12 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                atT(55.0, [&]() { for (const Vessel& v : ships) if (v.sog > 8.0 && v.len > 100) { selectedShip = v.mmsi; break; } });
                shotT(60.0, "tac-ship");
                atT(61.0, [&]() { setTactical(false); });
            }
            if (scenario == "route") {
                atT(1.0, [&]() { opts.showHints = false; setMode(Mode::Map); adsb.setEnabled(true); mapWidthPx = screenWidth * 7.0; mapCentreU = (-80.0 + 180.0) / 360.0; const double sn = std::sin(41.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                atT(15.0, [&]() { for (const Aircraft& a : aircraftList) { selectedAc = a.hex; break; } routeForced = true; routeShown = true; routeCard.hasRoute = true; routeCard.fromName = "New York (JFK)"; routeCard.toName = "Chicago (ORD)"; routeCard.fromLat = 40.64; routeCard.fromLon = -73.78; routeCard.toLat = 41.98; routeCard.toLon = -87.9; });
                shotT(18.0, "route-line");
                atT(19.0, [&]() { routeForced = false; });
            }
            if (scenario == "mil") {
                atT(1.0, [&]() { opts.showHints = false; setMode(Mode::Map); adsb.setEnabled(true); mapWidthPx = screenWidth * 40.0; mapCentreU = (-77.0 + 180.0) / 360.0; const double sn = std::sin(38.9 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(25.0, "mil-all");
                atT(25.5, [&]() { opts.milFilter = 2; });
                shotT(28.0, "mil-only");
                atT(28.5, [&]() { for (const Aircraft& a : aircraftList) if (a.mil && !a.ground) { selectedAc = a.hex; break; } });
                shotT(40.0, "mil-selected");
                atT(40.5, [&]() { opts.milFilter = 0; selectedAc.clear(); mapWidthPx = screenWidth * 9.0; mapCentreU = (-80.0 + 180.0) / 360.0; const double sn2 = std::sin(37.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn2) / (1 - sn2)) / (4 * PI_D); });
                for (int n = 0; n < 3; ++n) {
                    atT(42.0 + n * 14.0, [&, n]() { int skip = n * 6; for (const Aircraft& a : aircraftList) if (!a.call.empty() && !a.ground && a.altFt > 20000 && a.call.size() >= 4 && std::isalpha((unsigned char)a.call[0]) && !a.mil && skip-- <= 0) { selectedAc = a.hex; break; } });
                    static const char* nm[] = { "route-1", "route-2", "route-3" };
                    shotT(52.0 + n * 14.0, nm[n]);
                }
                atT(95.0, [&]() { selectedAc.clear(); adsb.setEnabled(false); shipsOn = true; ais.setEnabled(true); opts.milFilter = 2; mapWidthPx = screenWidth * 25.0; mapCentreU = (24.94 + 180.0) / 360.0; const double sn = std::sin(60.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                atT(115.0, [&]() { for (const Vessel& v : ships) if (ais::isMilitaryVessel(v)) { selectedShip = v.mmsi; break; } });
                shotT(125.0, "mil-ship");
                atT(126.0, [&]() {});
            }
            if (scenario == "info") {
                atT(1.0, [&]() { opts.showHints = false; setMode(Mode::Globe); pick("ISS (ZARYA)", 1.5f); });
                shotT(9.0, "info-iss");
                atT(9.5, [&]() { pick("HST", 1.5f); });
                shotT(17.0, "info-hst");
                atT(17.5, [&]() { selected = -1; follow = false; for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.rfind("STARLINK-", 0) == 0) { selected = (int)i; break; } });
                shotT(24.0, "info-starlink");
                atT(24.5, [&]() { selected = -1; follow = false; setMode(Mode::Solar); selectMission(idx("europaclipper"), true); solarCam.goal = solarCam.dist = 6.0; });
                shotT(32.0, "info-mission");
                atT(32.5, [&]() { selMission = -1; setMode(Mode::Map); adsb.setEnabled(true); mapWidthPx = screenWidth * 70.0; mapCentreU = (-73.95 + 180.0) / 360.0; const double sn = std::sin(40.72 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                atT(50.0, [&]() { for (const Aircraft& a : aircraftList) if (!a.call.empty() && !a.type.empty() && aircraftTypeName(a.type)[0]) { selectedAc = a.hex; break; } });
                shotT(60.0, "info-aircraft");
                atT(61.0, [&]() { selectedAc.clear(); adsb.setEnabled(false); shipsOn = true; ais.setEnabled(true); mapWidthPx = screenWidth * 60.0; mapCentreU = (24.94 + 180.0) / 360.0; const double sn = std::sin(60.12 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                atT(85.0, [&]() { for (const Vessel& v : ships) if (v.name.size() >= 6 && v.imo && v.len > 150) { selectedShip = v.mmsi; break; } });
                shotT(95.0, "info-ship");
                atT(96.0, [&]() {});
            }
            if (scenario == "panels") {
                // Quick visual check of the panels and views touched by recent merges.
                atT(2.0, [&]() { opts.showHints = false; setMode(Mode::Globe); layersOpen = true; });
                shotT(4.0, "layers-globe");
                atT(4.5, [&]() { setMode(Mode::Sky); layersOpen = true; opts.showDeepSky = true; opts.showConst = true; });
                shotT(6.5, "layers-sky");
                atT(7.0, [&]() { layersOpen = false; simTime = utcToUnix(2026, 12, 20, 3, 0, 0); paused = true; for (int i = 0; i < kNumHighlights; ++i) if (std::string(kHighlights[i].searchName) == "M31") applyHighlight(i); });
                shotT(9.0, "sky-m31");
                atT(9.2, [&]() { paused = false; simTime = nowUnix(); });
                atT(9.5, [&]() { setMode(Mode::Map); layersOpen = true; });
                shotT(11.5, "layers-map");
                atT(12.0, [&]() { layersOpen = false; setMode(Mode::Globe); presetsOpen = true; });
                shotT(14.0, "presets");
                atT(14.5, [&]() { presetsOpen = false; tourActive = true; tourTimer = 0.0; applyHighlight(tourIndex); });
                shotT(17.0, "tour");
                atT(17.5, [&]() { tourActive = false; opts.satCategory = 2; });
                shotT(20.0, "filter-starlink");
                atT(20.5, [&]() { opts.satCategory = 0; helpOpen = true; });
                shotT(22.5, "help");
                atT(23.0, [&]() {});
            }
            if (scenario == "perf2") {
                atT(0.3, [&]() { ClearWindowState(FLAG_VSYNC_HINT); opts.showHints = false; setMode(Mode::Map); mapWidthPx = screenWidth * 1.1; mapCentreU = 0.5; mapCentreV = 0.4; });
                atT(9.5, [&]() { opts.windOn = true; });
                atT(15.5, [&]() { adsb.setEnabled(true); });
                atT(21.5, [&]() { shipsOn = true; ais.setEnabled(true); });
                atT(27.5, [&]() { opts.radarOn = true; radarFeed.setEnabled(true); });
                atT(33.5, [&]() { quakesOn = eventsOn = auroraOn = true; hazards.setQuakes(true); hazards.setEvents(true); hazards.setAurora(true); });
                atT(39.5, [&]() { launchesOn = decayOn = true; launchFeed.setEnabled(true); });
                atT(46.0, [&]() {});
            }
            if (scenario == "perf") {
                atT(0.3, [&]() {
                    ClearWindowState(FLAG_VSYNC_HINT); opts.showHints = false; setMode(Mode::Globe); distGoal = dist = 22.0f; faceGlobeTowards(30.0, 10.0);
                    quakesOn = eventsOn = auroraOn = launchesOn = decayOn = true; hazards.setQuakes(true); hazards.setEvents(true); hazards.setAurora(true); launchFeed.setEnabled(true);
                });
                atT(18.5, [&]() {
                    setMode(Mode::Map); mapWidthPx = screenWidth * 6.0; mapCentreU = (10.0 + 180.0) / 360.0; const double sn = std::sin(50.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
                    adsb.setEnabled(true); shipsOn = true; ais.setEnabled(true); opts.radarOn = true; radarFeed.setEnabled(true); opts.windOn = true; opts.acTrails = true;
                });
                atT(38.5, [&]() { mapWidthPx = screenWidth * 1.1; mapCentreU = 0.5; mapCentreV = 0.4; });
                atT(55.5, [&]() { quakesOn = eventsOn = auroraOn = launchesOn = decayOn = false; hazards.setQuakes(false); hazards.setEvents(false); hazards.setAurora(false); launchFeed.setEnabled(false);
                                  adsb.setEnabled(false); shipsOn = false; ais.setEnabled(false); opts.radarOn = false; opts.windOn = false; setMode(Mode::Solar); opts.missionTrails = 1; solarCam.goal = solarCam.dist = 6.0; });
                atT(63.5, [&]() { station = { true, 40.7, -74.0 }; ++stationVer; opts.passHours = 2; setMode(Mode::Sky); skyFov = 75.0f; });
                atT(71.0, [&]() {});
            }
            if (scenario == "models2") {
                static const char* names[] = { "CSS (TIANHE)", "SOYUZ", "IRIDIUM", "CYGNUS", "SHENZHOU", " R/B", " DEB", "INTELSAT", "SKYNET", "GOES" };
                static const char* shots[] = { "n_tiangong", "n_soyuz", "n_iridium", "n_cygnus", "n_shenzhou", "n_rocket", "n_debris", "n_comsat", "n_comsat2", "n_goes" };
                at(5, [&]() { opts.showHints = false; setMode(Mode::Globe); simTime = utcToUnix(2026, 11, 27, 12, 0, 0); paused = true; opts.satLEO = opts.satMEO = opts.satGEO = opts.satHEO = true; });
                for (int i = 0; i < 10; ++i) {
                    at(10 + i * 60, [&, i]() { pick(names[i], 0.3f); });
                    shot(60 + i * 60, shots[i]);
                }
            }
            if (scenario == "models") {
                at(5, [&]() { opts.showHints = false; setMode(Mode::Globe); simTime = utcToUnix(2026, 11, 27, 12, 0, 0); paused = true; pick("ISS (ZARYA)", 0.35f); });
                shot(80, "m1_iss");
                at(85, [&]() { pick("HST", 0.3f); });
                shot(160, "m2_hubble");
                at(165, [&]() { pick("STARLINK-1", 0.3f); });
                shot(240, "m3_starlink");
                at(245, [&]() { pick("NAVSTAR", 0.9f); });
                shot(320, "m4_gps");
                at(325, [&]() { pick("DRAGON", 0.3f); });
                shot(400, "m5_capsule");
            }
            if (scenario == "icons") {
                at(5, [&]() { iconSheet = true; });
                shot(30, "i1_sheet");
                at(35, [&]() { iconSheet = false; opts.showHints = false; adsb.setEnabled(true); shipsOn = true; ais.setEnabled(true); setMode(Mode::Map); mapWidthPx = screenWidth * 70.0; mapCentreU = (-73.95 + 180.0) / 360.0;
                                const double sn = std::sin(40.72 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(25.0, "i2_map_nyc");
                atT(25.5, [&]() { adsb.setEnabled(false); mapWidthPx = screenWidth * 60.0; mapCentreU = (24.94 + 180.0) / 360.0; const double sn = std::sin(60.12 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(40.0, "i3_ships_helsinki");
                atT(40.5, [&]() { shipsOn = false; ais.setEnabled(false); setMode(Mode::Globe); opts.satLEO = true;
                                   for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.find("ISS (ZARYA)") != std::string::npos) { selected = (int)i; break; }
                                   follow = true; distGoal = dist = 1.6f; });
                shotT(44.0, "i4_globe");
            }
            if (scenario == "history") {
                atT(0.3, [&]() { opts.showHints = false; setMode(Mode::Map); adsb.setEnabled(true); mapWidthPx = screenWidth * 14.0; mapCentreU = (-74.0 + 180.0) / 360.0;
                                 const double sn = std::sin(40.7 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(70.0, "x1_live");
                atT(71.0, [&]() { replayOn = true; replayBackMin = 0.9f; });
                shotT(74.0, "x2_replay");
                atT(75.0, [&]() { replayPlay = true; });
                shotT(79.0, "x3_replay_play");
            }
            if (scenario == "wind") {
                at(5, [&]() { opts.showHints = false; setMode(Mode::Map); opts.windOn = true; mapWidthPx = screenWidth * 3.0; mapCentreU = (-60.0 + 180.0) / 360.0;
                              const double sn = std::sin(40.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D); });
                shotT(14.0, "w1_wind");
            }
            if (scenario == "sky2") {
                at(5, [&]() { opts.showHints = false; station = { true, 40.7, -74.0 }; ++stationVer; setMode(Mode::Sky); simTime = utcToUnix(2026, 12, 20, 3, 0, 0); paused = true; skyAz = 3.14159f; skyEl = 0.9f; skyFov = 75.0f; });
                shot(40, "e1_sky_deepsky");
                at(45, [&]() { eclipsesOpen = true; });
                shot(80, "e2_eclipses");
            }
            if (scenario == "smoke") {
                at(5, [&]() {
                    opts.showHints = false; opts.osNotify = false; opts.passAlerts = true; station = { true, 40.7, -74.0 }; ++stationVer;
                    quakesOn = eventsOn = auroraOn = launchesOn = decayOn = true;
                    hazards.setQuakes(true); hazards.setEvents(true); hazards.setAurora(true); launchFeed.setEnabled(true);
                    setMode(Mode::Globe);
                    for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.find("ISS (ZARYA)") != std::string::npos) { selected = (int)i; break; }
                });
                at(30, [&]() { const int before = selected >= 0 ? entities[selected].norad : -1; reloadCatalog(); TraceLog(LOG_INFO, "SMOKE reload: selected norad before=%d after=%d entities=%zu", before, selected >= 0 ? entities[selected].norad : -1, entities.size()); });
                shot(60, "k1_globe");
                at(70, [&]() { setMode(Mode::Map); });
                shot(130, "k2_map");
                at(140, [&]() { setMode(Mode::Sky); });
                shot(170, "k3_sky");
                at(180, [&]() { opts.missionTrails = 1; selectMission(idx("voyager2"), true); });
                shot(260, "k4_solar_full");
                at(270, [&]() { setMode(Mode::Galaxy); });
                shot(300, "k5_galaxy");
                at(310, [&]() { setMode(Mode::Globe); reloadCatalog(); selectMission(idx("artemis2"), true); });
                shot(380, "k6_globe_mission");
                at(390, [&]() { reloadCatalog(); toggleFavourite(0); toggleFavourite(0); setMode(Mode::Solar); selBody = -1; });
                shot(430, "k7_solar_after");
            }
            if (scenario == "passes") {
                at(5, [&]() {
                    opts.showHints = false; station = { true, 40.7, -74.0 }; ++stationVer; opts.passHours = 2; opts.passAlerts = true; opts.osNotify = false;
                    setMode(Mode::Sky); skyAz = 3.14159f; skyEl = 0.7f; skyFov = 110.0f;
                });
                shot(70, "d1_sky_planner");
                at(75, [&]() { layersOpen = true; });
                shot(110, "d2_sky_layers");
                at(115, [&]() { layersOpen = false; exportPassCalendar(); });
                shot(140, "d3_ics_banner");
                at(145, [&]() { setMode(Mode::Globe); layersOpen = true; });
                shot(190, "d4_globe_layers");
                at(195, [&]() {
                    layersOpen = false; opts.satCat[0] = false;
                    for (size_t i = 0; i < entities.size(); ++i) if (entities[i].name.find("ISS (ZARYA)") != std::string::npos) { selected = (int)i; break; }
                    follow = false; distGoal = dist = 14.0f;
                });
                shot(260, "d5_sat_panel_no_starlink");
                at(265, [&]() { if (selected >= 0) toggleFavourite(selected); });
                shot(300, "d6_favourite");
            }
            if (scenario == "hazards") {
                atT(0.3, [&]() {
                    opts.showHints = false; setMode(Mode::Globe); distGoal = dist = 20.0f; faceGlobeTowards(25.0, -105.0);
                    quakesOn = eventsOn = auroraOn = launchesOn = true;
                    hazards.setQuakes(true); hazards.setEvents(true); hazards.setAurora(true); launchFeed.setEnabled(true);
                });
                shotT(14.0, "h1_globe_all");
                atT(14.5, [&]() {
                    setMode(Mode::Map); mapWidthPx = screenWidth * 5.0; mapCentreU = (-100.0 + 180.0) / 360.0;
                    const double sn = std::sin(36.0 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
                });
                shotT(24.0, "h2_map_usa");
                atT(24.5, [&]() { mapWidthPx = screenWidth * 1.4; mapCentreU = 0.62; mapCentreV = 0.42; });
                shotT(27.0, "h3_map_world");
                atT(27.5, [&]() {
                    setMode(Mode::Globe); quakesOn = eventsOn = false; hazards.setQuakes(false); hazards.setEvents(false); decayOn = true; distGoal = dist = 14.0f; faceGlobeTowards(60.0, 20.0);
                });
                shotT(29.5, "h4_aurora_decay");
            }
            if (scenario == "overlays") {  // the extra overlays (overlays.hpp), over the US east coast, Europe and the globe
                auto look = [&](double lat, double lon, double zoom) {
                    setMode(Mode::Map); mapWidthPx = screenWidth * zoom; mapCentreU = (lon + 180.0) / 360.0;
                    const double sn = std::sin(lat * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
                };
                atT(0.3, [&, look]() {
                    opts.showHints = false; adsb.setEnabled(false); shipsOn = false; ais.setEnabled(false); look(38.0, -76.0, 9.0);
                    for (ov::Id id : { ov::BORDERS, ov::STATES, ov::AIRPORTS, ov::METAR, ov::NWS, ov::BUOYS, ov::SIGMET, ov::SST }) setOverlay(id, true);
                });
                shotT(16.0, "o1_map_us");
                atT(16.5, [&, look]() {
                    for (ov::Id id : { ov::STATES, ov::AIRPORTS, ov::METAR, ov::NWS, ov::SST }) setOverlay(id, false);
                    for (ov::Id id : { ov::PORTS, ov::SEAMARKS, ov::RAIL, ov::SITES, ov::CABLES, ov::AOD }) setOverlay(id, true);
                    look(50.0, 5.0, 7.0);
                });
                shotT(27.0, "o2_map_europe");
                atT(27.5, [&]() {
                    for (ov::Id id : { ov::PORTS, ov::SEAMARKS, ov::RAIL, ov::SIGMET, ov::BUOYS, ov::AOD }) setOverlay(id, false);
                    for (ov::Id id : { ov::TIMEZONES, ov::GDACS, ov::FIREBALLS, ov::NHC }) setOverlay(id, true);
                    setMode(Mode::Globe); distGoal = dist = 22.0f; faceGlobeTowards(20.0, 20.0);
                });
                shotT(34.0, "o3_globe");
                atT(34.5, [&]() { for (int i = 0; i < ov::COUNT; ++i) setOverlay((ov::Id)i, false); overlaysOpen = true; setMode(Mode::Map); });
                shotT(36.0, "o4_panel");
                atT(36.2, [&]() { for (int i = 0; i < ov::COUNT; ++i) setOverlay((ov::Id)i, true); });
                shotT(38.5, "o5_panel_all");
                atT(39.0, [&]() { for (int i = 0; i < ov::COUNT; ++i) setOverlay((ov::Id)i, false); });
            }
            if (scenario == "intel") {  // close approaches, geofence alerts, asteroid card, decay watch
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); pick("ISS (ZARYA)", 3.0f); approachOpen = true; startApproach(); });
                shotT(25.0, "i1_approach");
                atT(25.5, [&]() {
                    approachOpen = false; selected = -1; follow = false; setMode(Mode::Map);
                    mapWidthPx = screenWidth * 6.0; mapCentreU = (24.9 + 180.0) / 360.0;
                    const double sn = std::sin(60.17 * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
                    adsb.setEnabled(true); shipsOn = true; ais.setEnabled(true);
                    fences.zones.clear(); fences.add({ "Gulf of Finland", 59.9, 25.0, 100.0 }); fences.add({ "Helsinki", 60.17, 24.94, 25.0 }); fences.rules.anyAircraft = true; zonesDirty = true;
                    alertsOpen = true;
                    alertLog = { "17:42  Military aircraft RCH123 (C17) entered Gulf of Finland at 31000 ft", "17:40  Vessel TESTSHIP went dark in Helsinki: no AIS for 24 min, last seen making 12 kt" };
                    setOverlay(ov::NEO, true);
                });
                shotT(40.0, "i2_alerts");
                atT(40.5, [&]() { alertsOpen = false; setMode(Mode::Globe); adsb.setEnabled(false); shipsOn = false; ais.setEnabled(false); decayOn = true; distGoal = dist = 18.0f; faceGlobeTowards(30.0, 20.0); overlaysOpen = true; });
                shotT(43.0, "i3_cards_overlays");
                atT(43.5, [&]() { overlaysOpen = false; setOverlay(ov::NEO, false); decayOn = false; fences.zones.clear(); saveFences(); });
            }
            if (scenario == "cine2") { atT(0.5, [&]() { opts.showHints = false; cineStartTour(1); }); shotT(5.0, "d_sun"); shotT(20.0, "d_mars"); shotT(33.0, "d_jup"); atT(36.0, [&]() { cineStop(); }); }
            if (scenario == "earth") {  // close-up detail: day, day with the grain switched off for comparison, and night
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); selected = -1; follow = false; paused = true; opts.fx = 1; simTime = utcToUnix(2026, 12, 17, 11, 0, 0); });
                atT(1.5, [&]() { faceGlobeTowards(45.5, 9.5); pitch = 0.0f; });
                atT(3.0, [&]() { dist = distGoal = 6.9f; selected = -1; }); shotT(11.0, "e1");
                atT(11.2, [&]() { const float one = 1.0f; SetShaderValue(earthSh, GetShaderLocation(earthSh, "dayPx"), &one, SHADER_UNIFORM_FLOAT); SetShaderValue(earthSh, GetShaderLocation(earthSh, "nightPx"), &one, SHADER_UNIFORM_FLOAT); }); shotT(12.5, "e2_off");
                atT(12.7, [&]() { setEarthTexelSizes(); simTime = utcToUnix(2026, 12, 17, 22, 0, 0); }); atT(13.7, [&]() { faceGlobeTowards(45.5, 9.5); dist = distGoal = 6.9f; selected = -1; }); shotT(20.0, "e3");
            }
            if (scenario == "bodies") {  // the shaded Sun and planets in the solar-system view
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Solar); opts.showMissions = false; paused = true; opts.fx = 1; timeScale = 1.0; selBody = BODY_SUN; followBody = true; focus(BODY_SUN); solarCam.goal = 0.05; });
                shotT(3.0, "b_sun");
                static const char* bodyShots[8] = { "b_p0", "b_p1", "b_p2", "b_p3", "b_p4", "b_p5", "b_p6", "b_p7" };
                for (int i = 0; i < 8; ++i) { atT(3.2 + i * 2.2, [&, i]() { focus(i); solarCam.goal = std::max(0.002, PLANETS[i].radiusKm / AU_KM * 7.0); }); shotT(4.6 + i * 2.2, bodyShots[i]); }
                atT(22.0, [&]() { opts.showMissions = true; });
            }
            if (scenario == "aurora") {  // the aurora shells seen from the night side over northern Canada
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); selected = -1; follow = false; paused = true; opts.fx = 1; simTime = utcToUnix(2026, 12, 17, 6, 40, 0); auroraOn = true; hazards.setAurora(true); faceGlobeTowards(66.0, -100.0); pitch = 0.75f; dist = distGoal = 13.0f; });
                atT(12.0, [&]() { faceGlobeTowards(74.0, -100.0); dist = distGoal = 10.0f; }); shotT(14.0, "a1");
                atT(14.2, [&]() { faceGlobeTowards(62.0, -100.0); dist = distGoal = 14.0f; }); shotT(16.0, "a2");
                atT(16.2, [&]() { auroraOn = false; hazards.setAurora(false); });
            }
            if (scenario == "mw") {  // the procedural Milky Way from a few angles
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); selected = -1; follow = false; paused = true; opts.fx = 1; dist = distGoal = 70.0f; yaw = 0.3f; pitch = 0.15f; yawV = pitchV = 0; });
                shotT(2.5, "w1");
                atT(2.7, [&]() { yaw = 2.2f; pitch = -0.2f; }); shotT(4.5, "w2");
                atT(4.7, [&]() { yaw = 4.0f; pitch = 0.5f; }); shotT(6.5, "w3");
                atT(6.7, [&]() { const Vector3 sr = Vector3Normalize(toRender(sunDirEci(simTime))); yaw = std::atan2(sr.x, sr.z) + 3.14159f - 0.42f; pitch = -std::asin(sr.y); yawV = pitchV = 0; dist = distGoal = 15.0f; }); shotT(8.5, "w4_limb");
            }
            if (scenario == "fx") {  // the same views with the effects off, on and intense
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); selected = -1; follow = false; paused = true; faceSun(false); dist = distGoal = 15.0f; opts.fx = 0; });
                shotT(3.0, "f1_off");
                atT(3.2, [&]() { opts.fx = 1; }); shotT(5.0, "f2_on");
                atT(5.2, [&]() { const Vector3 sr = Vector3Normalize(toRender(sunDirEci(simTime))); yaw = std::atan2(sr.x, sr.z) + 3.14159f - 0.50f; pitch = -std::asin(sr.y); yawV = pitchV = 0; dist = distGoal = 15.0f; opts.fx = 0; }); shotT(7.0, "f3_limb_off");
                atT(7.2, [&]() { opts.fx = 1; }); shotT(9.0, "f4_limb_on");
                atT(9.2, [&]() { opts.fx = 2; }); shotT(11.0, "f5_limb_intense");
                atT(11.2, [&]() { setMode(Mode::Solar); opts.showMissions = false; solarCam.goal = solarCam.dist = 3.0; opts.fx = 1; }); shotT(14.0, "f6_solar");
                atT(14.2, [&]() { setMode(Mode::Galaxy); }); shotT(17.0, "f7_galaxy");
                atT(17.2, [&]() { setMode(Mode::Sky); station = { true, 60.17, 24.94 }; ++stationVer; }); shotT(21.0, "f8_sky");
                atT(21.2, [&]() { opts.fx = 1; });
            }
            if (scenario == "cine3") { atT(0.5, [&]() { opts.showHints = false; cineStartTour(2); }); shotT(15.0, "m_dover"); shotT(25.0, "m_nyc"); shotT(35.0, "m_sing"); atT(38.0, [&]() { cineStop(); }); }
            if (scenario == "cine") {  // each cinematic tour, a few frames of each
                atT(0.5, [&]() { opts.showHints = false; cineStartTour(0); });
                shotT(2.5, "c1_title"); shotT(15.0, "c1_night"); shotT(28.0, "c1_iss"); shotT(40.0, "c1_starlink"); shotT(50.0, "c1_geo");
                atT(62.0, [&]() { cineStop(); cineStartTour(1); });
                shotT(66.0, "c2_sun"); shotT(86.0, "c2_jupiter"); shotT(120.0, "c2_wide"); shotT(128.0, "c2_galaxy");
                atT(140.0, [&]() { cineStop(); cineStartTour(2); });
                shotT(158.0, "c3_dover");
                atT(172.0, [&]() { cineStop(); });
            }
            if (scenario == "sky") {  // sky-tonight card and launch visibility from a ground station
                atT(0.5, [&]() { opts.showHints = false; setMode(Mode::Globe); station.set = true; station.lat = 28.54; station.lon = -81.38; skyOn = true; launchesOn = true; launchFeed.setEnabled(true); distGoal = dist = 14.0f; faceGlobeTowards(28.5, -81.4); });
                shotT(12.0, "s1_sky");
                atT(12.5, [&]() { skyOn = false; launchesOn = false; launchFeed.setEnabled(false); station.set = false; });
            }
            if (scenario == "link") {  // a shared link is applied, then the app writes a link for what it now shows
                atT(0.5, [&]() { opts.showHints = false; Link l; const bool ok = parseLink("spacemap://v1?m=map&lat=48.8500&lon=2.3500&z=14.000&t=1797000000&ov=borders,airports&l=ab&base=1&sat=25544", l); TraceLog(LOG_INFO, "LINK parse %d", (int)ok); if (ok) applyLink(l); });
                atT(3.0, [&]() { TraceLog(LOG_INFO, "LINK now %s", makeLink().c_str()); });
                shotT(5.0, "l1_link");
                atT(5.5, [&]() { for (int i = 0; i < ov::COUNT; ++i) setOverlay((ov::Id)i, false); adsb.setEnabled(false); shipsOn = false; ais.setEnabled(false); paused = false; simTime = nowUnix(); selected = -1; });
            }
            if (scenario == "starship") {
                at(5, [&]() { opts.showHints = false; opts.satLEO = opts.satMEO = opts.satGEO = opts.satHEO = false; setMode(Mode::Globe); selectMission(idx("starship"), false);
                              simTime = missions[idx("starship")].launch + 1500.0; paused = true; distGoal = dist = 30.0f; faceGlobeTowards(0.0, -10.0); });
                shot(200, "s1_coast");
                at(205, [&]() { simTime = missions[idx("starship")].launch + 3000.0; faceGlobeTowards(-10.0, 50.0); });
                shot(330, "s2_reentry");
                at(335, [&]() { selectMission(idx("artemis1"), true); simTime = missions[idx("artemis1")].launch + 4.0 * 86400.0; });
                shot(500, "s3_artemis1");
                at(505, [&]() { selectMission(idx("jwst"), true); simTime = missions[idx("jwst")].launch + 20.0 * 86400.0; });
                shot(660, "s4_jwst");
            }
            if (scenario == "missions") {
                at(5, [&]() { opts.showHints = false; setMode(Mode::Solar); solarCam.goal = solarCam.dist = 420.0; showLabels = true; });
                shot(40, "01_solar_overview");
                at(45, [&]() { selectMission(idx("voyager1"), true); solarCam.goal = solarCam.dist = 300.0; });
                shot(140, "02_voyager1");
                at(145, [&]() { simTime = utcToUnix(2004, 7, 1, 12, 0, 0); selectMission(idx("cassini"), false); solarCam.goal = solarCam.dist = 0.4; paused = true; });
                shot(330, "03_cassini_saturn");
                at(335, [&]() { missionsOpen = true; });
                shot(360, "04_mission_list");
                at(365, [&]() { missionsOpen = false; simTime = nowUnix(); paused = false; selectMission(idx("europaclipper"), true); solarCam.goal = solarCam.dist = 6.0; });
                shot(500, "05_europa_clipper_now");
                at(505, [&]() { setMode(Mode::Globe); selectMission(idx("artemis2"), true); });
                shot(580, "06_artemis2");
                at(585, [&]() { selectMission(idx("apollo11"), true); });
                shot(660, "07_apollo11");
                at(665, [&]() { selectMission(idx("starship"), false); simTime = missions[idx("starship")].launch + 1500.0; paused = true; distGoal = dist = 24.0f; faceGlobeTowards(5.0, -20.0); });
                shot(740, "08_starship");
                at(745, [&]() { setMode(Mode::Solar); simTime = nowUnix(); paused = false; solarCam.goal = solarCam.dist = 6.0; selBody = -1; selMission = -1; });
                shot(820, "09_solar_inner");
            }
        }
        {   // frame-time measurement windows, used by the "perf" scenario
            static struct Win { double s, e; const char* name; double acc; int n; bool done; } wins[] = { { 13, 18, "globe, all live layers", 0, 0, false }, { 33, 38, "map, Europe: aircraft+ships+radar+wind+hazards", 0, 0, false },
                { 50, 55, "map, whole world", 0, 0, false }, { 59, 63, "solar system, every full mission path", 0, 0, false }, { 66, 70, "sky, deep sky + planner", 0, 0, false } };
            static Win wins2[] = { { 6, 9, "world map, satellites only", 0, 0, false }, { 12, 15, "+ wind", 0, 0, false }, { 18, 21, "+ aircraft", 0, 0, false }, { 24, 27, "+ ships", 0, 0, false },
                                   { 30, 33, "+ radar", 0, 0, false }, { 36, 39, "+ earthquakes/events/aurora", 0, 0, false }, { 42, 45, "+ launches, decay watch", 0, 0, false } };
            if (scenario == "perf" || scenario == "perf2") {
                const double now = GetTime() - t0;
                Win* arr = scenario == "perf" ? wins : wins2;
                const size_t count = scenario == "perf" ? sizeof(wins) / sizeof(wins[0]) : sizeof(wins2) / sizeof(wins2[0]);
                for (size_t wi = 0; wi < count; ++wi) {
                    Win& w = arr[wi];
                    if (now >= w.s && now < w.e) { if (w.n == 0) for (double& v : profAcc) v = 0.0; w.acc += GetFrameTime(); ++w.n; }
                    else if (now >= w.e && !w.done) { w.done = true; if (scenario == "perf2") { TraceLog(LOG_INFO, "  prof ms/frame: aurora %.2f events %.2f quakes %.2f launches+decay %.2f wind %.2f aircraft-refresh %.2f aircraft-draw %.2f sat-dots %.2f propagate %.2f project %.2f", profAcc[0] / std::max(1, w.n), profAcc[1] / std::max(1, w.n), profAcc[2] / std::max(1, w.n), profAcc[3] / std::max(1, w.n), profAcc[4] / std::max(1, w.n), profAcc[5] / std::max(1, w.n), profAcc[6] / std::max(1, w.n), profAcc[7] / std::max(1, w.n), profAcc[8] / std::max(1, w.n), profAcc[9] / std::max(1, w.n)); } TraceLog(LOG_INFO, "PERF %-48s %6.2f ms/frame  (%5.0f fps over %d frames)", w.name, w.n ? w.acc / w.n * 1000.0 : 0.0, w.n ? w.n / w.acc : 0.0, w.n); }
                }
            }
        }
        while (next < steps.size() && (steps[next].sec >= 0.0 ? GetTime() - t0 >= steps[next].sec : frame >= steps[next].frame)) { steps[next].fn(); ++next; }
        if (next >= steps.size() && doneFrame < 0) doneFrame = frame;
        return doneFrame >= 0 && frame > doneFrame + 8;
    };

    auto runScriptedTour = [&]() -> bool {
        if (!shotPrefix.empty()) {
            const double tnow = GetTime();
            if (frame < 60) SetMousePosition(screenWidth - 4.0f, screenHeight * 0.6f);
            auto centreOn = [&](double lat, double lon, double zoom) {
                mapCentreU = (lon + 180.0) / 360.0;
                const double sn = std::sin(lat * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
                mapWidthPx = screenWidth * zoom;
            };
            if (frame == 10) { station = { true, 40.7, -74.0 }; ++stationVer; }
            if (frame == 30 && !entities.empty()) { selected = 0; follow = false; distGoal = dist = 16.0f; }
            if (frame == 100) { setMode(Mode::Solar); solarCam.goal = 40.0; }
            if (frame == 150) setMode(Mode::Galaxy);
            if (frame == 200) { galCam.tgoal = sunGal; galCam.goal = 150.0; selGal = galSunIdx; }
            if (frame == 262) { galCam.goal = 12000.0; galCam.tgoal = { 0, 0, 0 }; }
            if (frame == 300) {
                setMode(Mode::Globe); selected = -1; distGoal = dist = 16.0f;
                const Vector3 sr = Vector3Normalize(toRender(sunDirEci(simTime)));
                yaw = std::atan2(sr.x, sr.z) + 0.35f; pitch = std::asin(sr.y) * 0.5f + 0.12f; yawV = pitchV = 0;
            }
            if (frame == 297 && !(hdDay && hdNight)) {
                static double holdStart = -1.0;
                if (holdStart < 0) holdStart = tnow;
                if (tnow - holdStart < 180.0) --frame;
            }
            if (frame == 326) {
                const Vector3 sr = Vector3Normalize(toRender(sunDirEci(simTime)));
                yaw = std::atan2(sr.x, sr.z) + 3.14159f - 0.3f; pitch = -std::asin(sr.y) * 0.5f + 0.2f; yawV = pitchV = 0;
            }
            if (frame == 332) pendingShot = shotPrefix + "night.png";
            if (frame == 335) { setMode(Mode::Sky); skyAz = 0.0f; skyEl = 0.55f; skyFov = 105.0f; selected = -1; }
            if (frame == 352) pendingShot = shotPrefix + "skynorth.png";
            if (frame == 354) { skyAz = 3.14159f; skyEl = 0.6f; skyFov = 100.0f; }
            if (frame == 372) pendingShot = shotPrefix + "skysouth.png";
            if (frame == 374) { setMode(Mode::Map); mapWidthPx = screenWidth; mapCentreU = 0.5; mapCentreV = 0.4; selected = 0; }
            if (frame == 390) {
                centreOn(40.7, -74.0, 14.0);
                adsb.setEnabled(true); opts.radarOn = true; radarFeed.setEnabled(true); opts.cloudsOn = true; opts.windOn = true; wxProbe = true;
                selected = -1; scriptStep = 1; scriptT = tnow;
            }
            if (scriptStep == 1 && (tnow - scriptT > 26.0 || (tnow - scriptT > 9.0 && tiles.pending() == 0 && adsb.status().find("aircraft") != std::string::npos &&
                                                               wx.status().find("Open-Meteo") != std::string::npos))) { pendingShot = shotPrefix + "nyc.png"; scriptStep = 2; scriptT = tnow; }
            if (scriptStep == 2 && tnow - scriptT > 0.6) {
                adsb.setEnabled(false); opts.radarOn = false; opts.cloudsOn = false; opts.windOn = false; wxProbe = false;
                toggleShips(); centreOn(60.17, 24.94, 40.0); scriptStep = 3; scriptT = tnow;
            }
            if (scriptStep == 3 && (tnow - scriptT > 30.0 || (tnow - scriptT > 9.0 && tiles.pending() == 0 && ais.status().find("vessels") != std::string::npos))) { pendingShot = shotPrefix + "ships.png"; scriptStep = 4; scriptT = tnow; }
            if (scriptStep == 4 && tnow - scriptT > 0.6) { settingsOpen = true; scriptStep = 5; scriptT = tnow; }
            if (scriptStep == 5 && tnow - scriptT > 0.9) { pendingShot = shotPrefix + "settings.png"; scriptStep = 6; scriptT = tnow; }
            if (scriptStep == 6 && tnow - scriptT > 0.2) { settingsOpen = false; layersOpen = true; scriptStep = 7; scriptT = tnow; }
            if (scriptStep == 7 && tnow - scriptT > 0.9) { pendingShot = shotPrefix + "layers.png"; scriptStep = 8; scriptT = tnow; }
            if (scriptStep == 8 && tnow - scriptT > 0.2) { layersOpen = false; helpOpen = true; scriptStep = 9; scriptT = tnow; }
            if (scriptStep == 9 && tnow - scriptT > 0.9) { pendingShot = shotPrefix + "help.png"; scriptStep = 10; scriptT = tnow; }
            if (scriptStep == 10 && tnow - scriptT > 0.6) {
                helpOpen = false; setMode(Mode::Globe); faceGlobeTowards(40.7, -74.0); dist = distGoal = earthR + 0.9f; opts.showCities = true;
                scriptStep = 11; scriptT = tnow;
            }
            if (scriptStep == 11 && tnow - scriptT > 1.2) { pendingShot = shotPrefix + "globecities.png"; scriptStep = 12; scriptT = tnow; }
            if (scriptStep == 12 && tnow - scriptT > 0.3) { switchGlobeToMap(); scriptStep = 13; scriptT = tnow; }
            if (scriptStep == 13 && (tnow - scriptT > 14.0 || (tnow - scriptT > 5.0 && tiles.pending() == 0))) { pendingShot = shotPrefix + "handoff.png"; scriptStep = 14; scriptT = tnow; }
            if (scriptStep == 14 && tnow - scriptT > 0.4) { mapWidthPx = screenWidth * 1.0; mapCentreU = 0.45; mapCentreV = 0.4; scriptStep = 15; scriptT = tnow; }
            if (scriptStep == 15 && tnow - scriptT > 1.5) { pendingShot = shotPrefix + "mapcities.png"; scriptStep = 16; scriptT = tnow; }
            if (scriptStep == 16 && tnow - scriptT > 0.4) { switchMapToGlobe(); scriptStep = 17; scriptT = tnow; }
            if (scriptStep == 17 && tnow - scriptT > 1.5) { pendingShot = shotPrefix + "globeback.png"; scriptStep = 18; scriptT = tnow; }
            if (scriptStep == 18 && tnow - scriptT > 0.6) return true;
            if (frame == 90 || frame == 140 || frame == 190 || frame == 255 || frame == 296 || frame == 325 || frame == 365) pendingShot = shotPrefix + std::to_string(frame) + ".png";
        }

        return false;
    };

    auto handleKeyboardAndSearch = [&]() -> bool {
        if (timeOpen) {
            for (int ch; (ch = GetCharPressed()) > 0;)
                if ((std::isdigit(ch) || ch == '-' || ch == ':' || ch == ' ') && timeText.size() < 19) timeText.push_back((char)ch);
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !timeText.empty()) timeText.pop_back();
            if (IsKeyPressed(KEY_ESCAPE)) timeOpen = false;
            if (IsKeyPressed(KEY_ENTER)) {
                int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
                const int fieldsRead = std::sscanf(timeText.c_str(), "%d-%d-%d %d:%d:%d", &year, &month, &day, &hour, &minute, &second);
                if (fieldsRead >= 3 && month >= 1 && month <= 12 && day >= 1 && day <= 31) {
                    simTime = utcToUnix(year, month, day, hour, minute, second);
                    timeOpen = false;
                }
            }
        } else if (searching) {
            bool changed = false;
            for (int ch; (ch = GetCharPressed()) > 0;)
                if (ch >= 32 && ch < 127 && query.size() < 24) { query.push_back((char)ch); changed = true; }
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !query.empty()) { query.pop_back(); changed = true; }
            if (changed) recompute();
            const int shown = (int)std::min<size_t>(matches.size(), 8);
            if (IsKeyPressed(KEY_DOWN) && shown) matchSel = (matchSel + 1) % shown;
            if (IsKeyPressed(KEY_UP) && shown) matchSel = (matchSel + shown - 1) % shown;
            if (IsKeyPressed(KEY_ENTER) && !matches.empty()) { focus(matches[matchSel]); searching = false; }
            if (IsKeyPressed(KEY_ESCAPE)) searching = false;
        } else {
            if (IsKeyPressed(KEY_ESCAPE)) {
                if (tourActive) tourActive = false;
                else if (follow || followBody || followGal) follow = followBody = followGal = false;
                else if (helpOpen || settingsOpen || layersOpen || overlaysOpen || alertsOpen || approachOpen || missionsOpen || eclipsesOpen || presetsOpen) { helpOpen = settingsOpen = layersOpen = overlaysOpen = alertsOpen = approachOpen = missionsOpen = eclipsesOpen = presetsOpen = false; }
                else if (selected >= 0 || selBody >= 0 || selGal >= 0 || selMission >= 0 || !selectedAc.empty() || selectedShip) { selected = selBody = selGal = selMission = -1; selectedAc.clear(); selectedShip = 0; }
                else return true;
            }
            if (IsKeyPressed(KEY_SLASH)) { searching = true; query.clear(); matches.clear(); while (GetCharPressed() > 0) {} }
            if (IsKeyPressed(KEY_TAB)) {
                static const Mode order[] = { Mode::Globe, Mode::Map, Mode::Sky, Mode::Solar, Mode::Galaxy };
                int k = 0; for (int i = 0; i < 5; ++i) if (order[i] == mode) k = i;
                setMode(order[(k + 1) % 5]);
            }
            if (IsKeyPressed(KEY_E)) setMode(Mode::Globe);
            if (IsKeyPressed(KEY_M)) setMode(mode == Mode::Map ? Mode::Globe : Mode::Map);
            if (IsKeyPressed(KEY_P)) setMode(Mode::Solar);
            if (IsKeyPressed(KEY_W)) setMode(Mode::Galaxy);
            if (IsKeyPressed(KEY_S)) setMode(Mode::Sky);
            if (IsKeyPressed(KEY_Q)) opts.showConst = !opts.showConst;
            if (IsKeyPressed(KEY_I)) opts.showCities = !opts.showCities;
            if (IsKeyPressed(KEY_J)) { timeOpen = !timeOpen; if (timeOpen) timeText = fmtClock(simTime, false).substr(0, 16); }
            if (IsKeyPressed(KEY_SPACE)) paused = !paused;
            const double sgn = timeScale < 0 ? -1.0 : 1.0;
            if (IsKeyPressed(KEY_PERIOD)) timeScale = sgn * std::min(std::fabs(timeScale) * 2.0, 1.6e8);
            if (IsKeyPressed(KEY_COMMA)) timeScale = sgn * std::max(std::fabs(timeScale) / 2.0, 1.0);
            if (IsKeyPressed(KEY_T)) timeScale = -timeScale;
            if (IsKeyPressed(KEY_ONE)) timeScale = 1.0;
            if (IsKeyPressed(KEY_N)) { simTime = nowUnix(); timeScale = 1.0; }
            if (IsKeyPressed(KEY_L)) showLabels = !showLabels;
            if (IsKeyPressed(KEY_O)) showOrbits = !showOrbits;
            if (IsKeyPressed(KEY_C)) showConstellation = !showConstellation;
            if (IsKeyPressed(KEY_G)) showTrack = !showTrack;
            if (IsKeyPressed(KEY_A)) { adsb.setEnabled(!adsb.enabled()); if (adsb.enabled() && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_B)) { toggleShips(); if (shipsOn && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_Y)) opts.baseMap = (opts.baseMap + 1) % 4;
            if (IsKeyPressed(KEY_D)) { toggleRadar(); if (opts.radarOn && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_K)) { opts.cloudsOn = !opts.cloudsOn; if (opts.cloudsOn && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_Z)) { opts.windOn = !opts.windOn; if (opts.windOn && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_X)) { wxProbe = !wxProbe; if (wxProbe && mode != Mode::Map) setMode(Mode::Map); }
            if (IsKeyPressed(KEY_U)) opts.units = (opts.units + 1) % 3;
            auto needGlobeOrMap = [&]() { if (mode != Mode::Globe && mode != Mode::Map) setMode(Mode::Globe); };
            if (IsKeyPressed(KEY_F3)) { quakesOn = !quakesOn; hazards.setQuakes(quakesOn); if (quakesOn) needGlobeOrMap(); }
            if (IsKeyPressed(KEY_F4)) { eventsOn = !eventsOn; hazards.setEvents(eventsOn); if (eventsOn) needGlobeOrMap(); }
            if (IsKeyPressed(KEY_F5)) { auroraOn = !auroraOn; hazards.setAurora(auroraOn); if (auroraOn) needGlobeOrMap(); }
            if (IsKeyPressed(KEY_F6)) { launchesOn = !launchesOn; launchFeed.setEnabled(launchesOn); if (launchesOn) needGlobeOrMap(); }
            if (IsKeyPressed(KEY_F7)) { decayOn = !decayOn; if (decayOn) needGlobeOrMap(); }
            if (IsKeyPressed(KEY_APOSTROPHE)) setTactical(!opts.tactical);
            if (IsKeyPressed(KEY_LEFT_BRACKET)) { opts.milFilter = (opts.milFilter + 1) % 3; pushBanner(opts.milFilter == 0 ? "Showing all aircraft and ships" : opts.milFilter == 1 ? "Showing civilian aircraft and ships only" : "Showing military aircraft and ships only", Color{ 255, 150, 80, 255 }); }
            if (IsKeyPressed(KEY_SEMICOLON)) { overlaysOpen = !overlaysOpen; if (overlaysOpen) layersOpen = settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = alertsOpen = approachOpen = false; }
            if (IsKeyPressed(KEY_V)) { missionsOpen = !missionsOpen; if (missionsOpen) layersOpen = settingsOpen = eclipsesOpen = false; }
            if (IsKeyPressed(KEY_F9)) { eclipsesOpen = !eclipsesOpen; if (eclipsesOpen) layersOpen = settingsOpen = missionsOpen = false; }
            if (IsKeyPressed(KEY_F8)) { opts.passAlerts = !opts.passAlerts; pushBanner(opts.passAlerts ? (station.set ? "Pass alerts on" : "Pass alerts on - right-click to set your ground station") : "Pass alerts off", { 90, 200, 120, 255 }); }
            if (IsKeyPressed(KEY_BACKSLASH) && satMode && selected >= 0) toggleFavourite(selected);
            if (IsKeyPressed(KEY_F1)) helpOpen = !helpOpen;
            if (IsKeyPressed(KEY_F2)) { settingsOpen = !settingsOpen; layersOpen = presetsOpen = false; }
            if (IsKeyPressed(KEY_F10)) { presetsOpen = !presetsOpen; if (presetsOpen) layersOpen = settingsOpen = false; }
            if (IsKeyPressed(KEY_F11)) { tourActive = !tourActive; if (tourActive) { tourTimer = 0.0; applyHighlight(tourIndex); } }
            if (IsKeyPressed(KEY_F)) {
                if (mode == Mode::Globe && selected >= 0) { follow = !follow; if (follow) distGoal = std::min(distGoal, 3.0f); }
                else if (mode == Mode::Map && selected >= 0) follow = !follow;
                else if (mode == Mode::Sky && selected >= 0) follow = !follow;
                else if (mode == Mode::Solar && selBody >= 0) followBody = !followBody;
                else if (mode == Mode::Galaxy && selGal >= 0) { followGal = !followGal; if (followGal) galCam.tgoal = gal[selGal].pos; }
            }
            if (IsKeyPressed(KEY_H)) {
                if (mode == Mode::Map && station.set) {
                    mapCentreU = (station.lon + 180.0) / 360.0;
                    const double s = std::sin(station.lat * DEG); mapCentreV = 0.5 - std::log((1 + s) / (1 - s)) / (4 * PI_D);
                    mapWidthPx = std::max(mapWidthPx, (double)screenWidth * 40.0);
                } else if (mode == Mode::Galaxy) { followGal = false; galCam.tgoal = sunGal; galCam.goal = 60.0; }
                else if (mode == Mode::Solar) { followBody = false; solarCam.goal = 6.0; }
            }
            if (IsKeyPressed(KEY_R)) {
                yaw = 0.8f; pitch = 0.45f; distGoal = 22.0f; selected = -1; follow = false; yawV = pitchV = 0;
                solarCam.goal = 11.0; solarCam.pitch = 0.55f; followBody = false; selBody = -1; selMission = -1;
                galCam.goal = 32000.0; galCam.tgoal = { 0, 0, 0 }; galCam.pitch = 0.95f; followGal = false; selGal = -1;
                if (mode == Mode::Map) { mapWidthPx = screenWidth; mapCentreU = 0.5; mapCentreV = 0.42; }
            }
        }
        return false;
    };

    auto handleMouseNavigation = [&]() {
        if (selected < 0) follow = false;
        if (selBody < 0) followBody = false;
        if (selGal < 0) followGal = false;

        dragging = (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) && !ui.pressedOnUi;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            dragDist = 0.0f; yawV = pitchV = solarCam.yawV = solarCam.pitchV = galCam.yawV = galCam.pitchV = 0.0f;
        }
        if (dragging) { const Vector2 d = GetMouseDelta(); dragDist += std::fabs(d.x) + std::fabs(d.y); }
        wheelDelta = (searching || ui.overUi) ? 0.0f : GetMouseWheelMove();
        if (mode == Mode::Globe) {
            applyOrbitDrag(yaw, pitch, yawV, pitchV);
            if (follow) {
                if (wheelDelta != 0.0f) distGoal *= std::pow(0.9f, wheelDelta);
                distGoal = Clamp(distGoal, 0.025f, 1200.0f);
            } else {
                const float minAlt = opts.seamlessGlobe ? 0.04f : 0.4f;
                float altGoal = std::max(0.001f, distGoal - earthR);
                if (wheelDelta != 0.0f) altGoal *= std::pow(0.85f, wheelDelta);
                altGoal = Clamp(altGoal, minAlt, 1200.0f - earthR);
                distGoal = earthR + altGoal;
                const float handoffAlt = opts.seamlessGlobe ? 0.25f : 0.55f;
                if (wheelDelta > 0.0f && distGoal <= earthR + handoffAlt) switchGlobeToMap();
            }
            dist += (distGoal - dist) * (1.0f - std::exp(-14.0f * frameSeconds));
        } else if (mode == Mode::Solar) {
            applyOrbitDrag(solarCam.yaw, solarCam.pitch, solarCam.yawV, solarCam.pitchV);
            if (wheelDelta != 0.0f) solarCam.goal *= std::pow(0.88, wheelDelta);
            solarCam.goal = Clamp(solarCam.goal, 0.0008, 600.0);
            solarCam.dist += (solarCam.goal - solarCam.dist) * (1.0 - std::exp(-12.0 * frameSeconds));
        } else if (mode == Mode::Galaxy) {
            applyOrbitDrag(galCam.yaw, galCam.pitch, galCam.yawV, galCam.pitchV);
            if (wheelDelta != 0.0f) galCam.goal *= std::pow(0.88, wheelDelta);
            galCam.goal = Clamp(galCam.goal, 2.0, 4.0e6);
            galCam.dist += (galCam.goal - galCam.dist) * (1.0 - std::exp(-12.0 * frameSeconds));
            {
                const Vector3 dv = Vector3Subtract(galCam.tgoal, galCam.target);
                const float len = Vector3Length(dv);
                if (len > 1e-6f) {
                    const float step = std::min(len, std::max(len * (1.0f - std::exp(-9.0f * frameSeconds)), (float)galCam.dist * 1.5f * frameSeconds));
                    galCam.target = Vector3Add(galCam.target, Vector3Scale(dv, step / len));
                }
            }
        } else if (mode == Mode::Sky) {
            if (dragging && !searching) {
                const Vector2 d = GetMouseDelta();
                const float sens = skyFov * (float)DEG / screenHeight;
                skyAz -= d.x * sens;
                skyEl = Clamp(skyEl + d.y * sens, -0.25f, 1.5707f);
                follow = false;
            }
            if (wheelDelta != 0.0f) skyFov = Clamp(skyFov * std::pow(0.9f, wheelDelta), 8.0f, 170.0f);
        } else {
            if (dragging && !searching) {
                const Vector2 d = GetMouseDelta();
                mapCentreU -= d.x / mapWidthPx; mapCentreV -= d.y / mapWidthPx;
                follow = false;
            }
            if (wheelDelta < 0.0f && mapWidthPx <= screenWidth * 1.001) {
                switchMapToGlobe();
                return;
            }
            if (wheelDelta != 0.0f) {
                const Vector2 m = GetMousePosition();
                const double uAt = mapCentreU + (m.x - screenWidth * 0.5) / mapWidthPx, vAt = mapCentreV + (m.y - screenHeight * 0.5) / mapWidthPx;
                mapWidthPx = std::min(std::max(mapWidthPx * std::pow(1.3, (double)wheelDelta), (double)screenWidth), 256.0 * std::pow(2.0, 19));
                mapCentreU = uAt - (m.x - screenWidth * 0.5) / mapWidthPx; mapCentreV = vAt - (m.y - screenHeight * 0.5) / mapWidthPx;
            }
        }

    };

    auto updateSatellitePositions = [&]() {
        auto propagateOne = [&](size_t i) {
            Entity& e = entities[i];
            const Vec3d p = e.orbit.positionAt(simTime);
            e.pos = toRender(p);
            const double r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            e.altKm = r - earth.radiusKm;
            satEciLon[i] = std::atan2(p.y, p.x);
            satMercY[i] = mercatorWorldY(std::asin(p.z / r) / DEG);
        };
        if (satMode) {
            // Satellites barely move between frames, so when the view cannot show it the bulk update runs a few times a second.
            double step = 0.0;
            if (mode == Mode::Globe && dist > 6.0f && !follow) step = 0.5;
            else if (mode == Mode::Map && mapWidthPx / screenWidth < 4.0) step = 0.5;
            else if (mode == Mode::Sky) step = 0.1;
            if (std::fabs(simTime - lastPropT) >= step) {
                lastPropT = simTime;
                const size_t n = entities.size();
                auto propagateRange = [&](size_t a, size_t b) { for (size_t i = a; i < b; ++i) propagateOne(i); };
                workerPool.parallel_for(n, nThreads, propagateRange);
            } else if (selected >= 0) propagateOne((size_t)selected);  // the selection always moves smoothly
        } else if (selected >= 0) propagateOne((size_t)selected);
    };

    auto updateAstronomy = [&]() {
        daysSinceJ2000 = simTime / 86400.0 - 10957.5;
        earthRotationAngle = 2.0 * PI_D * std::fmod(0.7790572732640 + 1.00273781191135448 * daysSinceJ2000, 1.0);
        earthModel.transform = MatrixRotateY((float)earthRotationAngle);
        sunDirection = sunDirEci(simTime);
        sunSceneDirection = Vector3Normalize(toRender(sunDirection));
        moonScenePosition = toRender(moonPos(daysSinceJ2000));
        moonModel.transform = MatrixTranslate(moonScenePosition.x, moonScenePosition.y, moonScenePosition.z);
        sunDirectionEarthFixed = Vec3d{ sunDirection.x * std::cos(earthRotationAngle) + sunDirection.y * std::sin(earthRotationAngle), -sunDirection.x * std::sin(earthRotationAngle) + sunDirection.y * std::cos(earthRotationAngle), sunDirection.z };

    };

    auto updateCameraAndObserverFrame = [&]() {
        cam = Camera3D{};
        vp = MatrixIdentity();
        nearP = 0.01f;
        fwd = Vector3{ 0, 0, -1 };

        skyObs = station.set ? station : Station{ true, 0.0, 0.0 };
        skyE = { 1, 0, 0 }; skyN = { 0, 1, 0 }; skyU = { 0, 0, 1 }; obsPos = { 0, 0, 0 };
        sunAltDeg = 0.0; skyK = 1.0;
        fx = 0; fy = 1; fz = 0; rxv = 1; ryv = 0; ux = 0; uy = 0; uz = 1;
        if (mode == Mode::Sky) {
            const double lat = skyObs.lat * DEG, lamL = skyObs.lon * DEG + earthRotationAngle;
            skyE = { -std::sin(lamL), std::cos(lamL), 0.0 };
            skyN = { -std::sin(lat) * std::cos(lamL), -std::sin(lat) * std::sin(lamL), std::cos(lat) };
            skyU = { std::cos(lat) * std::cos(lamL), std::cos(lat) * std::sin(lamL), std::sin(lat) };
            obsPos = stationEci(skyObs, earthRotationAngle, earth.radiusKm);
            sunAltDeg = std::asin(std::max(-1.0, std::min(1.0, sunDirection.x * skyU.x + sunDirection.y * skyU.y + sunDirection.z * skyU.z))) / DEG;
            if (follow && selected >= 0) {
                const Vector3& q = entities[selected].pos;
                const Vec3d r{ q.x / kSceneUnitsPerKm - obsPos.x, -q.z / kSceneUnitsPerKm - obsPos.y, q.y / kSceneUnitsPerKm - obsPos.z };
                const double e = r.x * skyE.x + r.y * skyE.y + r.z * skyE.z, n = r.x * skyN.x + r.y * skyN.y + r.z * skyN.z, u = r.x * skyU.x + r.y * skyU.y + r.z * skyU.z;
                skyAz = (float)std::atan2(e, n); skyEl = (float)std::asin(u / std::sqrt(e * e + n * n + u * u));
            }
            skyAz = (float)std::fmod((double)skyAz, 2.0 * PI_D);
            skyK = (screenHeight * 0.5) / (2.0 * std::tan(skyFov * DEG / 4.0));
            const double cA = std::cos(skyAz), sA = std::sin(skyAz), cE = std::cos(skyEl), sE = std::sin(skyEl);
            fx = cE * sA; fy = cE * cA; fz = sE; rxv = cA; ryv = -sA; ux = -sE * sA; uy = -sE * cA; uz = cE;
            {
                const double T = (simTime / 86400.0 - 10957.5) / 36525.0, as = DEG / 3600.0;
                const double ze = (2306.2181 * T + 0.30188 * T * T + 0.017998 * T * T * T) * as, zz = (2306.2181 * T + 1.09468 * T * T + 0.018203 * T * T * T) * as,
                             th = (2004.3109 * T - 0.42665 * T * T - 0.041833 * T * T * T) * as;
                const double cz = std::cos(zz), sz = std::sin(zz), ct = std::cos(th), st = std::sin(th), cze = std::cos(ze), sze = std::sin(ze);
                skyP[0][0] = cze * ct * cz - sze * sz; skyP[0][1] = -sze * ct * cz - cze * sz; skyP[0][2] = -st * cz;
                skyP[1][0] = cze * ct * sz + sze * cz; skyP[1][1] = -sze * ct * sz + cze * cz; skyP[1][2] = -st * sz;
                skyP[2][0] = cze * st;                 skyP[2][1] = -sze * st;                 skyP[2][2] = ct;
            }
        }


        if (mode == Mode::Globe) {
            if (selected >= 0 && follow) lastGoal = entities[selected].pos;
            followBlend = Clamp(followBlend + (follow ? 1.0f : -1.0f) * frameSeconds * 2.5f, 0.0f, 1.0f);
            camTarget = Vector3Scale(lastGoal, followBlend * followBlend * (3.0f - 2.0f * followBlend));
            const float surfClearance = follow ? dist : std::max(0.005f, dist - earthR);
            nearP = Clamp(surfClearance * 0.12f, 0.001f, 0.05f);
            applyCamera(Vector3Add(camTarget, { dist * std::cos(pitch) * std::sin(yaw), dist * std::sin(pitch), dist * std::cos(pitch) * std::cos(yaw) }), camTarget, nearP, 3000.0);
            fwd = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
            SetShaderValue(earthSh, earthSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(earthSh, earthViewPosLoc, &cam.position, SHADER_UNIFORM_VEC3);
            SetShaderValue(atmoSh, atmosphereSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(atmoSh, atmosphereViewPosLoc, &cam.position, SHADER_UNIFORM_VEC3);
            SetShaderValue(atmoSh, atmospherePlanetRLoc, &earthR, SHADER_UNIFORM_FLOAT);
            SetShaderValue(moonSh, moonSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            { const Vector3 ez{ 0, 0, 0 }; SetShaderValue(moonSh, moonEarthPosLoc, &ez, SHADER_UNIFORM_VEC3); SetShaderValue(moonSh, moonEarthRLoc, &earthR, SHADER_UNIFORM_FLOAT); }
            {
                const Vector3 so = Vector3Normalize(Vector3{ (float)sunDirectionEarthFixed.x, (float)sunDirectionEarthFixed.z, (float)-sunDirectionEarthFixed.y });
                const float cT = (float)std::fmod(simTime / 86400.0 * 0.9, 500.0), cA = opts.showClouds ? 1.0f : 0.0f, sp = opts.showSpecular ? 1.0f : 0.0f;
                SetShaderValue(earthSh, earthSunObjectLoc, &so, SHADER_UNIFORM_VEC3);
                SetShaderValue(earthSh, earthCloudTimeLoc, &cT, SHADER_UNIFORM_FLOAT);
                SetShaderValue(cirrusSh, cirrusSunLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
                SetShaderValue(cirrusSh, cirrusViewLoc, &cam.position, SHADER_UNIFORM_VEC3);
                SetShaderValue(cirrusSh, cirrusTimeLoc, &cT, SHADER_UNIFORM_FLOAT);
                { const float tmv = (float)std::fmod(GetTime(), 3600.0); SetShaderValue(earthSh, earthTmLoc, &tmv, SHADER_UNIFORM_FLOAT); }
                SetShaderValue(earthSh, earthCloudAmountLoc, &cA, SHADER_UNIFORM_FLOAT);
                SetShaderValue(earthSh, earthSpecularLoc, &sp, SHADER_UNIFORM_FLOAT);
                SetShaderValue(earthSh, earthNightLightsLoc, &nightAmt, SHADER_UNIFORM_FLOAT);
                const float eclOn = Vector3DotProduct(Vector3Normalize(moonScenePosition), Vector3Normalize(sunSceneDirection)) > 0.90f ? 1.0f : 0.0f;
                SetShaderValue(earthSh, earthMoonPosLoc, &moonScenePosition, SHADER_UNIFORM_VEC3);
                SetShaderValue(earthSh, earthEclipseOnLoc, &eclOn, SHADER_UNIFORM_FLOAT);
                SetShaderValue(cirrusSh, cirrusMoonPosLoc, &moonScenePosition, SHADER_UNIFORM_VEC3);
                SetShaderValue(cirrusSh, cirrusEclipseOnLoc, &eclOn, SHADER_UNIFORM_FLOAT);
            }
        } else if (mode == Mode::Solar) {
            const double T = (simTime / 86400.0 - 10957.5) / 36525.0;
            for (int i = 0; i < NPLANETS; ++i) { bodyPos[i] = planetPos(i, T); Vec3d precise; if (planetTracks.position(i, simTime, precise)) bodyPos[i] = precise; }
            bodyPos[BODY_HALLEY] = smallBodyPos(halleyBody, T);
            bodyPos[BODY_SUN] = { 0, 0, 0 };
            for (size_t k = 0; k < helioMissions.size(); ++k) bodyPos[BODY_MISSION0 + k] = missions[helioMissions[k]].at(simTime);
            Vector3 goal{ 0, 0, 0 };
            if (selBody >= 0 && followBody) goal = { (float)bodyPos[selBody].x, (float)bodyPos[selBody].z, (float)-bodyPos[selBody].y };
            {
                const Vector3 dv = Vector3Subtract(goal, solarCam.target);
                const float len = Vector3Length(dv);
                if (len > 1e-9f) {
                    const float step = std::min(len, std::max(len * (1.0f - std::exp(-8.0f * frameSeconds)), (float)solarCam.dist * 1.5f * frameSeconds));
                    solarCam.target = Vector3Add(solarCam.target, Vector3Scale(dv, step / len));
                }
            }
            const float d = (float)solarCam.dist;

            applyCamera({ d * std::cos(solarCam.pitch) * std::sin(solarCam.yaw), d * std::sin(solarCam.pitch), d * std::cos(solarCam.pitch) * std::cos(solarCam.yaw) }, { 0, 0, 0 }, d * 0.001, d * 1000.0 + 1000.0);
            fwd = Vector3Normalize(Vector3Negate(cam.position));
        } else if (mode == Mode::Galaxy) {
            const float d = (float)galCam.dist;
            applyCamera({ d * std::cos(galCam.pitch) * std::sin(galCam.yaw), d * std::sin(galCam.pitch), d * std::cos(galCam.pitch) * std::cos(galCam.yaw) }, { 0, 0, 0 }, d * 0.001, d * 1000.0 + 1.0e7);
            fwd = Vector3Normalize(Vector3Negate(cam.position));
        }

    };

    auto projectSatellitesAndFindHover = [&]() {
        hovered = -1; hovBody = -1; hovGal = -1; hoveredAc = -1; hoveredShip = -1;
        mouse = GetMousePosition();
        pickOk = !searching && !ui.overUi && (dragDist < 5.0f || !dragging);

        if (mode == Mode::Map) {
            const double halfV = screenHeight * 0.5 / mapWidthPx;
            if (halfV < 0.5) mapCentreV = std::min(std::max(mapCentreV, halfV), 1.0 - halfV); else mapCentreV = 0.5;
            mapCentreU -= std::floor(mapCentreU);
            if (follow && selected >= 0) {
                const Vector3& q = entities[selected].pos;
                const double rx = q.x, ry = -q.z, rz = q.y;
                const double lat = std::asin(rz / std::sqrt(rx * rx + ry * ry + rz * rz)) / DEG, lon = (std::atan2(ry, rx) - earthRotationAngle) / DEG;
                mapCentreU = (lon + 180.0) / 360.0; mapCentreV = mercatorWorldY(lat);
            }
        }
        if (satMode) {
            for (size_t i = 0; i < entities.size(); ++i) {
                bool hideConst = (entities[i].kind == Kind::Constellation && !showConstellation);
                if (opts.satCategory == 2 || opts.satCategory == 5) hideConst = false;
                const bool hide = (hideConst || !orbitOn(entities[i]) || !matchesSatCategory(entities[i], opts.satCategory)) && (int)i != selected;
                if (mode == Mode::Sky) {
                    const Vector3& q = entities[i].pos;
                    const Vec3d sp{ q.x / kSceneUnitsPerKm, -q.z / kSceneUnitsPerKm, q.y / kSceneUnitsPerKm }, r{ sp.x - obsPos.x, sp.y - obsPos.y, sp.z - obsPos.z };
                    double e, n, u;
                    toHorizontalFrame(r, e, n, u);
                    const double rng = std::sqrt(e * e + n * n + u * u);
                    bool ok = u > 0.0 && projectSkyDirection(e / rng, n / rng, u / rng, screenPositions[i]);
                    vis[i] = !hide && ok && screenPositions[i].x > -20 && screenPositions[i].x < screenWidth + 20 && screenPositions[i].y > -20 && screenPositions[i].y < screenHeight + 20;
                    skyLit[i] = sunlit(sp, sunDirection, earth.radiusKm) ? 1 : 0;
                } else if (mode == Mode::Map) {
                    double du2 = ((satEciLon[i] - earthRotationAngle) / DEG + 180.0) / 360.0 - mapCentreU; du2 -= std::floor(du2 + 0.5);
                    screenPositions[i] = { (float)(screenWidth * 0.5 + du2 * mapWidthPx), (float)(screenHeight * 0.5 + (satMercY[i] - mapCentreV) * mapWidthPx) };
                    vis[i] = !hide && screenPositions[i].x > -20 && screenPositions[i].x < screenWidth + 20 && screenPositions[i].y > -20 && screenPositions[i].y < screenHeight + 20;
                } else {
                    const bool front = Vector3DotProduct(Vector3Subtract(entities[i].pos, cam.position), fwd) > 0.0f;
                    vis[i] = !hide && front && !occludedByBody(cam.position, entities[i].pos, earthR);
                    screenPositions[i] = projectToScreen(entities[i].pos);
                    if (mode == Mode::Globe && vis[i]) {  // satellites in Earth's shadow go dark
                        const Vector3& q = entities[i].pos;
                        skyLit[i] = sunlit(Vec3d{ q.x / kSceneUnitsPerKm, -q.z / kSceneUnitsPerKm, q.y / kSceneUnitsPerKm }, sunDirection, earth.radiusKm) ? 1 : 0;
                    }
                }
            }
            if (pickOk) {
                float best = 14.0f * 14.0f;
                for (size_t i = 0; i < entities.size(); ++i) {
                    if (!vis[i]) continue;
                    float dx = screenPositions[i].x - mouse.x, dy = screenPositions[i].y - mouse.y, d2 = dx * dx + dy * dy;
                    if (d2 < best) { best = d2; hovered = (int)i; }
                }
            }
        }

    };

    auto refreshMapDataLayers = [&]() {
        steadyNow = steadySeconds();
        ais.setStreamKey(opts.aisKey);
        if (mode == Mode::Map) {
            double lat0, lon0, lat1, lon1, latC, lonC;
            screenToLatLon(0, 0, lat0, lon0); screenToLatLon(screenWidth, screenHeight, lat1, lon1); screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, latC, lonC);
            if (adsb.enabled()) {
                AdsbRegion reg;
                reg.valid = true; reg.cLat = latC; reg.cLon = lonC;
                reg.minLat = std::min(lat0, lat1); reg.maxLat = std::max(lat0, lat1);
                reg.minLon = lon0 <= lon1 ? lon0 : -180.0; reg.maxLon = lon0 <= lon1 ? lon1 : 180.0;
                const double a1 = latC * DEG, a2 = lat0 * DEG, dl = (lon0 - lonC) * DEG;
                reg.halfDiagNm = std::acos(Clamp((float)(std::sin(a1) * std::sin(a2) + std::cos(a1) * std::cos(a2) * std::cos(dl)), -1.0f, 1.0f)) * 3440.065;
                adsb.setRegion(reg);
            } else adsb.setRegion(AdsbRegion{});
            if (shipsOn) {  // the aisstream.io subscription follows what is on screen
                AisRegion ar;
                ar.valid = true;
                ar.minLat = std::min(lat0, lat1); ar.maxLat = std::max(lat0, lat1);
                ar.minLon = lon0 <= lon1 ? lon0 : lonC - 30.0; ar.maxLon = lon0 <= lon1 ? lon1 : lonC + 30.0;
                ais.setRegion(ar);
                static bool hinted = false;  // once per run: explain why ships are missing outside the Baltic
                if (!hinted && opts.aisKey.empty() && WebSocketClient::available() && !(latC > 53.0 && latC < 67.0 && lonC > 8.0 && lonC < 32.0)) {
                    hinted = true;
                    pushBanner("Ships outside the Baltic need a free aisstream.io key: Settings > Ships", Color{ 255, 128, 60, 255 });
                }
            } else ais.setRegion(AisRegion{});
            WeatherRequest wr;
            wr.valid = wxProbe || opts.windOn;
            wr.cLat = latC; wr.cLon = lonC; wr.minLat = std::min(lat0, lat1); wr.maxLat = std::max(lat0, lat1);
            wr.minLon = lon0 <= lon1 ? lon0 : -180.0; wr.maxLon = lon0 <= lon1 ? lon1 : 180.0; wr.wantGrid = opts.windOn;
            wx.setEnabled(wr.valid);
            wx.setRequest(wr);

            float bestAc = 13.0f * 13.0f, bestShip = 13.0f * 13.0f;
            const double acT0 = GetTime();
            if (adsb.enabled() || replayOn) {
                if (replayOn) aircraftList = aircraftAtReplay();
                else if (adsb.version() != acVer) { aircraftList = adsb.snapshot(); acVer = adsb.version(); }
                aircraftScreen.resize(aircraftList.size()); aircraftLatLon.resize(aircraftList.size());
                for (size_t i = 0; i < aircraftList.size(); ++i) {
                    const Aircraft& a = aircraftList[i];
                    double lat = a.lat, lon = a.lon;
                    const double age = std::min(steadyNow - a.stamp, 60.0);
                    if (!a.ground && a.gs > 1.0 && age > 0.0) {
                        const double nm = a.gs * age / 3600.0, trk = a.track * DEG;
                        lat += nm * std::cos(trk) / 60.0;
                        lon += nm * std::sin(trk) / (60.0 * std::max(0.05, std::cos(lat * DEG)));
                    }
                    aircraftLatLon[i] = { lat, lon };
                    aircraftScreen[i] = latLonToScreen(lat, lon);
                    if (pickOk && passesAircraftFilter(a)) {
                        const float dx = aircraftScreen[i].x - mouse.x, dy = aircraftScreen[i].y - mouse.y, d2 = dx * dx + dy * dy;
                        if (d2 < bestAc) { bestAc = d2; hoveredAc = (int)i; }
                    }
                }
            }
            profAdd(5, acT0);
            if (shipsOn || replayOn) {
                if (replayOn) ships = shipsAtReplay();
                else if (ais.version() != shipVer) { ships = ais.snapshot(); shipVer = ais.version(); }
                shipScreen.resize(ships.size()); shipLatLon.resize(ships.size());
                for (size_t i = 0; i < ships.size(); ++i) {
                    const Vessel& v = ships[i];
                    double lat = v.lat, lon = v.lon;
                    const double age = std::min(steadyNow - v.stamp, 600.0);
                    if (v.sog >= 0.5 && age > 0.0) {
                        const double nm = v.sog * age / 3600.0, trk = v.cog * DEG;
                        lat += nm * std::cos(trk) / 60.0;
                        lon += nm * std::sin(trk) / (60.0 * std::max(0.05, std::cos(lat * DEG)));
                    }
                    shipLatLon[i] = { lat, lon };
                    shipScreen[i] = latLonToScreen(lat, lon);
                    if (pickOk && passesShipFilter(v)) {
                        const float dx = shipScreen[i].x - mouse.x, dy = shipScreen[i].y - mouse.y, d2 = dx * dx + dy * dy;
                        if (d2 < bestShip) { bestShip = d2; hoveredShip = (int)i; }
                    }
                }
            }
            {
                auto d2 = [&](Vector2 a) { return (a.x - mouse.x) * (a.x - mouse.x) + (a.y - mouse.y) * (a.y - mouse.y); };
                float dSat = hovered >= 0 ? d2(screenPositions[hovered]) : 1e9f, dAc = hoveredAc >= 0 ? bestAc : 1e9f, dSh = hoveredShip >= 0 ? bestShip : 1e9f;
                const float m = std::min(dSat, std::min(dAc, dSh));
                if (dSat != m) hovered = -1;
                if (dAc != m) hoveredAc = -1;
                if (dSh != m) hoveredShip = -1;
            }
        } else { adsb.setRegion(AdsbRegion{}); ais.setRegion(AisRegion{}); wx.setEnabled(false); wx.setRequest(WeatherRequest{}); }

    };

    auto pickSolarAndGalaxyObjects = [&]() {
        hovMission = -1;
        if (mode == Mode::Globe && pickOk && hovered < 0) {
            float best = 14.0f * 14.0f;
            for (int mi : earthMissions) {
                const Mission& m = missions[mi];
                if (!missionShown(mi) || !m.covers(simTime)) continue;
                const Vector3 p = missionScenePos(m, simTime);
                if (Vector3DotProduct(Vector3Subtract(p, cam.position), fwd) <= 0.0f || occludedByBody(cam.position, p, earthR)) continue;
                const Vector2 s = projectToScreen(p);
                const float dx = s.x - mouse.x, dy = s.y - mouse.y, d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; hovMission = mi; }
            }
        }
        bodyScr.clear();
        if (mode == Mode::Solar) {
            bodyScr.resize(bodyPos.size());
            float best = 15.0f * 15.0f;
            for (size_t i = 0; i < bodyPos.size(); ++i) {
                float w; bodyScr[i] = projectToScreen(solarRelativePosition(bodyPos[i]), &w);
                if (w <= 0 || !pickOk) continue;
                if ((int)i >= BODY_MISSION0 && !missionShown(helioMissions[i - BODY_MISSION0])) continue;
                const float dx = bodyScr[i].x - mouse.x, dy = bodyScr[i].y - mouse.y, d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; hovBody = (int)i; }
            }
        }

        galScr.clear();
        if (mode == Mode::Galaxy) {
            galScr.resize(gal.size());
            float best = 13.0f * 13.0f;
            for (size_t i = 0; i < gal.size(); ++i) {
                float w; galScr[i] = projectToScreen(Vector3Subtract(gal[i].pos, galCam.target), &w);
                if (w <= 0 || !pickOk) continue;
                if (gal[i].kind == 0 && galCam.dist > 5000.0) continue;
                const float dx = galScr[i].x - mouse.x, dy = galScr[i].y - mouse.y, d2 = dx * dx + dy * dy;
                if (d2 < best) { best = d2; hovGal = (int)i; }
            }
        }

    };

    auto handleClicks = [&]() {
        if (!searching && !ui.pressedOnUi && IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && dragDist < 5.0f) {
            if (satMode) {
                if (mode == Mode::Globe && hovMission >= 0 && hovered < 0) { selMission = hovMission; selected = -1; }
                else { selected = hovered; selMission = -1; }
                selectedAc = (mode == Mode::Map && hoveredAc >= 0) ? aircraftList[hoveredAc].hex : std::string();
                selectedShip = (mode == Mode::Map && hoveredShip >= 0) ? ships[hoveredShip].mmsi : 0;
            }
            else if (mode == Mode::Solar) selBody = hovBody;
            else selGal = hovGal;
        }
        if (!searching && !ui.pressedOnUi && !ui.overUi && IsMouseButtonReleased(MOUSE_BUTTON_RIGHT) && dragDist < 5.0f && satMode && mode != Mode::Sky) {
            if (mode == Mode::Map) {
                double la, lo; screenToLatLon(mouse.x, mouse.y, la, lo);
                setStation(la, lo);
            } else {
                const Ray ray = GetScreenToWorldRay(mouse, cam);
                const float b = Vector3DotProduct(ray.position, ray.direction), c = Vector3DotProduct(ray.position, ray.position) - earthR * earthR;
                const float disc = b * b - c;
                if (disc >= 0.0f) {
                    const Vector3 hit = Vector3Add(ray.position, Vector3Scale(ray.direction, -b - std::sqrt(disc)));
                    const double rx = hit.x, ry = -hit.z, rz = hit.y;
                    double lon = std::fmod((std::atan2(ry, rx) - earthRotationAngle) / DEG, 360.0);
                    if (lon > 180.0) lon -= 360.0; else if (lon < -180.0) lon += 360.0;
                    setStation(std::asin(rz / earthR) / DEG, lon);
                }
            }
        }

    };

    auto updatePassPredictions = [&]() {
        const int cfg = opts.passHours * 10 + opts.passMinEl;
        if (selected >= 0 && station.set && (passSel != selected || passVer != stationVer || passCfg != cfg || std::fabs(simTime - passT) > 1800.0)) {
            passes = computePasses(entities[selected], station, simTime, earth.radiusKm, kPassHours[opts.passHours], 8, kMinElDeg[opts.passMinEl] * DEG);
            passSel = selected; passVer = stationVer; passT = simTime; passCfg = cfg;
        }

    };

    auto drawGlobeScene = [&]() {
        drawStarBackdrop(cam.position);
        if (Vector3DotProduct(sunSceneDirection, fwd) > 0.0f) {
            Vector2 p = projectToScreen(Vector3Add(cam.position, Vector3Scale(sunSceneDirection, 100.0f)));
            DrawCircleGradient((int)p.x, (int)p.y, 90, Fade({ 255, 235, 190, 255 }, 0.55f), BLANK);
            DrawCircleGradient((int)p.x, (int)p.y, 26, Fade({ 255, 250, 235, 255 }, 0.9f), BLANK);
        }
        rlSetClipPlanes(nearP, 3000.0);
        BeginMode3D(cam);
        DrawModel(earthModel, { 0, 0, 0 }, 1.0f, WHITE);
        if (opts.seamlessGlobe && dist < earthR + 1.5f && !follow) {
            if (!tilesStarted) { tiles.start(); tilesStarted = true; }
            tiles.beginFrame((unsigned)frame);
            const int gLayer = opts.baseMap == 3 && modisLayer >= 0 ? modisLayer : osmLayer;
            globeTileRenderer.draw(tiles, gLayer, opts.baseMap == 1, globeTileSh, globeTileSunLoc, globeTileAlphaLoc, globeTileDarkLoc,
                                   sunSceneDirection, cam.position, cam.target, earthR, earthRotationAngle, 1.0f);
            tiles.evict();
        }
        DrawModel(moonModel, { 0, 0, 0 }, 1.0f, WHITE);
        for (size_t i = 0; i < entities.size(); ++i) {
            const Entity& e = entities[i];
            bool sel = (int)i == selected;
            if (!sel && !(showOrbits && e.labeled)) continue;
            Color c = sel ? Color{ 255, 255, 255, 255 } : Color{ e.color.r, e.color.g, e.color.b, 110 };
            drawOrbitPath(e, simTime, c);
        }
        if (selected >= 0) {
            const Entity& e = entities[selected];
            if (showTrack) drawGroundTrack(e, simTime, earth.radiusKm, { 255, 220, 90, 255 });
            DrawLine3D(e.pos, Vector3Scale(Vector3Normalize(e.pos), earthR), Fade(WHITE, 0.5f));
            if (e.orbit.useSgp4) {  // a glowing comet trail over the part of the orbit just flown, tapering and fading with age
                const double span = e.orbit.period() * 0.20;
                const int M = 40;
                const Color tc = { 150, 215, 255, 255 };
                BeginBlendMode(BLEND_ADDITIVE);
                Vector3 pv = e.pos;
                for (int k = 1; k <= M; ++k) {
                    const Vector3 cur = toRender(e.orbit.positionAt(simTime - span * k / M));
                    const float f0 = 1.0f - (float)(k - 1) / M, f1 = 1.0f - (float)k / M;
                    const float px = Vector3Distance(cam.position, pv) * 0.0032f;
                    DrawCylinderEx(pv, cur, px * (0.25f + 0.75f * f0), px * (0.25f + 0.75f * f1), 5, Fade(tc, 0.50f * f0 * f0));
                    DrawCylinderEx(pv, cur, px * (0.7f + 1.6f * f0), px * (0.7f + 1.6f * f1), 5, Fade(tc, 0.10f * f0 * f0));   // soft outer glow
                    pv = cur;
                }
                EndBlendMode();
            }

            // Line-of-sight satellite footprint horizon circle
            const float satDist = Vector3Length(e.pos);
            if (satDist > earthR * 1.001f) {
                const float cosTheta = earthR / satDist;
                const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
                const Vector3 u = Vector3Normalize(e.pos);
                Vector3 v1 = std::fabs(u.y) < 0.9f ? Vector3CrossProduct(u, { 0, 1, 0 }) : Vector3CrossProduct(u, { 1, 0, 0 });
                v1 = Vector3Normalize(v1);
                const Vector3 v2 = Vector3CrossProduct(u, v1);
                const float rRing = earthR * 1.0015f;
                const Vector3 centerPt = Vector3Scale(u, rRing * cosTheta);
                const float ringRadius = rRing * sinTheta;
                Vector3 prevPt{};
                for (int k = 0; k <= 64; ++k) {
                    const float a = k * 2.0f * (float)PI / 64.0f;
                    const Vector3 curPt = Vector3Add(centerPt, Vector3Add(Vector3Scale(v1, ringRadius * std::cos(a)), Vector3Scale(v2, ringRadius * std::sin(a))));
                    if (k > 0) DrawLine3D(prevPt, curPt, Fade({ 130, 220, 255, 255 }, 0.70f));
                    prevPt = curPt;
                }
            }
        }
        if (station.set) {
            const Vector3 gp = toRender(stationEci(station, earthRotationAngle, earth.radiusKm * 1.002));
            DrawSphere(gp, std::max(0.004f, dist * 0.0028f), { 90, 255, 140, 255 });
            if (selected >= 0 && lookAngles(station, Vec3d{ entities[selected].pos.x / kSceneUnitsPerKm, -entities[selected].pos.z / kSceneUnitsPerKm, entities[selected].pos.y / kSceneUnitsPerKm }, earthRotationAngle, earth.radiusKm).el > 0.0)
                DrawLine3D(gp, entities[selected].pos, { 90, 255, 140, 255 });
        }
        for (int mi : earthMissions) {
            if (!missionShown(mi)) continue;
            const Mission& m = missions[mi];
            const bool sel = selMission == mi, hov = hovMission == mi;
            const bool have = m.covers(simTime);
            const double upTo = std::min(simTime, missionEndEff(m));
            const Vector3 nowP = have ? missionScenePos(m, upTo) : Vector3{};
            Vector3 prev = missionScenePos(m, m.t[0]);
            bool passed = false;
            for (size_t i = 1; i < m.t.size(); ++i) {
                const Vector3 cur = missionScenePos(m, m.t[i]);
                if (!passed && m.t[i] > upTo) {
                    if (have) { DrawLine3D(prev, nowP, Fade(m.color, 1.0f)); prev = nowP; }
                    passed = true;
                }
                if (!passed) DrawLine3D(prev, cur, Fade(m.color, sel || hov ? 1.0f : 0.8f));
                else if ((i & 1) == 0) DrawLine3D(prev, cur, Fade(m.color, 0.38f));
                prev = cur;
            }
        }
        selectedModelShown = false;
        if (selected >= 0) {  // close up, the selected satellite is drawn as a 3D model at a constant readable size
            const Entity& e = entities[selected];
            const float d = Vector3Distance(cam.position, e.pos);
            if (d < 4.0f) {
                const Vector3 velocity = Vector3Subtract(toRender(e.orbit.positionAt(simTime + 5.0)), toRender(e.orbit.positionAt(simTime)));
                drawSpacecraftModel(modelKindFor(e.name, e.cat, e.kind == Kind::Ship, e.oclass), spacecraftFrame(e.pos, velocity), d * 0.07f, e.color, (float)GetTime());
                selectedModelShown = true;
            }
        }
        if (opts.showSwaths) space_fx::drawSatelliteSwathsAndISL(entities, selected, earthR, (float)GetTime());
        if (opts.showCorridors) {
            space_fx::drawJetStreamParticles(earthR, earthRotationAngle, (float)GetTime());
            if (adsb.enabled()) space_fx::draw3DFlightCorridors(aircraftList, earthR, earthRotationAngle, dist);
        }
        if (eventsOn) space_fx::drawCycloneVortexes(eventList, earthR, earthRotationAngle, (float)GetTime(), dist);
        if (launchesOn) space_fx::drawLaunchAscents3D(launchList, earthR, earthRotationAngle, simTime, sunSceneDirection, (float)GetTime());
        if (opts.showMagnetosphere) {
            const float kp = hazards.weather().kpOk ? (float)hazards.weather().kp : 2.5f;
            space_fx::drawMagnetosphere(sunSceneDirection, earthR, kp, (float)GetTime(), dist);
        }
        if (opts.showDsn) {
            if (dsnFeed.version() != dsnVer) { dsnVer = dsnFeed.version(); dsnLinks = dsnFeed.links(); }
            dsn_viz::drawDsnBeams3D(dsnLinks, missions, simTime, earthR, earthRotationAngle, (float)GetTime());
        }
        orbSandbox.draw3D(selected >= 0 ? &entities[selected].orbit : nullptr, simTime, kSceneUnitsPerKm);
        if (opts.showClouds) { cirrusModel.transform = earthModel.transform; DrawModel(cirrusModel, { 0, 0, 0 }, 1.0f, WHITE); }
        BeginBlendMode(BLEND_ADDITIVE);
        if (auroraOn && !auroraList.empty()) {
            const float tt = (float)GetTime();
            SetShaderValue(auroraSh, auroraSunLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(auroraSh, auroraViewLoc, &cam.position, SHADER_UNIFORM_VEC3);
            SetShaderValue(auroraSh, auroraTimeLoc, &tt, SHADER_UNIFORM_FLOAT);
            auroraLow.transform = auroraHigh.transform = earthModel.transform;
            const float low = 0.0f, high = 1.0f;
            SetShaderValue(auroraSh, auroraLayerLoc, &low, SHADER_UNIFORM_FLOAT); DrawModel(auroraLow, { 0, 0, 0 }, 1.0f, WHITE);
            SetShaderValue(auroraSh, auroraLayerLoc, &high, SHADER_UNIFORM_FLOAT); DrawModel(auroraHigh, { 0, 0, 0 }, 1.0f, WHITE);
        }
        DrawModel(atmoModel, { 0, 0, 0 }, 1.0f, WHITE);
        EndBlendMode();
        EndMode3D();
    };

    // ---- Tactical view (Map): dimmed map, geodesic range rings and bearing lines, NATO-style track symbols, velocity leaders ----
    const Color tacCiv{ 205, 214, 226, 255 }, tacMil = kMilitaryColor, tacGreen{ 176, 192, 208, 255 };
    static const double kUnitKm[3] = { 1.0, 1.609344, 1.852 };
    static const char* kUnitName[3] = { "km", "mi", "nm" };
    setTactical = [&](bool on) {
        opts.tactical = on;
        if (on) { if (mode != Mode::Map) setMode(Mode::Map); if (!adsb.enabled()) adsb.setEnabled(true); if (!shipsOn) toggleShips(); }
    };
    // The reference point for ranges and bearings: the ground station, or the middle of the screen when none is set.
    auto tacRef = [&](double& lat, double& lon) -> bool {
        if (station.set) { lat = station.lat; lon = station.lon; return true; }
        screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, lat, lon);
        return false;
    };
    auto destPoint = [&](double lat, double lon, double brgDeg, double distKm) -> Vector2 {
        const double d = distKm / 6371.0, b = brgDeg * DEG, la = lat * DEG, lo = lon * DEG;
        const double la2 = std::asin(std::clamp(std::sin(la) * std::cos(d) + std::cos(la) * std::sin(d) * std::cos(b), -1.0, 1.0));
        const double lo2 = lo + std::atan2(std::sin(b) * std::sin(d) * std::cos(la), std::cos(d) - std::sin(la) * std::sin(la2));
        return latLonToScreen(la2 / DEG, lo2 / DEG);
    };
    auto bearingDeg = [&](double lat1, double lon1, double lat2, double lon2) {
        const double p1 = lat1 * DEG, p2 = lat2 * DEG, dl = (lon2 - lon1) * DEG;
        const double y = std::sin(dl) * std::cos(p2), x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
        return std::fmod(std::atan2(y, x) / DEG + 360.0, 360.0);
    };
    // UTM coordinates (Kruger series) for the cursor readout.
    auto toUtm = [](double lat, double lon, int& zone, char& band, double& east, double& north) {
        zone = std::clamp((int)std::floor((lon + 180.0) / 6.0) + 1, 1, 60);
        const double lon0 = (zone - 1) * 6.0 - 180.0 + 3.0;
        const double a = 6378137.0, f = 1.0 / 298.257223563, k0 = 0.9996, n = f / (2.0 - f);
        const double A = a / (1.0 + n) * (1.0 + n * n / 4.0 + n * n * n * n / 64.0);
        const double al[3] = { n / 2.0 - 2.0 * n * n / 3.0 + 5.0 * n * n * n / 16.0, 13.0 * n * n / 48.0 - 3.0 * n * n * n / 5.0, 61.0 * n * n * n / 240.0 };
        const double phi = lat * DEG, lam = (lon - lon0) * DEG, e = std::sqrt(f * (2.0 - f));
        const double t = std::sinh(std::atanh(std::sin(phi)) - e * std::atanh(e * std::sin(phi)));
        const double xi0 = std::atan2(t, std::cos(lam)), eta0 = std::atanh(std::sin(lam) / std::sqrt(1.0 + t * t));
        double xi = xi0, eta = eta0;
        for (int j = 1; j <= 3; ++j) { xi += al[j - 1] * std::sin(2.0 * j * xi0) * std::cosh(2.0 * j * eta0); eta += al[j - 1] * std::cos(2.0 * j * xi0) * std::sinh(2.0 * j * eta0); }
        east = 500000.0 + k0 * A * eta;
        north = k0 * A * xi + (lat < 0 ? 10000000.0 : 0.0);
        band = "CDEFGHJKLMNPQRSTUVWX"[std::clamp((int)std::floor((lat + 80.0) / 8.0), 0, 19)];
    };
    auto fmtDeg = [](double v, bool isLat, double step) -> std::string {
        const char hemi = isLat ? (v < 0 ? 'S' : 'N') : (v < 0 ? 'W' : 'E');
        const double av = std::fabs(v);
        int d = (int)std::floor(av + 1e-9);
        const double rem = (av - d) * 60.0;
        int m = (int)std::floor(rem + 1e-6);
        const int sec = (int)std::lround((rem - m) * 60.0);
        if (step >= 1.0) return std::string(TextFormat("%d\xC2\xB0%c", d, hemi));
        if (step >= 1.0 / 60.0 - 1e-9) return std::string(TextFormat("%d\xC2\xB0%02d'%c", d, m, hemi));
        return std::string(TextFormat("%d\xC2\xB0%02d'%02d\"%c", d, m, sec % 60, hemi));
    };
    // The tactical map's reference layer: a labelled lat/lon graticule, UTM zones and latitude bands, and a scale bar.
    auto drawTacticalGrid = [&]() {
        double la0, lo0, la1, lo1;
        screenToLatLon(0, 0, la0, lo0); screenToLatLon(screenWidth, screenHeight, la1, lo1);
        if (lo1 <= lo0) { lo0 = -180; lo1 = 180; }
        const double latLo = std::min(la0, la1), latHi = std::max(la0, la1);
        static const double steps[] = { 30, 10, 5, 2, 1, 0.5, 0.25, 0.1, 0.05, 1.0 / 60.0 * 2, 1.0 / 60.0, 1.0 / 120.0, 1.0 / 360.0, 1.0 / 720.0 };
        double step = steps[0];
        for (double st : steps) if (st / 360.0 * mapWidthPx >= 120.0) step = st; else break;
        const Color gridC = Fade(Color{ 170, 215, 255, 255 }, 0.34f), textC = Color{ 205, 232, 255, 255 };
        for (double lo = std::ceil(lo0 / step) * step; lo <= lo1; lo += step) {
            const Vector2 a = latLonToScreen(0, lo);
            DrawLineV({ a.x, 0 }, { a.x, screenHeight }, gridC);
            { const std::string t = fmtDeg(lo, false, step); DrawRectangleRec({ a.x + 2, screenHeight - 49.0f, (float)UiMeasure(t.c_str(), 11) + 6, 15 }, Fade(Color{ 2, 8, 16, 255 }, 0.6f)); UiText(t.c_str(), (int)a.x + 5, (int)screenHeight - 47, 11, textC); }
        }
        for (double la = std::ceil(latLo / step) * step; la <= latHi; la += step) {
            const Vector2 a = latLonToScreen(la, 0);
            DrawLineV({ 0, a.y }, { screenWidth, a.y }, gridC);
            { const std::string t = fmtDeg(la, true, step); DrawRectangleRec({ 3, a.y - 15.0f, (float)UiMeasure(t.c_str(), 11) + 6, 15 }, Fade(Color{ 2, 8, 16, 255 }, 0.6f)); UiText(t.c_str(), 6, (int)a.y - 13, 11, textC); }
        }
        // UTM zones (6 degrees wide) and latitude bands (8 degrees tall, letters C to X), while they are wide enough to read.
        if (mapWidthPx / 360.0 * 6.0 >= 70.0) {
            const Color zoneC = Fade(Color{ 255, 220, 120, 255 }, 0.45f);
            for (int z = 0; z <= 60; ++z) {
                const double lo = -180.0 + z * 6.0;
                if (lo < lo0 - 6.0 || lo > lo1 + 6.0) continue;
                const Vector2 a = latLonToScreen(0, lo);
                DrawLineEx({ a.x, 0 }, { a.x, screenHeight }, 1.6f, zoneC);
                const Vector2 m = latLonToScreen(0, lo + 3.0);
                if (z < 60 && m.x > 20 && m.x < screenWidth - 20) UiText(TextFormat("%d", z + 1), (int)m.x - 6, (int)toolbarHeight + 40, 12, Fade(Color{ 255, 220, 120, 255 }, 0.9f));
            }
            for (int b = 0; b <= 20; ++b) {
                const double la = b == 20 ? 84.0 : -80.0 + b * 8.0;
                if (la < latLo - 8.0 || la > latHi + 8.0) continue;
                const Vector2 a = latLonToScreen(la, 0);
                DrawLineEx({ 0, a.y }, { screenWidth, a.y }, 1.6f, zoneC);
                if (b < 20) { const Vector2 m = latLonToScreen(la + 4.0, 0); if (m.y > toolbarHeight + 60 && m.y < screenHeight - 60) UiText(TextFormat("%c", "CDEFGHJKLMNPQRSTUVWX"[b]), (int)screenWidth - 330, (int)m.y - 6, 12, Fade(Color{ 255, 220, 120, 255 }, 0.9f)); }
            }
        }
        // scale bar
        {
            double cLa, cLo;
            screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, cLa, cLo);
            const double u = kUnitKm[std::clamp(opts.units, 0, 2)], mPerPx = 40075016.686 * std::cos(cLa * DEG) / mapWidthPx;
            const double target = 150.0 * mPerPx / (1000.0 * u);
            double nice = 1.0;
            for (double base = 1e-4; base < 1e7; base *= 10.0) for (double m : { 1.0, 2.0, 5.0 }) if (base * m <= target) nice = base * m;
            const float len = (float)(nice * 1000.0 * u / mPerPx), x0 = screenWidth * 0.5f + 330.0f, y0 = screenHeight - 40.0f;
            DrawRectangleRec({ x0 - 6, y0 - 18, len + 12, 34 }, Fade(Color{ 2, 8, 16, 255 }, 0.55f));
            for (int i = 0; i < 4; ++i) DrawRectangleRec({ x0 + len * i / 4.0f, y0 - 2, len / 4.0f, 5 }, (i & 1) ? Fade(WHITE, 0.15f) : Fade(WHITE, 0.9f));
            DrawRectangleLinesEx({ x0, y0 - 2, len, 5 }, 1.0f, WHITE);
            UiText(TextFormat("%g %s", nice, kUnitName[std::clamp(opts.units, 0, 2)]), (int)x0, (int)y0 - 16, 11, WHITE);
        }
    };
    auto tacticalAirSymbol = [&](Vector2 p, float r, bool mil, bool ground, bool sel) {
        const Color col = ground ? Color{ 150, 160, 170, 255 } : mil ? tacMil : Fade(tacCiv, 0.78f);
        if (ground) {
            DrawRectangleV({ p.x - r * 0.5f, p.y - r * 0.5f }, { r, r }, Fade(col, 0.5f));
            DrawRectangleLinesEx({ p.x - r * 0.5f, p.y - r * 0.5f, r, r }, 1.0f, col);
        } else {
            DrawCircleSector(p, r, 180.0f, 360.0f, 14, Fade(col, mil ? 0.45f : 0.22f));  // the dome of an air-track frame
            DrawCircleSectorLines(p, r, 180.0f, 360.0f, 14, col);
            if (mil) DrawCircleSectorLines(p, r + 3.0f, 180.0f, 360.0f, 14, col);
            DrawCircleV(p, 1.6f, col);
        }
        if (sel) DrawRectangleLinesEx({ p.x - r - 6, p.y - r - 6, 2 * r + 12, 2 * r + 12 }, 1.0f, WHITE);
    };
    auto tacticalShipSymbol = [&](Vector2 p, float r, bool mil, bool sel) {
        const Color col = mil ? tacMil : Fade(tacCiv, 0.78f);
        DrawCircleV(p, r, Fade(col, mil ? 0.4f : 0.22f));
        DrawCircleLines((int)p.x, (int)p.y, r, col);
        if (mil) DrawCircleLines((int)p.x, (int)p.y, r + 3.0f, col);
        if (sel) DrawRectangleLinesEx({ p.x - r - 6, p.y - r - 6, 2 * r + 12, 2 * r + 12 }, 1.0f, WHITE);
    };
    // Velocity leader: where the track will be in `seconds` if it holds course and speed.
    auto tacticalLeader = [&](Vector2 p, double headingDeg, double speedMs, double seconds, double lat, float r, Color col) {
        const double mPerPx = 40075016.686 * std::cos(lat * DEG) / mapWidthPx;
        const float len = (float)(speedMs * seconds / std::max(1e-6, mPerPx));
        if (len < r + 4.0f) return;
        const float sx = (float)std::sin(headingDeg * DEG), sy = (float)-std::cos(headingDeg * DEG);
        DrawLineEx({ p.x + sx * r, p.y + sy * r }, { p.x + sx * len, p.y + sy * len }, 1.4f, Fade(col, 0.9f));
    };
    auto tacticalBlock = [&](Vector2 p, float r, const std::string& l1, const std::string& l2, Color col, bool bright) {
        const int fs = 11;
        const int w = std::max(UiMeasure(l1.c_str(), fs), UiMeasure(l2.c_str(), fs)) + 8;
        const float x = p.x + r + 10.0f, y = p.y - 24.0f;
        DrawLine((int)(p.x + r * 0.7f), (int)(p.y - r * 0.7f), (int)x, (int)y + 13, Fade(col, 0.5f));
        DrawRectangleRec({ x, y, (float)w, 26.0f }, Fade(Color{ 2, 10, 6, 255 }, 0.72f));
        DrawRectangleLinesEx({ x, y, (float)w, 26.0f }, 1.0f, Fade(col, bright ? 0.9f : 0.45f));
        UiText(l1.c_str(), (int)x + 4, (int)y + 2, fs, col);
        UiText(l2.c_str(), (int)x + 4, (int)y + 13, fs, Color{ 170, 200, 185, 255 });
    };
    auto tacticalTrackLine = [&](double lat, double lon) {  // bearing and range from the reference point to the selected track
        double rLat, rLon;
        tacRef(rLat, rLon);
        const double dist = greatCircleKm(rLat, rLon, lat, lon), brg = bearingDeg(rLat, rLon, lat, lon);
        Vector2 prev = latLonToScreen(rLat, rLon), mid = prev;
        for (int i = 1; i <= 40; ++i) {
            const Vector2 cur = destPoint(rLat, rLon, brg, dist * i / 40.0);
            if ((i & 1) && std::fabs(cur.x - prev.x) < screenWidth * 0.5f) DrawLineEx(prev, cur, 1.4f, Fade(WHITE, 0.75f));
            prev = cur;
            if (i == 20) mid = cur;
        }
        const std::string t = TextFormat("BRG %03.0f   RNG %.0f %s", brg, dist / kUnitKm[std::clamp(opts.units, 0, 2)], kUnitName[std::clamp(opts.units, 0, 2)]);
        const int w = UiMeasure(t.c_str(), 11) + 8;
        DrawRectangleRec({ mid.x - w * 0.5f, mid.y - 8.0f, (float)w, 16.0f }, Fade(BLACK, 0.7f));
        UiText(t.c_str(), (int)(mid.x - w * 0.5f) + 4, (int)mid.y - 6, 11, WHITE);
    };
    auto tacticalPrediction = [&](double lat, double lon, double headingDeg, double speedMs) {  // where the track will be in 1, 5 and 10 minutes
        for (int m : { 1, 5, 10 }) {
            const Vector2 q = destPoint(lat, lon, headingDeg, speedMs * m * 60.0 / 1000.0);
            DrawCircleLines((int)q.x, (int)q.y, 3.0f, WHITE);
            UiText(TextFormat("%d", m), (int)q.x + 5, (int)q.y - 5, 10, WHITE);
        }
    };

    auto drawMapScene = [&]() {

        const Vector3 sunE{ (float)sunDirectionEarthFixed.x, (float)sunDirectionEarthFixed.y, (float)sunDirectionEarthFixed.z };
        const float centerV[2] = { (float)mapCentreU, (float)mapCentreV }, spanV[2] = { (float)(screenWidth / mapWidthPx), (float)(screenHeight / mapWidthPx) };
        SetShaderValue(mapSh, mapSunDirLoc, &sunE, SHADER_UNIFORM_VEC3);  // must precede BeginShaderMode (it unbinds the shader)
        SetShaderValue(mapSh, mapCenterLoc, centerV, SHADER_UNIFORM_VEC2);
        SetShaderValue(mapSh, mapSpanLoc, spanV, SHADER_UNIFORM_VEC2);
        SetShaderValue(mapSh, mapNightLightsLoc, &nightAmt, SHADER_UNIFORM_FLOAT);
        SetShaderValueTexture(mapSh, mapNightTextureLoc, nightTex);
        BeginShaderMode(mapSh);
        DrawTexturePro(earthTex, { 0, 0, (float)earthTex.width, (float)earthTex.height }, { 0, 0, screenWidth, screenHeight }, { 0, 0 }, 0.0f, WHITE);
        EndShaderMode();

        const double zoomF = mapWidthPx / screenWidth;
        const double unixNow = nowUnix();
        double cLat, cLon;
        screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, cLat, cLon);
        bool ovTilesOn = false;
        for (int i = 0; i < ov::COUNT; ++i) ovTilesOn = ovTilesOn || (ovOn[i] && ov::defs()[i].kind == ov::Tile);
        if (!tilesStarted && (opts.baseMap != 0 || opts.radarOn || opts.cloudsOn || ovTilesOn)) { tiles.start(2); tilesStarted = true; }  // OSM policy: at most 2 connections
        if (steadyNow - layerCheck > 20.0) {
            layerCheck = steadyNow;
            const std::string d = formatTime(unixNow - 86400.0, "%Y-%m-%d");
            modisLayer = tiles.addLayer("modis/" + d, "https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/MODIS_Terra_CorrectedReflectance_TrueColor/default/" + d + "/GoogleMapsCompatible_Level9/{z}/{y}/{x}.jpg", ".jpg");
            const char* satId = (cLon >= 70 || cLon < -165) ? "Himawari_AHI_Band13_Clean_Infrared" : cLon < -112 ? "GOES-West_ABI_Band13_Clean_Infrared" : "GOES-East_ABI_Band13_Clean_Infrared";
            irLayer = tiles.addLayer(std::string("ir/") + satId + "/" + gibsTimeSlot(unixNow, 40, true),
                                     std::string("https://gibs.earthdata.nasa.gov/wmts/epsg3857/best/") + satId + "/default/" + gibsTimeSlot(unixNow, 40, false) + "/GoogleMapsCompatible_Level6/{z}/{y}/{x}.png", ".png");
            for (int i = 0; i < ov::COUNT; ++i) {
                ov::TileSource ts;
                if (ovOn[i] && ov::defs()[i].kind == ov::Tile && ov::tileSource((ov::Id)i, unixNow, ts)) { ovTileLayer[i] = tiles.addLayer(ts.subdir, ts.url, ts.ext); ovTileMax[i] = ts.maxZoom; }
            }
        }
        if (radarFeed.version() != radarVer) {
            radarVer = radarFeed.version();
            radarFrames = radarFeed.frames();
            const std::string host = radarFeed.host();
            radarLayers.clear();
            for (const RadarFrame& f : radarFrames)
                radarLayers.push_back(tiles.addLayer("radar/" + f.path.substr(f.path.find_last_of('/') + 1), host + f.path + "/256/{z}/{x}/{y}/2/1_1.png", ".png"));
            radarIdx = std::max(0, (int)radarLayers.size() - 1);
        }

        auto drawTiles = [&](int layer, int maxZ, float alphaMul, int dark, bool paint) -> bool {
            if (layer < 0 || alphaMul <= 0.002f) return false;
            bool allLoaded = true;
            const int zt = std::clamp((int)std::ceil(std::log2(mapWidthPx / 256.0)), 0, maxZ);
            const int n = 1 << zt;
            const double ts = mapWidthPx / n;
            const double u0 = mapCentreU - screenWidth * 0.5 / mapWidthPx, u1 = mapCentreU + screenWidth * 0.5 / mapWidthPx, v0 = mapCentreV - screenHeight * 0.5 / mapWidthPx, v1 = mapCentreV + screenHeight * 0.5 / mapWidthPx;
            const int tx0 = (int)std::floor(u0 * n), tx1 = (int)std::floor(u1 * n);
            const int ty0 = std::max(0, (int)std::floor(v0 * n)), ty1 = std::min(n - 1, (int)std::floor(v1 * n));
            if (paint) { const float df = (float)dark; SetShaderValue(tileSh, tileDarkLoc, &df, SHADER_UNIFORM_FLOAT); BeginShaderMode(tileSh); }
            int count = 0;
            for (int ty = ty0; ty <= ty1 && count < 300; ++ty)
                for (int tx = tx0; tx <= tx1 && count < 300; ++tx, ++count) {
                    const int wx2 = ((tx % n) + n) % n;
                    float fa = 1.0f;
                    const Texture2D* t = tiles.get(layer, zt, wx2, ty, true, &fa);
                    if (!t) allLoaded = false;
                    if (!paint) continue;
                    Rectangle src{ 0, 0, 0, 0 };
                    bool parent = false;
                    if (t) src = { 0, 0, (float)t->width, (float)t->height };
                    for (int up = 1; !t && up <= 4 && zt - up >= 0; ++up) {
                        const Texture2D* pt = tiles.get(layer, zt - up, wx2 >> up, ty >> up, false);
                        if (pt) { const float sz = (float)pt->width / (1 << up); src = { (float)(wx2 & ((1 << up) - 1)) * sz, (float)(ty & ((1 << up) - 1)) * sz, sz, sz }; t = pt; parent = true; }
                    }
                    if (!t) continue;
                    const float px = (float)(screenWidth * 0.5 + (tx / (double)n - mapCentreU) * mapWidthPx), py = (float)(screenHeight * 0.5 + (ty / (double)n - mapCentreV) * mapWidthPx);
                    DrawTexturePro(*t, src, { px, py, (float)ts + 0.6f, (float)ts + 0.6f }, { 0, 0 }, 0.0f, Fade(WHITE, alphaMul * (parent ? 1.0f : fa)));
                }
            if (paint) EndShaderMode();
            return allLoaded;
        };

        if (opts.baseMap == 3) drawTiles(modisLayer, 9, Clamp((float)((zoomF - 1.05) / 0.8), 0.0f, 1.0f), 0, true);
        else if (opts.baseMap == 1 || opts.baseMap == 2) drawTiles(osmLayer, 19, Clamp((float)((zoomF - 1.6) / 1.6), 0.0f, 1.0f), opts.baseMap == 1 ? 1 : 0, true);
        for (int i = 0; i < ov::COUNT; ++i)  // extra imagery overlays sit under the clouds and radar
            if (ovOn[i] && ov::defs()[i].kind == ov::Tile) drawTiles(ovTileLayer[i], ovTileMax[i], i == ov::SEAMARKS ? std::min(1.0f, opts.ovOpacity + 0.2f) : i == ov::RAIL ? opts.ovOpacity * 0.7f : opts.ovOpacity, 0, true);
        if (opts.cloudsOn) drawTiles(irLayer, 6, 0.62f, 0, true);
        if (opts.radarOn && !radarLayers.empty()) {

            std::vector<char> ready(radarLayers.size(), 0);
            for (size_t i = 0; i < radarLayers.size(); ++i) ready[i] = drawTiles(radarLayers[i], 7, opts.radarOpacity, 0, false) ? 1 : 0;

            if (radarPlay && steadyNow >= radarNext) {
                for (int k = 1; k <= (int)radarLayers.size(); ++k) {
                    const int j = (radarIdx + k) % (int)radarLayers.size();
                    if (ready[j]) { radarIdx = j; break; }
                }
                radarNext = steadyNow + (radarIdx == (int)radarLayers.size() - 1 ? 2.2 : 0.55);
            }
            radarIdx = std::clamp(radarIdx, 0, (int)radarLayers.size() - 1);
            int show = radarIdx;
            if (!ready[show]) {
                int found = -1;
                for (int j = show; j >= 0 && found < 0; --j) if (ready[j]) found = j;
                for (int j = (int)radarLayers.size() - 1; j > show && found < 0; --j) if (ready[j]) found = j;
                if (found >= 0) show = found;
            }
            radarShown = show;
            drawTiles(radarLayers[show], 7, opts.radarOpacity, 0, true);
        }
        tiles.evict(1100);

        if (opts.showNightLights && opts.baseMap != 0) {
            SetShaderValue(mapNightSh, mapNightSunLoc, &sunE, SHADER_UNIFORM_VEC3);
            SetShaderValue(mapNightSh, mapNightCenterLoc, centerV, SHADER_UNIFORM_VEC2);
            SetShaderValue(mapNightSh, mapNightSpanLoc, spanV, SHADER_UNIFORM_VEC2);
            BeginShaderMode(mapNightSh);
            DrawTexturePro(earthTex, { 0, 0, 1, 1 }, { 0, 0, screenWidth, screenHeight }, { 0, 0 }, 0.0f, WHITE);
            EndShaderMode();
        }

        DrawRectangleGradientV(0, 0, (int)screenWidth, 120, Fade(BLACK, 0.55f), BLANK);
        DrawRectangleGradientV(0, (int)screenHeight - 130, (int)screenWidth, 130, BLANK, Fade(BLACK, 0.60f));
        DrawRectangleGradientH(0, 0, 90, (int)screenHeight, Fade(BLACK, 0.35f), BLANK);
        DrawRectangleGradientH((int)screenWidth - 90, 0, 90, (int)screenHeight, BLANK, Fade(BLACK, 0.35f));

        if (opts.tactical) {
            DrawRectangle(0, 0, (int)screenWidth, (int)screenHeight, Fade(Color{ 8, 16, 30, 255 }, 0.40f));  // mute the map a little so the symbols stand out
            drawTacticalGrid();
        }
        if (!opts.tactical) {
            const float ga = opts.baseMap == 0 ? 1.0f : Clamp(1.0f - (float)((zoomF - 2.0) / 4.0), 0.0f, 1.0f);
            static const double steps[] = { 60, 30, 15, 10, 5, 2, 1, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01 };
            double step = 60;
            for (double st : steps) if (st / 360.0 * mapWidthPx >= 90.0) step = st; else break;
            double la0, lo0, la1, lo1;
            screenToLatLon(0, 0, la0, lo0); screenToLatLon(screenWidth, screenHeight, la1, lo1);
            if (lo1 < lo0) { lo0 = -180; lo1 = 180; }
            if (ga > 0.01f) {
                for (double lo = std::ceil(lo0 / step) * step; lo <= lo1; lo += step) {
                    const Vector2 a = latLonToScreen(0, lo);
                    DrawLineV({ a.x, 0 }, { a.x, screenHeight }, Fade(WHITE, (std::fabs(lo) < 1e-9 ? 0.22f : 0.07f) * ga));
                    if (step >= 0.1) UiText(TextFormat(step < 1 ? "%.1f" : "%.0f", lo), (int)a.x + 3, (int)screenHeight - 50, 11, Fade(WHITE, 0.45f * ga));
                }
                for (double la = std::ceil(std::min(la0, la1) / step) * step; la <= std::max(la0, la1); la += step) {
                    const Vector2 a = latLonToScreen(la, 0);
                    DrawLineV({ 0, a.y }, { screenWidth, a.y }, Fade(WHITE, (std::fabs(la) < 1e-9 ? 0.22f : 0.07f) * ga));
                    if (step >= 0.1) UiText(TextFormat(step < 1 ? "%.1f" : "%.0f", la), 6, (int)a.y - 12, 11, Fade(WHITE, 0.45f * ga));
                }
            }
        }

        if (opts.windOn) {
            const std::vector<WeatherPoint> grid = wx.grid();
            windStreams.updateAndDraw(grid, screenWidth, screenHeight, frameSeconds, latLonToScreen);
            for (const WeatherPoint& wp : grid) {
                const Vector2 c = latLonToScreen(wp.lat, wp.lon);
                if (c.x < -40 || c.x > screenWidth + 40 || c.y < -40 || c.y > screenHeight + 40) continue;
                const float to = (float)((wp.windDir + 180.0) * DEG), kt = (float)wp.windKt;
                const Vector2 dir{ std::sin(to), -std::cos(to) }, perp{ -dir.y, dir.x };
                const float len = 14.0f + std::min(kt, 55.0f) * 0.85f;
                const Color col = Fade(kt < 10 ? Color{ 130, 200, 255, 255 } : kt < 20 ? Color{ 90, 235, 190, 255 } : kt < 30 ? Color{ 235, 235, 90, 255 } : kt < 40 ? Color{ 255, 170, 60, 255 } : Color{ 255, 85, 85, 255 }, 0.55f);
                const Vector2 a{ c.x - dir.x * len * 0.5f, c.y - dir.y * len * 0.5f }, b{ c.x + dir.x * len * 0.5f, c.y + dir.y * len * 0.5f };
                DrawLineEx({ a.x + 1, a.y + 1 }, { b.x + 1, b.y + 1 }, 3.2f, Fade(BLACK, 0.3f));
                DrawLineEx(a, b, 2.4f, col);
                DrawTriangle(b, { b.x - dir.x * 8 - perp.x * 4.5f, b.y - dir.y * 8 - perp.y * 4.5f }, { b.x - dir.x * 8 + perp.x * 4.5f, b.y - dir.y * 8 + perp.y * 4.5f }, col);
                UiText(TextFormat("%.0f kt", kt), (int)c.x - 14, (int)c.y + 8, 11, Fade(WHITE, 0.6f));
            }
            // Flow animation: particles drift through the wind field interpolated (inverse-distance) from the grid.
            const double windT0 = GetTime();
            if (grid.size() >= 4) {
                struct Particle { Vector2 pos{}, trail[7]{}; float age = 0, life = 0, acc = 0; };
                static std::vector<Particle> particles(1000);
                // Interpolate the 8x5 grid onto a finer screen-aligned field once per frame; particles then do a cheap lookup.
                constexpr int FW = 40, FH = 24;
                static float fu[FH + 1][FW + 1], fv[FH + 1][FW + 1];
                const float cellW = screenWidth / FW, cellH = (screenHeight - toolbarHeight) / FH;
                for (int gy = 0; gy <= FH; ++gy)
                    for (int gx = 0; gx <= FW; ++gx) {
                        double la, lo; screenToLatLon(gx * cellW, toolbarHeight + gy * cellH, la, lo);
                        double sw = 0, su = 0, sv = 0;
                        for (const WeatherPoint& wp : grid) {
                            double dl = wp.lon - lo; dl -= 360.0 * std::floor((dl + 180.0) / 360.0);
                            const double dx = dl * std::cos(la * DEG), dy = wp.lat - la, w = 1.0 / (dx * dx + dy * dy + 0.05), to = (wp.windDir + 180.0) * DEG;
                            sw += w; su += w * wp.windKt * std::sin(to); sv += w * wp.windKt * std::cos(to);
                        }
                        fu[gy][gx] = (float)(su / sw); fv[gy][gx] = (float)(sv / sw);
                    }
                auto windAtScreen = [&](float x, float y, float& u, float& v, float& speed) {
                    const float gx = std::clamp(x / cellW, 0.0f, FW - 0.001f), gy = std::clamp((y - toolbarHeight) / cellH, 0.0f, FH - 0.001f);
                    const int ix = (int)gx, iy = (int)gy;
                    const float tx = gx - ix, ty = gy - iy;
                    u = (fu[iy][ix] * (1 - tx) + fu[iy][ix + 1] * tx) * (1 - ty) + (fu[iy + 1][ix] * (1 - tx) + fu[iy + 1][ix + 1] * tx) * ty;
                    v = (fv[iy][ix] * (1 - tx) + fv[iy][ix + 1] * tx) * (1 - ty) + (fv[iy + 1][ix] * (1 - tx) + fv[iy + 1][ix + 1] * tx) * ty;
                    speed = std::sqrt(u * u + v * v);
                };
                auto respawn = [&](Particle& q) {
                    q.pos = { (float)GetRandomValue(0, (int)screenWidth), (float)GetRandomValue((int)toolbarHeight, (int)screenHeight) };
                    for (Vector2& t : q.trail) t = q.pos;
                    q.life = 1.2f + GetRandomValue(0, 280) / 100.0f; q.age = GetRandomValue(0, 100) / 100.0f * q.life;
                };
                static bool seeded = false;
                if (!seeded) { for (Particle& q : particles) respawn(q); seeded = true; }
                for (Particle& q : particles) {
                    q.age += frameSeconds;
                    if (q.age > q.life || q.pos.x < -5 || q.pos.x > screenWidth + 5 || q.pos.y < toolbarHeight - 5 || q.pos.y > screenHeight + 5) { respawn(q); q.age = 0; continue; }
                    float u, v, sp; windAtScreen(q.pos.x, q.pos.y, u, v, sp);
                    q.acc += frameSeconds;
                    if (q.acc >= 0.035f) { q.acc = 0.0f; for (int k = 6; k > 0; --k) q.trail[k] = q.trail[k - 1]; q.trail[0] = q.pos; }
                    q.pos.x += u * 3.6f * std::min(frameSeconds, 0.05f);
                    q.pos.y -= v * 3.6f * std::min(frameSeconds, 0.05f);
                    const float life = std::min(1.0f, std::min(q.age / 0.4f, (q.life - q.age) / 0.6f));
                    const Color c = sp < 10 ? Color{ 150, 215, 255, 255 } : sp < 20 ? Color{ 120, 245, 200, 255 } : sp < 30 ? Color{ 240, 240, 120, 255 } : sp < 40 ? Color{ 255, 180, 80, 255 } : Color{ 255, 110, 110, 255 };
                    DrawLineV(q.pos, q.trail[1], Fade(c, life * 0.8f)); DrawLineV(q.trail[1], q.trail[4], Fade(c, life * 0.35f));  // two segments keep the line count low
                }
            }
            profAdd(4, windT0);
        }

        {
            const Vector2 sp = latLonToScreen(std::asin(sunDirection.z) / DEG, (std::atan2(sunDirection.y, sunDirection.x) - earthRotationAngle) / DEG);
            DrawCircleGradient((int)sp.x, (int)sp.y, 26, Fade({ 255, 235, 150, 255 }, 0.75f), BLANK);
            DrawCircle((int)sp.x, (int)sp.y, 4, { 255, 245, 200, 255 });
            const double mrx = moonScenePosition.x, mry = -moonScenePosition.z, mrz = moonScenePosition.y;
            const Vector2 mp = latLonToScreen(std::asin(mrz / std::sqrt(mrx * mrx + mry * mry + mrz * mrz)) / DEG, (std::atan2(mry, mrx) - earthRotationAngle) / DEG);
            DrawCircle((int)mp.x, (int)mp.y, 4, LIGHTGRAY);
            UiText("Moon", (int)mp.x + 8, (int)mp.y - 6, 12, LIGHTGRAY);
        }
        if (selected >= 0 && showTrack) {
            const Entity& e = entities[selected];
            const double span = std::min(e.orbit.period(), 1.5 * 86400.0);
            Vector2 prev{}; bool have = false;
            for (int i = -40; i <= 240; ++i) {
                const double t = simTime + span * i / 240.0;
                const Vec3d p = e.orbit.positionAt(t);
                const Vector2 cur = latLonToScreen(std::atan2(p.z, std::hypot(p.x, p.y)) / DEG, (std::atan2(p.y, p.x) - eraAt(t)) / DEG);
                if (have && std::fabs(cur.x - prev.x) < screenWidth * 0.5f) DrawLineEx(prev, cur, i < 0 ? 1.3f : 2.0f, i < 0 ? Fade({ 255, 220, 90, 255 }, 0.35f) : Color{ 255, 220, 90, 255 });
                prev = cur; have = true;
            }
        }
        if (selected >= 0) {
            const Entity& e = entities[selected];
            const double rSat = e.altKm + earth.radiusKm;
            if (rSat > earth.radiusKm * 1.001) {
                const double theta = std::acos(Clamp(earth.radiusKm / rSat, 0.0, 1.0));
                const double rx2 = e.pos.x / kSceneUnitsPerKm, ry2 = -e.pos.z / kSceneUnitsPerKm, rz2 = e.pos.y / kSceneUnitsPerKm;
                const double subLat = std::atan2(rz2, std::hypot(rx2, ry2));
                const double subLon = std::atan2(ry2, rx2) - earthRotationAngle;
                const double sinSubLat = std::sin(subLat), cosSubLat = std::cos(subLat);
                const double sinTheta = std::sin(theta), cosTheta = std::cos(theta);

                Vector2 prevPt{}; bool have = false;
                for (int k = 0; k <= 72; ++k) {
                    const double b = k * 2.0 * PI_D / 72.0;
                    const double sinLat = sinSubLat * cosTheta + cosSubLat * sinTheta * std::cos(b);
                    const double clat = std::asin(Clamp(sinLat, -1.0, 1.0));
                    const double yVal = std::sin(b) * sinTheta * cosSubLat;
                    const double xVal = cosTheta - sinSubLat * sinLat;
                    const double clon = subLon + std::atan2(yVal, xVal);

                    double lonDeg = clon / DEG;
                    lonDeg = std::fmod(std::fmod(lonDeg + 180.0, 360.0) + 360.0, 360.0) - 180.0;
                    const Vector2 curPt = latLonToScreen(clat / DEG, lonDeg);
                    if (have && std::fabs(curPt.x - prevPt.x) < screenWidth * 0.45f) {
                        DrawLineEx(prevPt, curPt, 1.8f, Fade({ 130, 220, 255, 255 }, 0.65f));
                    }
                    prevPt = curPt; have = true;
                }
            }
        }
        if (station.set) {
            const Vector2 g = latLonToScreen(station.lat, station.lon);
            DrawCircleGradient((int)g.x, (int)g.y, 16, Fade({ 90, 255, 140, 255 }, 0.35f), BLANK);
            DrawPoly(g, 4, 7.0f, 45.0f, { 90, 255, 140, 255 });
            UiText("Ground station", (int)g.x + 11, (int)g.y - 7, 12, { 90, 255, 140, 255 });
        }
        for (size_t i = 0; i < entities.size(); ++i) {
            const Entity& e = entities[i];
            if (!vis[i] || e.dot) continue;
            icons.drawOutlined(satelliteIcon(e.name, e.cat, e.kind == Kind::Ship), screenPositions[i], 19.0f * opts.markerScale, 0.0f, e.color);
        }

        std::unordered_set<long long> labelCells;
        auto labelFree = [&](float x, float y) { return labelCells.insert((long long)((int)(x / 84.0f)) * 100003LL + (int)(y / 15.0f)).second; };

        const float cityFade = opts.baseMap == 0 ? 1.0f : Clamp((float)((10.0 - zoomF) / 4.0), 0.0f, 1.0f);
        if (opts.showCities && cityFade > 0.01f) {
            const double minimumImportance = 14.0e6 / std::pow(zoomF, 1.75);
            for (const City& city : cities) {
                if (city.importance < minimumImportance) continue;
                const Vector2 p = latLonToScreen(city.latitude, city.longitude);
                if (p.x < -40 || p.x > screenWidth + 40 || p.y < -20 || p.y > screenHeight + 20) continue;
                const float radius = (float)Clamp(2.2 + std::log10(std::max(1.0, city.population / 1.0e5)) * 1.6, 2.2, 5.5) * opts.markerScale;
                const Color fill = city.capital ? Color{ 226, 232, 242, 255 } : Color{ 150, 162, 178, 255 };  // steel tones: cities stay quiet so the traffic stands out
                DrawCircleV(p, radius + 1.6f, Fade(BLACK, 0.6f * cityFade));
                DrawCircleV(p, radius, Fade(fill, cityFade));
                if (city.capital) DrawCircleLines((int)p.x, (int)p.y, radius + 3.0f, Fade(fill, 0.7f * cityFade));
                if (showLabels && labelFree(p.x + 9, p.y)) {
                    UiText(city.name.c_str(), (int)p.x + 10, (int)p.y - 6, 13, Fade(BLACK, 0.8f * cityFade));
                    UiText(city.name.c_str(), (int)p.x + 9, (int)p.y - 7, 13, Fade(city.capital ? Color{ 226, 232, 242, 255 } : Color{ 176, 188, 204, 255 }, 0.95f * cityFade));
                }
            }
        }

        const double acDrawT0 = GetTime();
        struct ProfGuard { std::function<void()> f; ~ProfGuard() { f(); } } acGuard{ [&]() { profAdd(6, acDrawT0); } };
        if (adsb.enabled() || replayOn) {
            const float sz = (float)Clamp(4.8 + std::log2(std::max(1.0, zoomF)) * 0.45, 4.8, 10.5) * opts.markerScale;
            const bool trails = opts.acTrails && zoomF > 6.0;
            int tacVisible = 0;  // tactical view: how crowded the screen is decides whether every track gets a data block
            if (opts.tactical) for (size_t i = 0; i < aircraftList.size(); ++i) { const Vector2 q = aircraftScreen[i]; if (q.x > 0 && q.x < screenWidth && q.y > 0 && q.y < screenHeight && passesAircraftFilter(aircraftList[i])) ++tacVisible; }
            for (size_t i = 0; i < aircraftList.size(); ++i) {
                const Aircraft& a = aircraftList[i];
                if (!passesAircraftFilter(a)) continue;
                const Vector2 p = aircraftScreen[i];
                if (p.x < -30 || p.x > screenWidth + 30 || p.y < -30 || p.y > screenHeight + 30) continue;
                const bool sel = a.hex == selectedAc, hov = (int)i == hoveredAc;
                const Color c = a.ground ? Color{ 96, 106, 120, 255 } : a.mil ? kMilitaryColor : (a.hasAlt ? altColor(a.altFt) : Color{ 170, 180, 192, 255 });
                if ((trails || sel) && a.trail.size() > 1) {
                    Vector2 prev = latLonToScreen(a.trail[0].first, a.trail[0].second);
                    for (size_t k = 1; k < a.trail.size(); ++k) {
                        const Vector2 cur = latLonToScreen(a.trail[k].first, a.trail[k].second);
                        if (std::fabs(cur.x - prev.x) < screenWidth * 0.4f) DrawLineEx(prev, cur, 1.6f, Fade(c, 0.12f + 0.55f * k / a.trail.size()));
                        prev = cur;
                    }
                    if (std::fabs(p.x - prev.x) < screenWidth * 0.4f) DrawLineEx(prev, p, 1.6f, Fade(c, 0.7f));
                }
                const float s = sz * (sel || hov ? 1.5f : 1.0f);
                if (isGroundVehicleType(a.type)) { DrawRectangleV({ p.x - s * 0.5f, p.y - s * 0.5f }, { s, s }, Fade(c, 0.9f)); DrawRectangleLinesEx({ p.x - s * 0.5f, p.y - s * 0.5f, s, s }, 1.0f, Fade(BLACK, 0.7f)); if (sel) DrawCircleLines((int)p.x, (int)p.y, s + 6, WHITE); continue; }
                float typeScale = 1.0f;
                const Icon aircraftGlyph = aircraftIcon(a.type, &typeScale, a.gs);
                const float glyph = s * 3.0f * typeScale * (a.ground ? 0.75f : 1.0f);
                if (opts.tactical) {
                    const float tr = (float)Clamp(4.5 + std::log2(std::max(1.0, zoomF)) * 0.5, 5.0, 10.0) * opts.markerScale * (a.mil ? 1.3f : 0.8f);
                    const double aLat = aircraftLatLon[i].first, aLon = aircraftLatLon[i].second;
                    const Color tc = a.mil ? tacMil : tacCiv;
                    if (tacVisible > 350 && !a.mil && !sel && !hov) { DrawCircleV(p, 2.2f, Fade(tacCiv, 0.6f)); continue; }  // crowded: civilians thin out to dots so the map stays readable
                    tacticalAirSymbol(p, tr, a.mil, a.ground, sel);
                    if (!a.ground) tacticalLeader(p, a.track, a.gs * 0.514444, 120.0, aLat, tr, tc);
                    if (sel) { tacticalTrackLine(aLat, aLon); if (!a.ground) tacticalPrediction(aLat, aLon, a.track, a.gs * 0.514444); }
                    if (sel || hov || a.mil || ((zoomF > 32.0 || tacVisible < 70) && labelFree(p.x, p.y)))
                        tacticalBlock(p, tr, a.call.empty() ? a.hex : a.call, a.ground ? std::string("GND") : std::string(TextFormat("FL%03.0f  %.0fK  %03.0f", a.altFt / 100.0, a.gs, a.track)), tc, sel || hov);
                } else {
                    icons.drawAircraft(aircraftGlyph, p, glyph, (float)a.track, a.ground ? Fade(c, 0.8f) : c, a.ground ? 0.0f : (float)Clamp(a.altFt / 40000.0, 0.0, 1.0));
                    if (a.mil) DrawCircleLines((int)p.x, (int)p.y, glyph * 0.62f + 2.0f, Fade(Color{ 255, 120, 50, 255 }, 0.9f));
                }
                if (a.squawk == "7700" || a.squawk == "7600" || a.squawk == "7500") {  // emergency squawk: a pulsing red alert ring
                    const float ph = (float)std::fmod(GetTime() * 1.5, 1.0);
                    DrawCircleLines((int)p.x, (int)p.y, s + 4.0f, Color{ 255, 64, 64, 255 });
                    DrawCircleLines((int)p.x, (int)p.y, s + 4.0f + ph * s * 3.0f, Fade(Color{ 255, 64, 64, 255 }, 1.0f - ph));
                }
                if (sel) DrawCircleLines((int)p.x, (int)p.y, s + 6, WHITE);
                if (!opts.tactical && ((showLabels && zoomF > 14.0 && !a.call.empty() && labelFree(p.x, p.y)) || sel || hov))
                    UiText(a.call.empty() ? a.hex.c_str() : a.call.c_str(), (int)p.x + (int)s + 5, (int)p.y - 6, 12, sel || hov ? WHITE : Fade(c, 0.95f));
            }
        }

        if (routeShown && !selectedAc.empty() && mode == Mode::Map) {  // great-circle line from the departure to the arrival airport
            const double la1 = routeCard.fromLat * DEG, lo1 = routeCard.fromLon * DEG, la2 = routeCard.toLat * DEG, lo2 = routeCard.toLon * DEG;
            const Vec3d va{ std::cos(la1) * std::cos(lo1), std::cos(la1) * std::sin(lo1), std::sin(la1) };
            const Vec3d vb{ std::cos(la2) * std::cos(lo2), std::cos(la2) * std::sin(lo2), std::sin(la2) };
            const double ang = std::acos(std::clamp(va.x * vb.x + va.y * vb.y + va.z * vb.z, -1.0, 1.0));
            auto along = [&](double t) -> Vector2 {
                if (ang < 1e-6) return latLonToScreen(routeCard.fromLat, routeCard.fromLon);
                const double k1 = std::sin((1.0 - t) * ang) / std::sin(ang), k2 = std::sin(t * ang) / std::sin(ang);
                const double x = va.x * k1 + vb.x * k2, y = va.y * k1 + vb.y * k2, z = va.z * k1 + vb.z * k2;
                return latLonToScreen(std::asin(std::clamp(z, -1.0, 1.0)) / DEG, std::atan2(y, x) / DEG);
            };
            Vector2 prev = along(0.0);
            for (int k = 1; k <= 120; ++k) {
                const Vector2 cur = along(k / 120.0);
                if (std::fabs(cur.x - prev.x) < screenWidth * 0.5f) {
                    DrawLineEx(prev, cur, 5.0f, Fade(BLACK, 0.55f));  // halo so the route reads over a busy map
                    DrawLineEx(prev, cur, 2.4f, (k & 4) ? Fade(Color{ 255, 255, 255, 255 }, 0.95f) : Fade(Color{ 120, 220, 255, 255 }, 0.95f));
                }
                prev = cur;
            }
            for (int end = 0; end < 2; ++end) {
                const Vector2 q = along(end);
                DrawCircleV(q, 5.0f, Fade(BLACK, 0.6f)); DrawCircleLines((int)q.x, (int)q.y, 5.0f, WHITE);
                UiText((end ? routeCard.toName : routeCard.fromName).c_str(), (int)q.x + 9, (int)q.y - 7, 12, WHITE);
            }
        }
        if (shipsOn) {
            const double mPerPx = 40075016.686 / mapWidthPx;
            for (size_t i = 0; i < ships.size(); ++i) {
                const Vessel& v = ships[i];
                if (!passesShipFilter(v)) continue;
                const Vector2 p = shipScreen[i];
                if (p.x < -60 || p.x > screenWidth + 60 || p.y < -60 || p.y > screenHeight + 60) continue;
                const int cat = ais::category(v.shipType);
                const Color c = shipColor(cat, v.shipType);
                const bool sel = v.mmsi == selectedShip, hov = (int)i == hoveredShip;
                if (((opts.acTrails && zoomF > 6.0) || sel) && v.trail.size() > 1) {
                    Vector2 prev = latLonToScreen(v.trail[0].first, v.trail[0].second);
                    for (size_t k = 1; k < v.trail.size(); ++k) {
                        const Vector2 cur = latLonToScreen(v.trail[k].first, v.trail[k].second);
                        if (std::fabs(cur.x - prev.x) < screenWidth * 0.4f) DrawLineEx(prev, cur, 1.5f, Fade(c, 0.10f + 0.5f * k / v.trail.size()));
                        prev = cur;
                    }
                    if (std::fabs(p.x - prev.x) < screenWidth * 0.4f) DrawLineEx(prev, p, 1.5f, Fade(c, 0.65f));
                }
                float s = (float)Clamp(5.5 + std::log2(std::max(1.0, zoomF)) * 0.35, 5.5, 11.0) * opts.markerScale;
                if (v.len > 0) {
                    const double lenPx = v.len / (mPerPx / std::max(0.05, 1.0 / std::cos(shipLatLon[i].first * DEG)));
                    if (lenPx > s * 2.2) s = (float)std::min(lenPx * 0.5, 320.0);
                }
                if (sel || hov) s *= 1.25f;
                const bool moving = v.sog >= 0.5;
                const float hd = (float)((v.heading < 360 ? v.heading : v.cog));
                if (opts.tactical) {
                    const bool shipMil = ais::isMilitaryVessel(v);
                    const float tr = (float)Clamp(4.5 + std::log2(std::max(1.0, zoomF)) * 0.4, 5.0, 9.0) * opts.markerScale * (shipMil ? 1.3f : 0.8f);
                    const Color tc = shipMil ? tacMil : tacCiv;
                    tacticalShipSymbol(p, tr, shipMil, sel);
                    if (moving) tacticalLeader(p, hd, v.sog * 0.514444, 600.0, shipLatLon[i].first, tr, tc);
                    if (sel) tacticalTrackLine(shipLatLon[i].first, shipLatLon[i].second);
                    if (sel || hov || shipMil || (zoomF > 30.0 && labelFree(p.x, p.y)))
                        tacticalBlock(p, tr, v.name.empty() ? std::string(TextFormat("MMSI %d", v.mmsi)) : v.name, std::string(TextFormat("%.1fK  %03.0f", v.sog, hd)), tc, sel || hov);
                } else {
                    icons.drawShip(shipIcon(cat, v.shipType), p, s * 2.7f, hd, moving ? c : Fade(c, 0.7f), (float)v.sog);
                    if (ais::isMilitaryVessel(v)) DrawCircleLines((int)p.x, (int)p.y, s * 1.5f + 2.0f, Fade(Color{ 255, 120, 50, 255 }, 0.9f));
                }
                if (sel) DrawCircleLines((int)p.x, (int)p.y, s + 7, WHITE);
                if (!opts.tactical && ((showLabels && zoomF > 22.0 && !v.name.empty() && labelFree(p.x, p.y)) || sel || hov))
                    UiText(v.name.empty() ? TextFormat("MMSI %d", v.mmsi) : v.name.c_str(), (int)p.x + (int)s + 6, (int)p.y - 6, 12, sel || hov ? WHITE : Fade(c, 0.95f));
            }
        }

        if (wxProbe) {
            const Vector2 c{ screenWidth * 0.5f, screenHeight * 0.5f };
            DrawCircleLines((int)c.x, (int)c.y, 9, Fade(WHITE, 0.8f));
            DrawLine((int)c.x - 16, (int)c.y, (int)c.x - 5, (int)c.y, Fade(WHITE, 0.8f)); DrawLine((int)c.x + 5, (int)c.y, (int)c.x + 16, (int)c.y, Fade(WHITE, 0.8f));
            DrawLine((int)c.x, (int)c.y - 16, (int)c.x, (int)c.y - 5, Fade(WHITE, 0.8f)); DrawLine((int)c.x, (int)c.y + 5, (int)c.x, (int)c.y + 16, Fade(WHITE, 0.8f));
        }

        // Mini-Globe Picture-in-Picture (PiP) Inset
        if (!cineOn) {
            BeginTextureMode(miniGlobeTex);
            ClearBackground(Color{ 10, 14, 24, 255 });
            Camera3D miniCam{};
            miniCam.up = { 0, 1, 0 };
            miniCam.fovy = 40.0f;
            miniCam.projection = CAMERA_PERSPECTIVE;
            double mapLat, mapLon;
            screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, mapLat, mapLon);
            const double mLatR = mapLat * DEG, mLonR = mapLon * DEG + earthRotationAngle;
            const float mDist = 25.0f;
            miniCam.position = { (float)(mDist * std::cos(mLatR) * std::sin(mLonR)), (float)(mDist * std::sin(mLatR)), (float)(mDist * std::cos(mLatR) * std::cos(mLonR)) };
            miniCam.target = { 0, 0, 0 };
            SetShaderValue(earthSh, earthSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(earthSh, earthViewPosLoc, &miniCam.position, SHADER_UNIFORM_VEC3);
            BeginMode3D(miniCam);
            DrawModel(earthModel, { 0, 0, 0 }, 1.0f, WHITE);
            if (station.set) {
                const Vector3 gp = toRender(stationEci(station, earthRotationAngle, earth.radiusKm * 1.002));
                DrawSphere(gp, 0.35f, { 90, 255, 140, 255 });
            }
            if (selected >= 0) {
                DrawSphere(entities[selected].pos, 0.45f, entities[selected].color);
            }
            EndMode3D();
            EndTextureMode();

            const float pipW = 140.0f, pipH = 140.0f;
            const float pipX = screenWidth - pipW - 14.0f;
            const float pipY = screenHeight - (opts.showStatus ? 22.0f : 0.0f) - pipH - 14.0f;
            const Rectangle pipRect{ pipX, pipY, pipW, pipH };
            uiShadowBox(pipRect, 0.90f);
            DrawTexturePro(miniGlobeTex.texture, { 0, 0, (float)miniGlobeTex.texture.width, -(float)miniGlobeTex.texture.height }, pipRect, { 0, 0 }, 0.0f, WHITE);
            const bool pipHov = CheckCollisionPointRec(mouse, pipRect);
            DrawRectangleLinesEx(pipRect, 1.2f, pipHov ? Color{ 130, 200, 255, 255 } : Fade(WHITE, 0.35f));
            UiText("Globe View", (int)pipX + 8, (int)pipY + 6, 11, pipHov ? WHITE : Fade(WHITE, 0.75f));
            if (pipHov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !ui.overUi) {
                switchMapToGlobe();
            }
        }
    };

    // A sphere (kind 0..7), or the Sun (8), drawn per pixel into a square around its screen position.
    auto drawBodyDisc = [&](int kind, Vector2 s, float r, Vector3 lightView, float ringOuter) {
        const bool inTarget = opts.fx > 0 && mode != Mode::Map;
        const float scaleF = inTarget ? 1.0f : (float)GetRenderWidth() / screenWidth, tt = (float)GetTime();
        const float spin = tt * 0.05f * ((kind == 1 || kind == 6) ? -1.0f : 1.0f) + kind * 1.3f;
        const int k = kind;
        SetShaderValue(bodySh, bodyCenterLoc, &s, SHADER_UNIFORM_VEC2); SetShaderValue(bodySh, bodyRadiusLoc, &r, SHADER_UNIFORM_FLOAT);
        SetShaderValue(bodySh, bodyScaleLoc, &scaleF, SHADER_UNIFORM_FLOAT); SetShaderValue(bodySh, bodyScreenHLoc, &screenHeight, SHADER_UNIFORM_FLOAT);
        SetShaderValue(bodySh, bodyLightLoc, &lightView, SHADER_UNIFORM_VEC3); SetShaderValue(bodySh, bodyKindLoc, &k, SHADER_UNIFORM_INT);
        SetShaderValue(bodySh, bodySpinLoc, &spin, SHADER_UNIFORM_FLOAT); SetShaderValue(bodySh, bodyTimeLoc, &tt, SHADER_UNIFORM_FLOAT); SetShaderValue(bodySh, bodyRingLoc, &ringOuter, SHADER_UNIFORM_FLOAT);
        const float extent = kind == 8 ? r * 4.4f : r * std::max(1.15f, ringOuter) + 4.0f;
        BeginShaderMode(bodySh);
        DrawRectangle((int)(s.x - extent), (int)(s.y - extent), (int)(2.0f * extent) + 1, (int)(2.0f * extent) + 1, WHITE);
        EndShaderMode();
    };
    auto drawSolarSystemScene = [&]() {
        drawStarBackdrop(cam.position);
        const double T = (simTime / 86400.0 - 10957.5) / 36525.0;
        const double d = solarCam.dist;
        const double pxPerAU = (screenHeight * 0.5) / (d * std::tan(22.5 * DEG));
        auto line3 = [&](const Vec3d& a, const Vec3d& b, Color c) {
            float w0, w1;
            const Vector2 p0 = projectToScreen(solarRelativePosition(a), &w0), p1 = projectToScreen(solarRelativePosition(b), &w1);
            if (w0 > 0 && w1 > 0) DrawLineV(p0, p1, c);
        };

        {
            static const double rings[] = { 0.1, 0.25, 0.5, 1, 2, 5, 10, 20, 50, 100 };
            for (double R : rings) {
                const double rpx = R * pxPerAU;
                if (rpx < 28.0 || rpx > 20000.0) continue;
                Vec3d prev = eclipticToEquatorial({ R, 0, 0 });
                for (int k = 1; k <= 96; ++k) {
                    const double a = 2.0 * PI_D * k / 96;
                    const Vec3d cur = eclipticToEquatorial({ R * std::cos(a), R * std::sin(a), 0 });
                    line3(prev, cur, Fade(WHITE, 0.07f));
                    prev = cur;
                }
                float w; const Vector2 lp = projectToScreen(solarRelativePosition(eclipticToEquatorial({ R, 0, 0 })), &w);
                if (w > 0 && lp.x > 0 && lp.x < screenWidth && lp.y > 0 && lp.y < screenHeight) UiText(R < 1 ? TextFormat("%.2g AU", R) : TextFormat("%.0f AU", R), (int)lp.x + 4, (int)lp.y, 11, Fade(WHITE, 0.35f));
            }
        }

        for (int i = 0; i < NPLANETS; ++i) {
            const KeplerEl el = planetElements(i, T);
            Vec3d prev = orbitPoint(el, 0.0);
            const Color c{ PLANETS[i].r, PLANETS[i].g, PLANETS[i].b, (unsigned char)(i == selBody ? 230 : 110) };
            for (int k = 1; k <= 200; ++k) { const Vec3d cur = orbitPoint(el, k / 200.0); line3(prev, cur, c); prev = cur; }
        }
        {
            Vec3d prev = orbitPoint(halleyBody.el, 0.0);
            for (int k = 1; k <= 400; ++k) { const Vec3d cur = orbitPoint(halleyBody.el, k / 400.0); line3(prev, cur, Fade({ 170, 255, 220, 255 }, selBody == BODY_HALLEY ? 0.8f : 0.3f)); prev = cur; }
        }

        {
            const double days = simTime / 86400.0 - 10957.5;
            const KeplerEl jup = planetElements(4, T);
            for (const Rock& r : rocks) {
                KeplerEl k = r.el;
                k.MDeg = r.trojan ? jup.MDeg + r.mOff : r.el.MDeg + r.n * days;
                const Vec3d p = eclipticToEquatorial(keplerEcliptic(k));
                float w; const Vector2 s = projectToScreen(solarRelativePosition(p), &w);
                if (w <= 0 || s.x < 0 || s.x >= screenWidth || s.y < 0 || s.y >= screenHeight) continue;
                DrawPixelV(s, r.el.a > 20.0 ? Color{ 110, 140, 190, 150 } : r.trojan ? Color{ 200, 170, 120, 190 } : Color{ 170, 160, 150, 170 });
            }
        }

        for (size_t k = 0; k < helioMissions.size(); ++k) {
            const int mi = helioMissions[k];
            const Mission& m = missions[mi];
            const int bi = BODY_MISSION0 + (int)k;
            const bool sel = selBody == bi, hov = hovBody == bi;
            if (!sel && !(opts.showMissions && missionPasses(m))) continue;
            const double upTo = std::min(simTime, missionEndEff(m));
            const bool have = m.covers(simTime);
            if (!sel && opts.missionTrails == 2) continue;
            Vector2 prev{}; float prevW = 0.0f;
            bool havePrev = false, passed = false;
            auto emit = [&](const Vec3d& p, double t, size_t idx) {
                float w; const Vector2 sp = projectToScreen(solarRelativePosition(p), &w);
                if (!passed && t > upTo) {
                    passed = true;
                    if (have && havePrev) {
                        float w2; const Vector2 np = projectToScreen(solarRelativePosition(bodyPos[bi]), &w2);
                        if (prevW > 0 && w2 > 0) DrawLineEx(prev, np, sel ? 2.4f : 1.5f, Fade(m.color, sel ? 1.0f : 0.8f));
                        prev = np; prevW = w2;
                    }
                }
                if (havePrev && w > 0 && prevW > 0 && std::fabs(sp.x - prev.x) < 6000.0f && std::fabs(sp.y - prev.y) < 6000.0f) {
                    if (!passed) DrawLineEx(prev, sp, sel ? 2.4f : hov ? 2.0f : 1.5f, Fade(m.color, sel ? 1.0f : hov ? 0.95f : 0.8f));
                    else if ((idx & 1) == 0) DrawLineV(prev, sp, Fade(m.color, sel ? 0.65f : 0.30f));
                }
                prev = sp; prevW = w; havePrev = true;
            };
            // Unless it is selected, a spacecraft only shows a short tail either side of its position, sized to the zoom level.
            double tLo = m.tStart(), tHi = m.tEnd();
            if (!sel && opts.missionTrails == 0) {
                const double speedAuPerSec = std::max(1e-9, m.speedAt(std::clamp(simTime, m.tStart(), m.tEnd())));
                const double half = std::clamp(0.22 * solarCam.dist / speedAuPerSec, 4.0 * 86400.0, 70.0 * 365.25 * 86400.0);
                tLo = std::max(tLo, simTime - half); tHi = std::min(tHi, simTime + half);
                if (tHi <= tLo) continue;
            }
            if (tLo > m.tStart()) emit(m.at(tLo), tLo, 0);
            for (size_t i = 0; i < m.t.size(); ++i) if (m.t[i] > tLo && m.t[i] < tHi) emit({ m.s[i][0], m.s[i][1], m.s[i][2] }, m.t[i], i + 1);
            if (tHi < m.tEnd()) emit(m.at(tHi), tHi, 0);
        }

        {
            const Vector2 s = bodyScr[BODY_SUN];
            const float r = (float)std::max(4.0, SUN_RADIUS_KM / AU_KM * pxPerAU);
            if (r >= 6.0f) drawBodyDisc(8, s, r, { 0, 0, 1 }, 0.0f);
            else {
                DrawCircleGradient((int)s.x, (int)s.y, r * 5.0f + 20.0f, Fade({ 255, 220, 140, 255 }, 0.55f), BLANK);
                DrawCircle((int)s.x, (int)s.y, r, { 255, 245, 210, 255 });
            }
        }

        for (int i = 0; i < NPLANETS + 1; ++i) {
            const bool halleyB = i == BODY_HALLEY;
            float w; const Vector2 s = projectToScreen(solarRelativePosition(bodyPos[i]), &w);
            if (w <= 0) continue;
            const Color c = halleyB ? Color{ 170, 255, 220, 255 } : Color{ PLANETS[i].r, PLANETS[i].g, PLANETS[i].b, 255 };
            const float rTrue = halleyB ? 0.0f : (float)(PLANETS[i].radiusKm / AU_KM * pxPerAU);
            const float r = std::max(halleyB ? 2.5f : 3.0f, rTrue);
            if (halleyB) {
                const Vec3d hNext = smallBodyPos(halleyBody, T + 1.0 / 36525.0);
                const Vec3d hVel{ hNext.x - bodyPos[i].x, hNext.y - bodyPos[i].y, hNext.z - bodyPos[i].z };
                solar_3d::drawDualTailComet(bodyPos[i], hVel, pxPerAU, solarRelativePosition, projectToScreen);
            }
            else if (r >= 5.0f) {
                const Vector3 pw = solarRelativePosition(bodyPos[i]), sw = solarRelativePosition(bodyPos[BODY_SUN]);
                const Vector3 L = Vector3Normalize(Vector3Subtract(sw, pw)), right = Vector3Normalize(Vector3CrossProduct(fwd, cam.up)), upv = Vector3CrossProduct(right, fwd);
                drawBodyDisc(i, s, r, { Vector3DotProduct(L, right), Vector3DotProduct(L, upv), -Vector3DotProduct(L, fwd) }, i == 5 ? 2.3f : 0.0f);
            } else {
                DrawCircleV(s, r, c);
                DrawCircleV({ s.x + r * 0.28f, s.y + r * 0.28f }, r * 0.72f, Fade(BLACK, 0.28f));
                if (i == 3 && r >= 3.5f) {
                    // Mars Northern Polar Ice Cap
                    DrawCircleV({ s.x, s.y - r * 0.70f }, r * 0.26f, Fade({ 245, 250, 255, 255 }, 0.90f));
                }
                if (i == 4 && r >= 4.0f) {
                    // Jupiter equatorial cloud belts & Great Red Spot
                    DrawLineEx({ s.x - r * 0.85f, s.y - r * 0.26f }, { s.x + r * 0.85f, s.y - r * 0.26f }, std::max(1.0f, r * 0.22f), Fade({ 165, 110, 75, 255 }, 0.65f));
                    DrawLineEx({ s.x - r * 0.90f, s.y + r * 0.22f }, { s.x + r * 0.90f, s.y + r * 0.22f }, std::max(1.0f, r * 0.24f), Fade({ 150, 95, 65, 255 }, 0.70f));
                    if (r >= 7.0f) DrawCircleV({ s.x + r * 0.38f, s.y + r * 0.24f }, r * 0.16f, Fade({ 195, 80, 50, 255 }, 0.85f));
                }
                if (i == 5 && r > 2.5f) {
                    // Saturn ring system with Cassini division (A Ring, Cassini gap, B Ring, C Ring)
                    const float asp = 0.38f;
                    DrawEllipseLines((int)s.x, (int)s.y, r * 2.30f, r * 2.30f * asp, Fade(c, 0.55f));
                    DrawEllipseLines((int)s.x, (int)s.y, r * 2.05f, r * 2.05f * asp, Fade(c, 0.65f));
                    DrawEllipseLines((int)s.x, (int)s.y, r * 1.92f, r * 1.92f * asp, Fade({ 240, 220, 180, 255 }, 0.85f));
                    DrawEllipseLines((int)s.x, (int)s.y, r * 1.72f, r * 1.72f * asp, Fade({ 230, 210, 170, 255 }, 0.75f));
                    DrawEllipseLines((int)s.x, (int)s.y, r * 1.52f, r * 1.52f * asp, Fade({ 210, 190, 150, 255 }, 0.60f));
                    DrawEllipseLines((int)s.x, (int)s.y, r * 1.30f, r * 1.30f * asp, Fade({ 160, 150, 130, 255 }, 0.30f));
                }
            }
            if (i == selBody || i == hovBody) DrawCircleLines((int)s.x, (int)s.y, r + 6.0f, i == selBody ? WHITE : GRAY);
            if (showLabels || i == selBody || i == hovBody) UiText(halleyB ? "Halley" : PLANETS[i].name, (int)s.x + (int)r + 5, (int)s.y - 7, 14, Fade(c, 0.95f));
            if (opts.showSolar3D && !halleyB && r >= 8.0f) {
                const double days = simTime / 86400.0 - 10957.5;
                const float moonScale = i == 2 ? 1.0f : 6.0f;
                for (int m = 0; m < solar_3d::NMOONS; ++m) {
                    if (solar_3d::MOONS[m].planetIdx != i) continue;
                    const Vec3d off = solar_3d::moonOffsetAU(m, days, moonScale);
                    const Vec3d mp = { bodyPos[i].x + off.x, bodyPos[i].y + off.y, bodyPos[i].z + off.z };
                    float mw; const Vector2 ms = projectToScreen(solarRelativePosition(mp), &mw);
                    if (mw <= 0) continue;
                    const float mr = std::max(2.0f, r * 0.09f);
                    DrawCircleV(ms, mr, solar_3d::MOONS[m].col);
                    if (showLabels || r > 18.0f) UiText(solar_3d::MOONS[m].name, (int)ms.x + (int)mr + 3, (int)ms.y - 5, 11, Fade(solar_3d::MOONS[m].col, 0.8f));
                }
            }
        }
        if (selBody == BODY_SUN || hovBody == BODY_SUN) DrawCircleLines((int)bodyScr[BODY_SUN].x, (int)bodyScr[BODY_SUN].y, 14.0f, selBody == BODY_SUN ? WHITE : GRAY);
        UiText("Sun", (int)bodyScr[BODY_SUN].x + 12, (int)bodyScr[BODY_SUN].y - 20, 14, { 255, 230, 150, 255 });

        for (size_t k = 0; k < helioMissions.size(); ++k) {
            const int mi = helioMissions[k], bi = BODY_MISSION0 + (int)k;
            if (!missionShown(mi)) continue;
            const Mission& m = missions[mi];
            const bool sel = selBody == bi, hov = hovBody == bi, ended = simTime > missionEndEff(m);
            float w; const Vector2 s = projectToScreen(solarRelativePosition(bodyPos[bi]), &w);
            if (w <= 0) continue;
            const Color c = ended ? Fade(m.color, 0.45f) : m.color;
            const float r = sel || hov ? 6.5f : 5.0f;
            icons.drawOutlined(Icon::Probe, s, r * 3.4f, 0.0f, c);
            if (sel || hov) DrawCircleLines((int)s.x, (int)s.y, r + 7.0f, sel ? WHITE : GRAY);
            if (showLabels || sel || hov) UiText(m.name.c_str(), (int)s.x + (int)r + 6, (int)s.y - 7, 13, Fade(c, 0.95f));
        }
    };

    // ---- Live hazard layers, launches and decay watch (Globe and Map views) ----------------------------------------
    auto viewPoint = [&](double lat, double lon, Vector2& out) -> bool {
        if (mode == Mode::Map) {
            out = latLonToScreen(lat, lon);
        } else {
            const double la = lat * DEG, lo = lon * DEG;
            const Vector3 dir{ (float)(std::cos(la) * std::cos(lo)), (float)std::sin(la), (float)(-std::cos(la) * std::sin(lo)) };
            const Vector3 wp = Vector3Transform(Vector3Scale(dir, earthR * 1.002f), earthModel.transform);
            if (Vector3DotProduct(wp, cam.position) < earthR * earthR) return false;  // far side of the globe
            out = projectToScreen(wp);
        }
        return out.x > -20.0f && out.x < screenWidth + 20.0f && out.y > toolbarHeight - 8.0f && out.y < screenHeight + 20.0f;
    };
    auto focusLatLon = [&](double lat, double lon) {
        if (mode == Mode::Map) {
            mapCentreU = (lon + 180.0) / 360.0;
            const double sn = std::sin(lat * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
            mapWidthPx = std::max(mapWidthPx, (double)screenWidth * 24.0);
        } else { faceGlobeTowards(lat, lon); distGoal = std::min(distGoal, earthR + 6.0f); }
    };
    auto countdown = [&](double t) -> std::string {
        const double d = t - nowUnix();
        if (d <= 0) return d > -7200 ? "now" : "launched";
        const long long s = (long long)d;
        if (s >= 86400) return TextFormat("T-%lldd %02lldh", s / 86400, (s % 86400) / 3600);
        return TextFormat("T-%02lld:%02lld:%02lld", s / 3600, (s % 3600) / 60, s % 60);
    };
    auto refreshHazardData = [&]() {
        if (hazards.version() != hazardVer) {
            hazardVer = hazards.version();
            quakeList = hazards.quakes(); eventList = hazards.events(); auroraList = hazards.aurora(); spaceWx = hazards.weather();
            std::fill(auroraPix.begin(), auroraPix.end(), (unsigned char)0);  // the forecast grid as a texture for the aurora shells
            for (const AuroraPoint& a : auroraList) {
                const int x = (((int)std::floor(a.lon + 180.0f)) % 360 + 360) % 360, y = std::clamp((int)std::floor(90.0f - a.lat), 0, 180);
                auroraPix[(size_t)y * 360 + x] = (unsigned char)std::min(255, (int)(a.p * 2.55f));
            }
            UpdateTexture(auroraTex, auroraPix.data());
        }
        if (launchFeed.version() != launchVer) { launchVer = launchFeed.version(); launchList = launchFeed.launches(); }
    };

    auto drawHazardOverlays = [&]() {
        if (mode != Mode::Globe && mode != Mode::Map) return;
        refreshHazardData();
        hazardTip.clear();
        float bestD = 11.0f * 11.0f;
        auto consider = [&](const Vector2& s, const std::function<std::string()>& tipFn) {
            const float dx = s.x - mouse.x, dy = s.y - mouse.y, d2 = dx * dx + dy * dy;
            if (d2 < bestD && !ui.overUi) { bestD = d2; hazardTip = tipFn(); }  // text is built only for a new nearest marker
        };
        const double nowT = nowUnix();
        double pt = GetTime();
        if (auroraOn && !auroraList.empty()) {
            BeginBlendMode(BLEND_ADDITIVE);
            // One OVATION grid cell is 1 degree: size the dots so neighbours blend into a continuous band at any zoom.
            const float pxPerUnit = (float)(screenHeight * 0.5 / (std::max(0.5f, dist - earthR) * 0.414));
            const float cell = mode == Mode::Map ? (float)(mapWidthPx / 360.0) + 1.0f : std::clamp(0.111f * pxPerUnit * 0.8f, 1.6f, 14.0f);
            for (const AuroraPoint& a : auroraList) {
                Vector2 s;
                if (mode == Mode::Globe) continue;  // the globe draws the aurora as glowing shells instead
                if (!viewPoint(a.lat, a.lon, s)) continue;
                const float alpha = std::min(0.45f, a.p / 70.0f + 0.04f);
                const Color c = a.p >= 30 ? Color{ 255, 120, 200, 255 } : a.p >= 12 ? Color{ 160, 255, 120, 255 } : Color{ 60, 235, 160, 255 };
                if (mode == Mode::Map) DrawRectangleV({ s.x - cell * 0.5f, s.y - cell * 0.5f }, { cell, cell / std::max(0.3f, (float)std::cos(a.lat * DEG)) }, Fade(c, alpha));
                else DrawCircleV(s, cell, Fade(c, alpha * 0.55f));
            }
            EndBlendMode();
        }
        profAdd(0, pt); pt = GetTime();
        if (eventsOn) {
            const float k = opts.markerScale;
            for (const NaturalEvent& e : eventList) {
                Vector2 s;
                if (!viewPoint(e.lat, e.lon, s)) continue;
                if (e.category == "wildfires") {
                    const float r = (2.2f + std::min(2.6f, (float)std::log10(std::max(10.0, e.magnitude)) * 0.6f)) * k;
                    icons.draw(Icon::Disc, s, (r + 1.5f) * 2.0f, 0.0f, Fade(Color{ 255, 90, 20, 255 }, 0.30f));
                    icons.draw(Icon::Disc, s, r * 2.0f, 0.0f, Color{ 255, 150, 40, 235 });
                } else if (e.category == "volcanoes") {
                    DrawPoly(s, 3, 7.5f * k, -90.0f, Color{ 255, 70, 60, 255 });
                    DrawPolyLinesEx(s, 3, 9.0f * k, -90.0f, 1.2f, Fade(BLACK, 0.7f));
                } else if (e.category == "severeStorms") {
                    DrawCircleLines((int)s.x, (int)s.y, 9.0f * k, Color{ 200, 140, 255, 255 });
                    DrawCircleV(s, 3.0f * k, Color{ 200, 140, 255, 255 });
                } else if (e.category == "floods") {
                    DrawRectangleV({ s.x - 4.0f * k, s.y - 4.0f * k }, { 8.0f * k, 8.0f * k }, Color{ 80, 160, 255, 235 });
                } else {
                    icons.draw(Icon::Disc, s, 7.0f * k, 0.0f, Color{ 200, 200, 120, 220 });
                }
                consider(s, [&e]() {
                    const char* kind = e.category == "wildfires" ? "Wildfire: " : e.category == "volcanoes" ? "Volcano: " : e.category == "severeStorms" ? "Storm: " : e.category == "floods" ? "Flood: " : "";
                    std::string tip = std::string(kind) + e.title + (e.magnitude > 0 ? TextFormat("  (%.0f %s)", e.magnitude, e.unit.c_str()) : "");
                    if (e.time > 0) tip += "  ·  " + formatTime(e.time, "%Y-%m-%d");
                    return tip;
                });
            }
        }
        profAdd(1, pt); pt = GetTime();
        if (quakesOn) {
            for (const Quake& q : quakeList) {
                Vector2 s;
                if (!viewPoint(q.lat, q.lon, s)) continue;
                const float r = std::clamp(2.0f + (float)(q.mag - 2.5) * 2.6f, 3.0f, 20.0f) * opts.markerScale;
                const Color c = q.depthKm < 35 ? Color{ 255, 80, 70, 255 } : q.depthKm < 100 ? Color{ 255, 170, 60, 255 } : q.depthKm < 300 ? Color{ 120, 230, 120, 255 } : Color{ 90, 160, 255, 255 };
                const double age = (nowT - q.time) / 3600.0;
                const float a = age < 1.0 ? 1.0f : age < 6.0 ? 0.85f : 0.65f;
                DrawCircleV(s, r, Fade(c, 0.28f * a));
                DrawCircleLines((int)s.x, (int)s.y, r, Fade(c, a));
                DrawCircleV(s, 1.8f, Fade(c, a));
                if (q.tsunami) DrawCircleLines((int)s.x, (int)s.y, r + 3.0f, Color{ 90, 220, 255, 255 });
                consider(s, [&q, age]() { return std::string(TextFormat("M%.1f  %s  ·  depth %.0f km  ·  %.0f h ago%s", q.mag, q.place.c_str(), q.depthKm, std::max(0.0, age), q.tsunami ? "  ·  tsunami alert" : "")); });
            }
        }
        profAdd(2, pt); pt = GetTime();
        if (launchesOn) {
            std::vector<size_t> shownPad;
            for (size_t i = 0; i < launchList.size(); ++i) {
                const Launch& l = launchList[i];
                if (!l.hasPad || l.net < nowT - 7200.0) continue;
                bool dup = false;
                for (size_t j : shownPad) if (std::fabs(launchList[j].lat - l.lat) < 0.05 && std::fabs(launchList[j].lon - l.lon) < 0.05) { dup = true; break; }
                if (dup) continue;  // several launches from one pad: show the soonest
                shownPad.push_back(i);
                Vector2 s;
                if (!viewPoint(l.lat, l.lon, s)) continue;
                const double hours = (l.net - nowT) / 3600.0;
                const Color c = hours < 24.0 ? Color{ 255, 220, 90, 255 } : hours < 72.0 ? Color{ 255, 160, 70, 255 } : Color{ 170, 182, 205, 255 };
                if (hours < 24.0) DrawCircleLines((int)s.x, (int)s.y, 10.0f + 3.0f * std::sin((float)GetTime() * 3.0f), Fade(c, 0.6f));
                icons.drawOutlined(Icon::Rocket, s, 20.0f * opts.markerScale, 0.0f, c);
                std::string nm = l.name.substr(0, l.name.find(" | "));
                if (showLabels) UiText((nm + "  " + countdown(l.net)).c_str(), (int)s.x + 11, (int)s.y - 7, 12, Fade(c, 0.95f));
                consider(s, [&]() { return l.name + "  ·  " + l.provider + "  ·  " + countdown(l.net) + "  ·  " + l.pad + ", " + l.location; });
            }
        }
        if (decayOn) {
            for (size_t i = 0; i < entities.size(); ++i) {
                if (!vis[i]) continue;
                const double perigee = entities[i].orbit.a * (1.0 - entities[i].orbit.e) - earth.radiusKm;
                if (perigee > 260.0) continue;
                DrawCircleLines((int)screenPositions[i].x, (int)screenPositions[i].y, 6.0f, Color{ 255, 90, 80, 230 });
            }
        }
        profAdd(3, pt);
        if (!hazardTip.empty() && ui.tip.empty()) { ui.tip = hazardTip; ui.tipAt = mouse; }
    };

    // Extra overlays: borders, airports, weather warnings, buoys, cables ... (overlays.hpp). Tile overlays are drawn with the map.
    auto drawExtraOverlays = [&]() {
        if (mode != Mode::Globe && mode != Mode::Map) return;
        bool any = false;
        for (int i = 0; i < ov::COUNT; ++i) {
            if (!ovOn[i] || ov::defs()[i].kind == ov::Tile) continue;
            any = true;
            if (ovFeed.version((ov::Id)i) != ovVer[i]) { ovVer[i] = ovFeed.version((ov::Id)i); ovData[i] = ovFeed.data((ov::Id)i); }
        }
        if (mode == Mode::Map && ovOn[ov::METAR]) {  // the METAR feed follows the area on screen
            double la0, lo0, la1, lo1;
            screenToLatLon(0, toolbarHeight, la1, lo0); screenToLatLon(screenWidth, screenHeight, la0, lo1);
            if (lo1 > lo0 && la1 > la0) ovFeed.setView(la0, lo0, la1, lo1); else ovFeed.setView(0, 0, 0, 0);
        }
        if (!any && fences.zones.empty()) return;
        ov::View v;
        v.map = mode == Mode::Map; v.sw = screenWidth; v.sh = screenHeight; v.top = toolbarHeight;
        v.cu = mapCentreU; v.cv = mapCentreV; v.mapW = mapWidthPx;
        if (v.map) v.pxPerDeg = (float)(mapWidthPx / 360.0);
        else v.pxPerDeg = (float)(screenHeight * 0.5 / (std::max(0.5f, dist - earthR) * 0.414)) * earthR * 0.01745f * 0.9f;
        v.mouse = mouse; v.hoverOk = !ui.overUi; v.labels = showLabels; v.opacity = opts.ovOpacity;
        const float R = earthR * 1.002f, camR2 = earthR * earthR;
        const Vector3 camPos = cam.position;
        const Vector3 camLocal = Vector3Transform(camPos, MatrixInvert(earthModel.transform));  // the camera in the globe's own frame: hidden points are rejected before any matrix work
        const float hideBelow = camR2 / R;
        auto proj = [&](const ov::Geo& g, Vector2& out) -> bool {
            if (v.map) {
                double du = g.u - mapCentreU; du -= std::floor(du + 0.5);
                out = { (float)(screenWidth * 0.5 + du * mapWidthPx), (float)(screenHeight * 0.5 + (g.v - mapCentreV) * mapWidthPx) };
                return true;
            }
            if (g.x * camLocal.x + g.y * camLocal.y + g.z * camLocal.z < hideBelow) return false;
            out = projectToScreen(Vector3Transform(Vector3{ g.x * R, g.y * R, g.z * R }, earthModel.transform));
            return true;
        };
        ov::Hover hov;
        static const ov::Id order[] = { ov::TIMEZONES, ov::STATES, ov::BORDERS, ov::CABLES, ov::SIGMET, ov::NWS, ov::PORTS, ov::AIRPORTS, ov::BUOYS, ov::METAR, ov::SITES, ov::GDACS, ov::FIREBALLS, ov::NHC };
        for (ov::Id id : order) if (ovOn[id] && ovData[id]) ov::drawOverlay(id, *ovData[id], v, proj, hov);
        if (zonesDirty) rebuildZones();
        ov::drawLines(zoneData, v, proj, hov, 2.0f, 0.95f, false, nullptr, 0, Color{ 255, 120, 60, 255 }, true);
        if (!hov.text.empty() && ui.tip.empty()) { ui.tip = hov.text; ui.tipAt = mouse; }
    };

    // Left-hand cards: space weather, launches and decay watch.
    auto drawLiveCards = [&]() {
        if (mode != Mode::Globe && mode != Mode::Map) return;
        refreshHazardData();
        int y = readoutBottomY + 6;
        const float cx = 12.0f, cw = 270.0f;
        if (auroraOn) {
            PanelData pd;
            pd.title = "Space weather"; pd.tc = { 120, 240, 170, 255 }; pd.sub = "NOAA Space Weather Prediction Center";
            if (spaceWx.kpOk) {
                const Color kc = spaceWx.kp >= 5 ? Color{ 255, 110, 90, 255 } : spaceWx.kp >= 4 ? Color{ 255, 210, 90, 255 } : positiveColor;
                pd.rows.push_back({ "Kp index", TextFormat("%.1f   %s", spaceWx.kp, geomagneticStorm(spaceWx.kp)), kc, false });
            }
            if (spaceWx.xrayOk) {
                const std::string cl = xrayClass(spaceWx.xrayFlux);
                const Color xc = cl[0] == 'X' ? Color{ 255, 90, 80, 255 } : cl[0] == 'M' ? Color{ 255, 160, 70, 255 } : cl[0] == 'C' ? Color{ 255, 220, 100, 255 } : positiveColor;
                pd.rows.push_back({ "Solar X-rays", cl + "  (GOES)", xc, false });
            }
            if (spaceWx.auroraOk) pd.rows.push_back({ "Aurora", TextFormat("forecast for %s UTC", formatTime(spaceWx.auroraForecast, "%H:%M").c_str()), textColor, false });
            if (pd.rows.empty()) pd.rows.push_back({ "Status", "loading...", mutedColor, false });
            const int h = uiDrawPanel(pd, (int)cx, y, (int)cw);
            ui.region({ cx, (float)y, cw, (float)h });
            y += h + 8;
        }
        if (launchesOn) {
            const double nowT = nowUnix();
            std::vector<const Launch*> up;
            for (const Launch& l : launchList) if (l.net >= nowT - 7200.0) up.push_back(&l);
            const int rows = (int)std::min<size_t>(up.size(), 7);
            const float h = 58.0f + std::max(1, rows) * 24.0f + 6.0f;
            uiShadowBox({ cx, (float)y, cw, h });
            ui.region({ cx, (float)y, cw, h });
            DrawRectangle((int)cx + 1, y + 1, 4, 52, Fade(Color{ 255, 205, 90, 255 }, 0.9f));
            UiText("Upcoming launches", (int)cx + 14, y + 8, 20, Color{ 255, 205, 90, 255 });
            UiText("Launch Library 2  ·  click to centre on the pad", (int)cx + 14, y + 33, 12, mutedColor);
            if (up.empty()) UiText(launchFeed.status().empty() ? "loading..." : launchFeed.status().c_str(), (int)cx + 14, y + 62, 13, mutedColor);
            for (int i = 0; i < rows; ++i) {
                const Launch& l = *up[i];
                const float ry = y + 58.0f + i * 24.0f;
                const Rectangle rr{ cx + 6, ry, cw - 12, 23 };
                const bool hv = ui.hover(rr);
                if (hv) DrawRectangleRounded(rr, 0.2f, 4, Fade(WHITE, 0.08f));
                const double hours = (l.net - nowT) / 3600.0;
                const Color c = hours < 24.0 ? Color{ 255, 220, 90, 255 } : hours < 72.0 ? Color{ 255, 170, 80, 255 } : Color{ 190, 200, 220, 255 };
                UiText(countdown(l.net).c_str(), (int)cx + 14, (int)ry + 4, 12, c);
                std::string nm = l.name.substr(0, l.name.find(" | ")) + "  " + (l.mission.empty() ? "" : l.mission);
                if (nm.size() > 28) nm = nm.substr(0, 27) + "...";
                UiText(nm.c_str(), (int)cx + 88, (int)ry + 4, 13, textColor);
                if (station.set && l.hasPad && !sky::launchVisibility(station, l.lat, l.lon, l.net, earth.radiusKm).empty()) DrawCircle((int)(cx + cw - 16), (int)ry + 12, 4.0f, Color{ 110, 230, 140, 255 });  // can be seen from your station
                if (hv) { ui.tip = l.name + "  ·  " + l.provider + "  ·  " + l.pad + ", " + l.location + "  ·  " + l.statusName; ui.tipAt = mouse; }
                if (ui.clicked(rr) && l.hasPad) focusLatLon(l.lat, l.lon);
                if (hv && station.set && l.hasPad) { const std::string vis = sky::launchVisibility(station, l.lat, l.lon, l.net, earth.radiusKm); if (!vis.empty()) ui.tip += "  ·  from your station: " + vis; }
            }
            y += (int)h + 8;
        }
        if (ovOn[ov::NEO] && ovData[ov::NEO]) {
            const auto& rowsN = ovData[ov::NEO]->rows;
            const int n = (int)std::min<size_t>(rowsN.size(), 7);
            const float h = 58.0f + std::max(1, n) * 36.0f + 6.0f;
            uiShadowBox({ cx, (float)y, cw, h });
            ui.region({ cx, (float)y, cw, h });
            DrawRectangle((int)cx + 1, y + 1, 4, 52, Fade(Color{ 190, 160, 255, 255 }, 0.9f));
            UiText("Asteroid flybys", (int)cx + 14, y + 8, 20, Color{ 200, 175, 255, 255 });
            UiText("NASA / JPL  ·  LD = lunar distance (384,400 km)", (int)cx + 14, y + 33, 12, mutedColor);
            if (n == 0) UiText("none in the next 60 days, or loading", (int)cx + 14, y + 62, 13, mutedColor);
            for (int i = 0; i < n; ++i) {
                const float ry = y + 58.0f + i * 36.0f;
                UiText(rowsN[i].first.c_str(), (int)cx + 14, (int)ry + 2, 13, textColor);
                UiText(rowsN[i].second.c_str(), (int)cx + 14, (int)ry + 19, 11, mutedColor);
            }
            y += (int)h + 8;
        }
        if (skyOn) {
            const double nowT = nowUnix();
            if (station.set && (nowT - skyCacheAt > 60.0 || station.lat != skyCacheLat || station.lon != skyCacheLon)) { skyCache = sky::compute(station, nowT, earth.radiusKm); skyCacheAt = nowT; skyCacheLat = station.lat; skyCacheLon = station.lon; }
            const float h = station.set ? 262.0f : 84.0f;
            uiShadowBox({ cx, (float)y, cw, h });
            ui.region({ cx, (float)y, cw, h });
            DrawRectangle((int)cx + 1, y + 1, 4, 52, Fade(Color{ 120, 170, 255, 255 }, 0.9f));
            UiText("Sky tonight", (int)cx + 14, y + 8, 20, Color{ 150, 190, 255, 255 });
            if (!station.set) UiText("Right-click the globe or map to set your ground station", (int)cx + 14, y + 40, 12, mutedColor);
            else {
                UiText(TextFormat("%.2f, %.2f  ·  times in UTC", station.lat, station.lon), (int)cx + 14, y + 33, 12, mutedColor);
                const sky::Tonight& w = skyCache;
                auto row = [&](float ry, const char* label, double t, const char* none) {
                    UiText(label, (int)cx + 14, (int)ry, 13, mutedColor);
                    const bool otherDay = t > 0 && std::floor(t / 86400.0) != std::floor(nowT / 86400.0);
                    UiText(t > 0 ? (formatTime(t, "%H:%M") + (otherDay ? "  (next day)" : "")).c_str() : none, (int)cx + 190, (int)ry, 13, textColor);
                };
                float ry = y + 58.0f;
                UiText(w.sunUp ? "The Sun is up" : "The Sun is down", (int)cx + 14, (int)ry, 13, w.sunUp ? Color{ 255, 220, 120, 255 } : textColor); ry += 22.0f;
                row(ry, "Sunset", w.sunset, "none in 30 h"); ry += 20.0f;
                row(ry, "Civil dusk (sky darkens)", w.civilDusk, "none in 30 h"); ry += 20.0f;
                row(ry, "Astronomical dusk", w.astroDusk, "never fully dark"); ry += 20.0f;
                row(ry, "Astronomical dawn", w.astroDawn, "never fully dark"); ry += 20.0f;
                row(ry, "Sunrise", w.sunrise, "none in 30 h"); ry += 24.0f;
                UiText(TextFormat("%s  ·  %.0f%% lit", w.phase.c_str(), w.illumination * 100.0), (int)cx + 14, (int)ry, 13, Color{ 230, 230, 200, 255 }); ry += 20.0f;
                row(ry, "Moonrise", w.moonrise, "none in 30 h"); ry += 20.0f;
                row(ry, "Moonset", w.moonset, "none in 30 h"); ry += 20.0f;
                UiText(w.darkHours > 0 ? TextFormat("Moon-free dark sky: %.1f h", w.darkHours) : "No moon-free dark window tonight", (int)cx + 14, (int)ry, 13, w.darkHours > 0 ? Color{ 130, 220, 150, 255 } : mutedColor);
            }
            y += (int)h + 8;
        }
        if (decayOn && satMode) {
            std::vector<std::pair<double, int>> low;
            for (size_t i = 0; i < entities.size(); ++i) {
                const double perigee = entities[i].orbit.a * (1.0 - entities[i].orbit.e) - earth.radiusKm;
                if (perigee < 260.0 && perigee > 100.0) low.push_back({ perigee, (int)i });
            }
            std::sort(low.begin(), low.end());
            const int rows = (int)std::min<size_t>(low.size(), 7);
            const float h = 58.0f + std::max(1, rows) * 24.0f + 6.0f;
            uiShadowBox({ cx, (float)y, cw, h });
            ui.region({ cx, (float)y, cw, h });
            DrawRectangle((int)cx + 1, y + 1, 4, 52, Fade(Color{ 255, 100, 90, 255 }, 0.9f));
            UiText("Decay watch", (int)cx + 14, y + 8, 20, Color{ 255, 120, 110, 255 });
            UiText(TextFormat("%zu objects with perigee under 260 km", low.size()), (int)cx + 14, y + 33, 12, mutedColor);
            if (low.empty()) UiText("none in the loaded catalogue", (int)cx + 14, y + 62, 13, mutedColor);
            for (int i = 0; i < rows; ++i) {
                const Entity& e = entities[low[i].second];
                const float ry = y + 58.0f + i * 24.0f;
                const Rectangle rr{ cx + 6, ry, cw - 12, 23 };
                if (ui.hover(rr)) DrawRectangleRounded(rr, 0.2f, 4, Fade(WHITE, 0.08f));
                UiText(TextFormat("%.0f km", low[i].first), (int)cx + 14, (int)ry + 4, 12, Color{ 255, 140, 110, 255 });
                std::string nm = e.name; if (nm.size() > 17) nm = nm.substr(0, 16) + "...";
                UiText(nm.c_str(), (int)cx + 78, (int)ry + 4, 13, textColor);
                const double lifeDays = estimateLifetimeDays(e.orbit.a - earth.radiusKm, e.bstar);  // a rough re-entry estimate from the drag term
                const char* life = lifeDays < 0 ? "" : lifeDays < 2.0 ? TextFormat("~%.0f h", lifeDays * 24.0) : lifeDays < 90.0 ? TextFormat("~%.0f d", lifeDays) : lifeDays < 700.0 ? TextFormat("~%.0f mo", lifeDays / 30.4) : TextFormat("~%.0f y", lifeDays / 365.25);
                UiText(life, (int)(cx + cw - 12 - UiMeasure(life, 12)), (int)ry + 4, 12, Color{ 255, 170, 120, 255 });
                if (ui.clicked(rr)) { if (mode != Mode::Globe) setMode(Mode::Globe); selected = low[i].second; selMission = -1; follow = true; distGoal = 0.6f; }
            }
            y += (int)h + 8;
        }
    };

    auto drawMissionOverlay = [&]() {
        if (mode != Mode::Globe) return;
        for (int mi : earthMissions) {
            if (!missionShown(mi)) continue;
            const Mission& m = missions[mi];
            if (!m.covers(simTime)) continue;
            const Vector3 p = missionScenePos(m, std::min(simTime, missionEndEff(m)));
            if (Vector3DotProduct(Vector3Subtract(p, cam.position), fwd) <= 0.0f || occludedByBody(cam.position, p, earthR)) continue;
            const Vector2 s = projectToScreen(p);
            const bool sel = selMission == mi, hov = hovMission == mi;
            const Icon mi2 = m.key == "starship" ? Icon::Rocket : (m.key == "jwst" || m.key == "roman") ? Icon::SatTelescope : Icon::Capsule;
            icons.drawOutlined(mi2, s, (sel || hov ? 30.0f : 22.0f) * opts.markerScale, 0.0f, m.color);
            if (sel || hov) DrawCircleLines((int)s.x, (int)s.y, 19, sel ? WHITE : GRAY);
            if (showLabels || sel || hov) UiText(m.name.c_str(), (int)s.x + 14, (int)s.y - 7, 14, Fade(m.color, 0.97f));
        }
    };

    auto drawSkyScene = [&]() {

        auto lerpC = [](Color a, Color b, float t) { return Color{ (unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t), (unsigned char)(a.b + (b.b - a.b) * t), 255 }; };
        struct Key { float alt; Color top, hor; };
        static const Key keys[] = { { -18, { 2, 4, 12, 255 }, { 10, 14, 30, 255 } }, { -12, { 6, 10, 32, 255 }, { 30, 36, 70, 255 } }, { -6, { 18, 30, 75, 255 }, { 120, 80, 110, 255 } },
                                    { 0, { 40, 70, 130, 255 }, { 235, 150, 90, 255 } }, { 10, { 60, 110, 190, 255 }, { 150, 190, 235, 255 } } };
        Color skyTop = keys[0].top, skyHor2 = keys[0].hor;
        const float sa = (float)sunAltDeg;
        if (sa >= keys[4].alt) { skyTop = keys[4].top; skyHor2 = keys[4].hor; }
        else if (sa > keys[0].alt)
            for (int k = 1; k < 5; ++k)
                if (sa <= keys[k].alt) { const float t = (sa - keys[k - 1].alt) / (keys[k].alt - keys[k - 1].alt); skyTop = lerpC(keys[k - 1].top, keys[k].top, t); skyHor2 = lerpC(keys[k - 1].hor, keys[k].hor, t); break; }
        DrawRectangleGradientV(0, 0, (int)screenWidth, (int)screenHeight, skyTop, skyHor2);
        {
            double se, sn, su;
            toHorizontalFrame(sunDirection, se, sn, su);
            const float fVec[3] = { (float)fx, (float)fy, (float)fz };
            const float rVec[3] = { (float)rxv, (float)ryv, 0.0f };
            const float uVec[3] = { (float)ux, (float)uy, (float)uz };
            const float sVec[3] = { (float)se, (float)sn, (float)su };
            const float tanHalf[2] = { (float)(screenWidth * 0.5 / skyK), (float)(screenHeight * 0.5 / skyK) };
            const float res[2] = { screenWidth, screenHeight };
            const float expVal = 1.0f;
            SetShaderValue(skySh, skyFwdLoc, fVec, SHADER_UNIFORM_VEC3);
            SetShaderValue(skySh, skyRightLoc, rVec, SHADER_UNIFORM_VEC3);
            SetShaderValue(skySh, skyUpLoc, uVec, SHADER_UNIFORM_VEC3);
            SetShaderValue(skySh, skyTanLoc, tanHalf, SHADER_UNIFORM_VEC2);
            SetShaderValue(skySh, skyResLoc, res, SHADER_UNIFORM_VEC2);
            SetShaderValue(skySh, skySunLoc, sVec, SHADER_UNIFORM_VEC3);
            SetShaderValue(skySh, skyExpLoc, &expVal, SHADER_UNIFORM_FLOAT);
            BeginShaderMode(skySh);
            DrawRectangle(0, 0, (int)screenWidth, (int)screenHeight, WHITE);
            EndShaderMode();
        }
        const float starVis = Clamp((float)((-sunAltDeg - 3.0) / 9.0), 0.0f, 1.0f);
        const double Tc = (simTime / 86400.0 - 10957.5) / 36525.0;

        {
            const double elRings[] = { 0.0, -4.0, -10.0, -20.0, -35.0, -55.0, -80.0 };
            const int NA = 72, NR = 7;
            static Vector2 pts[7][73];
            static bool okp[7][73];
            for (int ri = 0; ri < NR; ++ri)
                for (int ai = 0; ai <= NA; ++ai) {
                    const double az = ai * 2.0 * PI_D / NA, el = elRings[ri] * DEG;
                    okp[ri][ai] = projectSkyDirection(std::cos(el) * std::sin(az), std::cos(el) * std::cos(az), std::sin(el), pts[ri][ai]);
                }
            const Color g0 = lerpC({ 14, 16, 18, 255 }, skyHor2, 0.18f), g1 = { 6, 7, 8, 255 };
            for (int ri = 0; ri < NR - 1; ++ri)
                for (int ai = 0; ai < NA; ++ai) {
                    if (!(okp[ri][ai] && okp[ri][ai + 1] && okp[ri + 1][ai] && okp[ri + 1][ai + 1])) continue;
                    const Color c = lerpC(g0, g1, std::min(1.0f, ri / 3.0f));
                    const Vector2 a = pts[ri][ai], b = pts[ri][ai + 1], d = pts[ri + 1][ai], e2 = pts[ri + 1][ai + 1];
                    DrawTriangle(a, d, b, c); DrawTriangle(a, b, d, c); DrawTriangle(b, d, e2, c); DrawTriangle(b, e2, d, c);
                }
            for (int ai = 0; ai < NA; ++ai) if (okp[0][ai] && okp[0][ai + 1]) DrawLineEx(pts[0][ai], pts[0][ai + 1], 1.5f, Fade(WHITE, 0.35f));
            for (double el : { 30.0, 60.0 }) {
                Vector2 pv{}; bool have = false;
                for (int ai = 0; ai <= NA; ++ai) {
                    const double az = ai * 2.0 * PI_D / NA, e = el * DEG;
                    Vector2 q;
                    const bool ok = projectSkyDirection(std::cos(e) * std::sin(az), std::cos(e) * std::cos(az), std::sin(e), q);
                    if (ok && have) DrawLineV(pv, q, Fade(WHITE, 0.07f));
                    pv = q; have = ok;
                }
            }
            static const char* cardinals[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
            for (int k = 0; k < 8; ++k) {
                const double az = k * PI_D / 4.0, e = 3.0 * DEG;
                Vector2 q;
                if (projectSkyDirection(std::cos(e) * std::sin(az), std::cos(e) * std::cos(az), std::sin(e), q))
                    UiText(cardinals[k], (int)q.x - UiMeasure(cardinals[k], k % 2 ? 12 : 16) / 2, (int)q.y - 20, k % 2 ? 12 : 16, k % 2 ? Fade(WHITE, 0.5f) : Color{ 235, 240, 250, 255 });
            }
        }

        if (starVis > 0.01f) {
            for (const auto& b : band) {
                const Vec3d v = precessToDate({ b.first.x, -b.first.z, b.first.y });
                double e, n, u;
                toHorizontalFrame(v, e, n, u);
                if (u < 0.0) continue;
                Vector2 q;
                if (projectSkyDirection(e, n, u, q)) DrawPixelV(q, Fade(b.second, starVis * 0.8f));
            }
            if (opts.showConst) {
                for (const ConstellationSegment& g : consSegs) {
                    double e1, n1, u1, e2, n2, u2;
                    toHorizontalFrame(precessToDate(g.from), e1, n1, u1); toHorizontalFrame(precessToDate(g.to), e2, n2, u2);
                    if (u1 < -0.05 && u2 < -0.05) continue;
                    Vector2 a, b;
                    if (projectSkyDirection(e1, n1, u1, a) && projectSkyDirection(e2, n2, u2, b)) DrawLineV(a, b, Fade({ 105, 150, 235, 255 }, 0.38f * starVis));
                }
                for (const ConstellationLabel& c : consLabels) {
                    double e, n, u;
                    toHorizontalFrame(precessToDate(c.direction), e, n, u);
                    Vector2 q;
                    if (u > 0.02 && projectSkyDirection(e, n, u, q)) UiText(c.name.c_str(), (int)q.x - UiMeasure(c.name.c_str(), 12) / 2, (int)q.y - 6, 12, Fade({ 125, 165, 245, 255 }, 0.75f * starVis));
                }
            }
            for (const auto& st : sky) {
                const Vec3d v = precessToDate({ st.direction.x, -st.direction.z, st.direction.y });
                double e, n, u;
                toHorizontalFrame(v, e, n, u);
                if (u < -0.01) continue;
                Vector2 q;
                if (!projectSkyDirection(e, n, u, q) || q.x < -10 || q.x > screenWidth + 10 || q.y < -10 || q.y > screenHeight + 10) continue;
                const float ext = 0.35f + 0.65f * Clamp((float)(u / 0.25), 0.0f, 1.0f);
                const float k = starVis * ext * opts.starBright;
                const Color c{ (unsigned char)std::min(255.0f, st.color.r * k * 1.25f), (unsigned char)std::min(255.0f, st.color.g * k * 1.25f), (unsigned char)std::min(255.0f, st.color.b * k * 1.25f), 255 };
                const int sz = st.pixelSize + (st.pixelSize > 1 ? 1 : 0);
                if (sz <= 1) DrawPixelV(q, c); else DrawCircleV(q, sz * 0.7f, c);
            }
            if (opts.showDeepSky) {
                const float vis2 = starVis * opts.starBright;
                const Color ink{ 255, 190, 120, 255 };
                for (const DeepSkyObject& o : deepSky) {
                    double e, n, u;
                    toHorizontalFrame(precessToDate(o.direction), e, n, u);
                    if (u < 0.0) continue;
                    Vector2 q;
                    if (!projectSkyDirection(e, n, u, q) || q.x < -20 || q.x > screenWidth + 20 || q.y < -20 || q.y > screenHeight + 20) continue;
                    if (o.mag > 8.5 && skyFov > 70.0f) continue;  // keep a wide view uncluttered
                    // apparent size in pixels from the angular size and the current field of view
                    const float pxPerDeg = (float)(screenHeight / std::max(10.0f, skyFov));
                    const float r = std::clamp((float)(o.sizeArcmin / 60.0) * pxPerDeg * 0.5f, 4.0f, 40.0f);
                    const Color c = Fade(ink, 0.8f * vis2);
                    if (o.type == "G") DrawEllipseLines((int)q.x, (int)q.y, r * 1.3f, r * 0.7f, c);
                    else if (o.type == "GCl") { DrawCircleLines((int)q.x, (int)q.y, r, c); DrawLine((int)(q.x - r), (int)q.y, (int)(q.x + r), (int)q.y, c); DrawLine((int)q.x, (int)(q.y - r), (int)q.x, (int)(q.y + r), c); }
                    else if (o.type == "OCl" || o.type == "*Ass") { for (int k = 0; k < 8; k += 2) DrawCircleSectorLines(q, r, k * 45.0f, k * 45.0f + 30.0f, 4, c); }
                    else if (o.type == "PN") { DrawCircleLines((int)q.x, (int)q.y, r * 0.7f, c); DrawCircleV(q, 1.5f, c); }
                    else DrawRectangleLines((int)(q.x - r * 0.8f), (int)(q.y - r * 0.8f), (int)(r * 1.6f), (int)(r * 1.6f), c);
                    if (showLabels && (o.mag <= 7.0 || skyFov < 60.0f)) UiText(o.label().c_str(), (int)(q.x + r + 5), (int)q.y - 6, 12, Fade(ink, 0.85f * vis2));
                }
            }

            // Major Meteor Shower Radiants
            if (opts.showConst && starVis > 0.20f) {
                for (int s = 0; s < kNumShowers; ++s) {
                    const auto& mtr = kShowers[s];
                    const double ra = mtr.raHours * 15.0 * DEG, dec = mtr.decDeg * DEG;
                    const Vec3d v = precessToDate({ std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec) });
                    double e, n, u;
                    toHorizontalFrame(v, e, n, u);
                    if (u < -0.01) continue;
                    Vector2 q;
                    if (!projectSkyDirection(e, n, u, q) || q.x < -20 || q.x > screenWidth + 20 || q.y < -20 || q.y > screenHeight + 20) continue;
                    DrawCircleLines((int)q.x, (int)q.y, 5.0f, Fade({ 255, 215, 120, 255 }, 0.65f * starVis));
                    DrawLine((int)q.x - 7, (int)q.y, (int)q.x + 7, (int)q.y, Fade({ 255, 215, 120, 255 }, 0.75f * starVis));
                    DrawLine((int)q.x, (int)q.y - 7, (int)q.x, (int)q.y + 7, Fade({ 255, 215, 120, 255 }, 0.75f * starVis));
                    if (showLabels) {
                        UiText(mtr.name, (int)q.x + 9, (int)q.y - 7, 12, Fade({ 255, 225, 150, 255 }, 0.85f * starVis));
                        UiText(mtr.peak, (int)q.x + 9, (int)q.y + 6, 10, Fade(mutedColor, 0.75f * starVis));
                    }
                }
            }
        }

        if (auroraOn) sky_fx::drawSkyAurora(auroraList, skyObs.lat, skyObs.lon, starVis, (float)GetTime(), projectSkyDirection);
        if (adsb.enabled()) sky_fx::drawSkyAircraft(aircraftList, skyObs.lat, skyObs.lon, showLabels, projectSkyDirection);
        terrainHorizon.updateForStation(skyObs.lat, skyObs.lon);
        terrainHorizon.draw(projectSkyDirection);

        const Vec3d sunUnit = sunDirection;
        Vector2 sunScr{ 0, 0 };
        bool sunOk = false;
        {
            double e, n, u;
            toHorizontalFrame(sunUnit, e, n, u);
            sunOk = u > -0.08 && projectSkyDirection(e, n, u, sunScr);
            if (sunOk) {
                DrawCircleGradient((int)sunScr.x, (int)sunScr.y, 170, Fade({ 255, 225, 170, 255 }, u > 0 ? 0.55f : 0.30f), BLANK);
                DrawCircleGradient((int)sunScr.x, (int)sunScr.y, 34, Fade({ 255, 250, 235, 255 }, 0.9f), BLANK);
                DrawCircleV(sunScr, (float)std::max(7.0, skyK * 0.0047), { 255, 250, 232, 255 });
                if (showLabels) UiText("Sun", (int)sunScr.x + 14, (int)sunScr.y - 8, 14, { 255, 235, 170, 255 });
            }
        }
        {
            const Vec3d mg = moonPos(daysSinceJ2000), mt{ mg.x - obsPos.x, mg.y - obsPos.y, mg.z - obsPos.z };
            const double ml = std::sqrt(mt.x * mt.x + mt.y * mt.y + mt.z * mt.z);
            double e, n, u;
            toHorizontalFrame({ mt.x / ml, mt.y / ml, mt.z / ml }, e, n, u);
            Vector2 mp;
            if (u > -0.05 && projectSkyDirection(e, n, u, mp)) {
                const double mgl = std::sqrt(mg.x * mg.x + mg.y * mg.y + mg.z * mg.z);
                const double cosEl = (mg.x * sunUnit.x + mg.y * sunUnit.y + mg.z * sunUnit.z) / mgl;
                const float frac = (float)((1.0 - cosEl) * 0.5), rm = (float)std::max(8.0, skyK * 0.0047);
                const float chi = sunOk ? std::atan2(sunScr.y - mp.y, sunScr.x - mp.x) : 0.0f;
                DrawCircleGradient((int)mp.x, (int)mp.y, rm * 4.0f, Fade({ 200, 210, 235, 255 }, 0.14f), BLANK);
                DrawCircleV(mp, rm, { 34, 38, 48, 255 });
                const float a = rm * (1.0f - 2.0f * frac);
                for (int t = -90; t < 90; t += 10) {
                    auto pt = [&](float x, float y) { return Vector2{ mp.x + x * std::cos(chi) - y * std::sin(chi), mp.y + x * std::sin(chi) + y * std::cos(chi) }; };
                    const float t0 = t * (float)DEG, t1 = (t + 10) * (float)DEG;
                    const Vector2 l0 = pt(rm * std::cos(t0), rm * std::sin(t0)), l1 = pt(rm * std::cos(t1), rm * std::sin(t1));
                    const Vector2 m0 = pt(a * std::cos(t0), rm * std::sin(t0)), m1 = pt(a * std::cos(t1), rm * std::sin(t1));
                    const Color mc{ 236, 236, 226, 255 };
                    DrawTriangle(l0, m0, l1, mc); DrawTriangle(l0, l1, m0, mc); DrawTriangle(l1, m0, m1, mc); DrawTriangle(l1, m1, m0, mc);
                }
                DrawCircleLines((int)mp.x, (int)mp.y, rm, Fade(WHITE, 0.25f));
                if (showLabels) UiText(TextFormat("Moon  %.0f%%", frac * 100.0f), (int)mp.x + (int)rm + 8, (int)mp.y - 7, 14, { 225, 228, 240, 255 });
            }
        }
        {
            static const double pmag[] = { 0.0, -4.2, 0.0, 0.8, -2.2, 0.7, 5.7, 7.8, 14.0 };
            const Vec3d ep = planetPos(2, Tc);
            for (int i = 0; i < 8; ++i) {
                if (i == 2) continue;
                const Vec3d pp = planetPos(i, Tc);
                Vec3d g{ pp.x - ep.x, pp.y - ep.y, pp.z - ep.z };
                const double gl = std::sqrt(g.x * g.x + g.y * g.y + g.z * g.z);
                double e, n, u;
                toHorizontalFrame(precessToDate({ g.x / gl, g.y / gl, g.z / gl }), e, n, u);
                Vector2 q;
                if (u < -0.02 || !projectSkyDirection(e, n, u, q)) continue;
                if (pmag[i] > 6.0 && starVis < 0.6f) continue;
                const float vis = pmag[i] < -2.0 ? 1.0f : Clamp(0.25f + (1.0f - (float)sunAltDeg / 12.0f) * 0.75f, 0.15f, 1.0f);
                const float r = (float)Clamp(2.2 + (3.5 - pmag[i]) * 0.75, 2.2, 7.5);
                const Color c{ PLANETS[i].r, PLANETS[i].g, PLANETS[i].b, 255 };
                DrawCircleGradient((int)q.x, (int)q.y, r * 3.5f, Fade(c, 0.35f * vis), BLANK);
                DrawCircleV(q, r, Fade(c, 0.4f + 0.6f * vis));
                UiText(PLANETS[i].name, (int)q.x + (int)r + 5, (int)q.y - 7, 13, Fade(c, 0.95f));
            }
        }

        for (size_t i = 0; i < entities.size(); ++i) {
            const Entity& e = entities[i];
            if (!vis[i] || e.dot) continue;
            const Color c = skyLit[i] ? e.color : Fade(e.color, 0.3f);
            icons.drawOutlined(satelliteIcon(e.name, e.cat, e.kind == Kind::Ship), screenPositions[i], 22.0f * opts.markerScale, 0.0f, c);
        }
        if (!station.set)
            UiText("Showing the sky from 0°N 0°E.  Right-click the globe or map to set your own location.", (int)(screenWidth - UiMeasure("Showing the sky from 0°N 0°E.  Right-click the globe or map to set your own location.", 14)) / 2, 52, 14, { 255, 220, 120, 255 });
    };

    auto drawGalaxyScene = [&]() {
        const double d = galCam.dist;
        const double pxPerPc = (screenHeight * 0.5) / (d * std::tan(22.5 * DEG));
        const Vector3 tg = galCam.target;
        const float procFade = (float)Clamp((std::log10(d) - std::log10(60.0)) / (std::log10(3000.0) - std::log10(60.0)), 0.0, 1.0);

        const float kProj = (screenHeight * 0.5f) / std::tan(22.5f * (float)DEG);

        if (procFade > 0.0f) {
            for (const solar_3d::GalNebula& neb : solar_3d::galaxyNebulae()) {
                float nw; const Vector2 ns = projectToScreen(Vector3Subtract(galacticToRender(neb.pos.x, neb.pos.z, neb.pos.y), tg), &nw);
                if (nw <= 0) continue;
                const float nr = std::min(neb.radiusPc * (kProj / nw), 320.0f);
                if (nr < 3.0f || ns.x < -nr || ns.x > screenWidth + nr || ns.y < -nr || ns.y > screenHeight + nr) continue;
                DrawCircleGradient((int)ns.x, (int)ns.y, nr, Fade(neb.col, 0.08f * procFade), BLANK);
            }
            float w; const Vector2 gc = projectToScreen(Vector3Subtract({ 0, 0, 0 }, tg), &w);
            if (w > 0) {
                const float k = kProj / w;
                const float rd = std::min(3500.0f * k, 4000.0f), rb = std::min(900.0f * k, 2000.0f);
                if (gc.x > -rd && gc.x < screenWidth + rd && gc.y > -rd && gc.y < screenHeight + rd) {
                    DrawCircleGradient((int)gc.x, (int)gc.y, std::max(rd, 6.0f), Fade({ 255, 210, 140, 255 }, 0.30f * procFade), BLANK);
                    DrawCircleGradient((int)gc.x, (int)gc.y, std::max(rb, 3.0f), Fade({ 255, 235, 190, 255 }, 0.42f * procFade), BLANK);
                }
            }
        }
        canvas.begin(screenWidth, screenHeight);
        if (procFade > 0.01f) {
            for (const GalPoint& p : galaxy) {
                float w; const Vector2 s = projectToScreen({ p.x - tg.x, p.z - tg.y, -p.y - tg.z }, &w);
                if (w <= 0 || s.x < 0 || s.x >= screenWidth || s.y < 0 || s.y >= screenHeight) continue;
                const int a = (int)(p.a * procFade);
                canvas.plot(s.x, s.y, p.r * a / 255, p.g * a / 255, p.b * a / 255, 1);
            }
        }
        for (size_t i = 0; i < catPos.size(); ++i) {
            float w; const Vector2 s = projectToScreen(Vector3Subtract(catPos[i], tg), &w);
            if (w <= 0 || s.x < 0 || s.x >= screenWidth || s.y < 0 || s.y >= screenHeight) continue;
            const int sz = d < 400.0 ? catSz[i] + (d < 60.0 ? 1 : 0) : 1;
            const int mutedColor = d > 2000.0 ? 150 : 255;
            canvas.plot(s.x, s.y, catCol[i].r * mutedColor / 255, catCol[i].g * mutedColor / 255, catCol[i].b * mutedColor / 255, sz);
        }
        canvas.flush(screenWidth, screenHeight);

        {
            static const double rings[] = { 10.0, 100.0, 1000.0, 10000.0 };
            for (double R : rings) {
                const double rpx = R * pxPerPc;
                if (rpx < 30.0 || rpx > 12000.0) continue;
                Vector3 prev{}; bool have = false; bool first = true;
                for (int k = 0; k <= 120; ++k) {
                    const double a = 2.0 * PI_D * k / 120;
                    const Vector3 cur = Vector3Subtract(galacticToRender(GAL_SUN_X + R * std::cos(a), R * std::sin(a), GAL_SUN_Z), tg);
                    if (have) {
                        float w0, w1; const Vector2 p0 = projectToScreen(prev, &w0), p1 = projectToScreen(cur, &w1);
                        if (w0 > 0 && w1 > 0) DrawLineV(p0, p1, Fade({ 120, 200, 255, 255 }, 0.22f));
                        if (first && w1 > 0 && p1.x > 0 && p1.x < screenWidth && p1.y > 0 && p1.y < screenHeight) { UiText(R >= 1000 ? TextFormat("%.0f kpc", R / 1000.0) : TextFormat("%.0f pc", R), (int)p1.x + 3, (int)p1.y, 11, Fade({ 120, 200, 255, 255 }, 0.7f)); first = false; }
                    }
                    prev = cur; have = true;
                }
            }
        }

        if (d > 6000.0 && showLabels) {
            for (const SpiralArmName& arm : kSpiralArmNames) {
                const double psi = 2.35, r = galArmRadius(arm.armIndex, psi);
                float w; const Vector2 s = projectToScreen(Vector3Subtract(galacticToRender(r * std::cos(psi), r * std::sin(psi), 0), tg), &w);
                if (w > 0) UiText(arm.name, (int)s.x, (int)s.y, 13, Fade({ 150, 190, 255, 255 }, 0.8f));
            }
        }
        exo::drawExoplanetSystems(tg, d, simTime, showLabels, galacticToRender, projectToScreen);

        for (size_t i = 0; i < gal.size(); ++i) {
            const GalObj& o = gal[i];
            float w; const Vector2 sp = projectToScreen(Vector3Subtract(o.pos, tg), &w);
            if (w <= 0 || sp.x < -40 || sp.x > screenWidth + 40 || sp.y < -40 || sp.y > screenHeight + 40) continue;
            const bool sel = (int)i == selGal, hov = (int)i == hovGal;
            if (o.kind == 2) {
                DrawCircleGradient((int)sp.x, (int)sp.y, std::min(2500.0f, std::max(7.0f, o.sizePc * kProj / w)), Fade(o.col, 0.4f), BLANK);
                UiText(o.name.c_str(), (int)sp.x + 10, (int)sp.y - 7, 14, Fade(o.col, 0.9f));
            } else if (o.kind == 1) {
                DrawCircleLines((int)sp.x, (int)sp.y, 6, o.col);
                UiText(o.name.c_str(), (int)sp.x + 10, (int)sp.y - 7, 14, o.col);
            } else {
                const bool labelOk = showLabels && ((d < 40.0) || (d < 400.0 && o.mag < 2.5f) || (d < 3000.0 && o.mag < 1.2f));
                if (labelOk || sel || hov) UiText(o.name.c_str(), (int)sp.x + 7, (int)sp.y - 6, 13, Fade(o.col, 0.9f));
            }
            if (sel) DrawCircleLines((int)sp.x, (int)sp.y, 11, WHITE);
            else if (hov) DrawCircleLines((int)sp.x, (int)sp.y, 11, GRAY);
        }

        {
            const double target = 140.0 / pxPerPc;
            const double mag10 = std::pow(10.0, std::floor(std::log10(target)));
            const double nice = target / mag10 >= 5 ? 5 * mag10 : target / mag10 >= 2 ? 2 * mag10 : mag10;
            const float len = (float)(nice * pxPerPc);
            const int bx = (int)(screenWidth * 0.5f - len * 0.5f), by = (int)screenHeight - 74;
            DrawLine(bx, by, bx + (int)len, by, Fade(WHITE, 0.8f)); DrawLine(bx, by - 4, bx, by + 4, Fade(WHITE, 0.8f)); DrawLine(bx + (int)len, by - 4, bx + (int)len, by + 4, Fade(WHITE, 0.8f));
            const std::string lab = fmtParsec(nice);
            UiText(lab.c_str(), (int)(screenWidth * 0.5f) - UiMeasure(lab.c_str(), 14) / 2, by - 20, 14, Fade(WHITE, 0.9f));
        }
    };

    auto drawGlobeCities = [&]() {
        if (mode != Mode::Globe || !opts.showCities) return;
        const double altitude = std::max(0.05, (double)dist - earthR);
        const double minimumImportance = 14.0e6 * std::pow(altitude / 16.0, 2.2);
        std::unordered_set<long long> usedLabelCells;
        for (const City& city : cities) {
            if (city.importance < minimumImportance) continue;
            const Vector3 position = Vector3Transform(Vector3Scale(city.surfaceDirection, earthR * 1.001f), earthModel.transform);
            if (occludedByBody(cam.position, position, earthR)) continue;
            const Vector2 p = projectToScreen(position);
            if (p.x < 0 || p.x > screenWidth || p.y < 0 || p.y > screenHeight) continue;
            const Color fill = city.capital ? Color{ 226, 232, 242, 255 } : Color{ 150, 162, 178, 255 };  // steel tones: cities stay quiet so the traffic stands out
            DrawCircleV(p, 3.2f * opts.markerScale, Fade(BLACK, 0.6f));
            DrawCircleV(p, 2.1f * opts.markerScale, fill);
            const long long cell = (long long)((int)(p.x / 90.0f)) * 100003LL + (int)(p.y / 16.0f);
            if (showLabels && usedLabelCells.insert(cell).second) {
                UiText(city.name.c_str(), (int)p.x + 7, (int)p.y - 5, 12, Fade(BLACK, 0.8f));
                UiText(city.name.c_str(), (int)p.x + 6, (int)p.y - 6, 12, Fade(WHITE, 0.92f));
            }
        }
    };

    auto drawSatelliteOverlay = [&]() {
        if (satMode) {
            const double dotT0 = GetTime();
            rlSetTexture(0);
            for (size_t i = 0; i < entities.size(); ++i) {  // raw quads: far cheaper than 15,000 DrawRectangle calls
                if (!vis[i] || !entities[i].dot) continue;
                const Color dc = (mode == Mode::Sky && !skyLit[i]) ? Fade(entities[i].color, 0.22f) : (mode == Mode::Globe && !skyLit[i]) ? Fade(entities[i].color, 0.26f) : entities[i].color;
                const float dx = (float)(int)screenPositions[i].x - 1.0f, dy = (float)(int)screenPositions[i].y - 1.0f;
                rlCheckRenderBatchLimit(4);
                rlBegin(RL_QUADS);
                rlColor4ub(dc.r, dc.g, dc.b, dc.a);
                rlVertex2f(dx, dy); rlVertex2f(dx, dy + 2.0f); rlVertex2f(dx + 2.0f, dy + 2.0f); rlVertex2f(dx + 2.0f, dy);
                rlEnd();
            }
            profAdd(7, dotT0);
            if (showLabels) {
                for (size_t i = 0; i < entities.size(); ++i) {
                    if (!vis[i] || !entities[i].labeled) continue;
                    UiText(entities[i].name.c_str(), (int)screenPositions[i].x + 9, (int)screenPositions[i].y - 7, 14, Fade(entities[i].color, 0.95f));
                }
                if (mode == Mode::Globe && Vector3DotProduct(Vector3Subtract(moonScenePosition, cam.position), fwd) > 0.0f && !occludedByBody(cam.position, moonScenePosition, earthR)) {
                    Vector2 mp = projectToScreen(moonScenePosition);
                    UiText("Moon", (int)mp.x + 12, (int)mp.y - 7, 14, { 200, 200, 200, 230 });
                }
            }
            for (size_t i = 0; i < entities.size(); ++i) {  // labelled objects, stations and crew vehicles as icons
                if (!vis[i] || entities[i].dot || ((int)i == selected && selectedModelShown)) continue;
                if (mode == Mode::Globe) icons.drawOutlined(satelliteIcon(entities[i].name, entities[i].cat, entities[i].kind == Kind::Ship), screenPositions[i], (i == (size_t)selected || (int)i == hovered ? 30.0f : 22.0f) * opts.markerScale, 0.0f, entities[i].color);
            }
            for (int idx : { hovered, selected }) {  // selected or hovered dots get an icon too
                if (idx >= 0 && vis[idx] && entities[idx].dot && !(idx == selected && selectedModelShown)) icons.drawOutlined(satelliteIcon(entities[idx].name, entities[idx].cat, false), screenPositions[idx], 24.0f * opts.markerScale, 0.0f, entities[idx].color);
            }
            for (int idx : { hovered, selected }) {
                if (idx < 0 || !vis[idx]) continue;
                DrawCircleLines((int)screenPositions[idx].x, (int)screenPositions[idx].y, 11, idx == selected ? WHITE : GRAY);
                if (!entities[idx].labeled) UiText(entities[idx].name.c_str(), (int)screenPositions[idx].x + 14, (int)screenPositions[idx].y - 7, 14, WHITE);
            }
        }

    };

    auto drawToolbar = [&]() {
        showQuickToggles = screenWidth > 1420.0f;

        DrawRectangle(0, 0, (int)screenWidth, (int)toolbarHeight, { 9, 12, 20, 232 });
        DrawLine(0, (int)toolbarHeight, (int)screenWidth, (int)toolbarHeight, Fade(WHITE, 0.10f));
        ui.region({ 0, 0, screenWidth, toolbarHeight });
        bx = 8.0f; layersX = 8.0f;
        if (addLeftToolbarButton("Earth", mode == Mode::Globe, "Globe view  (E)")) setMode(Mode::Globe);
        if (addLeftToolbarButton("Map", mode == Mode::Map, "Zoomable map with live data  (M)")) setMode(Mode::Map);
        if (addLeftToolbarButton("Sky", mode == Mode::Sky, "The sky from your ground station  (S)")) setMode(Mode::Sky);
        if (addLeftToolbarButton("Solar System", mode == Mode::Solar, "Planets, comet, asteroid belts  (P)")) setMode(Mode::Solar);
        if (addLeftToolbarButton("Milky Way", mode == Mode::Galaxy, "The galaxy and nearby stars  (W)")) setMode(Mode::Galaxy);
        bx += 10.0f;
        layersX = bx;
        if (addLeftToolbarButton("Layers", layersOpen, "Live layers, base map and filters")) { layersOpen = !layersOpen; if (layersOpen) settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = overlaysOpen = false; }
        overlaysX = bx;
        if (addLeftToolbarButton("Overlays", overlaysOpen, "Borders, airports, weather warnings, buoys, cables, imagery  (;)")) { overlaysOpen = !overlaysOpen; if (overlaysOpen) layersOpen = settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = alertsOpen = approachOpen = false; }
        alertsX = bx;
        if (addLeftToolbarButton("Alerts", alertsOpen, "Geofences, alert rules and webhook delivery")) { alertsOpen = !alertsOpen; if (alertsOpen) layersOpen = settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = overlaysOpen = approachOpen = false; }
        approachX = bx;
        if (satMode && addLeftToolbarButton("Approaches", approachOpen, "Close approaches for the selected satellite")) { approachOpen = !approachOpen; if (approachOpen) layersOpen = settingsOpen = missionsOpen = presetsOpen = eclipsesOpen = overlaysOpen = alertsOpen = false; }
        presetsX = bx;
        if (addLeftToolbarButton("Presets", presetsOpen, "Highlights & tour  (F10)")) { presetsOpen = !presetsOpen; if (presetsOpen) layersOpen = settingsOpen = missionsOpen = eclipsesOpen = false; }
        if (addLeftToolbarButton("Labels", showLabels, "Labels  (L)")) showLabels = !showLabels;
        missionsX = bx;
        if (addLeftToolbarButton("Missions", missionsOpen, "Spacecraft missions: past, active and planned  (V)")) { missionsOpen = !missionsOpen; if (missionsOpen) layersOpen = settingsOpen = eclipsesOpen = false; }
        eclipsesX = bx;
        if (addLeftToolbarButton("Eclipses", eclipsesOpen, "Upcoming solar and lunar eclipses  (F9)")) { eclipsesOpen = !eclipsesOpen; if (eclipsesOpen) layersOpen = settingsOpen = missionsOpen = false; }
        if (satMode && showQuickToggles && addLeftToolbarButton("Track", showTrack, "Ground track of the selected satellite  (G)")) showTrack = !showTrack;
        if (mode == Mode::Map && showQuickToggles) {
            if (addLeftToolbarButton("Aircraft", adsb.enabled(), "Live ADS-B aircraft  (A)")) adsb.setEnabled(!adsb.enabled());
            if (addLeftToolbarButton("Ships", shipsOn, "Live AIS vessels  (B)")) toggleShips();
            if (addLeftToolbarButton("Radar", opts.radarOn, "Rain radar  (D)")) toggleRadar();
            if (addLeftToolbarButton("Tactical", opts.tactical, "Tactical map: graticule, UTM zones, NATO-style track symbols, military contact list  (')")) setTactical(!opts.tactical);
            {
                static const char* milLabel[] = { "All traffic", "Civilian", "Military" };
                if (addLeftToolbarButton(milLabel[opts.milFilter], opts.milFilter != 0, "Aircraft and ships: all, civilian only or military only  ([)")) opts.milFilter = (opts.milFilter + 1) % 3;
            }
        }
        rx = screenWidth - 8.0f;
        if (addRightToolbarButton("Help", helpOpen, "Keyboard shortcuts  (F1)")) helpOpen = !helpOpen;
        if (addRightToolbarButton("Settings", settingsOpen, "Options  (F2)")) { settingsOpen = !settingsOpen; if (settingsOpen) layersOpen = missionsOpen = presetsOpen = false; }
        if (addRightToolbarButton("Search", searching, "Search  (/)")) { searching = !searching; query.clear(); matches.clear(); }
        rx -= 10.0f;
        if (addRightToolbarButton("Now", false, "Jump to real time  (N)")) { simTime = nowUnix(); timeScale = 1.0; }
        if (addRightToolbarButton(">>", false, "Faster  (.)")) timeScale = (timeScale < 0 ? -1.0 : 1.0) * std::min(std::fabs(timeScale) * 2.0, 1.6e8);
        {
            const std::string sp = TextFormat("x%.0f", timeScale);
            const float w = (float)UiMeasure(sp.c_str(), 14) + 10.0f;
            rx -= w;
            UiText(sp.c_str(), (int)rx + 5, 9, 14, timeScale < 0 ? Color{ 255, 190, 90, 255 } : WHITE);
            rx -= 2.0f;
        }
        if (addRightToolbarButton(paused ? "Play" : "Pause", paused, "Pause / resume time  (Space)")) paused = !paused;
        if (addRightToolbarButton("<<", false, "Slower  (,)")) timeScale = (timeScale < 0 ? -1.0 : 1.0) * std::max(std::fabs(timeScale) / 2.0, 1.0);
        if (addRightToolbarButton("Time", timeOpen, "Jump to a date and time  (J)")) { timeOpen = !timeOpen; if (timeOpen) timeText = fmtClock(simTime, false).substr(0, 16); }

    };

    auto drawTopLeftReadout = [&]() {
        readoutBottomY = (int)toolbarHeight + 8;
        {
            const size_t nObj = mode == Mode::Solar ? (size_t)NPLANETS + 2 + rocks.size() : mode == Mode::Galaxy ? galaxy.size() + catPos.size() : entities.size();
            UiText(TextFormat("%d FPS   %zu objects   %s", GetFPS(), nObj, modeName(mode)), 12, readoutBottomY, 13, mutedColor);
            readoutBottomY += 19;
            UiText(fmtClock(simTime, opts.localTime).c_str(), 12, readoutBottomY, 18, WHITE);
            readoutBottomY += 26;
            if (follow && selected >= 0) { UiText(TextFormat("Following %s  (F / Esc to release)", entities[selected].name.c_str()), 12, readoutBottomY, 14, { 255, 220, 90, 255 }); readoutBottomY += 20; }
            if (followBody && selBody >= 0) { UiText(TextFormat("Following %s  (F / Esc to release)", candName(selBody).c_str()), 12, readoutBottomY, 14, { 255, 220, 90, 255 }); readoutBottomY += 20; }
            if (followGal && selGal >= 0) { UiText(TextFormat("Following %s  (F / Esc to release)", gal[selGal].name.c_str()), 12, readoutBottomY, 14, { 255, 220, 90, 255 }); readoutBottomY += 20; }
            if (mode == Mode::Galaxy) { UiText(TextFormat("view distance %s", fmtParsec(galCam.dist).c_str()), 12, readoutBottomY, 13, mutedColor); readoutBottomY += 19; }
            if (mode == Mode::Solar) { UiText(TextFormat("view distance %.3g AU", solarCam.dist), 12, readoutBottomY, 13, mutedColor); readoutBottomY += 19; }
            if (mode == Mode::Sky) {
                UiText(TextFormat("Observer %.2f°, %.2f°   Sun altitude %.0f°   looking az %.0f° el %.0f°   fov %.0f°", skyObs.lat, skyObs.lon, sunAltDeg, std::fmod(skyAz / DEG + 360.0, 360.0), skyEl / DEG, skyFov), 12, readoutBottomY, 13, mutedColor);
                readoutBottomY += 19;
            }
            if (tourActive) {
                UiText(TextFormat("Tour: %s  (F11 / Esc)", kHighlights[tourIndex].name), 12, readoutBottomY, 13, { 130, 220, 255, 255 });
                readoutBottomY += 19;
            }
            if (satMode && opts.satCategory > 0 && opts.satCategory < 7) {
                static const char* catNames[] = { "All", "Stations & Crewed", "Starlink", "Navigation", "Weather & EO", "Comms", "Geostationary" };
                UiText(TextFormat("Filter: %s", catNames[opts.satCategory]), 12, readoutBottomY, 13, { 255, 200, 100, 255 });
                readoutBottomY += 19;
            }
            if (satMode && station.set) {
                if (skyPassVer != stationVer || std::fabs(simTime - skyPassT) > 1800.0) {
                    skyPasses.clear();
                    for (int ei : notable) for (const Pass& ps : computePasses(entities[ei], station, simTime, earth.radiusKm)) skyPasses.push_back({ ei, ps });
                    std::sort(skyPasses.begin(), skyPasses.end(), [](const SkyPass& a, const SkyPass& b) { return a.ps.aos < b.ps.aos; });
                    skyPassVer = stationVer; skyPassT = simTime;
                }
                const SkyPass* nextVisible = nullptr;
                for (const auto& sp : skyPasses) {
                    if (sp.ps.vis && sp.ps.los >= simTime) {
                        nextVisible = &sp;
                        break;
                    }
                }
                if (nextVisible) {
                    const auto& sp = *nextVisible;
                    if (simTime >= sp.ps.aos && simTime <= sp.ps.los) {
                        UiText(TextFormat("Pass now: %s (max %.0f°, ends %s)", entities[sp.ent].name.c_str(), sp.ps.maxEl / DEG, fmtCountdown(sp.ps.los - simTime).c_str()), 12, readoutBottomY, 13, positiveColor);
                    } else {
                        UiText(TextFormat("Next pass: %s in %s (el %.0f° at %s)", entities[sp.ent].name.c_str(), fmtCountdown(sp.ps.aos - simTime).c_str(), sp.ps.maxEl / DEG, fmtHm(sp.ps.aos).c_str()), 12, readoutBottomY, 13, { 140, 220, 255, 255 });
                    }
                    readoutBottomY += 19;
                }
            }
        }


    };

    // ---- geofence alerts, close approaches, shareable links and export ----------------------------------------------------
    saveFences = [&]() { fences.save(paths::dataPath("geofences.txt")); zonesDirty = true; };
    auto deliverAlerts = [&](const std::vector<std::string>& events) {
        const double nowS = steadySeconds();
        if (nowS - webhookWindow > 60.0) { webhookWindow = nowS; webhookSent = 0; }
        int shown = 0;
        for (const std::string& e : events) {
            alertLog.insert(alertLog.begin(), formatTime(nowUnix(), "%H:%M") + "  " + e);
            if (alertLog.size() > 8) alertLog.pop_back();
            if (shown++ < 3) { pushBanner(e, Color{ 255, 150, 60, 255 }); if (opts.osNotify) osNotify("Space Map alert", e); }
            if (!opts.webhook.empty() && webhookSent < 10) { ++webhookSent; postWebhook(opts.webhook, e, appDir); }  // at most 10 a minute
        }
    };

    startApproach = [&]() {
        if (selected < 0 || selected >= (int)entities.size()) { pushBanner("Select a satellite first, then screen it for close approaches.", Color{ 255, 190, 90, 255 }); return; }
        if (ap->busy) return;
        const Entity& t = entities[selected];
        if (t.orbit.a < 6400.0 || t.orbit.a > 80000.0) { pushBanner("Close-approach screening works for Earth-orbiting satellites.", Color{ 255, 190, 90, 255 }); return; }
        std::vector<std::pair<int, Orbit>> others;
        for (size_t i = 0; i < entities.size(); ++i) {
            const Entity& e = entities[i];
            if ((int)i == selected || e.kind == Kind::Ship || e.kind == Kind::Constellation || e.orbit.a < 6400.0 || e.orbit.a > 80000.0) continue;
            if (!conj::shellsOverlap(t.orbit, e.orbit, 80.0)) continue;
            others.emplace_back((int)i, e.orbit);
        }
        { std::lock_guard<std::mutex> lk(ap->m); ap->results.clear(); ap->target = t.name; ap->from = simTime; }
        ap->busy = true; ap->cancel = false; ap->pct = 0;
        const Orbit target = t.orbit;
        const double t0 = simTime;
        auto state = ap;
        std::thread([state, target, others = std::move(others), t0]() {
            auto r = findApproaches(target, others, t0, 72.0, 50.0, &state->cancel, &state->pct, 40, true);
            std::lock_guard<std::mutex> lk(state->m);
            state->results = std::move(r);
            state->busy = false;
        }).detach();
    };

    makeLink = [&]() -> std::string {
        Link l;
        l.mode = mode == Mode::Map ? "map" : mode == Mode::Globe ? "globe" : mode == Mode::Sky ? "sky" : mode == Mode::Solar ? "solar" : "galaxy";
        if (mode == Mode::Map) {
            double la, lo; screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, la, lo);
            l.lat = la; l.lon = lo; l.zoom = mapWidthPx / screenWidth; l.hasView = true;
        } else if (mode == Mode::Globe) {
            const Vector3 c = Vector3Transform(cam.position, MatrixInvert(earthModel.transform));
            const float len = Vector3Length(c);
            if (len > 0.0f) { l.lat = std::asin(c.y / len) / DEG; l.lon = std::atan2(-c.z, c.x) / DEG; l.zoom = dist; l.hasView = true; }
        }
        if (std::fabs(simTime - nowUnix()) > 5.0) { l.t = simTime; l.hasTime = true; }
        l.overlays = opts.overlays;
        if (adsb.enabled()) l.layers += 'a';
        if (shipsOn) l.layers += 'b';
        if (opts.radarOn) l.layers += 'd';
        if (opts.cloudsOn) l.layers += 'k';
        if (opts.windOn) l.layers += 'w';
        if (opts.tactical) l.layers += 'x';
        l.base = opts.baseMap;
        if (selected >= 0 && selected < (int)entities.size() && entities[selected].norad > 0) l.sat = entities[selected].norad;
        return formatLink(l);
    };

    applyLink = [&](const Link& l) {
        setMode(l.mode == "map" ? Mode::Map : l.mode == "globe" ? Mode::Globe : l.mode == "sky" ? Mode::Sky : l.mode == "solar" ? Mode::Solar : Mode::Galaxy);
        if (l.mode == "map" && l.hasView) {
            mapWidthPx = screenWidth * l.zoom; mapCentreU = (l.lon + 180.0) / 360.0;
            const double sn = std::sin(l.lat * DEG); mapCentreV = 0.5 - std::log((1 + sn) / (1 - sn)) / (4 * PI_D);
        } else if (l.mode == "globe" && l.hasView) { faceGlobeTowards(l.lat, l.lon); distGoal = dist = (float)std::clamp(l.zoom, (double)earthR + 0.3, 400.0); }
        if (l.hasTime) { simTime = l.t; paused = true; }
        for (int i = 0; i < ov::COUNT; ++i) {
            const std::string key = std::string(",") + ov::defs()[i].key + ",", all = "," + l.overlays + ",";
            const bool want = all.find(key) != std::string::npos;
            if (want != ovOn[i]) setOverlay((ov::Id)i, want);
        }
        auto has = [&](char c) { return l.layers.find(c) != std::string::npos; };
        adsb.setEnabled(has('a'));
        if (has('b') != shipsOn) toggleShips();
        if (has('d') != opts.radarOn) toggleRadar();
        opts.cloudsOn = has('k'); opts.windOn = has('w');
        if (has('x') != opts.tactical) setTactical(has('x'));
        if (l.base >= 0) opts.baseMap = std::clamp(l.base, 0, 3);
        if (l.sat > 0) for (size_t i = 0; i < entities.size(); ++i) if (entities[i].norad == l.sat) { selected = (int)i; break; }
    };

    auto exportView = [&]() {
        GeoJsonWriter w;
        for (const Aircraft& a : aircraftList) {
            if (a.lat == 0 && a.lon == 0) continue;
            w.point(a.lat, a.lon, { { "kind", "aircraft" }, { "callsign", a.call }, { "hex", a.hex }, { "type", a.type }, { "altitude_ft", std::to_string((int)a.altFt) }, { "speed_kt", std::to_string((int)a.gs) }, { "heading", std::to_string((int)a.track) }, { "military", classifyMilitary(a) ? "yes" : "no" } });
        }
        for (const Vessel& v : ships) {
            if (!v.hasPos) continue;
            w.point(v.lat, v.lon, { { "kind", "vessel" }, { "name", v.name }, { "mmsi", std::to_string(v.mmsi) }, { "type", ais::shipTypeName(v.shipType) }, { "speed_kt", std::to_string((int)v.sog) }, { "destination", v.dest }, { "military", ais::isMilitaryVessel(v) ? "yes" : "no" } });
        }
        for (int i = 0; i < ov::COUNT; ++i) {
            if (!ovOn[i] || !ovData[i] || ov::defs()[i].kind == ov::Tile) continue;
            for (const ov::Pt& p : ovData[i]->pts) w.point(p.g.lat, p.g.lon, { { "kind", ov::defs()[i].key }, { "label", p.label } });
            for (const ov::Ln& l : ovData[i]->lines) {
                std::vector<std::pair<double, double>> r;
                for (const ov::Geo& g : l.v) r.emplace_back(g.lat, g.lon);
                w.line(r, { { "kind", ov::defs()[i].key }, { "label", l.label } });
            }
        }
        for (const ov::Ln& l : zoneData.lines) {
            std::vector<std::pair<double, double>> r;
            for (const ov::Geo& g : l.v) r.emplace_back(g.lat, g.lon);
            w.line(r, { { "kind", "geofence" }, { "label", l.label } });
        }
        const std::string path = paths::dataPath("export_" + formatTime(nowUnix(), "%Y%m%d_%H%M%S") + ".geojson");
        std::ofstream f(path, std::ios::binary);
        f << w.str();
        pushBanner(f.good() && w.count() > 0 ? "Exported " + std::to_string(w.count()) + " features to " + path : "Nothing to export: turn on aircraft, ships or an overlay first.", Color{ 120, 220, 160, 255 });
    };

    auto drawApproachPopup = [&]() {
        if (!approachOpen) return;
        if (layersOpen || settingsOpen || missionsOpen || presetsOpen || eclipsesOpen || overlaysOpen || alertsOpen) approachOpen = false;
        if (!approachOpen) return;
        std::vector<Approach> res; std::string target; double from = 0;
        { std::lock_guard<std::mutex> lk(ap->m); res = ap->results; target = ap->target; from = ap->from; }
        const bool busy = ap->busy;
        const float pw = 430.0f, lx = std::max(8.0f, std::min(approachX, screenWidth - pw - 770.0f)), py = toolbarHeight + 6.0f;  // clear of the info cards on the right
        const int rows = (int)std::min<size_t>(res.size(), 12);
        const float ph = 150.0f + std::max(1, rows) * 25.0f;
        uiShadowBox({ lx, py, pw, ph }, 0.94f);
        ui.region({ lx, py, pw, ph });
        UiText("CLOSE APPROACHES", (int)lx + 14, (int)py + 10, 13, { 150, 190, 255, 255 });
        const bool haveSel = selected >= 0 && selected < (int)entities.size();
        UiText(haveSel ? ("Selected: " + entities[selected].name).c_str() : "Select a satellite on the globe first", (int)lx + 14, (int)py + 30, 12, mutedColor);
        if (ui.button({ lx + 14, py + 52, 250, 26 }, busy ? TextFormat("Screening...  %d%%", (int)ap->pct) : "Screen for the next 72 hours", false, "Propagates the selected satellite and every object in an overlapping orbital shell, then refines each encounter")) startApproach();
        if (busy && ui.button({ lx + 272, py + 52, 70, 26 }, "Cancel")) ap->cancel = true;
        if (!target.empty()) UiText(TextFormat("%s  ·  from %s UTC  ·  within 50 km", target.c_str(), formatTime(from, "%m-%d %H:%M").c_str()), (int)lx + 14, (int)py + 88, 12, textColor);
        if (res.empty()) UiText(busy ? "working..." : target.empty() ? "no results yet" : "no approaches under 50 km", (int)lx + 14, (int)py + 112, 13, mutedColor);
        for (int i = 0; i < rows; ++i) {
            const Approach& a = res[i];
            const Rectangle rr{ lx + 6, py + 108.0f + i * 25.0f, pw - 12, 24 };
            const bool hv = ui.hover(rr);
            if (hv) DrawRectangleRounded(rr, 0.2f, 4, Fade(WHITE, 0.08f));
            const Color mc = a.missKm < 5.0 ? Color{ 255, 90, 80, 255 } : a.missKm < 15.0 ? Color{ 255, 170, 70, 255 } : textColor;
            UiText(formatTime(a.t, "%m-%d %H:%M").c_str(), (int)rr.x + 8, (int)rr.y + 5, 12, textColor);
            UiText(TextFormat("%.1f km", a.missKm), (int)rr.x + 112, (int)rr.y + 5, 12, mc);
            UiText(TextFormat("%.1f km/s", a.relKms), (int)rr.x + 180, (int)rr.y + 5, 12, mutedColor);
            std::string nm = a.index >= 0 && a.index < (int)entities.size() ? entities[a.index].name : ""; if (nm.size() > 22) nm = nm.substr(0, 21) + "...";
            UiText(nm.c_str(), (int)rr.x + 252, (int)rr.y + 5, 12, textColor);
            if (hv) { ui.tip = "Click to jump to 90 s before closest approach"; ui.tipAt = mouse; }
            if (ui.clicked(rr) && a.index >= 0 && a.index < (int)entities.size()) {
                simTime = a.t - 90.0; paused = false; timeScale = 1.0;
                if (mode != Mode::Globe) setMode(Mode::Globe);
                selected = a.index; follow = true; distGoal = 0.8f;
            }
        }
        UiText("Screening uses element sets, good to a km or two near their epoch.", (int)lx + 14, (int)(py + ph - 36), 11, mutedColor);
        UiText("Treat the list as a heads-up, not a collision probability.", (int)lx + 14, (int)(py + ph - 21), 11, mutedColor);
    };

    auto drawAlertsPopup = [&]() {
        if (!alertsOpen) return;
        if (layersOpen || settingsOpen || missionsOpen || presetsOpen || eclipsesOpen || overlaysOpen || approachOpen) alertsOpen = false;
        if (!alertsOpen) return;
        const float pw = 420.0f, lx = std::min(alertsX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f;
        const int nz = (int)fences.zones.size(), nl = (int)std::min<size_t>(alertLog.size(), 6);
        const float ph = 44.0f + (19.0f + std::max(1, nz) * 24.0f + 62.0f) + (19.0f + 5 * 24.0f + 6.0f) + (19.0f + 24.0f + 36.0f) + (19.0f + std::max(1, nl) * 16.0f + 12.0f);
        uiShadowBox({ lx, py, pw, ph }, 0.94f);
        ui.region({ lx, py, pw, ph });
        UiText("ALERTS AND GEOFENCES", (int)lx + 14, (int)py + 10, 13, { 150, 190, 255, 255 });
        UiText(adsb.enabled() || shipsOn ? "watching the live aircraft and ship layers" : "turn on Aircraft (A) or Ships (B) to watch traffic", (int)lx + 14, (int)py + 28, 11, adsb.enabled() || shipsOn ? mutedColor : Color{ 255, 190, 90, 255 });
        float y = py + 46.0f;
        const float tx = lx + 6.0f, tw = pw - 12.0f;
        drawPopupSectionTitle(lx, y, "ZONES");
        if (nz == 0) { UiText("No zones yet. Pan the map, then add one below.", (int)tx + 8, (int)y + 4, 12, mutedColor); y += 24.0f; }
        for (int i = 0; i < nz; ++i) {
            const Zone& z = fences.zones[i];
            const Rectangle rr{ tx, y, tw - 34, 22 };
            if (ui.hover(rr)) DrawRectangleRounded(rr, 0.2f, 4, Fade(WHITE, 0.08f));
            UiText(TextFormat("%s  ·  %.0f km  ·  %.2f, %.2f", z.name.c_str(), z.radiusKm, z.lat, z.lon), (int)rr.x + 8, (int)y + 4, 12, textColor);
            if (ui.clicked(rr)) focusLatLon(z.lat, z.lon);
            if (ui.button({ tx + tw - 28, y, 26, 22 }, "x", false, "Remove this zone")) { fences.remove((size_t)i); saveFences(); break; }
            y += 24.0f;
        }
        y += 2.0f;
        ui.stepper(tx, y, tw, "New zone radius", { "10 km", "25 km", "50 km", "100 km", "250 km" }, zoneRadiusIdx); y += 28.0f;
        if (ui.button({ tx + 2, y, 240, 24 }, "Add a zone at the map centre", false, "Open the Map view, centre it where you want the zone, then click")) {
            if (mode != Mode::Map) pushBanner("Open the Map view and centre it on the place to watch.", Color{ 255, 190, 90, 255 });
            else if (nz >= 12) pushBanner("At most 12 zones.", Color{ 255, 190, 90, 255 });
            else {
                static const double radii[] = { 10, 25, 50, 100, 250 };
                double la, lo; screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, la, lo);
                Zone z; z.name = "Zone " + std::to_string(nz + 1); z.lat = la; z.lon = lo; z.radiusKm = radii[std::clamp(zoneRadiusIdx, 0, 4)];
                fences.add(z); saveFences();
            }
        }
        y += 34.0f;
        drawPopupSectionTitle(lx, y, "TRIGGERS");
        bool ch = false;
        ch |= ui.toggle(tx, y, tw, "Military aircraft and vessels enter a zone", fences.rules.military); y += 24.0f;
        ch |= ui.toggle(tx, y, tw, "Any aircraft enters a zone", fences.rules.anyAircraft); y += 24.0f;
        ch |= ui.toggle(tx, y, tw, "Any vessel enters a zone", fences.rules.anyVessel); y += 24.0f;
        ch |= ui.toggle(tx, y, tw, "Vessel goes dark in a zone (no AIS for 20 min)", fences.rules.dark, "Only vessels that were making 2+ knots"); y += 24.0f;
        ch |= ui.toggle(tx, y, tw, "Emergency squawk anywhere (7500, 7600, 7700)", fences.rules.emergency); y += 30.0f;
        if (ch) { fences.reset(); saveFences(); }
        drawPopupSectionTitle(lx, y, "DELIVERY");
        ui.toggle(tx, y, tw, "Desktop notification", opts.osNotify); y += 24.0f;
        std::string wh = opts.webhook.empty() ? "none" : opts.webhook.substr(0, opts.webhook.find('/', 8)) + "/...";
        UiText(("Webhook: " + wh).c_str(), (int)tx + 8, (int)y + 5, 12, opts.webhook.empty() ? mutedColor : textColor);
        if (ui.button({ tx + tw - 214, y, 90, 24 }, "Paste URL", false, "Paste a Discord or Slack incoming-webhook URL from the clipboard")) {
            const char* c = GetClipboardText();
            std::string u = c ? c : "";
            while (!u.empty() && (u.back() == ' ' || u.back() == 10 || u.back() == 13)) u.pop_back();
            while (!u.empty() && u.front() == ' ') u.erase(u.begin());
            if (validWebhookUrl(u)) { opts.webhook = u; opts.save(); pushBanner("Webhook saved.", Color{ 120, 220, 160, 255 }); }
            else pushBanner("The clipboard does not hold an https:// webhook URL.", Color{ 255, 190, 90, 255 });
        }
        if (ui.button({ tx + tw - 118, y, 54, 24 }, "Test") && !opts.webhook.empty()) { postWebhook(opts.webhook, "Space Map test alert", appDir); pushBanner("Test message sent.", Color{ 120, 220, 160, 255 }); }
        if (ui.button({ tx + tw - 60, y, 56, 24 }, "Clear") && !opts.webhook.empty()) { opts.webhook.clear(); opts.save(); }
        y += 36.0f;
        drawPopupSectionTitle(lx, y, "RECENT ALERTS");
        if (nl == 0) UiText("none yet", (int)tx + 8, (int)y, 12, mutedColor);
        for (int i = 0; i < nl; ++i) {
            std::string a = alertLog[i]; if (a.size() > 62) a = a.substr(0, 61) + "...";
            UiText(a.c_str(), (int)tx + 8, (int)(y + i * 16.0f), 11, textColor);
        }
    };

    auto drawOverlaysPopup = [&]() {
        if (layersOpen || settingsOpen || missionsOpen || presetsOpen || eclipsesOpen || alertsOpen || approachOpen) overlaysOpen = false;  // one popup at a time
        if (!overlaysOpen) return;
        const float pw = 592.0f, lx = std::min(overlaysX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f, ph = 480.0f;
        uiShadowBox({ lx, py, pw, ph }, 0.92f);
        ui.region({ lx, py, pw, ph });
        const float tw = 280.0f, tx = lx + 6.0f, tx2 = lx + 302.0f;
        float y = py + 10.0f, y2 = py + 10.0f;
        auto row = [&](float x, float& yy, ov::Id id) {
            bool v = ovOn[id];
            const ov::Def& d = ov::defs()[id];
            std::string label = d.name;
            if (d.kind == ov::Tile) label += "  (map)";
            if (ui.toggle(x, yy, tw, label.c_str(), v, d.hint)) { setOverlay(id, v); if (v && d.kind == ov::Tile && mode != Mode::Map) setMode(Mode::Map); }
            if (ovOn[id] && d.kind == ov::Feed) {
                const std::string st = ovFeed.status(id);
                if (!st.empty()) UiText(st.c_str(), (int)x + 26, (int)yy + 20, 10, { 120, 135, 160, 255 });
                yy += 12;
            }
            yy += 24;
        };
        drawPopupSectionTitle(lx, y, "WEATHER AND OCEAN");
        for (ov::Id id : { ov::SST, ov::AOD, ov::BUOYS, ov::NWS, ov::NHC }) row(tx, y, id);
        y += 4; drawPopupSectionTitle(lx, y, "DISASTERS AND SPACE");
        for (ov::Id id : { ov::GDACS, ov::FIREBALLS, ov::NEO, ov::SITES }) row(tx, y, id);
        y += 4; drawPopupSectionTitle(lx, y, "OPACITY");
        ui.slider(tx, y, tw, "Overlay opacity", opts.ovOpacity, 0.2f, 1.0f);
        drawPopupSectionTitle(lx + 296.0f, y2, "AVIATION");
        for (ov::Id id : { ov::AIRPORTS, ov::METAR, ov::SIGMET }) row(tx2, y2, id);
        y2 += 4; drawPopupSectionTitle(lx + 296.0f, y2, "MARITIME");
        for (ov::Id id : { ov::PORTS, ov::SEAMARKS, ov::CABLES }) row(tx2, y2, id);
        y2 += 4; drawPopupSectionTitle(lx + 296.0f, y2, "REFERENCE");
        for (ov::Id id : { ov::BORDERS, ov::STATES, ov::TIMEZONES, ov::RAIL }) row(tx2, y2, id);
        if (ui.released) opts.save();
        float ys = py + ph - 84.0f;
        drawPopupSectionTitle(lx, ys, "SHARE AND EXPORT");
        if (ui.button({ tx + 2, ys, 176, 26 }, "Copy link to this view", false, "Copies a spacemap:// link with the view, time, layers and selection")) { SetClipboardText(makeLink().c_str()); pushBanner("Link copied to the clipboard.", Color{ 120, 220, 160, 255 }); }
        if (ui.button({ tx + 184, ys, 176, 26 }, "Open link from clipboard", false, "Applies a spacemap:// link that was copied from another copy of the app")) {
            const char* c = GetClipboardText(); Link l;
            if (c && parseLink(c, l)) applyLink(l); else pushBanner("The clipboard does not hold a spacemap:// link.", Color{ 255, 190, 90, 255 });
        }
        if (ui.button({ tx + 366, ys, 210, 26 }, "Export visible data (GeoJSON)", false, "Aircraft, ships, enabled overlays and geofences, written to the data folder")) exportView();
        UiText("Imagery overlays draw on the Map view; everything else also draws on the globe.", (int)lx + 14, (int)(py + ph - 22), 11, { 120, 135, 160, 255 });
    };

    auto drawLayersPopup = [&]() {
        if (layersOpen) {
            const bool wide = mode == Mode::Globe || mode == Mode::Sky;
            const float pw = wide ? 592.0f : 292.0f, lx = std::min(layersX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f;
            const float ph = mode == Mode::Map ? 566.0f : wide ? 500.0f : mode == Mode::Solar ? 180.0f : 70.0f;
            uiShadowBox({ lx, py, pw, ph }, 0.92f);
            ui.region({ lx, py, pw, ph });
            float y = py + 10.0f;
            const float tx = lx + 6.0f, tw = wide ? 280.0f : pw - 12.0f;
            if (mode == Mode::Map) {
                drawPopupSectionTitle(lx, y, "BASE MAP");
                ui.stepper(tx, y, tw, "Style", { "Blue Marble", "OSM Dark", "OSM Standard", "NASA MODIS (daily)" }, opts.baseMap); y += 30;
                drawPopupSectionTitle(lx, y, "LIVE DATA OVERLAYS");
                { bool v = adsb.enabled(); if (ui.toggle(tx, y, tw, "Aircraft  (ADS-B)   [A]", v)) adsb.setEnabled(v); y += 24; }
                { bool v = shipsOn; if (ui.toggle(tx, y, tw, opts.aisKey.empty() ? "Ships  (AIS: Baltic / Finland)   [B]" : "Ships  (AIS: live, worldwide)   [B]", v, "Digitraffic open data; add your own NMEA feed in spacemap.cfg")) toggleShips(); y += 24; }
                { bool v = opts.radarOn; if (ui.toggle(tx, y, tw, "Rain radar  (RainViewer)   [D]", v)) toggleRadar(); y += 24; }
                ui.toggle(tx, y, tw, "Cloud imagery  (GOES / Himawari IR)   [K]", opts.cloudsOn, "NASA GIBS; covers the Americas and Asia-Pacific"); y += 24;
                ui.toggle(tx, y, tw, "Wind vectors  (Open-Meteo)   [Z]", opts.windOn); y += 24;
                ui.toggle(tx, y, tw, "Weather at map centre   [X]", wxProbe); y += 28;
                ui.slider(tx, y, tw, "Radar opacity", opts.radarOpacity, 0.2f, 1.0f); y += 30;
                ui.stepper(tx, y, tw, "Aircraft and ships", { "All", "Civilian", "Military" }, opts.milFilter); y += 30;
                drawPopupSectionTitle(lx, y, "DISPLAY");
                ui.toggle(tx, y, tw, "Labels   [L]", showLabels); y += 24;
                ui.toggle(tx, y, tw, "Ground track   [G]", showTrack); y += 24;
                ui.toggle(tx, y, tw, "City names   [I]", opts.showCities); y += 24;
                { bool tv = opts.tactical; if (ui.toggle(tx, y, tw, "Tactical view   [']", tv, "Tactical map: graticule, UTM zones, scale bar, track symbols with velocity leaders, military contacts")) setTactical(tv); y += 24; }
                ui.toggle(tx, y, tw, "Trails behind aircraft and ships", opts.acTrails); y += 28;
                drawPopupSectionTitle(lx, y, "HAZARDS, SPACE WEATHER, LAUNCHES");
                { bool v = quakesOn; if (ui.toggle(tx, y, tw, "Earthquakes  (USGS, M2.5+)   [F3]", v)) { quakesOn = v; hazards.setQuakes(v); } y += 24; }
                { bool v = eventsOn; if (ui.toggle(tx, y, tw, "Wildfires, volcanoes, storms  (NASA)   [F4]", v)) { eventsOn = v; hazards.setEvents(v); } y += 24; }
                { bool v = auroraOn; if (ui.toggle(tx, y, tw, "Aurora forecast + space weather   [F5]", v)) { auroraOn = v; hazards.setAurora(v); } y += 24; }
                { bool v = launchesOn; if (ui.toggle(tx, y, tw, "Upcoming rocket launches   [F6]", v)) { launchesOn = v; launchFeed.setEnabled(v); } y += 24; }
            } else if (mode == Mode::Globe || mode == Mode::Sky) {
                const float cx2 = lx + 296.0f, tx2 = cx2 + 6.0f;
                float y2 = py + 10.0f;
                auto orbitClasses = [&](float x, float tx0, float& yy) {
                    drawPopupSectionTitle(x, yy, mode == Mode::Sky ? "SATELLITES BY ORBIT" : "ORBIT CLASSES");
                    ui.toggle(tx0, yy, tw, "Low Earth orbit (LEO)", opts.satLEO); yy += 24;
                    ui.toggle(tx0, yy, tw, "Medium Earth orbit (navigation)", opts.satMEO); yy += 24;
                    ui.toggle(tx0, yy, tw, "Geostationary (GEO)", opts.satGEO); yy += 24;
                    ui.toggle(tx0, yy, tw, "Highly elliptical (HEO)", opts.satHEO); yy += 28;
                };
                auto groups = [&](float x, float tx0, float& yy) {
                    drawPopupSectionTitle(x, yy, "SATELLITE GROUPS");
                    ui.stepper(tx0, yy, tw, "Constellation", { "All", "Stations", "Starlink", "Navigation", "Weather & EO", "Comms", "Geostationary" }, opts.satCategory); yy += 28;
                    for (int g = 0; g < kSatCategories; ++g) { ui.toggle(tx0, yy, tw, satCategoryName(g), opts.satCat[g]); yy += 24; }
                    yy += 4;
                };
                auto passSettings = [&](float x, float tx0, float& yy) {
                    drawPopupSectionTitle(x, yy, "PASS PLANNER AND ALERTS");
                    ui.stepper(tx0, yy, tw, "Planner window", { "24 hours", "3 days", "7 days" }, opts.passHours); yy += 28;
                    ui.stepper(tx0, yy, tw, "Minimum elevation", { "0°", "10°", "20°", "30°" }, opts.passMinEl); yy += 28;
                    ui.toggle(tx0, yy, tw, "Warn me before visible passes   [F8]", opts.passAlerts, "Watches the labelled satellites (ISS, Tiangong, Hubble) and your favourites"); yy += 24;
                    ui.stepper(tx0, yy, tw, "Warn", { "5 min before", "10 min before", "30 min before" }, opts.alertLead); yy += 28;
                    ui.toggle(tx0, yy, tw, "Also send a desktop notification", opts.osNotify); yy += 28;
                    if (ui.button({ tx0 + 2, yy, 230, 24 }, "Save week of passes (.ics)", false, "Calendar file with the next 7 days of passes, with reminders")) exportPassCalendar();
                    yy += 28;
                };
                if (mode == Mode::Globe) {
                    drawPopupSectionTitle(lx, y, "EARTH");
                    ui.toggle(tx, y, tw, "Clouds", opts.showClouds); y += 24;
                    ui.toggle(tx, y, tw, "Ocean sun-glint", opts.showSpecular); y += 24;
                    ui.toggle(tx, y, tw, "City lights at night", opts.showNightLights); y += 24;
                    ui.toggle(tx, y, tw, "Constellation lines   [Q]", opts.showConst); y += 24;
                    ui.toggle(tx, y, tw, "City names   [I]", opts.showCities); y += 24;
                    ui.toggle(tx, y, tw, "Seamless 3D map tiles", opts.seamlessGlobe); y += 24;
                    ui.toggle(tx, y, tw, "Magnetosphere & solar wind", opts.showMagnetosphere); y += 24;
                    ui.toggle(tx, y, tw, "Sensor swaths & ISL mesh", opts.showSwaths); y += 24;
                    ui.toggle(tx, y, tw, "3D flight corridors & jet stream", opts.showCorridors); y += 24;
                    { bool v = opts.showDsn; if (ui.toggle(tx, y, tw, "NASA Deep Space Network beams", v)) { opts.showDsn = v; dsnFeed.setEnabled(v); } y += 24; }
                    ui.toggle(tx, y, tw, "EarthCam / Chase-Cam PiP", opts.earthCamPip, "Live nadir or 3D chase camera when a satellite is selected"); y += 24;
                    ui.toggle(tx, y, tw, "Long-exposure light trails", opts.longExposure, "Accumulates star, satellite and city-light trails"); y += 28;
                    drawPopupSectionTitle(lx, y, "SATELLITES");
                    ui.toggle(tx, y, tw, "Labels   [L]", showLabels); y += 24;
                    ui.toggle(tx, y, tw, "Orbit lines of named objects   [O]", showOrbits); y += 24;
                    ui.toggle(tx, y, tw, "LEO mega-constellations   [C]", showConstellation); y += 24;
                    ui.toggle(tx, y, tw, "Ground track of selection   [G]", showTrack); y += 28;
                    drawPopupSectionTitle(lx, y, "LIVE LAYERS");
                    { bool v = quakesOn; if (ui.toggle(tx, y, tw, "Earthquakes  (USGS, M2.5+)   [F3]", v)) { quakesOn = v; hazards.setQuakes(v); } y += 24; }
                    { bool v = eventsOn; if (ui.toggle(tx, y, tw, "Wildfires, volcanoes, storms  (NASA)   [F4]", v)) { eventsOn = v; hazards.setEvents(v); } y += 24; }
                    { bool v = auroraOn; if (ui.toggle(tx, y, tw, "Aurora forecast + space weather   [F5]", v)) { auroraOn = v; hazards.setAurora(v); } y += 24; }
                    { bool v = launchesOn; if (ui.toggle(tx, y, tw, "Upcoming rocket launches   [F6]", v)) { launchesOn = v; launchFeed.setEnabled(v); } y += 24; }
                    ui.toggle(tx, y, tw, "Decay watch (low perigee)   [F7]", decayOn); y += 28;
                    ui.toggle(tx, y, tw, "Sky tonight (twilight, Moon, dark window)", skyOn, "Needs your ground station: right-click the globe or map"); y += 28;
                } else {
                    drawPopupSectionTitle(lx, y, "SKY");
                    ui.toggle(tx, y, tw, "Labels   [L]", showLabels); y += 24;
                    ui.toggle(tx, y, tw, "Constellation lines and names   [Q]", opts.showConst); y += 24;
                    ui.toggle(tx, y, tw, "Deep-sky objects (Messier)", opts.showDeepSky); y += 24;
                    ui.toggle(tx, y, tw, "Only visible passes in the planner", skyVisOnly); y += 24;
                    ui.toggle(tx, y, tw, "Long-exposure star trails", opts.longExposure); y += 28;
                    orbitClasses(lx, tx, y);
                }
                if (mode == Mode::Globe) orbitClasses(cx2, tx2, y2);
                groups(cx2, tx2, y2);
                passSettings(cx2, tx2, y2);
            } else if (mode == Mode::Solar) {
                drawPopupSectionTitle(lx, y, "DISPLAY");
                ui.toggle(tx, y, tw, "Labels   [L]", showLabels); y += 28;
                drawPopupSectionTitle(lx, y, "SPACECRAFT");
                ui.toggle(tx, y, tw, "Show spacecraft and their paths", opts.showMissions); y += 24;
                ui.stepper(tx, y, tw, "Paths", { "Tails", "Full", "Selected" }, opts.missionTrails); y += 28;
                ui.stepper(tx, y, tw, "Show", { "All", "Completed", "Active", "Planned" }, missionFilter);
            } else {
                drawPopupSectionTitle(lx, y, "DISPLAY");
                ui.toggle(tx, y, tw, "Labels   [L]", showLabels);
            }
        }

    };

    auto drawMissionsPopup = [&]() {
        if (!missionsOpen) return;
        const double nowT = nowUnix();
        std::vector<int> order;
        int counts[4] = { 0, 0, 0, 0 };
        for (size_t i = 0; i < missions.size(); ++i) {
            const MStatus st = missions[i].status(nowT);
            ++counts[0]; ++counts[st == MStatus::Past ? 1 : st == MStatus::Active ? 2 : 3];
            if (missionPasses(missions[i])) order.push_back((int)i);
        }
        auto rank = [&](int i) { const MStatus st = missions[i].status(nowT); return st == MStatus::Planned ? 0 : st == MStatus::Active ? 1 : 2; };
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return rank(a) != rank(b) ? rank(a) < rank(b) : missions[a].launch > missions[b].launch; });
        const float pw = 352.0f, lx = std::min(missionsX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f, rowH = 23.0f, headH = 80.0f, footH = 30.0f;
        const float ph = std::min(screenHeight - py - 34.0f, headH + (float)order.size() * rowH + footH);
        const float listY = py + headH, listH = ph - headH - footH;
        uiShadowBox({ lx, py, pw, ph }, 0.94f);
        ui.region({ lx, py, pw, ph });
        UiText("SPACECRAFT MISSIONS", (int)lx + 14, (int)py + 10, 13, { 150, 190, 255, 255 });
        {
            const std::string shown = TextFormat("%zu shown", order.size());
            UiText(shown.c_str(), (int)(lx + pw - 14 - UiMeasure(shown.c_str(), 12)), (int)py + 11, 12, mutedColor);
            const char* names[4] = { "All", "Completed", "Active", "Planned" };
            float fx = lx + 10.0f;
            for (int f = 0; f < 4; ++f) {
                const std::string label = std::string(names[f]) + " " + std::to_string(counts[f]);
                const float w = (float)UiMeasure(label.c_str(), 13) + 16.0f;
                if (ui.button({ fx, py + 34.0f, w, 24 }, label.c_str(), missionFilter == f, nullptr, f == 3 ? Color{ 255, 205, 90, 255 } : Color{ 90, 160, 255, 255 })) { missionFilter = f; missionScroll = 0.0f; }
                fx += w + 4.0f;
            }
        }
        DrawLine((int)lx + 10, (int)(py + headH - 8), (int)(lx + pw - 10), (int)(py + headH - 8), Fade(WHITE, 0.09f));
        const float contentH = (float)order.size() * rowH;
        const bool overList = ui.hover({ lx, listY, pw, listH });
        if (overList) missionScroll -= GetMouseWheelMove() * rowH * 2.0f;
        missionScroll = std::clamp(missionScroll, 0.0f, std::max(0.0f, contentH - listH));
        BeginScissorMode((int)lx, (int)listY, (int)pw, (int)listH);
        for (size_t i = 0; i < order.size(); ++i) {
            const float y = listY + (float)i * rowH - missionScroll;
            if (y + rowH < listY || y > listY + listH) continue;
            const Mission& m = missions[order[i]];
            const MStatus st = m.status(nowT);
            const Rectangle row{ lx + 6, y, pw - 12, rowH - 1 };
            const bool h = overList && ui.hover(row);
            const bool sel = (m.frame == MFrame::Sun ? selBody == missionBody[order[i]] : selMission == order[i]);
            if (sel) DrawRectangleRounded(row, 0.2f, 4, Fade(m.color, 0.22f));
            else if (h) DrawRectangleRounded(row, 0.2f, 4, Fade(WHITE, 0.08f));
            DrawRectangle((int)lx + 14, (int)y + 7, 9, 9, m.color);
            UiText(m.name.c_str(), (int)lx + 30, (int)y + 4, 14, sel ? WHITE : Color{ 222, 228, 240, 255 });
            const std::string right = st == MStatus::Planned ? "planned" : st == MStatus::Active ? "since " + formatTime(m.launch, "%Y") : formatTime(m.launch, "%Y") + "-" + formatTime(m.end != 0 ? m.end : m.tEnd(), "%Y");
            UiText(right.c_str(), (int)(lx + pw - 14 - UiMeasure(right.c_str(), 12)), (int)y + 5, 12, missionStatusColor(st));
            if (h && ui.clicked(row)) selectMission(order[i], true);
        }
        EndScissorMode();
        if (contentH > listH) {
            const float trackH = listH - 8.0f, thumbH = std::max(24.0f, trackH * listH / contentH), thumbY = listY + 4.0f + (trackH - thumbH) * (missionScroll / (contentH - listH));
            DrawRectangleRounded({ lx + pw - 7.0f, thumbY, 3.0f, thumbH }, 1.0f, 4, Fade(WHITE, 0.25f));
        }
        UiText("Click a mission to jump to it. Esc closes.", (int)lx + 14, (int)(py + ph - 22), 12, mutedColor);
    };

    auto drawEclipsesPopup = [&]() {
        if (!eclipsesOpen) return;
        if (std::fabs(simTime - eclipseFrom) > 45.0 * 86400.0) { eclipseList = findEclipses(simTime - 86400.0, 4.0, 12); eclipseFrom = simTime; }
        const float pw = 372.0f, lx = std::min(eclipsesX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f, rowH = 25.0f;
        const float ph = 64.0f + std::max<size_t>(1, eclipseList.size()) * rowH + 52.0f;
        uiShadowBox({ lx, py, pw, ph }, 0.94f);
        ui.region({ lx, py, pw, ph });
        UiText("ECLIPSES", (int)lx + 14, (int)py + 10, 13, { 150, 190, 255, 255 });
        UiText("from the simulation time  ·  click to jump to the maximum", (int)lx + 14, (int)py + 31, 12, mutedColor);
        for (size_t i = 0; i < eclipseList.size(); ++i) {
            const Eclipse& e = eclipseList[i];
            const Rectangle row{ lx + 6, py + 56.0f + (float)i * rowH, pw - 12, rowH - 1 };
            const bool h = ui.hover(row);
            if (h) DrawRectangleRounded(row, 0.2f, 4, Fade(WHITE, 0.08f));
            if (ui.clicked(row)) { simTime = e.time - 600.0; paused = false; timeScale = 1.0; }
            const Color c = e.solar ? Color{ 255, 214, 110, 255 } : Color{ 190, 205, 235, 255 };
            DrawCircleV({ row.x + 12, row.y + 12 }, 6.0f, e.solar ? Color{ 40, 40, 50, 255 } : Color{ 205, 210, 225, 255 });
            if (e.solar) DrawCircleLines((int)row.x + 12, (int)row.y + 12, 7.0f, c);
            UiText(e.solar ? "Solar" : "Lunar", (int)row.x + 26, (int)row.y + 5, 13, c);
            UiText(e.kind.c_str(), (int)row.x + 76, (int)row.y + 5, 13, e.kind == "Total" ? Color{ 255, 255, 255, 255 } : textColor);
            UiText(formatTime(e.time, "%Y-%m-%d %H:%M UTC").c_str(), (int)(row.x + row.width - 8 - UiMeasure(formatTime(e.time, "%Y-%m-%d %H:%M UTC").c_str(), 13)), (int)row.y + 5, 13, textColor);
        }
        UiText("Predicted from the app's Sun and Moon model. Times are good to a few", (int)lx + 14, (int)(py + ph - 38), 11, mutedColor);
        UiText("minutes; marginal eclipses may be classified differently.", (int)lx + 14, (int)(py + ph - 23), 11, mutedColor);
    };

    auto drawPresetsPopup = [&]() {
        if (presetsOpen) {
            const float pw = 360.0f, lx = std::min(presetsX, screenWidth - pw - 8.0f), py = toolbarHeight + 6.0f;
            if (cineTours.empty()) buildCineTours();
            const float ph = 74.0f + 56.0f + (float)cineTours.size() * 34.0f + kNumHighlights * 32.0f;
            uiShadowBox({ lx, py, pw, ph }, 0.94f);
            ui.region({ lx, py, pw, ph });
            float y = py + 10.0f;
            const float tx = lx + 6.0f, tw = pw - 12.0f;
            drawPopupSectionTitle(lx, y, "CINEMATIC TOURS");
            for (int i = 0; i < (int)cineTours.size(); ++i) {
                const Rectangle r{ tx, y, tw, 30.0f };
                ui.region(r);
                const bool hov = ui.hover(r);
                if (hov) DrawRectangleRounded(r, 0.25f, 4, Color{ 255, 255, 255, 24 });
                UiText(cineTours[i].name, (int)tx + 8, (int)y + 3, 13, hov ? WHITE : Color{ 215, 225, 240, 255 });
                UiText(cineTours[i].blurb, (int)tx + 8, (int)y + 17, 10, mutedColor);
                if (ui.clicked(r)) { presetsOpen = false; cineStartTour(i); }
                y += 34.0f;
            }
            drawPopupSectionTitle(lx, y, "AMBIENT TOUR");
            if (ui.toggle(tx, y, tw, "Auto-cycle highlights   [F11]", tourActive, "Smoothly advances through perspectives every 18s")) {
                if (tourActive) { tourTimer = 0.0; applyHighlight(tourIndex); }
            }
            y += 28.0f;
            drawPopupSectionTitle(lx, y, TextFormat("KEYFRAME CAMERA (%zu)", camKeyframes.size()));
            {
                const float bw = (tw - 10.0f) / 3.0f;
                if (ui.button({ tx, y, bw, 24.0f }, "+ Keyframe", false, "Record current view and time")) {
                    camKeyframes.push_back({ mode, yaw, pitch, dist, mapCentreU, mapCentreV, mapWidthPx, simTime });
                }
                if (ui.button({ tx + bw + 5.0f, y, bw, 24.0f }, kfPlaying ? "Stop" : "Play", kfPlaying, "Play smooth camera path")) {
                    if (!kfPlaying && camKeyframes.size() >= 2) { kfPlaying = true; kfTime = 0.0f; presetsOpen = false; }
                    else kfPlaying = false;
                }
                if (ui.button({ tx + 2.0f * (bw + 5.0f), y, bw, 24.0f }, "Clear", false, "Clear recorded keyframes")) {
                    camKeyframes.clear(); kfPlaying = false;
                }
                y += 30.0f;
            }
            drawPopupSectionTitle(lx, y, "CURATED HIGHLIGHTS");
            for (int i = 0; i < kNumHighlights; ++i) {
                const auto& h = kHighlights[i];
                const Rectangle r{ tx, y, tw, 28.0f };
                ui.region(r);
                const bool hov = ui.hover(r);
                const bool act = (tourIndex == i);
                if (hov || act) DrawRectangleRounded(r, 0.25f, 4, act ? Color{ 50, 80, 130, 200 } : Color{ 255, 255, 255, 24 });
                UiText(h.name, (int)tx + 8, (int)y + 3, 13, hov || act ? WHITE : Color{ 215, 225, 240, 255 });
                UiText(h.desc, (int)tx + 8, (int)y + 16, 10, mutedColor);
                if (ui.clicked(r)) {
                    applyHighlight(i);
                    tourIndex = i;
                    presetsOpen = false;
                }
                y += 32.0f;
            }
        }
    };

    auto drawSettingsPopup = [&]() {
        static bool settingsWas = false;
        if (settingsOpen) {
            const float pw = 340.0f, lx = 8.0f, py = toolbarHeight + 6.0f, ph = 698.0f;
            uiShadowBox({ lx, py, pw, ph }, 0.94f);
            ui.region({ lx, py, pw, ph });
            float y = py + 10.0f;
            const float tx = lx + 6.0f, tw = pw - 12.0f;
            drawPopupSectionTitle(lx, y, "GENERAL");
            ui.stepper(tx, y, tw, "Units", { "Metric", "Imperial", "Aviation / marine" }, opts.units); y += 28;
            ui.toggle(tx, y, tw, "Show times in local time zone", opts.localTime); y += 24;
            ui.slider(tx, y, tw, "Marker size", opts.markerScale, 0.5f, 2.5f); y += 26;
            ui.slider(tx, y, tw, "Star brightness", opts.starBright, 0.4f, 2.0f); y += 26;
            ui.toggle(tx, y, tw, "Show shortcut hints", opts.showHints); y += 24;
            ui.toggle(tx, y, tw, "Show status bar", opts.showStatus); y += 24;
            if (ui.toggle(tx, y, tw, "Vertical sync", opts.vsync)) { if (opts.vsync) SetWindowState(FLAG_VSYNC_HINT); else ClearWindowState(FLAG_VSYNC_HINT); } y += 28;
            ui.stepper(tx, y, tw, "Cinematic effects", { "Off", "Cinematic", "Intense" }, opts.fx); y += 30;
            drawPopupSectionTitle(lx, y, "AIRCRAFT");
            ui.toggle(tx, y, tw, "Show aircraft on the ground", opts.acGround); y += 24;
            ui.stepper(tx, y, tw, "Minimum altitude", { "All", ">= 10,000 ft", ">= 20,000 ft", ">= 30,000 ft" }, opts.acMinAlt); y += 30;
            drawPopupSectionTitle(lx, y, "SHIPS");
            ui.toggle(tx, y, tw, "Cargo", opts.shipCargo); y += 24;
            ui.toggle(tx, y, tw, "Tankers", opts.shipTanker); y += 24;
            ui.toggle(tx, y, tw, "Passenger and high-speed craft", opts.shipPass); y += 24;
            ui.toggle(tx, y, tw, "Fishing", opts.shipFish); y += 24;
            ui.toggle(tx, y, tw, "Tugs, pilots, sailing, other", opts.shipOther); y += 24;
            ui.toggle(tx, y, tw, "Hide stationary vessels", opts.shipMoving); y += 30;
            drawPopupSectionTitle(lx, y, "LIVE SHIPS WORLDWIDE  (aisstream.io)");
            UiText(opts.aisKey.empty() ? "Free key: sign up at aisstream.io, copy it, then paste." : TextFormat("Key ...%s   %s", opts.aisKey.substr(opts.aisKey.size() > 4 ? opts.aisKey.size() - 4 : 0).c_str(), ais.streamStatus().c_str()), (int)tx + 2, (int)y, 12, mutedColor);
            y += 20;
            if (!WebSocketClient::available()) UiText("This build has no WebSocket support (needs libcurl 7.86+).", (int)tx + 2, (int)y, 11, Color{ 255, 150, 90, 255 }), y += 18;
            if (ui.button({ tx + 2, y, 200, 26 }, "Paste key from clipboard", false, "Copy your API key from aisstream.io first, then click here")) {
                const char* clip = GetClipboardText();
                std::string k = clip ? clip : "";
                k.erase(std::remove_if(k.begin(), k.end(), [](unsigned char c) { return std::isspace(c) || c == '"' || c == '\''; }), k.end());
                const bool plausible = k.size() >= 20 && k.size() <= 80 && std::all_of(k.begin(), k.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
                if (plausible) { opts.aisKey = k; opts.save(); pushBanner("aisstream.io key saved. Live ships will appear shortly.", Color{ 120, 220, 160, 255 }); }
                else pushBanner("The clipboard doesn't look like an aisstream.io key", Color{ 255, 128, 60, 255 });
            }
            if (!opts.aisKey.empty() && ui.button({ tx + 208, y, 110, 26 }, "Remove key", false, "Go back to the Baltic-only feed")) { opts.aisKey.clear(); opts.save(); }
            y += 36;
            if (ui.button({ tx + 2, y, 150, 26 }, "Reset to defaults", false, "Restore all options")) { const std::string nm = opts.aisNmea; opts.reset(); opts.aisNmea = nm; }
            y += 34;
            UiText("Options are saved to spacemap.cfg when this panel closes.", (int)tx + 2, (int)y, 11, mutedColor);
            UiText(ais.hasNmea() ? TextFormat("AIS NMEA feed: %s (+ Digitraffic)", opts.aisNmea.c_str()) : "AIS: Digitraffic (Baltic). Set ais_nmea=host:port in spacemap.cfg for more.", (int)tx + 2, (int)y + 16, 11, mutedColor);
        }
        if (settingsWas && !settingsOpen) opts.save();
        settingsWas = settingsOpen;

    };

    auto drawHelpOverlay = [&]() {
        if (helpOpen) {
            const float pw = 760.0f, ph = 500.0f, hx = (screenWidth - pw) * 0.5f, hyy = std::max(toolbarHeight + 12.0f, (screenHeight - ph) * 0.5f);
            uiShadowBox({ hx, hyy, pw, ph }, 0.95f);
            ui.region({ hx, hyy, pw, ph });
            UiText("Keyboard & mouse", (int)hx + 20, (int)hyy + 14, 20, WHITE);
            struct KV { const char* k; const char* v; };
            const KV col1[] = { { "VIEWS", "" }, { "E  M  S  P  W", "Earth / Map / Sky / Solar System / Milky Way" }, { "Tab", "next view" }, { "NAVIGATION", "" }, { "Drag", "rotate (3D)  /  pan (map)  /  look around (sky)" },
                                { "Wheel", "zoom (to the cursor on the map)" }, { "Click", "select an object" }, { "Right-click", "place your ground station" }, { "/", "search (satellites, planets, stars)" },
                                { "V  F9", "spacecraft missions / eclipses" }, { "\\", "favourite the selected satellite" },
                                { "F", "follow / centre on the selection" }, { "H", "home: station on map, Sun in galaxy" }, { "R", "reset the view" }, { "Esc", "close panels, release, deselect, quit" } };
            const KV col2[] = { { "TIME", "" }, { "Space", "pause" }, { ", .  T  1  N", "slower / faster, reverse, real time, now" }, { "LAYERS", "" }, { "A", "live aircraft (ADS-B)" }, { "B", "ships (AIS)" }, { "[", "all / civilian / military traffic" }, { "'", "tactical view on the map" }, { "Shift", "hold: measure range and bearing (tactical)" },
                                { "D  K  Z  X", "rain radar / clouds / wind / weather at centre" }, { "Y", "cycle base map" }, { "L  O  C  G", "labels / orbits / constellations / ground track" },
                                { "F3 - F7", "quakes, fires, aurora, launches, decay" }, { ";", "overlays: borders, airports, warnings, buoys..." }, { "F8", "pass alerts on / off" }, { "U", "cycle units" }, { "J", "jump to a date and time" }, { "Q", "constellation lines" }, { "I", "city names" }, { "F10  F11", "presets / ambient tour" }, { "F1  F2  F12", "help / settings / screenshot" } };
            auto column = [&](const KV* rows, int n, float x0) {
                float y = hyy + 52.0f;
                for (int i = 0; i < n; ++i) {
                    if (rows[i].v[0] == 0) { y += 6; UiText(rows[i].k, (int)x0, (int)y, 11, { 120, 130, 150, 255 }); y += 20; continue; }
                    UiText(rows[i].k, (int)x0, (int)y, 14, { 130, 190, 255, 255 });
                    UiText(rows[i].v, (int)x0 + 112, (int)y, 14, textColor);
                    y += 23;
                }
            };
            column(col1, (int)(sizeof(col1) / sizeof(col1[0])), hx + 22);
            column(col2, (int)(sizeof(col2) / sizeof(col2[0])), hx + 392);
            UiText("Data: CelesTrak TLE (SGP4) - ADS-B: adsb.lol / OpenSky - AIS: Digitraffic - Radar: RainViewer - Weather: Open-Meteo - Imagery: NASA GIBS, OpenStreetMap",
                   (int)hx + 22, (int)(hyy + ph - 28), 11, mutedColor);
        }

    };

    auto drawMapOverlays = [&]() {
        if (mode == Mode::Map) {
            double cLat2, cLon2;
            screenToLatLon(screenWidth * 0.5, screenHeight * 0.5, cLat2, cLon2);
            float ly = screenHeight - (opts.showStatus ? 22.0f : 0.0f) - 10.0f;
            if (adsb.enabled()) {
                ly -= 38.0f;
                UiText("Aircraft altitude", 14, (int)ly, 11, mutedColor);
                for (int i = 0; i < 150; ++i) DrawRectangle(14 + i, (int)ly + 16, 1, 8, altColor(i / 150.0 * 46000.0));
                UiText("0", 14, (int)ly + 25, 10, mutedColor); UiText("FL460", 14 + 150 - 28, (int)ly + 25, 10, mutedColor);
                ly -= 4.0f;
            }
            if (shipsOn) {
                ly -= 40.0f;
                UiText("Vessels", 14, (int)ly, 11, mutedColor);
                const struct { const char* n; Color c; } kinds[] = { { "Cargo", shipColor(0, 70) }, { "Tanker", shipColor(1, 80) }, { "Passenger", shipColor(2, 60) }, { "Fishing", shipColor(3, 30) }, { "Other", shipColor(4, 50) }, { "Military", kMilitaryColor } };
                float kx = 14.0f;
                for (const auto& k : kinds) { DrawRectangle((int)kx, (int)ly + 19, 9, 9, k.c); UiText(k.n, (int)kx + 13, (int)ly + 16, 11, mutedColor); kx += 18.0f + UiMeasure(k.n, 11) + 8.0f; }
                ly -= 4.0f;
            }
            if (opts.radarOn) {
                ly -= 38.0f;
                UiText("Rain intensity", 14, (int)ly, 11, mutedColor);
                const Color rc[] = { { 120, 200, 255, 255 }, { 40, 140, 255, 255 }, { 40, 200, 90, 255 }, { 250, 230, 60, 255 }, { 255, 140, 30, 255 }, { 240, 40, 40, 255 }, { 220, 60, 220, 255 } };
                for (int i = 0; i < 6; ++i) DrawRectangleGradientH(14 + i * 25, (int)ly + 16, 25, 8, rc[i], rc[i + 1]);
                UiText("light", 14, (int)ly + 25, 10, mutedColor); UiText("heavy", 14 + 150 - 26, (int)ly + 25, 10, mutedColor);
            }

            {
                const double mpp = 40075016.686 * std::cos(cLat2 * DEG) / mapWidthPx;
                const double unit = opts.units == 0 ? 1000.0 : opts.units == 1 ? 1609.344 : 1852.0;
                const char* un = opts.units == 0 ? "km" : opts.units == 1 ? "mi" : "nm";
                double target = 130.0 * mpp / unit;
                const char* uname = un;
                double scale = unit;
                if (target < 1.0) { scale = opts.units == 0 ? 1.0 : 0.3048; uname = opts.units == 0 ? "m" : "ft"; target = 130.0 * mpp / scale; }
                const double m10 = std::pow(10.0, std::floor(std::log10(target)));
                const double nice = target / m10 >= 5 ? 5 * m10 : target / m10 >= 2 ? 2 * m10 : m10;
                const float len = (float)(nice * scale / mpp);
                const int sx = (int)screenWidth - 14 - (int)len, sy = (int)screenHeight - (opts.showStatus ? 22 : 0) - 24;
                DrawLine(sx, sy, sx + (int)len, sy, WHITE); DrawLine(sx, sy - 4, sx, sy + 4, WHITE); DrawLine(sx + (int)len, sy - 4, sx + (int)len, sy + 4, WHITE);
                const std::string lab = TextFormat(nice >= 1 ? "%.0f %s" : "%.1f %s", nice, uname);
                UiText(lab.c_str(), sx + (int)len - UiMeasure(lab.c_str(), 12), sy - 18, 12, WHITE);
            }

            if ((adsb.enabled() || shipsOn || replayOn) && !(opts.radarOn && !radarFrames.empty() && false)) {
                const float rw = 520.0f, rxx = (screenWidth - rw) * 0.5f, ryy = screenHeight - (opts.showStatus ? 22.0f : 0.0f) - 44.0f - ((opts.radarOn && !radarFrames.empty()) ? 42.0f : 0.0f);
                uiShadowBox({ rxx, ryy, rw, 34 }, 0.85f);
                ui.region({ rxx, ryy, rw, 34 });
                if (ui.button({ rxx + 6, ryy + 5, 70, 24 }, "History", replayOn, "Replay recent aircraft and ship traffic (kept for 3 hours)")) { replayOn = !replayOn; replayPlay = false; if (replayOn && replayBackMin < 1.0f) replayBackMin = 30.0f; }
                if (replayOn) {
                    if (ui.button({ rxx + 80, ryy + 5, 52, 24 }, replayPlay ? "Pause" : "Play", replayPlay, "Play forward to the present")) replayPlay = !replayPlay;
                    ui.slider(rxx + 136, ryy + 5, 270, "Back", replayBackMin, 0.0f, 180.0f, "%.0f min");
                    UiText(formatTime(nowUnix() - replayBackMin * 60.0, "%H:%M UTC").c_str(), (int)(rxx + rw - 96), (int)ryy + 9, 13, Color{ 255, 220, 90, 255 });
                } else {
                    const double span = std::min(acHist.oldest(), shipHist.oldest());
                    UiText(span < 1e17 ? TextFormat("%zu aircraft and %zu vessel positions recorded, back to %s UTC", acHist.sampleCount(), shipHist.sampleCount(), formatTime(span, "%H:%M").c_str()) : "recording aircraft and ship positions", (int)rxx + 86, (int)ryy + 9, 12, mutedColor);
                }
            }
            if (opts.radarOn && !radarFrames.empty()) {
                const float rw = 330.0f, rxx = (screenWidth - rw) * 0.5f, ryy = screenHeight - (opts.showStatus ? 22.0f : 0.0f) - 44.0f;
                uiShadowBox({ rxx, ryy, rw, 34 }, 0.85f);
                ui.region({ rxx, ryy, rw, 34 });
                if (ui.button({ rxx + 6, ryy + 5, 26, 24 }, "<", false, "Previous frame")) { radarPlay = false; radarIdx = (radarIdx + (int)radarLayers.size() - 1) % (int)radarLayers.size(); }
                if (ui.button({ rxx + 36, ryy + 5, 52, 24 }, radarPlay ? "Pause" : "Play", !radarPlay, "Animate the radar loop")) radarPlay = !radarPlay;
                if (ui.button({ rxx + 92, ryy + 5, 26, 24 }, ">", false, "Next frame")) { radarPlay = false; radarIdx = (radarIdx + 1) % (int)radarLayers.size(); }
                const RadarFrame& f = radarFrames[std::min<size_t>(radarShown, radarFrames.size() - 1)];
                const double ageMin = (nowUnix() - f.time) / 60.0;
                UiText(f.nowcast ? TextFormat("Radar  %s  (FORECAST)", fmtClock(f.time, opts.localTime).substr(11, 5).c_str())
                                 : TextFormat("Radar  %s  (%.0f min ago)", fmtClock(f.time, opts.localTime).substr(11, 5).c_str(), std::max(0.0, ageMin)),
                       (int)rxx + 128, (int)ryy + 9, 13, f.nowcast ? Color{ 120, 235, 255, 255 } : WHITE);
            }
        }

    };

    auto drawStatusBarAndHints = [&]() {
        if (opts.showStatus) {
            DrawRectangle(0, (int)screenHeight - 22, (int)screenWidth, 22, { 9, 12, 20, 235 });
            DrawLine(0, (int)screenHeight - 22, (int)screenWidth, (int)screenHeight - 22, Fade(WHITE, 0.08f));
            std::string st;
            auto add = [&](const std::string& t) { if (!t.empty()) { if (!st.empty()) st += "   ·   "; st += t; } };
            if (satMode) add(TextFormat("%zu satellites (SGP4: %zu)", entities.size(), (size_t)std::count_if(entities.begin(), entities.end(), [](const Entity& e) { return e.orbit.useSgp4; })));
            if (satMode && newestEpoch > 0) add(TextFormat("orbital elements %s old", fmtDuration(nowUnix() - newestEpoch).c_str()));
            if (opts.passAlerts && satMode) add(station.set ? "pass alerts on" : "pass alerts need a ground station");
            if (mode == Mode::Map) {
                if (adsb.enabled()) add(adsb.status());
                if (shipsOn) add(ais.status());
                if (opts.radarOn) add(radarFeed.status());
                if (opts.windOn || wxProbe) add(wx.status());
                if (tiles.pending() > 0) add(TextFormat("%zu tiles loading", tiles.pending()));
            }
            if (mode == Mode::Galaxy) add("HYG catalogue (17k stars) + procedural Milky Way model");
            if (mode == Mode::Sky) add(TextFormat("%s · %zu constellations · drag to look around, wheel to zoom", station.set ? "your station" : "default location", consLabels.size()));
            if (mode == Mode::Map || mode == Mode::Globe) {
                if (quakesOn || eventsOn || auroraOn) add(hazards.status());
                if (launchesOn) add(launchFeed.status());
                add(ovFeed.summary());
            }
            { const std::string es = imagery.status(); if (!es.empty()) add(es); }
            { const std::string ts = tleUpdater.status(); if (!ts.empty()) add(ts); }
            if (mode == Mode::Solar) add("Planets: JPL approximate ephemerides (1800-2050)  ·  spacecraft: JPL Horizons trajectories");
            UiText(st.c_str(), 10, (int)screenHeight - 18, 12, { 170, 180, 198, 255 });
            if (mode == Mode::Map) {
                double la, lo; screenToLatLon(mouse.x, mouse.y, la, lo);
                const std::string cs = TextFormat("%.4f, %.4f   zoom %.1fx", la, lo, mapWidthPx / screenWidth);
                UiText(cs.c_str(), (int)screenWidth - UiMeasure(cs.c_str(), 12) - 10, (int)screenHeight - 18, 12, { 200, 208, 225, 255 });
            }
        }
        if (tourActive) {
            const std::string th = TextFormat("Tour Mode: %s  (F11 or Esc to exit)", kHighlights[tourIndex].name);
            const int hw = UiMeasure(th.c_str(), 13);
            UiText(th.c_str(), (int)(screenWidth - hw) / 2, (int)screenHeight - (opts.showStatus ? 22 : 0) - 20, 13, { 130, 220, 255, 255 });
        } else if (opts.showHints && !helpOpen && !settingsOpen && !layersOpen && !presetsOpen && !(mode == Mode::Map && opts.radarOn)) {
            const char* hint = mode == Mode::Map ? "Drag pan  ·  wheel zoom  ·  A aircraft  ·  B ships  ·  D radar  ·  K clouds  ·  Z wind  ·  F1 help"
                             : mode == Mode::Globe ? "Drag rotate  ·  wheel zoom  ·  click a satellite  ·  right-click: ground station  ·  / search  ·  F1 help"
                             : "Drag rotate  ·  wheel zoom  ·  click to select  ·  / search  ·  F follow  ·  F1 help";
            const int hw = UiMeasure(hint, 12);
            UiText(hint, (int)(screenWidth - hw) / 2, (int)screenHeight - (opts.showStatus ? 22 : 0) - 20, 12, Fade(WHITE, 0.45f));
        }

    };

    // "Learn more" card shown beside the info panel: photo, article summary and links for the selected object.
    struct InfoLink { std::string label, url; };
    auto wrapPx = [&](const std::string& text, int fontSize, int maxPx, size_t maxLines) {
        std::vector<std::string> lines;
        std::string cur, word;
        std::istringstream in(text);
        bool cut = false;
        while (in >> word) {
            const std::string trial = cur.empty() ? word : cur + " " + word;
            if (UiMeasure(trial.c_str(), fontSize) <= maxPx) { cur = trial; continue; }
            lines.push_back(cur); cur = word;
            if (lines.size() == maxLines) { cut = true; break; }
        }
        if (!cut && !cur.empty()) lines.push_back(cur);
        if (lines.size() > maxLines) { lines.resize(maxLines); cut = true; }
        if (cut && !lines.empty()) { std::string& l = lines.back(); while (!l.empty() && UiMeasure((l + "...").c_str(), fontSize) > maxPx) l.pop_back(); l += "..."; }
        return lines;
    };
    auto infoTexture = [&](const std::string& file) -> const Texture2D* {
        if (file.empty()) return nullptr;
        auto it = infoTextures.find(file);
        if (it != infoTextures.end()) return it->second.id ? &it->second : nullptr;
        if (infoTextures.size() > 40) { for (auto& kv : infoTextures) if (kv.second.id) UnloadTexture(kv.second); infoTextures.clear(); }
        Texture2D t{};
        Image img = LoadImage(file.c_str());
        if (img.data) {
            if (img.width > 640) ImageResize(&img, 640, (int)(img.height * 640.0 / img.width));
            t = LoadTextureFromImage(img);
            if (t.id) SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
            UnloadImage(img);
        }
        auto& slot = infoTextures[file];
        slot = t;
        return slot.id ? &slot : nullptr;
    };
    bool hideLearnMore = false;
    std::string lastLearnMoreKey;
    auto drawInfoCard = [&](const InfoRequest& req, const std::vector<InfoLink>& links, int x, int y, int w, const std::string& title) {
        const InfoCard card = infoLookup.get(req);
        const Texture2D* tex = card.ready ? infoTexture(card.imageFile) : nullptr;
        std::vector<InfoLink> all;
        if (!card.wikiUrl.empty()) all.push_back({ "Read more on Wikipedia", card.wikiUrl });
        for (const auto& l : card.links) all.push_back({ l.first, l.second });
        for (const InfoLink& l : links) all.push_back(l);
        const int pad = 12, inner = w - 2 * pad, keyW = 96;
        std::vector<std::vector<std::string>> factLines;
        int factH = 0;
        for (const auto& f : card.facts) { factLines.push_back(wrapPx(f.second, 12, inner - keyW, 2)); factH += (int)factLines.back().size() * 16 + 2; }
        if (!card.facts.empty()) factH += 22;
        const int cols = 2, lead = card.wikiUrl.empty() ? 0 : 1, rows = lead + ((int)all.size() - lead + cols - 1) / cols;
        const int maxH = GetScreenHeight() - y - 34;  // leave room for the status bar
        int imgH = tex ? std::min(190, (int)(inner * (double)tex->height / tex->width)) : 0;
        std::vector<std::string> body;
        int h = 0;
        auto measure = [&]() {
            h = 34 + (tex ? imgH + 20 : 22) + (body.empty() ? 0 : (int)body.size() * 17 + 10) + factH + rows * 30 + 8;
        };
        for (int cap = card.facts.empty() ? 9 : 6; cap >= 2; --cap) {  // shorten the summary first, then the photo, until the card fits
            body = card.summary.empty() ? std::vector<std::string>{} : wrapPx(card.summary, 13, inner, (size_t)cap);
            measure();
            if (h <= maxH) break;
        }
        if (h > maxH && tex) { imgH = std::max(80, imgH - (h - maxH)); measure(); }
        uiShadowBox({ (float)x, (float)y, (float)w, (float)h });
        ui.region({ (float)x, (float)y, (float)w, (float)h });
        UiText("LEARN MORE", x + pad, y + 10, 11, { 120, 130, 150, 255 });
        DrawLine(x + pad + 84, y + 17, x + w - pad - 24, y + 17, Fade(WHITE, 0.10f));
        if (ui.button({ (float)(x + w - 26), (float)(y + 6), 20.0f, 20.0f }, "X", false, "Close")) hideLearnMore = true;
        int yy = y + 30;
        if (tex) {
            const float iw = std::min((float)inner, imgH * (float)tex->width / tex->height);
            const Rectangle dst{ x + pad + (inner - iw) * 0.5f, (float)yy, iw, (float)imgH };
            DrawRectangleRec(dst, { 232, 236, 244, 255 });  // backdrop for logos with transparency
            DrawTexturePro(*tex, { 0, 0, (float)tex->width, (float)tex->height }, dst, { 0, 0 }, 0.0f, WHITE);
            DrawRectangleLinesEx(dst, 1.0f, Fade(WHITE, 0.15f));
            yy += imgH + 3;
            UiText(card.credit.c_str(), x + pad, yy, 10, { 130, 140, 160, 255 });
            yy += 17;
        } else {
            UiText(!card.ready ? "Looking up photo and details..." : card.found ? "No photo available" : "No photo or article found for this object", x + pad, yy, 12, mutedColor);
            yy += 22;
        }
        if (!body.empty()) {
            for (const std::string& l : body) { UiText(l.c_str(), x + pad, yy, 13, { 205, 212, 228, 255 }); yy += 17; }
            yy += 10;
        }
        if (!card.facts.empty()) {
            DrawLine(x + pad, yy + 8, x + w - pad, yy + 8, Fade(WHITE, 0.10f));
            UiText("DETAILS", x + pad, yy + 1, 11, { 120, 130, 150, 255 });
            yy += 22;
            for (size_t i = 0; i < card.facts.size(); ++i) {
                UiText(card.facts[i].first.c_str(), x + pad, yy, 12, { 140, 150, 170, 255 });
                for (const std::string& l : factLines[i]) { UiText(l.c_str(), x + pad + keyW, yy, 12, { 225, 230, 240, 255 }); yy += 16; }
                yy += 2;
            }
        }
        const int bw = (inner - 6) / cols;
        for (size_t i = 0; i < all.size(); ++i) {
            const bool wide = (int)i < lead;
            const int j = (int)i - lead;
            const int cx = wide ? x + pad : x + pad + (j % cols) * (bw + 6), cy = yy + (wide ? 0 : (lead + j / cols) * 30);
            const Rectangle r{ (float)cx, (float)cy, wide ? (float)inner : (float)bw, 26.0f };
            if (ui.button(r, all[i].label.c_str(), false, all[i].url.c_str())) OpenURL(all[i].url.c_str());
        }
        (void)title;
        return h;
    };

    auto drawInfoPanels = [&]() {
        const int px = (int)screenWidth - 300;
        const int py0 = (int)toolbarHeight + 10;
        const Color classCol[] = { { 205, 214, 226, 255 }, { 188, 198, 212, 255 }, { 150, 160, 176, 255 }, { 236, 240, 246, 255 } };
        const char* classNames[] = { "Low Earth orbit (LEO)", "Medium Earth orbit (MEO)", "Geostationary / geosynchronous", "Highly elliptical (HEO)" };
        hoverTitle.clear(); hoverDetail.clear();
        if (!routeForced) routeShown = false;
        InfoRequest cardReq;
        std::vector<InfoLink> cardLinks;
        bool cardOn = false;
        int cardLeft = px;
        auto stripParens = [](std::string t) { for (size_t a; (a = t.find('(')) != std::string::npos;) { const size_t b = t.find(')', a); t.erase(a, b == std::string::npos ? std::string::npos : b - a + 1); } while (!t.empty() && t.back() == ' ') t.pop_back(); return t; };
        auto firstWord = [](const std::string& t) { return webinfo::lower(t.substr(0, t.find(' '))); };
        const std::vector<std::string> spaceWords = { "satellite", "spacecraft", "space station", "telescope", "constellation", "orbit", "rocket", "probe", "crew" };
        {
            PanelData pd;
            bool have = false;
            auto addRow = [&](const char* k, const std::string& v, Color c = { 235, 238, 245, 255 }) { pd.rows.push_back({ k, v, c, false }); };
            auto addSection = [&](const char* t) { pd.rows.push_back({ t, "", WHITE, true }); };
            auto addWide = [&](const std::string& t, Color c = { 200, 208, 225, 255 }) { pd.rows.push_back({ "", t, c, false, true }); };
            const int cm = currentMission();
            if (cm >= 0) {
                const Mission& m = missions[cm];
                const double nowT = nowUnix();
                const MStatus st = m.status(nowT);
                pd.title = m.name; pd.tc = m.color; pd.sub = m.agency;
                {
                    const std::string nm = stripParens(m.name);
                    cardOn = true;
                    cardReq = { "mission:" + m.key, { nm, nm + " spacecraft" }, { webinfo::lower(nm), firstWord(nm) }, { "mission", "spacecraft", "probe", "rocket", "launch", "satellite", "lander", "rover", "telescope", "program", "flight" }, "" };
                    cardLinks = { { "Search the web", "https://duckduckgo.com/?q=" + webinfo::urlEncode(nm + " " + m.agency + " mission") }, { "Wikimedia images", "https://commons.wikimedia.org/w/index.php?search=" + webinfo::urlEncode(nm) } };
                    {
                        std::string ag = m.agency; for (char& ch : ag) ch = (char)std::toupper((unsigned char)ch);
                        const char* site = ag.find("NASA") != std::string::npos ? "nasa.gov" : ag.find("ESA") != std::string::npos ? "esa.int" : ag.find("JAXA") != std::string::npos ? "jaxa.jp" :
                                           ag.find("ISRO") != std::string::npos ? "isro.gov.in" : ag.find("CNSA") != std::string::npos ? "cnsa.gov.cn" : ag.find("SPACEX") != std::string::npos ? "spacex.com" :
                                           ag.find("ROSCOSMOS") != std::string::npos ? "roscosmos.ru" : "";
                        if (site[0]) cardLinks.insert(cardLinks.begin(), { "Official page (best match)", "https://duckduckgo.com/?q=" + webinfo::urlEncode(std::string("!ducky site:") + site + " " + nm) });
                    }
                }
                addWide(m.kind, mutedColor);
                addWide("Destination: " + m.target, mutedColor);
                addSection("STATUS");
                addRow("Status", missionStatusName(st), missionStatusColor(st));
                addRow(m.launchKnown ? "Launch" : "Tracked from", fmtMissionDate(m.launch, false));
                if (m.end != 0) addRow(st == MStatus::Past ? "Ended" : "Ends", fmtMissionDate(m.end, false));
                addRow(simTime >= m.launch ? "Mission time" : "Launch in", fmtDuration(simTime - m.launch));
                if (m.covers(simTime)) {
                    addSection("AT THE SIMULATION TIME");
                    const double speed = m.speedAt(simTime);
                    auto speedText = [&](double kmPerSec) { return opts.units == 1 ? std::string(TextFormat("%.2f mi/s", kmPerSec * 0.621371)) : std::string(TextFormat("%.2f km/s", kmPerSec)); };
                    if (m.frame == MFrame::Sun) {
                        const Vec3d p = m.at(simTime), e0 = bodyPos[2];
                        const double r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
                        const double de = std::sqrt((p.x - e0.x) * (p.x - e0.x) + (p.y - e0.y) * (p.y - e0.y) + (p.z - e0.z) * (p.z - e0.z));
                        addRow("From Sun", TextFormat("%.2f AU", r));
                        addRow("From Earth", TextFormat("%.2f AU", de));
                        const double lt = de / LIGHT_AU_PER_MIN;
                        addRow("Light time", lt >= 120.0 ? std::string(TextFormat("%.1f hours", lt / 60.0)) : std::string(TextFormat("%.1f min", lt)));
                        addRow("Speed", speedText(speed * AU_KM));
                    } else {
                        const Vec3d p = m.at(simTime);
                        const double r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
                        Vec3d eci = p;
                        if (m.frame == MFrame::EarthFixed) { const double c = std::cos(earthRotationAngle), s = std::sin(earthRotationAngle); eci = { p.x * c - p.y * s, p.x * s + p.y * c, p.z }; }
                        addRow(r - earth.radiusKm < 20000.0 ? "Altitude" : "From Earth", fmtDistKm(opts, r - earth.radiusKm));
                        const double lat = std::atan2(eci.z, std::hypot(eci.x, eci.y)) / DEG;
                        double lon = std::fmod((std::atan2(eci.y, eci.x) - earthRotationAngle) / DEG, 360.0);
                        if (lon > 180.0) lon -= 360.0; else if (lon < -180.0) lon += 360.0;
                        if (r < 20000.0) addRow("Lat / Lon", TextFormat("%.2f° %c   %.2f° %c", std::fabs(lat), lat >= 0 ? 'N' : 'S', std::fabs(lon), lon >= 0 ? 'E' : 'W'));
                        const Vec3d mp = moonPos(daysSinceJ2000);
                        if (m.frame == MFrame::EarthInertial && r > 30000.0) addRow("From Moon", fmtDistKm(opts, std::sqrt((eci.x - mp.x) * (eci.x - mp.x) + (eci.y - mp.y) * (eci.y - mp.y) + (eci.z - mp.z) * (eci.z - mp.z))));
                        addRow(m.frame == MFrame::EarthFixed ? "Speed (vs Earth)" : "Speed", speedText(speed));
                    }
                } else {
                    addWide(simTime < m.tStart() ? "Not yet launched at this time" : "Tracking data ends before this time", mutedColor);
                }
                addSection("ABOUT");
                for (const std::string& line : wrapText(m.summary, 44)) addWide(line);
                if (!m.events.empty()) {
                    addSection("MILESTONES");
                    size_t first = 0;
                    while (first < m.events.size() && m.events[first].t < simTime - 1.0) ++first;
                    const size_t shown = std::min<size_t>(m.events.size(), 7);
                    size_t start = first >= 2 ? first - 2 : 0;
                    if (start + shown > m.events.size()) start = m.events.size() - shown;
                    for (size_t i = start; i < start + shown; ++i) {
                        const MEvent& ev = m.events[i];
                        const Color c = i < first ? Color{ 130, 140, 160, 255 } : i == first ? Color{ 255, 255, 255, 255 } : ev.approx ? Color{ 255, 215, 120, 255 } : textColor;
                        const std::vector<std::string> lines = wrapText(fmtMissionDate(ev.t, ev.approx) + "  " + ev.label, 44);
                        for (size_t l = 0; l < lines.size(); ++l) addWide(l ? "      " + lines[l] : lines[l], c);
                    }
                }
                const int panelX = px - 32;
                cardLeft = panelX;
                const int ph = uiDrawPanel(pd, panelX, py0, 320);
                if (cardOn) drawInfoCard(cardReq, cardLinks, panelX - 300, py0, 288, pd.title);
                ui.region({ (float)panelX, (float)py0, 320.0f, (float)ph });
                const float by = (float)(py0 + ph + 8);
                int prevEv = -1, nextEv = -1;
                for (size_t i = 0; i < m.events.size(); ++i) { if (m.events[i].t < simTime - 1.0) prevEv = (int)i; if (nextEv < 0 && m.events[i].t > simTime + 1.0) nextEv = (int)i; }
                ui.region({ (float)panelX, by, 320.0f, 28.0f });
                if (ui.button({ (float)panelX, by, 98, 26 }, "< Previous", false, "Jump to the previous milestone") && prevEv >= 0) simTime = m.events[prevEv].t;
                if (ui.button({ (float)panelX + 104, by, 98, 26 }, "Replay", false, "Replay the whole mission from the start")) replayMission(cm);
                if (ui.button({ (float)panelX + 208, by, 98, 26 }, "Next >", false, "Jump to the next milestone") && nextEv >= 0) simTime = m.events[nextEv].t;
            } else if (satMode && selected >= 0) {
                have = true;
                const Entity& e = entities[selected];
                const double r = e.altKm + earth.radiusKm;
                const double rx2 = e.pos.x / kSceneUnitsPerKm, ry2 = -e.pos.z / kSceneUnitsPerKm, rz2 = e.pos.y / kSceneUnitsPerKm;
                const double lat = std::atan2(rz2, std::hypot(rx2, ry2)) / DEG;
                double lon = std::fmod((std::atan2(ry2, rx2) - earthRotationAngle) / DEG, 360.0);
                if (lon > 180.0) lon -= 360.0; else if (lon < -180.0) lon += 360.0;
                const bool lit = sunlit(Vec3d{ rx2, ry2, rz2 }, sunDirection, earth.radiusKm);
                pd.title = e.name; pd.tc = e.color;
                pd.sub = std::string(kindName(e.kind)) + (e.group.empty() ? "" : "  ·  " + e.group);
                {
                    const std::string up = [&] { std::string u = e.name; for (char& ch : u) ch = (char)std::toupper((unsigned char)ch); return u; }();
                    const bool junk = up.find(" DEB") != std::string::npos || up.find(" R/B") != std::string::npos || up.rfind("OBJECT ", 0) == 0 || up.find("TBA") != std::string::npos;
                    const std::string clean = stripParens(e.name);
                    cardOn = true;
                    cardReq.key = "sat:" + (e.norad ? std::to_string(e.norad) : e.name);
                    cardReq.kind = "sat";
                    if (e.norad) cardReq.norad = std::to_string(e.norad);
                    if (!junk) {
                        if (!e.group.empty()) { cardReq.queries.push_back(e.group); cardReq.match.push_back(firstWord(e.group)); }
                        if (e.name == "HST") { cardReq.queries.push_back("Hubble Space Telescope"); cardReq.match.push_back("hubble"); }  // the catalogue name is just the abbreviation
                        cardReq.queries.push_back(clean); cardReq.match.push_back(firstWord(clean));
                        if (e.name != clean) cardReq.queries.push_back(e.name);
                        cardReq.keywords = spaceWords;
                    }
                    if (e.norad) {
                        const std::string id = std::to_string(e.norad);
                        cardLinks = { { "CelesTrak record", "https://celestrak.org/satcat/records.php?CATNR=" + id }, { "N2YO live track", "https://www.n2yo.com/satellite/?s=" + id },
                                      { "Heavens-Above", "https://www.heavens-above.com/orbit.aspx?satid=" + id }, { "Wikimedia images", "https://commons.wikimedia.org/w/index.php?search=" + webinfo::urlEncode(clean) } };
                    }
                }
                addSection("POSITION");
                addRow("Altitude", fmtDistKm(opts, e.altKm));
                addRow("Speed", opts.units == 1 ? std::string(TextFormat("%.2f mi/s", e.orbit.speedAt(r) * 0.621371)) : std::string(TextFormat("%.2f km/s", e.orbit.speedAt(r))));
                addRow("Lat / Lon", TextFormat("%.2f° %c   %.2f° %c", std::fabs(lat), lat >= 0 ? 'N' : 'S', std::fabs(lon), lon >= 0 ? 'E' : 'W'));
                addRow("Lighting", lit ? "Sunlit" : "In Earth's shadow", lit ? Color{ 255, 232, 150, 255 } : Color{ 150, 160, 190, 255 });
                const double fpTheta = std::acos(Clamp(earth.radiusKm / r, 0.0, 1.0));
                const double fpRadKm = earth.radiusKm * fpTheta;
                const double fpAreaMkm2 = 2.0 * PI_D * earth.radiusKm * earth.radiusKm * (1.0 - earth.radiusKm / r) / 1.0e6;
                addRow("Footprint radius", fmtDistKm(opts, fpRadKm));
                addRow("Coverage area", TextFormat("%.2f M km²", fpAreaMkm2));
                addSection("ORBIT");
                addRow("Class", classNames[e.oclass], classCol[e.oclass]);
                addRow("Period", TextFormat("%.1f min", e.orbit.period() / 60.0));
                addRow("Perigee", fmtDistKm(opts, e.orbit.a * (1.0 - e.orbit.e) - earth.radiusKm));
                addRow("Apogee", fmtDistKm(opts, e.orbit.a * (1.0 + e.orbit.e) - earth.radiusKm));
                addRow("Inclination", TextFormat("%.2f°", e.orbit.inc / DEG));
                addRow("Eccentricity", TextFormat("%.4f", e.orbit.e));
                if (e.revPerDay > 0) addRow("Revolutions", TextFormat("%.2f per day", e.revPerDay));
                if (e.oclass == 0 && e.orbit.e < 0.05) {
                    const double days = estimateLifetimeDays(e.orbit.a - earth.radiusKm, e.bstar);
                    if (days != -1.0) addRow("Est. lifetime", lifetimeText(days), days >= 0.0 && days < 365.0 ? Color{ 255, 150, 90, 255 } : textColor);
                    const SpaceWeather sw = hazards.weather();
                    if (sw.kpOk) addRow("Space weather", TextFormat("Kp %.1f  %s", sw.kp, geomagneticStorm(sw.kp)), sw.kp >= 5.0 ? Color{ 255, 150, 90, 255 } : textColor);
                }
                addSection("CATALOGUE");
                if (e.norad) addRow("NORAD ID", TextFormat("%d", e.norad));
                if (!e.intl.empty()) addRow("Int'l designator", TextFormat("%s  (launched %d)", e.intl.c_str(), e.launchYear));
                if (e.rev) addRow("Orbit number", TextFormat("%d", e.rev));
                {
                    const double ageDays = std::fabs(simTime - e.orbit.epoch) / 86400.0;
                    addRow("Elements age", TextFormat("%.1f days%s", ageDays, ageDays > 30.0 ? "  (stale)" : ageDays > 7.0 ? "  (ageing)" : ""), ageDays > 30.0 ? Color{ 255, 110, 90, 255 } : ageDays > 7.0 ? Color{ 255, 200, 90, 255 } : textColor);
                }
                addRow("Propagator", e.orbit.useSgp4 ? "SGP4" : "Kepler + J2", e.orbit.useSgp4 ? positiveColor : Color{ 255, 200, 120, 255 });
                if (e.bstar != 0.0) addRow("B* drag term", TextFormat("%.2e", e.bstar));
                if (station.set) {
                    addSection("FROM YOUR STATION");
                    const Look lk = lookAngles(station, Vec3d{ rx2, ry2, rz2 }, earthRotationAngle, earth.radiusKm);
                    const double dtDop = 0.5;
                    const Vec3d spNext = e.orbit.positionAt(simTime + dtDop);
                    const Look lkNext = lookAngles(station, spNext, eraAt(simTime + dtDop), earth.radiusKm);
                    const double rangeRate = (lkNext.range - lk.range) / dtDop;
                    const double dop145 = -145.800e3 * (rangeRate / 299792.458);
                    const double dop437 = -437.500e3 * (rangeRate / 299792.458);

                    if (lk.el > 0) {
                        addRow("Now", TextFormat("VISIBLE  el %.0f°  az %.0f°  %s", lk.el / DEG, lk.az / DEG, fmtDistKm(opts, lk.range).c_str()), positiveColor);
                        addRow("Range rate", TextFormat("%+.2f km/s", rangeRate));
                        addRow("Doppler (145.8M)", TextFormat("%+.2f kHz", dop145), std::fabs(dop145) > 0.1 ? Color{ 140, 220, 255, 255 } : textColor);
                        addRow("Doppler (437.5M)", TextFormat("%+.2f kHz", dop437), std::fabs(dop437) > 0.1 ? Color{ 140, 220, 255, 255 } : textColor);
                        const double fspl437 = 20.0 * std::log10(std::max(1.0, lk.range)) + 20.0 * std::log10(437.5) + 32.44;
                        const double latencyMs = lk.range / 299.792458;
                        addRow("FSPL (437.5 MHz)", TextFormat("%.1f dB  (%.1f ms)", fspl437, latencyMs));
                    } else {
                        addRow("Now", TextFormat("below horizon (el %.0f°)", lk.el / DEG), { 150, 150, 150, 255 });
                        addRow("Range rate", TextFormat("%+.2f km/s", rangeRate), mutedColor);
                    }
                    for (size_t i = 0; i < std::min<size_t>(passes.size(), 4); ++i) {
                        const Pass& ps = passes[i];
                        addRow(TextFormat("Pass %zu", i + 1), TextFormat("%s–%s  max %.0f°%s", fmtHm(ps.aos).c_str(), fmtHm(ps.los).c_str(), ps.maxEl / DEG, ps.vis ? "  visible" : ""), ps.vis ? positiveColor : textColor);
                    }
                }
            } else if (mode == Mode::Map && !selectedAc.empty()) {
                for (size_t i = 0; i < aircraftList.size(); ++i) {
                    if (aircraftList[i].hex != selectedAc || !passesAircraftFilter(aircraftList[i])) continue;
                    have = true;
                    const Aircraft& a = aircraftList[i];
                    const char* airline = airlineName(a.call);
                    const std::string typeName = aircraftTypeName(a.type);
                    pd.title = a.call.empty() ? a.hex : a.call;
                    pd.tc = a.hasAlt ? altColor(a.altFt) : WHITE;
                    pd.sub = airline[0] ? airline : (a.reg.empty() ? "Aircraft (ADS-B)" : "Aircraft  ·  " + a.reg);
                    {
                        std::string hexUp = a.hex; for (char& ch : hexUp) ch = (char)std::toupper((unsigned char)ch);
                        cardOn = true;
                        cardReq.key = "ac:" + a.hex + ":" + a.call;
                        cardReq.kind = "ac";
                        cardReq.callsign = a.call;
                        cardReq.photoHex = hexUp;
                        if (!typeName.empty()) {
                            const size_t sp = typeName.rfind(' ');
                            std::string model = webinfo::lower(sp == std::string::npos ? typeName : typeName.substr(sp + 1));
                            model = model.substr(0, model.find('-'));
                            cardReq.queries = { typeName };
                            cardReq.match = { model, firstWord(typeName) };
                            cardReq.keywords = { "aircraft", "airliner", "jet", "helicopter", "airplane", "plane", "turboprop" };
                        }
                        if (!a.call.empty()) { cardLinks.push_back({ "FlightAware", "https://flightaware.com/live/flight/" + a.call }); cardLinks.push_back({ "Flightradar24", "https://www.flightradar24.com/" + a.call }); }
                        cardLinks.push_back({ "ADS-B Exchange", "https://globe.adsbexchange.com/?icao=" + a.hex });
                        cardLinks.push_back({ "Planespotters", "https://www.planespotters.net/hex/" + hexUp });
                    }
                    addSection("AIRCRAFT");
                    if (a.mil) addRow("Category", "Military", Color{ 255, 150, 80, 255 });
                    addRow("Type", typeName.empty() ? (a.type.empty() ? "?" : a.type) : typeName + "  (" + a.type + ")");
                    if (!a.reg.empty()) addRow("Registration", a.reg);
                    if (hexCountry(a.hex)[0]) addRow("Registered in", hexCountry(a.hex));
                    addSection("FLIGHT");
                    addRow("Altitude", a.ground ? "On the ground" : a.hasAlt ? fmtAltFt(opts, a.altFt) : "?");
                    if (!a.ground) addRow("Vertical", a.vrate > 250 ? TextFormat("Climbing  %+.0f ft/min", a.vrate) : a.vrate < -250 ? TextFormat("Descending  %+.0f ft/min", a.vrate) : "Level flight", a.vrate > 250 ? Color{ 120, 230, 150, 255 } : a.vrate < -250 ? Color{ 255, 170, 90, 255 } : textColor);
                    addRow("Speed", fmtSpeedKt(opts, a.gs));
                    addRow("Heading", TextFormat("%.0f°", a.track));
                    addRow("Position", TextFormat("%.3f, %.3f", aircraftLatLon[i].first, aircraftLatLon[i].second));
                    if (station.set) {
                        const double dKm = greatCircleKm(station.lat, station.lon, aircraftLatLon[i].first, aircraftLatLon[i].second);
                        addRow("From station", fmtDistKm(opts, dKm));
                    }
                    {
                        const InfoCard ic = infoLookup.get(cardReq);
                        const double total0 = ic.hasRoute ? greatCircleKm(ic.fromLat, ic.fromLon, ic.toLat, ic.toLon) : 0.0;
                        const double viaKm = ic.hasRoute ? greatCircleKm(ic.fromLat, ic.fromLon, aircraftLatLon[i].first, aircraftLatLon[i].second) + greatCircleKm(aircraftLatLon[i].first, aircraftLatLon[i].second, ic.toLat, ic.toLon) : 0.0;
                        if (ic.ready && ic.hasRoute && viaKm < total0 * 1.06 + 60.0) {  // the callsign's usual route only counts when the aircraft is actually on it
                            addSection("ROUTE");
                            routeCard = ic; routeShown = true;
                            addRow("From", ic.fromName);
                            addRow("To", ic.toName);
                            const double total = greatCircleKm(ic.fromLat, ic.fromLon, ic.toLat, ic.toLon);
                            const double left = greatCircleKm(aircraftLatLon[i].first, aircraftLatLon[i].second, ic.toLat, ic.toLon);
                            addRow("Remaining", fmtDistKm(opts, left));
                            if (total > 50.0) addRow("Progress", TextFormat("%.0f %%  of %s", std::clamp(100.0 * (1.0 - left / total), 0.0, 100.0), fmtDistKm(opts, total).c_str()));
                            if (!a.ground && a.gs > 80.0 && left > 5.0) addRow("Arrives in (est.)", fmtDuration(left / (a.gs * 1.852) * 3600.0));
                        }
                    }
                    addSection("TRANSPONDER");
                    addRow("ICAO hex", a.hex);
                    if (!a.squawk.empty()) addRow("Squawk", a.squawk == "7700" ? a.squawk + "  EMERGENCY" : a.squawk == "7600" ? a.squawk + "  radio failure" : a.squawk == "7500" ? a.squawk + "  hijack" : a.squawk,
                                              (a.squawk == "7700" || a.squawk == "7600" || a.squawk == "7500") ? Color{ 255, 90, 90, 255 } : textColor);
                    addRow("Data age", TextFormat("%.0f s", std::max(0.0, steadyNow - a.stamp)));
                    break;
                }
            } else if (mode == Mode::Map && selectedShip) {
                for (size_t i = 0; i < ships.size(); ++i) {
                    if (ships[i].mmsi != selectedShip || !passesShipFilter(ships[i])) continue;
                    have = true;
                    const Vessel& v = ships[i];
                    const int cat = ais::category(v.shipType);
                    pd.title = v.name.empty() ? std::string(TextFormat("MMSI %d", v.mmsi)) : v.name;
                    pd.tc = shipColor(cat, v.shipType);
                    pd.sub = std::string(v.shipType ? ais::shipTypeName(v.shipType) : "Vessel (AIS)") + (ais::mmsiCountry(v.mmsi)[0] ? std::string("  ·  ") + ais::mmsiCountry(v.mmsi) : "");
                    {
                        cardOn = true;
                        cardReq.key = "ship:" + std::to_string(v.mmsi) + ":" + std::to_string(v.imo);
                        cardReq.kind = "ship";
                        if (v.imo) cardReq.imo = std::to_string(v.imo);
                        if (v.name.size() >= 4) {
                            cardReq.queries = { v.name + " ship", v.name };
                            cardReq.match = { webinfo::lower(v.name) };
                            cardReq.keywords = { "ship", "vessel", "ferry", "tanker", "cargo", "boat", "yacht", "icebreaker", "container", "cruise", "tug" };
                        }
                        cardLinks.push_back({ "MarineTraffic", "https://www.marinetraffic.com/en/ais/details/ships/mmsi:" + std::to_string(v.mmsi) });
                        if (v.imo) {
                            cardLinks.push_back({ "VesselFinder", "https://www.vesselfinder.com/vessels/details/" + std::to_string(v.imo) });
                            cardLinks.push_back({ "ShipSpotting photos", "https://www.shipspotting.com/photos/gallery?imo=" + std::to_string(v.imo) });
                        } else if (!v.name.empty()) cardLinks.push_back({ "Wikimedia images", "https://commons.wikimedia.org/w/index.php?search=" + webinfo::urlEncode(v.name) });
                    }
                    addSection("VOYAGE");
                    if (ais::isMilitaryVessel(v)) addRow("Category", v.shipType == 35 ? "Military" : "Law enforcement / government", Color{ 255, 150, 80, 255 });
                    addRow("Status", ais::navStatusName(v.navStat));
                    if (!v.dest.empty()) addRow("Destination", v.dest);
                    if (!v.eta.empty()) addRow("ETA", v.eta + "  (MM-DD HH:MM UTC)");
                    addSection("MOTION");
                    addRow("Speed", fmtSpeedKt(opts, v.sog));
                    addRow("Course over ground", TextFormat("%.0f°", v.cog));
                    if (v.heading < 360) addRow("Heading", TextFormat("%d°", v.heading));
                    addRow("Position", TextFormat("%.4f, %.4f", shipLatLon[i].first, shipLatLon[i].second));
                    if (station.set) {
                        const double dKm = greatCircleKm(station.lat, station.lon, shipLatLon[i].first, shipLatLon[i].second);
                        addRow("From station", fmtDistKm(opts, dKm));
                    }
                    addSection("VESSEL");
                    if (v.len > 0) addRow("Length × beam", opts.units == 0 ? std::string(TextFormat("%d × %d m", v.len, v.beam)) : std::string(TextFormat("%.0f × %.0f ft", v.len * 3.28084, v.beam * 3.28084)));
                    if (v.draught > 0) addRow("Draught", fmtLen(opts, v.draught));
                    addRow("MMSI", TextFormat("%d", v.mmsi));
                    if (v.imo) addRow("IMO number", TextFormat("%d", v.imo));
                    if (!v.callsign.empty()) addRow("Call sign", v.callsign);
                    addRow("Source", TextFormat("%s  ·  %.0f s old", v.src.c_str(), std::max(0.0, steadyNow - v.stamp)));
                    break;
                }
            } else if (mode == Mode::Solar && selBody >= 0) {
                have = true;
                const int i = selBody;
                const double T = (simTime / 86400.0 - 10957.5) / 36525.0;
                const Vec3d pp = bodyPos[i], e0 = bodyPos[2];
                const double r = std::sqrt(pp.x * pp.x + pp.y * pp.y + pp.z * pp.z);
                const double de = std::sqrt((pp.x - e0.x) * (pp.x - e0.x) + (pp.y - e0.y) * (pp.y - e0.y) + (pp.z - e0.z) * (pp.z - e0.z));
                pd.title = candName(i);
                pd.tc = i == BODY_SUN ? Color{ 255, 230, 150, 255 } : i == BODY_HALLEY ? Color{ 170, 255, 220, 255 } : Color{ PLANETS[i].r, PLANETS[i].g, PLANETS[i].b, 255 };
                pd.sub = i == BODY_SUN ? "G2V main-sequence star" : i == BODY_HALLEY ? "Periodic comet 1P/Halley" : i == 8 ? "Dwarf planet" : "Planet";
                if (i == BODY_SUN) {
                    addSection("STAR"); addRow("Radius", "695,700 km"); addRow("Distance", "1.00 AU  (Earth)"); addRow("Light time", "8.3 min to Earth");
                } else {
                    const KeplerEl el = i == BODY_HALLEY ? halleyBody.el : planetElements(i, T);
                    addSection("POSITION");
                    addRow("From Sun", TextFormat("%.3f AU", r));
                    addRow("", opts.units == 0 ? std::string(TextFormat("%.1f million km", r * AU_KM / 1e6)) : std::string(TextFormat("%.1f million mi", r * AU_KM * 0.621371 / 1e6)));
                    if (i != 2) { addRow("From Earth", TextFormat("%.3f AU", de)); addRow("Light time", TextFormat("%.1f min", de / LIGHT_AU_PER_MIN)); }
                    addSection("ORBIT");
                    addRow("Period", TextFormat("%.2f years", std::pow(el.a, 1.5)));
                    addRow("Semi-major axis", TextFormat("%.3f AU", el.a));
                    addRow("Eccentricity", TextFormat("%.4f", el.e));
                    addRow("Inclination", TextFormat("%.2f°", el.iDeg));
                    addRow("Orbital speed", TextFormat("%.1f km/s", 29.7847 * std::sqrt(std::max(0.0, 2.0 / r - 1.0 / el.a))));
                    if (i < NPLANETS) { addSection("BODY"); addRow("Radius", fmtDistKm(opts, PLANETS[i].radiusKm)); }
                }
            } else if (mode == Mode::Galaxy && selGal >= 0) {
                have = true;
                const GalObj& o = gal[selGal];
                const Vector3 dv = Vector3Subtract(o.pos, sunGal);
                const double ds = Vector3Length(dv), dgc = Vector3Length(o.pos);
                pd.title = o.name; pd.tc = o.col;
                pd.sub = o.kind == 0 ? "Star  ·  HYG catalogue" : o.kind == 2 ? "Galaxy" : "Landmark";
                addSection("DISTANCE");
                addRow("From the Sun", ds < 1.0 ? "-" : fmtParsec(ds));
                addRow("From the centre", fmtParsec(dgc));
                if (o.kind == 0) {
                    addSection("STAR");
                    addRow("Apparent magnitude", TextFormat("%.2f", o.mag));
                    addRow("B-V colour index", TextFormat("%.2f", o.bv));
                    const double tK = 4600.0 * (1.0 / (0.92 * o.bv + 1.7) + 1.0 / (0.92 * o.bv + 0.62));
                    addRow("Temperature", TextFormat("~%.0f K", tK));
                }
            }
            if (have) {
                if (cardOn && cardReq.key != lastLearnMoreKey) { lastLearnMoreKey = cardReq.key; hideLearnMore = false; }
                const int ph = uiDrawPanel(pd, px, py0, 288);
                if (ui.button({ (float)(px + 288 - 26), (float)(py0 + 6), 20.0f, 20.0f }, "X", false, "Close")) {
                    selected = -1; follow = false; selectedAc.clear(); selectedShip = 0;
                    selBody = -1; followBody = false; selGal = -1; followGal = false; selMission = -1;
                }
                if (cardOn && !hideLearnMore) drawInfoCard(cardReq, cardLinks, cardLeft - 300, py0, 288, pd.title);
                if (satMode && selected >= 0 && cm < 0 && entities[selected].norad) {
                    const bool fav = favourites.count(entities[selected].norad) > 0;
                    if (ui.button({ (float)px, (float)(py0 + ph + 8), 288.0f, 26.0f }, fav ? "Remove from favourites   [\\]" : "Add to favourites   [\\]", fav, "Favourites are always labelled and get pass alerts", { 255, 205, 90, 255 })) toggleFavourite(selected);
                    if (mode == Mode::Globe) {
                        if (ui.button({ (float)px, (float)(py0 + ph + 40), 288.0f, 26.0f }, orbSandbox.open ? "Hide Maneuver / Kessler Sandbox" : "Orbital Maneuver & Kessler Sandbox", orbSandbox.open, "Preview Delta-v burns and orbital fragmentation")) {
                            orbSandbox.open = !orbSandbox.open;
                            orbSandbox.satIndex = selected;
                        }
                        if (orbSandbox.open) {
                            const float sy = (float)(py0 + ph + 72);
                            uiShadowBox({ (float)px, sy, 288.0f, 132.0f }, 0.92f);
                            ui.region({ (float)px, sy, 288.0f, 132.0f });
                            ui.slider((float)px + 10, sy + 8, 268.0f, "Prograde dV", orbSandbox.dvProgradeMs, -500.0f, 500.0f, "%+.0f m/s");
                            ui.slider((float)px + 10, sy + 38, 268.0f, "Normal dV", orbSandbox.dvNormalMs, -500.0f, 500.0f, "%+.0f m/s");
                            if (ui.button({ (float)px + 10, sy + 72, 168.0f, 24.0f }, "Simulate Fragmentation", orbSandbox.kesslerActive, "Spawn 160 Kessler debris fragments")) {
                                orbSandbox.triggerKessler(entities[selected].orbit, simTime);
                            }
                            if (ui.button({ (float)px + 184, sy + 72, 94.0f, 24.0f }, "Reset", false, "Reset burn and debris")) orbSandbox.reset();
                            const Orbit pOrb = sandbox::OrbitalSandbox::perturbOrbit(entities[selected].orbit, simTime, orbSandbox.dvProgradeMs * 0.001, orbSandbox.dvNormalMs * 0.001);
                            UiText(TextFormat("New: %.0f x %.0f km", pOrb.a * (1.0 - pOrb.e) - earth.radiusKm, pOrb.a * (1.0 + pOrb.e) - earth.radiusKm), (int)px + 10, (int)sy + 104, 12, Color{ 255, 140, 240, 255 });
                        }
                    }
                }
            }
        }

    };

    // Tactical header strip and a list of the nearest military contacts (click one to select it).
    auto drawTacticalPanel = [&]() {
        if (mode != Mode::Map || !opts.tactical) return;
        double rLat, rLon;
        const bool haveStation = tacRef(rLat, rLon);
        const int ui2 = std::clamp(opts.units, 0, 2);
        int air = 0, airMil = 0, sfc = 0, sfcMil = 0;
        struct Contact { double rangeKm, brg; bool ship; int index; };
        std::vector<Contact> mil;
        if (adsb.enabled()) for (size_t i = 0; i < aircraftList.size(); ++i) {
            const Aircraft& a = aircraftList[i];
            if (!passesAircraftFilter(a)) continue;
            ++air;
            if (a.mil) { ++airMil; mil.push_back({ greatCircleKm(rLat, rLon, aircraftLatLon[i].first, aircraftLatLon[i].second), bearingDeg(rLat, rLon, aircraftLatLon[i].first, aircraftLatLon[i].second), false, (int)i }); }
        }
        if (shipsOn) for (size_t i = 0; i < ships.size(); ++i) {
            const Vessel& v = ships[i];
            if (!passesShipFilter(v)) continue;
            ++sfc;
            if (ais::isMilitaryVessel(v)) { ++sfcMil; mil.push_back({ greatCircleKm(rLat, rLon, shipLatLon[i].first, shipLatLon[i].second), bearingDeg(rLat, rLon, shipLatLon[i].first, shipLatLon[i].second), true, (int)i }); }
        }
        const std::string head = TextFormat("TACTICAL    REF %s    AIR %d (%d mil)    SFC %d (%d mil)", haveStation ? "GND STN" : "MAP CENTRE", air, airMil, sfc, sfcMil);
        const int hw = UiMeasure(head.c_str(), 13) + 28;
        const Rectangle hr{ (screenWidth - hw) * 0.5f, toolbarHeight + 8.0f, (float)hw, 24.0f };
        uiShadowBox(hr, 0.85f);
        ui.region(hr);
        DrawRectangleLinesEx(hr, 1.0f, Fade(tacGreen, 0.5f));
        UiText(head.c_str(), (int)hr.x + 14, (int)hr.y + 5, 13, tacGreen);
        {
            const Vector2 mp = GetMousePosition();
            if (!ui.overUi && mp.y > toolbarHeight) {
                double cl, co;
                screenToLatLon(mp.x, mp.y, cl, co);
                int zone; char band; double ue, un;
                toUtm(cl, co, zone, band, ue, un);
                const std::string cur = std::string("CURSOR  ") + fmtDeg(cl, true, 1.0 / 3600.0) + "  " + fmtDeg(co, false, 1.0 / 3600.0) + TextFormat("     UTM %d%c  %.0fE  %.0fN", zone, band, ue, un);
                const int cw = UiMeasure(cur.c_str(), 11) + 20;
                DrawRectangleRec({ (screenWidth - cw) * 0.5f, hr.y + 28.0f, (float)cw, 18.0f }, Fade(Color{ 2, 8, 16, 255 }, 0.65f));
                UiText(cur.c_str(), (int)((screenWidth - cw) * 0.5f) + 10, (int)hr.y + 31, 11, Color{ 190, 225, 255, 255 });
                if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {  // hold Shift: range and bearing from the reference point to the cursor
                    tacticalTrackLine(cl, co);
                    DrawCircleLines((int)mp.x, (int)mp.y, 5.0f, WHITE);
                }
            }
        }

        std::sort(mil.begin(), mil.end(), [](const Contact& a, const Contact& b) { return a.rangeKm < b.rangeKm; });
        const int rows = (int)std::min<size_t>(mil.size(), 8);
        const float pw = 300.0f, px0 = 12.0f, py0 = (float)readoutBottomY + 6.0f, ph = 58.0f + std::max(1, rows) * 22.0f + 6.0f;
        uiShadowBox({ px0, py0, pw, ph }, 0.85f);
        ui.region({ px0, py0, pw, ph });
        DrawRectangle((int)px0 + 1, (int)py0 + 1, 4, 52, Fade(tacMil, 0.9f));
        UiText("Military contacts", (int)px0 + 14, (int)py0 + 8, 18, tacMil);
        UiText(TextFormat("%zu tracked  -  nearest first  -  click to select", mil.size()), (int)px0 + 14, (int)py0 + 31, 11, mutedColor);
        if (mil.empty()) UiText("none in view of the loaded feeds", (int)px0 + 14, (int)py0 + 58, 12, mutedColor);
        for (int i = 0; i < rows; ++i) {
            const Contact& c = mil[(size_t)i];
            const float ry = py0 + 56.0f + i * 22.0f;
            const Rectangle rr{ px0 + 6, ry, pw - 12, 21 };
            if (ui.hover(rr)) DrawRectangleRounded(rr, 0.2f, 4, Fade(WHITE, 0.08f));
            std::string name, info;
            if (c.ship) { const Vessel& v = ships[(size_t)c.index]; name = v.name.empty() ? std::string(TextFormat("MMSI %d", v.mmsi)) : v.name; info = "SFC"; }
            else { const Aircraft& a = aircraftList[(size_t)c.index]; name = a.call.empty() ? a.hex : a.call; info = a.type.empty() ? "AIR" : a.type; }
            if (name.size() > 11) name = name.substr(0, 11);
            UiText(name.c_str(), (int)px0 + 14, (int)ry + 4, 12, tacMil);
            UiText(info.c_str(), (int)px0 + 106, (int)ry + 4, 12, textColor);
            const std::string rb = TextFormat("%03.0f  %.0f %s", c.brg, c.rangeKm / kUnitKm[ui2], kUnitName[ui2]);
            UiText(rb.c_str(), (int)(px0 + pw - 12 - UiMeasure(rb.c_str(), 12)), (int)ry + 4, 12, tacGreen);
            if (ui.clicked(rr)) {
                if (c.ship) { selectedShip = ships[(size_t)c.index].mmsi; selectedAc.clear(); }
                else { selectedAc = aircraftList[(size_t)c.index].hex; selectedShip = 0; }
            }
        }
        readoutBottomY += (int)ph + 8;
    };

    auto drawWeatherCard = [&]() {
        if (mode == Mode::Map && wxProbe) {
            const WeatherPoint w = wx.center();
            PanelData pd;
            pd.title = "Weather"; pd.tc = { 130, 200, 255, 255 };
            pd.sub = w.ok ? std::string(TextFormat("%.2f, %.2f  ·  %s", w.lat, w.lon, weatherCodeName(w.code))) : "loading...";
            if (w.ok) {
                pd.rows.push_back({ "Temperature", TextFormat("%s   (feels %s)", fmtTemp(opts, w.temp).c_str(), fmtTemp(opts, w.feels).c_str()), textColor, false });
                pd.rows.push_back({ "Wind", TextFormat("%s  from %.0f°", fmtSpeedKt(opts, w.windKt).c_str(), w.windDir), textColor, false });
                pd.rows.push_back({ "Gusts", fmtSpeedKt(opts, w.gustKt), w.gustKt > 35 ? Color{ 255, 170, 90, 255 } : textColor, false });
                pd.rows.push_back({ "Cloud cover", TextFormat("%.0f %%", w.cloud), textColor, false });
                pd.rows.push_back({ "Precipitation", TextFormat("%.1f mm", w.precip), w.precip > 0.1 ? Color{ 120, 190, 255, 255 } : textColor, false });
                pd.rows.push_back({ "Humidity", TextFormat("%.0f %%", w.humidity), textColor, false });
                pd.rows.push_back({ "Pressure", TextFormat("%.0f hPa", w.pressure), textColor, false });
            }
            const int wh = uiDrawPanel(pd, 12, readoutBottomY + 6, 270);
            readoutBottomY += wh + 8;
        }

    };

    auto drawSkyPassPlanner = [&]() {
        if (layersOpen || presetsOpen || missionsOpen || eclipsesOpen) return;  // the planner sits on the left, where these popups open, so it steps aside
        if (mode == Mode::Sky && station.set) {
            const int cfg = opts.passHours * 10 + opts.passMinEl;
            if (skyPassVer != stationVer || skyPassCfg != cfg || std::fabs(simTime - skyPassT) > 1800.0) {
                skyPasses.clear();
                for (int ei : notable) for (const Pass& ps : computePasses(entities[ei], station, simTime, earth.radiusKm, kPassHours[opts.passHours], 10, kMinElDeg[opts.passMinEl] * DEG)) skyPasses.push_back({ ei, ps });
                std::sort(skyPasses.begin(), skyPasses.end(), [](const SkyPass& a, const SkyPass& b) { return a.ps.aos < b.ps.aos; });
                skyPassVer = stationVer; skyPassT = simTime; skyPassCfg = cfg;
            }
            std::vector<const SkyPass*> list;
            for (const SkyPass& sp : skyPasses) if (!skyVisOnly || sp.ps.vis) list.push_back(&sp);
            const int shown = (int)std::min<size_t>(list.size(), 10);
            const float pw = 338.0f, pxx = 12.0f, pyy = (float)readoutBottomY + 8.0f, ph2 = 58.0f + std::max(1, shown) * 24.0f;
            uiShadowBox({ pxx, pyy, pw, ph2 }, 0.8f);
            ui.region({ pxx, pyy, pw, ph2 });
            UiText("Next passes", (int)pxx + 14, (int)pyy + 9, 15, WHITE);
            UiText(TextFormat("UTC  ·  next %s  ·  click to jump", kPassHoursName[opts.passHours]), (int)pxx + 14, (int)pyy + 29, 11, mutedColor);
            if (ui.button({ pxx + pw - 124.0f, pyy + 8.0f, 54, 22 }, "Alerts", opts.passAlerts, opts.passAlerts ? "Alerts on: you are warned before visible passes  (F8)" : "Warn me before visible passes  (F8)", { 90, 200, 120, 255 })) opts.passAlerts = !opts.passAlerts;
            if (ui.button({ pxx + pw - 66.0f, pyy + 8.0f, 54, 22 }, ".ics", false, "Save the next 7 days of passes as a calendar file")) exportPassCalendar();
            if (list.empty()) UiText(skyVisOnly ? "no visible passes in this window" : "no passes in this window", (int)pxx + 14, (int)pyy + 58, 13, mutedColor);
            const std::string today = formatTime(simTime, "%Y-%m-%d");
            for (int i = 0; i < shown; ++i) {
                const SkyPass& sp = *list[i];
                const Rectangle row{ pxx + 6, pyy + 52.0f + i * 24.0f, pw - 12, 22 };
                const bool h = ui.hover(row);
                if (h) DrawRectangleRounded(row, 0.25f, 4, Fade(WHITE, 0.08f));
                if (ui.clicked(row)) { simTime = sp.ps.aos - 30.0; selected = sp.ent; follow = true; }
                const Color c = sp.ps.vis ? positiveColor : textColor;
                UiText(formatTime(sp.ps.aos, formatTime(sp.ps.aos, "%Y-%m-%d") == today ? "%H:%M" : "%d %H:%M").c_str(), (int)row.x + 8, (int)row.y + 4, 13, c);
                UiText(entities[sp.ent].name.substr(0, 14).c_str(), (int)row.x + 76, (int)row.y + 4, 13, c);
                UiText(TextFormat("%.0f° %s", sp.ps.maxEl / DEG, compassPoint(sp.ps.peakAz)), (int)row.x + 206, (int)row.y + 4, 13, c);
                UiText(TextFormat("%.0f min%s", (sp.ps.los - sp.ps.aos) / 60.0, sp.ps.vis ? " vis" : ""), (int)row.x + 268, (int)row.y + 4, 12, sp.ps.vis ? positiveColor : mutedColor);
            }
        }

    };

    auto drawTimeDialog = [&]() {
        if (timeOpen) {
            const float dw = 430.0f, dx = (screenWidth - dw) * 0.5f, dy = toolbarHeight + 12.0f;
            uiShadowBox({ dx, dy, dw, 118.0f }, 0.95f);
            ui.region({ dx, dy, dw, 118.0f });
            UiText("Jump to date and time (UTC)", (int)dx + 16, (int)dy + 10, 16, WHITE);
            DrawRectangleRounded({ dx + 16, dy + 38, dw - 32, 30 }, 0.2f, 4, { 28, 34, 50, 255 });
            DrawRectangleRoundedLines({ dx + 16, dy + 38, dw - 32, 30 }, 0.2f, 4, Fade({ 255, 220, 90, 255 }, 0.8f));
            UiText(TextFormat("%s%s", timeText.c_str(), ((int)(GetTime() * 2) % 2) ? "_" : " "), (int)dx + 26, (int)dy + 43, 18, WHITE);
            UiText("YYYY-MM-DD HH:MM  then Enter", (int)dx + 16, (int)dy + 72, 11, mutedColor);
            float bxx = dx + 16;
            auto addTimeStepButton = [&](const char* label, double dsec) { if (ui.button({ bxx, dy + 86, 60, 24 }, label)) { simTime += dsec; timeText = fmtClock(simTime, false).substr(0, 16); } bxx += 64; };
            addTimeStepButton("-1 d", -86400); addTimeStepButton("-1 h", -3600); addTimeStepButton("+1 h", 3600); addTimeStepButton("+1 d", 86400);
            if (ui.button({ bxx, dy + 86, 60, 24 }, "Now")) { simTime = nowUnix(); timeText = fmtClock(simTime, false).substr(0, 16); }
        }

    };

    auto drawIconSheet = [&]() {
        if (!iconSheet) return;
        DrawRectangle(0, 0, (int)screenWidth, (int)screenHeight, { 20, 26, 40, 255 });
        for (int i = 0; i < (int)Icon::Count; ++i) {
            const Vector2 c{ 75.0f + (i % 9) * 135.0f, 75.0f + (i / 9) * 160.0f };
            icons.drawOutlined((Icon)i, c, 100.0f, 0.0f, { 120, 200, 255, 255 });
            icons.draw((Icon)i, { c.x - 12.0f, c.y + 62.0f }, 22.0f, 0.0f, WHITE);
            icons.draw((Icon)i, { c.x + 18.0f, c.y + 62.0f }, 14.0f, 0.0f, WHITE);
        }
    };

    auto drawBanners = [&]() {
        const double sNow = steadySeconds();
        banners.erase(std::remove_if(banners.begin(), banners.end(), [&](const Banner& b) { return b.until < sNow; }), banners.end());
        float y = toolbarHeight + 10.0f;
        for (const Banner& b : banners) {
            const float fade = (float)std::min(1.0, (b.until - sNow) / 1.5);
            const int w = std::min((int)screenWidth - 40, UiMeasure(b.text.c_str(), 15) + 44);
            const float x = (screenWidth - w) * 0.5f;
            uiShadowBox({ x, y, (float)w, 36.0f }, 0.92f * fade);
            DrawRectangle((int)x + 1, (int)y + 1, 4, 34, Fade(b.accent, fade));
            UiText(b.text.c_str(), (int)x + 18, (int)y + 10, 15, Fade(WHITE, fade));
            y += 42.0f;
        }
    };

    auto drawHoverTooltip = [&]() {
        if (!ui.overUi && !searching) {
            if (hovered >= 0 && satMode) { hoverTitle = entities[hovered].name; hoverDetail = TextFormat("%s · %.2f km/s", fmtDistKm(opts, entities[hovered].altKm).c_str(), entities[hovered].orbit.speedAt(entities[hovered].altKm + earth.radiusKm)); }
            else if (hoveredAc >= 0) { const Aircraft& a = aircraftList[hoveredAc]; hoverTitle = a.call.empty() ? a.hex : a.call; hoverDetail = std::string(aircraftTypeName(a.type)[0] ? aircraftTypeName(a.type) : a.type.c_str()) + (a.hasAlt ? "  ·  " + fmtAltFt(opts, a.altFt) : ""); }
            else if (hoveredShip >= 0) { const Vessel& v = ships[hoveredShip]; hoverTitle = v.name.empty() ? std::string(TextFormat("MMSI %d", v.mmsi)) : v.name; hoverDetail = std::string(ais::shipTypeName(v.shipType)) + "  ·  " + fmtSpeedKt(opts, v.sog); }
            else if (hovBody >= 0) { hoverTitle = candName(hovBody); hoverDetail = "click for details"; }
            else if (hovGal >= 0) { hoverTitle = gal[hovGal].name; hoverDetail = fmtParsec(Vector3Length(Vector3Subtract(gal[hovGal].pos, sunGal))); }
            if (!hoverTitle.empty()) {
                const int tw2 = std::max(UiMeasure(hoverTitle.c_str(), 14), UiMeasure(hoverDetail.c_str(), 12)) + 18;
                const float tx2 = std::min(mouse.x + 16, screenWidth - tw2 - 8.0f), ty2 = std::min(mouse.y + 18, screenHeight - 60.0f);
                uiShadowBox({ tx2, ty2, (float)tw2, 42 }, 0.9f);
                UiText(hoverTitle.c_str(), (int)tx2 + 9, (int)ty2 + 5, 14, WHITE);
                UiText(hoverDetail.c_str(), (int)tx2 + 9, (int)ty2 + 23, 12, mutedColor);
            }
        }

    };

    auto drawSearchOverlay = [&]() {
        if (searching) {
            const int w = 360, x = GetScreenWidth() / 2 - w / 2, y = 46;
            const int shown = (int)std::min<size_t>(matches.size(), 8);
            const int h = 40 + shown * 22 + (query.empty() || matches.empty() ? 0 : 8);
            DrawRectangle(x, y, w, h, Fade(BLACK, 0.8f));
            DrawRectangleLines(x, y, w, h, { 255, 220, 90, 255 });
            UiText(TextFormat("Search %s: %s%s", mode == Mode::Solar ? "planets" : mode == Mode::Galaxy ? "stars" : "satellites", query.c_str(), ((int)(GetTime() * 2) % 2) ? "_" : " "), x + 10, y + 10, 20, RAYWHITE);
            for (int i = 0; i < shown; ++i) {
                if (i == matchSel) DrawRectangle(x + 4, y + 38 + i * 22, w - 8, 22, Fade({ 255, 220, 90, 255 }, 0.25f));
                const std::string nm = candName(matches[i]);
                const bool sat = mode == Mode::Globe || mode == Mode::Map;
                UiText(TextFormat("%s%s", nm.c_str(), sat && entities[matches[i]].norad ? TextFormat("   #%d", entities[matches[i]].norad) : ""), x + 12, y + 41 + i * 22, 16, candColor(matches[i]));
            }
            if (!query.empty() && matches.empty()) UiText("no matches", x + 12, y + 41, 16, GRAY);
            else if (matches.size() > 8) UiText(TextFormat("+%zu more", matches.size() - 8), x + w - 90, y + 14, 14, GRAY);
        }
    };

    if ((scenario.empty() || scenario == "defaults") && shotPrefix.empty() && !benchMode) {  // a normal launch opens on the live map, with aircraft and ships on
        setMode(Mode::Map);
        adsb.setEnabled(true);
        if (!shipsOn) toggleShips();
    }

    // ---- post-processing: the 3D scene is drawn into a texture, glow is blurred from it, and one shader composites the result ----
    auto ensureFxTargets = [&]() {
        const int w = std::max(16, (int)screenWidth), h = std::max(16, (int)screenHeight);
        if (fxScene.id != 0 && fxScene.texture.width == w && fxScene.texture.height == h) return;
        for (RenderTexture2D* t : { &fxScene, &fxA, &fxB, &fxC, &fxD }) if (t->id != 0) UnloadRenderTexture(*t);
        fxScene = LoadRenderTexture(w, h);
        fxA = LoadRenderTexture(std::max(8, w / 2), std::max(8, h / 2)); fxB = LoadRenderTexture(std::max(8, w / 2), std::max(8, h / 2));
        fxC = LoadRenderTexture(std::max(8, w / 4), std::max(8, h / 4)); fxD = LoadRenderTexture(std::max(8, w / 4), std::max(8, h / 4));
        for (RenderTexture2D* t : { &fxScene, &fxA, &fxB, &fxC, &fxD }) { SetTextureFilter(t->texture, TEXTURE_FILTER_BILINEAR); SetTextureWrap(t->texture, TEXTURE_WRAP_CLAMP); }
    };
    // Draws `src` (stored upside down, as raylib stores render textures) into the target, optionally through a shader.
    auto fxPass = [&](RenderTexture2D& dst, const Texture2D& src, const Shader* sh) {
        BeginTextureMode(dst);
        if (sh) BeginShaderMode(*sh);
        DrawTexturePro(src, { 0, 0, (float)src.width, -(float)src.height }, { 0, 0, (float)dst.texture.width, (float)dst.texture.height }, { 0, 0 }, 0.0f, WHITE);
        if (sh) EndShaderMode();
        EndTextureMode();
    };
    auto fxBlur = [&](RenderTexture2D& a, RenderTexture2D& b) {  // a -> b horizontally, then b -> a vertically
        const float tx[2] = { 1.0f / a.texture.width, 0.0f }, ty[2] = { 0.0f, 1.0f / a.texture.height };
        SetShaderValue(blurSh, blurDirLoc, tx, SHADER_UNIFORM_VEC2); fxPass(b, a.texture, &blurSh);
        SetShaderValue(blurSh, blurDirLoc, ty, SHADER_UNIFORM_VEC2); fxPass(a, b.texture, &blurSh);
    };
    auto runFx = [&]() {
        const Texture2D* sceneTex = &fxScene.texture;
        if (opts.longExposure) {
            const int w = fxScene.texture.width, h = fxScene.texture.height;
            if (trailA.id == 0 || trailA.texture.width != w || trailA.texture.height != h) {
                if (trailA.id != 0) UnloadRenderTexture(trailA);
                if (trailB.id != 0) UnloadRenderTexture(trailB);
                trailA = LoadRenderTexture(w, h); trailB = LoadRenderTexture(w, h);
                BeginTextureMode(trailA); ClearBackground(BLACK); EndTextureMode();
                lastTrailMode = mode;
            } else if (lastTrailMode != mode) {
                BeginTextureMode(trailA); ClearBackground(BLACK); EndTextureMode();
                lastTrailMode = mode;
            }
            const float decay = 0.96f;
            SetShaderValue(trailSh, trailDecayLoc, &decay, SHADER_UNIFORM_FLOAT);
            BeginTextureMode(trailB);
            BeginShaderMode(trailSh);
            SetShaderValueTexture(trailSh, trailPrevLoc, trailA.texture);
            DrawTexturePro(fxScene.texture, { 0, 0, (float)w, -(float)h }, { 0, 0, (float)w, (float)h }, { 0, 0 }, 0.0f, WHITE);
            EndShaderMode();
            EndTextureMode();
            std::swap(trailA, trailB);
            sceneTex = &trailA.texture;
        }
        const float strength = opts.fx >= 2 ? 1.0f : 0.55f;
        const float texel[2] = { 1.0f / sceneTex->width, 1.0f / sceneTex->height };
        SetShaderValue(brightSh, brightTexelLoc, texel, SHADER_UNIFORM_VEC2);
        fxPass(fxA, *sceneTex, &brightSh);
        fxBlur(fxA, fxB); fxBlur(fxA, fxB);
        fxPass(fxC, fxA.texture, nullptr);
        fxBlur(fxC, fxD); fxBlur(fxC, fxD);
        // where the Sun is on screen, and how much of it the Earth is hiding
        float sunUv[2] = { 0.5f, 0.5f }, sunAmt = 0.0f;
        if (opts.fx > 0) {
            Vector3 sunWorld{}; bool have = false; float vis = 1.0f;
            if (mode == Mode::Globe && Vector3DotProduct(sunSceneDirection, fwd) > 0.05f) {
                sunWorld = Vector3Add(cam.position, Vector3Scale(sunSceneDirection, 100.0f)); have = true;
                const float t = -Vector3DotProduct(cam.position, sunSceneDirection);
                const float closest = t > 0.0f ? Vector3Length(Vector3Add(cam.position, Vector3Scale(sunSceneDirection, t))) : 1e9f;
                vis = Clamp((closest - earthR) / (earthR * 0.05f), 0.0f, 1.0f);  // fades out as the Earth covers the Sun
            } else if (mode == Mode::Solar) {
                sunWorld = solarRelativePosition(bodyPos[BODY_SUN]);
                have = Vector3DotProduct(Vector3Normalize(Vector3Subtract(sunWorld, cam.position)), fwd) > 0.05f; vis = 0.6f;
            }
            if (have) {
                const Vector2 p = projectToScreen(sunWorld);
                sunUv[0] = p.x / screenWidth; sunUv[1] = 1.0f - p.y / screenHeight;
                const float off = std::max(std::fabs(sunUv[0] - 0.5f), std::fabs(sunUv[1] - 0.5f));
                sunAmt = vis * strength * Clamp((0.95f - off) / 0.35f, 0.0f, 1.0f);  // fades as the Sun leaves the frame
            }
        }
        const float res[2] = { screenWidth, screenHeight }, bloomAmt = 0.40f * strength + 0.12f, vig = opts.fx >= 2 ? 0.55f : 0.35f;
        SetShaderValue(fxSh, fxResLoc, res, SHADER_UNIFORM_VEC2);
        SetShaderValue(fxSh, fxBloomAmtLoc, &bloomAmt, SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxSh, fxVignetteLoc, &vig, SHADER_UNIFORM_FLOAT);
        SetShaderValue(fxSh, fxSunPosLoc, sunUv, SHADER_UNIFORM_VEC2);
        SetShaderValue(fxSh, fxSunAmtLoc, &sunAmt, SHADER_UNIFORM_FLOAT);
        const float aa = (mode == Mode::Globe || mode == Mode::Solar) ? 1.0f : 0.0f;  // edge smoothing helps the globe and orbits, and would soften text in the sky views
        SetShaderValue(fxSh, fxAaLoc, &aa, SHADER_UNIFORM_FLOAT);
        BeginShaderMode(fxSh);
        SetShaderValueTexture(fxSh, fxBloomALoc, fxA.texture);
        SetShaderValueTexture(fxSh, fxBloomBLoc, fxC.texture);
        DrawTexturePro(*sceneTex, { 0, 0, (float)sceneTex->width, -(float)sceneTex->height }, { 0, 0, screenWidth, screenHeight }, { 0, 0 }, 0.0f, WHITE);
        EndShaderMode();
    };

    while (!WindowShouldClose()) {
        if (kfPlaying && camKeyframes.size() >= 2) {
            kfTime += frameSeconds * 0.25f; // 4 seconds per segment
            const int seg = (int)kfTime;
            if (seg >= (int)camKeyframes.size() - 1) { kfPlaying = false; }
            else {
                const float f = kfTime - (float)seg;
                const float s = f * f * (3.0f - 2.0f * f);
                const CamKeyframe& a = camKeyframes[seg], & b = camKeyframes[seg + 1];
                if (a.m != mode) setMode(a.m);
                yaw = a.yaw + (b.yaw - a.yaw) * s;
                pitch = a.pitch + (b.pitch - a.pitch) * s;
                dist = distGoal = a.dist + (b.dist - a.dist) * s;
                mapCentreU = a.u + (b.u - a.u) * s;
                mapCentreV = a.v + (b.v - a.v) * s;
                mapWidthPx = a.w + (b.w - a.w) * s;
                simTime = a.t + (b.t - a.t) * s;
            }
        }
        {
            const float wGain = (mode == Mode::Map && opts.windOn) ? 0.5f : 0.0f;
            const float rGain = (mode == Mode::Map && opts.radarOn) ? 0.6f : 0.0f;
            const float oGain = (mode == Mode::Globe) ? 0.5f : 0.0f;
            const float gGain = (mode == Mode::Globe && opts.showMagnetosphere && dist > earthR * 1.4f && dist < earthR * 3.2f) ? 0.7f : 0.0f;
            spatialAudio.update(wGain, rGain, oGain, gGain);
        }
        beginFrame();
        if (reportBenchmark()) break;
        swapInHighResolutionEarth();
        if (runScriptedTour()) break;
        if (runScenario()) break;
        if (cineOn) {
            cineTick();
            handleMouseNavigation();  // its camera easing must keep running; a click ends the tour before it can steer
        } else {
            if (handleKeyboardAndSearch()) break;
            handleMouseNavigation();
        }
        if (!paused) simTime += frameSeconds * timeScale;
        if (tourActive) {
            tourTimer += (double)frameSeconds;
            if (tourTimer >= 18.0) {
                tourTimer = 0.0;
                tourIndex = (tourIndex + 1) % kNumHighlights;
                applyHighlight(tourIndex);
            }
        }

        if (tleUpdater.takeUpdated()) reloadCatalog();
        updateAlerts();
        double stageT = GetTime();
        updateSatellitePositions(); profAdd(8, stageT); stageT = GetTime();
        updateAstronomy();
        updateCameraAndObserverFrame();
        projectSatellitesAndFindHover(); profAdd(9, stageT);
        recordHistory();
        refreshMapDataLayers();
        if (!startLink.empty() && frame == 20) { Link l; if (parseLink(startLink, l)) applyLink(l); else TraceLog(LOG_WARNING, "--link: not a spacemap:// link"); startLink.clear(); }
        if (!replayOn && (adsb.enabled() || shipsOn || !fences.zones.empty()) && steadySeconds() >= geoNext) {  // geofence rules, every 2 s
            geoNext = steadySeconds() + 2.0;
            const double sn = steadySeconds();
            static const std::vector<Aircraft> noAircraft;
            static const std::vector<Vessel> noVessels;
            std::vector<double> ages(shipsOn ? ships.size() : 0);
            for (size_t i = 0; i < ages.size(); ++i) ages[i] = sn - ships[i].stamp;
            const auto events = fences.update(adsb.enabled() ? aircraftList : noAircraft, shipsOn ? ships : noVessels, ages, sn);
            if (!events.empty()) deliverAlerts(events);
        }
        if (api.running() && steadySeconds() >= apiNext) {  // publish the API snapshot once a second
            apiNext = steadySeconds() + 1.0;
            const double sn = steadySeconds();
            std::string sel = apisnap::selectedJson(false, "", 0, 0, 0, 0, 0);
            if (selected >= 0 && selected < (int)entities.size()) {
                const Entity& e = entities[selected];
                if (e.orbit.a > 0) {
                    const Vec3d p0 = e.orbit.positionAt(simTime), p1 = e.orbit.positionAt(simTime + 1.0);
                    const double r = std::sqrt(p0.x * p0.x + p0.y * p0.y + p0.z * p0.z);
                    const double v = std::sqrt((p1.x - p0.x) * (p1.x - p0.x) + (p1.y - p0.y) * (p1.y - p0.y) + (p1.z - p0.z) * (p1.z - p0.z));
                    sel = apisnap::selectedJson(true, e.name, e.norad, e.orbit.a, e.orbit.period() / 60.0, r - earth.radiusKm, v);
                }
            }
            std::string st = "{\"app\":\"spacemap\",\"time_utc\":\"" + formatTime(simTime, "%Y-%m-%dT%H:%M:%SZ") + "\",\"mode\":" + std::to_string((int)mode) + ",\"aircraft\":" + std::to_string(aircraftList.size()) + ",\"vessels\":" + std::to_string(ships.size()) + ",\"objects\":" + std::to_string(entities.size()) + "}";
            std::string ac = apisnap::aircraftJson(adsb.enabled() ? aircraftList : std::vector<Aircraft>{}, sn), vs = apisnap::vesselsJson(shipsOn ? ships : std::vector<Vessel>{}, sn), al = apisnap::alertsJson(alertLog);
            std::lock_guard<std::mutex> lk(apiSnap->m);
            apiSnap->status = std::move(st); apiSnap->aircraft = std::move(ac); apiSnap->vessels = std::move(vs); apiSnap->selected = std::move(sel); apiSnap->alerts = std::move(al);
        }
        pickSolarAndGalaxyObjects();
        if (!cineOn) handleClicks();
        updatePassPredictions();
        BeginDrawing();
        ClearBackground(mode == Mode::Galaxy ? Color{ 1, 1, 4, 255 } : Color{ 2, 3, 8, 255 });
        tiles.beginFrame((unsigned)frame);


        const bool fxOn = opts.fx > 0 && mode != Mode::Map;  // the flat map stays crisp and untouched
        if (fxOn) { ensureFxTargets(); BeginTextureMode(fxScene); ClearBackground(mode == Mode::Galaxy ? Color{ 1, 1, 4, 255 } : Color{ 2, 3, 8, 255 }); }
        switch (mode) {
            case Mode::Globe: drawGlobeScene(); break;
            case Mode::Map: drawMapScene(); break;
            case Mode::Solar: drawSolarSystemScene(); break;
            case Mode::Sky: drawSkyScene(); break;
            case Mode::Galaxy: drawGalaxyScene(); break;
        }
        if (fxOn) { EndTextureMode(); runFx(); }
        if (mode == Mode::Globe && selected >= 0 && opts.earthCamPip && !cineOn) {
            const Entity& se = entities[selected];
            const Vector3 vel = Vector3Subtract(toRender(se.orbit.positionAt(simTime + 5.0)), toRender(se.orbit.positionAt(simTime)));
            const Vector3 fwdDir = Vector3LengthSqr(vel) > 1e-9f ? Vector3Normalize(vel) : Vector3{ 0, 0, 1 };
            const Vector3 upDir = Vector3Normalize(se.pos);
            Camera3D eCam{};
            eCam.fovy = 54.0f; eCam.projection = CAMERA_PERSPECTIVE;
            if (earthCamMode == 0) {
                eCam.position = se.pos;
                eCam.target = { 0, 0, 0 };
                eCam.up = fwdDir;
            } else {
                eCam.position = Vector3Add(Vector3Subtract(se.pos, Vector3Scale(fwdDir, 0.22f)), Vector3Scale(upDir, 0.09f));
                eCam.target = Vector3Add(se.pos, Vector3Scale(fwdDir, 0.35f));
                eCam.up = upDir;
            }
            BeginTextureMode(earthCamTex);
            ClearBackground({ 2, 3, 8, 255 });
            SetShaderValue(earthSh, earthSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(earthSh, earthViewPosLoc, &eCam.position, SHADER_UNIFORM_VEC3);
            rlSetClipPlanes(0.01, 200.0);
            BeginMode3D(eCam);
            DrawModel(earthModel, { 0, 0, 0 }, 1.0f, WHITE);
            if (earthCamMode == 1) drawSpacecraftModel(modelKindFor(se.name, se.cat, se.kind == Kind::Ship, se.oclass), spacecraftFrame(se.pos, vel), 0.025f, se.color, (float)GetTime());
            BeginBlendMode(BLEND_ADDITIVE);
            SetShaderValue(atmoSh, atmosphereSunDirLoc, &sunSceneDirection, SHADER_UNIFORM_VEC3);
            SetShaderValue(atmoSh, atmosphereViewPosLoc, &eCam.position, SHADER_UNIFORM_VEC3);
            DrawModel(atmoModel, { 0, 0, 0 }, 1.0f, WHITE);
            EndBlendMode();
            EndMode3D();
            EndTextureMode();

            const float pw = 320.0f, ph = 200.0f;
            const float px = screenWidth - pw - 16.0f, py = screenHeight - (opts.showStatus ? 24.0f : 0.0f) - ph - 16.0f;
            const Rectangle pRec{ px, py, pw, ph };
            uiShadowBox(pRec, 0.92f);
            DrawTexturePro(earthCamTex.texture, { 0, 0, (float)earthCamTex.texture.width, -(float)earthCamTex.texture.height }, pRec, { 0, 0 }, 0.0f, WHITE);
            const bool pHov = CheckCollisionPointRec(mouse, pRec);
            DrawRectangleLinesEx(pRec, 1.2f, pHov ? Color{ 130, 205, 255, 255 } : Fade(WHITE, 0.35f));
            UiText(earthCamMode == 0 ? TextFormat("%s  •  EarthCam (click to switch)", se.name.c_str()) : TextFormat("%s  •  Chase Cam (click to switch)", se.name.c_str()),
                   (int)px + 8, (int)py + 6, 11, pHov ? WHITE : Fade(WHITE, 0.85f));
            if (pHov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !ui.overUi) earthCamMode = 1 - earthCamMode;
        }
        drawSatelliteOverlay();
        drawMissionOverlay();
        drawGlobeCities();
        drawExtraOverlays();
        drawHazardOverlays();
        if (viewFade > 0.0f) {
            DrawRectangle(0, 0, (int)screenWidth, (int)screenHeight, Fade(BLACK, viewFade));
            viewFade = std::max(0.0f, viewFade - frameSeconds * 2.6f);
        }
        if (!cineOn) {
        drawToolbar();
        drawTopLeftReadout();
        drawLayersPopup();
        drawOverlaysPopup();
        drawAlertsPopup();
        drawApproachPopup();
        drawMissionsPopup();
        drawEclipsesPopup();
        drawPresetsPopup();
        drawSettingsPopup();
        drawHelpOverlay();
        drawMapOverlays();
        drawStatusBarAndHints();
        if (mode == Mode::Map || mode == Mode::Globe) {
            const float barH = 24.0f;
            const float startX = 320.0f;
            const float maxX = screenWidth - 312.0f;
            float bx0 = startX;
            float barY = toolbarHeight + (opts.tactical && mode == Mode::Map ? 56.0f : 8.0f);
            auto chip = [&](const char* lbl, bool on, const char* tip) -> bool {
                const float w = (float)UiMeasure(lbl, 12) + 16.0f;
                if (bx0 + w > maxX && bx0 > startX) { bx0 = startX; barY += barH + 5.0f; }
                const bool clicked = ui.button({ bx0, barY, w, barH }, lbl, on, tip);
                bx0 += w + 5.0f;
                return clicked;
            };
            if (mode == Mode::Map) {
                if (chip("Satellite", opts.baseMap == 0, "Blue Marble satellite imagery")) { opts.baseMap = 0; opts.save(); }
                if (chip("Dark", opts.baseMap == 1, "Dark street map")) { opts.baseMap = 1; opts.save(); }
                if (chip("Map", opts.baseMap == 2, "Standard street map")) { opts.baseMap = 2; opts.save(); }
                if (chip("MODIS", opts.baseMap == 3, "NASA MODIS daily satellite")) { opts.baseMap = 3; opts.save(); }
                bx0 += 6.0f;
                if (chip("Radar", opts.radarOn, "Live RainViewer precipitation radar  (D)")) toggleRadar();
                if (chip("Clouds", opts.cloudsOn, "Live IR satellite cloud cover  (K)")) opts.cloudsOn = !opts.cloudsOn;
                if (chip("Wind", opts.windOn, "Live surface wind field  (Z)")) opts.windOn = !opts.windOn;
                if (chip("Weather", wxProbe, "Live weather & forecast probe  (X)")) wxProbe = !wxProbe;
                if (chip("Aircraft", adsb.enabled(), "Live ADS-B aircraft  (A)")) adsb.setEnabled(!adsb.enabled());
                if (chip("Ships", shipsOn, "Live AIS vessels  (B)")) toggleShips();
            } else {
                if (chip("Clouds", opts.showClouds, "3D cloud layer")) { opts.showClouds = !opts.showClouds; opts.save(); }
                if (chip("Night Lights", opts.showNightLights, "City lights on night side")) { opts.showNightLights = !opts.showNightLights; opts.save(); }
                if (chip("Aurora", auroraOn, "NOAA aurora & space weather  (F5)")) { auroraOn = !auroraOn; hazards.setAurora(auroraOn); }
                if (chip("DSN", opts.showDsn, "NASA Deep Space Network radio beams")) { opts.showDsn = !opts.showDsn; dsnFeed.setEnabled(opts.showDsn); opts.save(); }
                if (chip("Magnetosphere", opts.showMagnetosphere, "3D Van Allen belts & solar wind")) { opts.showMagnetosphere = !opts.showMagnetosphere; opts.save(); }
            }
            if (chip("Borders", ovOn[ov::BORDERS], "Country borders")) setOverlay(ov::BORDERS, !ovOn[ov::BORDERS]);
            {
                const bool sevOn = ovOn[ov::NWS] || ovOn[ov::NHC];
                if (chip("Severe", sevOn, "NWS severe weather & tropical cyclones")) {
                    setOverlay(ov::NWS, !sevOn); setOverlay(ov::NHC, !sevOn);
                }
            }
            if (chip("Audio", opts.audioOn, "Procedural spatial audio soundscape")) {
                opts.audioOn = !opts.audioOn;
                spatialAudio.setEnabled(opts.audioOn);
                opts.save();
            }
        }
        drawInfoPanels();
        drawWeatherCard();
        drawTacticalPanel();
        drawLiveCards();
        drawSkyPassPlanner();
        drawTimeDialog();
        drawHoverTooltip();
        drawBanners();
        drawIconSheet();
        drawSearchOverlay();
        }
        drawCine();
        ui.drawTooltip();
        ui.end();
        if (!pendingShot.empty()) { saveShot(pendingShot); pendingShot.clear(); }
        if (IsKeyPressed(KEY_F12)) saveShot("spacemap.png");
        EndDrawing();
    }

    spatialAudio.shutdown();
    acHist.save(acHistFile); shipHist.save(shipHistFile);
    ais.shutdown();  // close the aisstream.io WebSocket politely
    CloseWindow();
    std::fflush(stdout);
    std::_Exit(0);
}
