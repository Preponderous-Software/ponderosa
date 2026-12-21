// ponderosa: walk or fly a streamed map of tiles built by `uv run ponderosa build`.
// `ponderosa --help` lists the options, and H in the window lists the controls.
#include <algorithm>
#include <cstring>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "big_map.h"
#include "gamepad.h"
#include "streetkit/app/gamepad_sdl.h"
#include "landmarks.h"
#include "places_walk.h"
#include "ponderosa.h"
#include "streetkit/app/script.h"
#include "settings.h"
#include "start_map.h"
#include "spot_panels.h"
#include "street_index.h"
#include "streetkit/app/load_pacer.h"
#include "streetkit/app/tile_reader.h"
#include "tile_stream.h"
#include "streaming.h"
#include "strata/strata.h"
#include "tile.h"
#include "walker.h"
#include "exe_dir.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;
double ms(Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); }

constexpr int kA = 4, kD = 7, kE = 8, kF = 9, kP = 19, kQ = 20, kSpace = 44, kLeftCtrl = 224, kRightCtrl = 228, kMinus = 45, kEquals = 46, k9 = 38, k0 = 39, kComma = 54, kPeriod = 55, kTab = 43, kPageUp = 75, kPageDown = 78, kH = 11, kI = 12, kN = 17, kR = 21, kZ = 29, kBackspace = 42, kS = 22, kW = 26, kEscape = 41, kLeftBracket = 47, kRightBracket = 48,
              kRight = 79, kLeft = 80, kDown = 81, kUp = 82;

constexpr int kG = 10, kT = 23;
constexpr int kK = 14, kSlash = 56, kB = 5, kDelete = 76, kM = 16, kEnter = 40, kKeypadEnter = 88, k1 = 30;

constexpr const char* kUsage =
    "ponderosa: walk or fly a map of tiles built by `uv run ponderosa build`\n"
    "\n"
    "  --tiles DIR        the tiles to open (default: the tiles folder beside the program)\n"
    "  --radius M         how far detailed tiles load (default 700, or your saved view)\n"
    "  --fly              start in the air, --altitude M above the ground (default 60)\n"
    "  --east M --north M start this far from the map's start point (else it continues where you left off)\n"
    "  --yaw D --pitch D  start facing this way; yaw 0 is north, 90 is east\n"
    "  --time T           time of day, 0 to 1 (default 0.45)\n"
    "  --width W --height H  window size\n"
    "  --help             this list\n"
    "\n"
    "Rendering without a window:\n"
    "  --headless         render and exit; saved settings are ignored\n"
    "  --screenshot FILE  write the frame to a PNG; --hud draws the status panel on it\n"
    "  --walk-ahead S     walk forward first, --run to run\n"
    "  --pass-east M --pass-north M  move in a straight line; fails if no tile unloaded\n"
    "  --bench N          time N frames turning once round and print frame stats (mean, p50, p95, max, draw calls, loads)\n"
    "  --bench-walk       walk ahead during --bench, streaming tiles as a walk does\n"
    "  --bench-unpaced    with --bench-walk, load a tile every frame it can (the old behaviour), to compare with the paced default\n"
    "  --sync-tiles       read tiles on the frame thread, as before (to compare with --bench-walk)\n"
    "  --upload-budget MS milliseconds of tile upload a frame may spend (default 2; 0 uploads a whole tile at once)\n"
    "  --terrain-bands N  upload a tile's ground in up to N pieces, one a step (default 6; a long view uses fewer, so that the tiles\n"
    "                     fit in the engine's 256 meshes; 1 uploads it whole)\n"
    "  --mesh-chunk T     upload big building meshes in pieces of T triangles (default 8000; 0 uploads each whole)\n"
    "  --cascades N       shadow cascades, 0 to 4 (default 4; 0 turns shadows off, for timing the rest)\n"
    "  --minimap          draw the corner minimap in a screenshot\n"
    "  --places           draw the Places panel (G) in a screenshot\n"
    "  --big-map          draw the large map (Shift+M) in a screenshot\n"
    "  --help-panel       draw the help (H) in a screenshot\n"
    "  --ui-scale S       text and panel size, 0.75 to 2 (default: follows the window; or ui_scale in the settings)\n"
    "  --guided           start the guided walk (T) before the screenshot\n"
    "  --start-screen     draw the start screen; --east/--north mark \"you were here\", --start-pick N selects a row\n"
    "\n"
    "Scripted input, for tests (docs/scripted-input.md):\n"
    "  --script FILE      play key presses and clicks from FILE into the real event loop with no window,\n"
    "                     check its expect lines, print the final state as JSON; never writes settings\n"
    "  --settings FILE    read the settings from FILE (a script starts from defaults without it)\n"
    "\n"
    "Press H in the window for the controls.\n";

struct Args {
    std::string tiles, screenshot, script, settings;  // tiles: empty means the tiles folder beside the program
    bool fly = false;
    float altitude = 60;  // metres above the ground when --fly starts
    int terrainBands = 6, meshChunk = 8000;  // how finely a tile's upload is cut into steps
    double uploadBudget = 2;  // ms of a tile's upload one frame may spend; a tile arrives over several frames
    float time = 0.45f, yaw = 40, pitch = 0, radius = 700, walkAhead = 0, east = 0, north = 0, passEast = 0, passNorth = 0;
    int width = 1280, height = 720, bench = 0, startPick = 0, cascades = 4;
    float uiScale = 0;  // --ui-scale: text and panel size, 0.75 to 2 (0: follow the window, or the saved setting)
    bool headless = false, run = false, hud = false, radiusGiven = false, startGiven = false, startScreen = false, minimap = false, bigMap = false, helpPanel = false, places = false, guided = false, benchWalk = false, syncTiles = false, benchUnpaced = false;  // startGiven: a flag chose where to start
};

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k == "--help" || k == "-h") {
            std::fputs(kUsage, stdout);
            std::exit(0);
        }
        const bool flag = k == "--fly" || k == "--headless" || k == "--run" || k == "--hud" || k == "--start-screen" || k == "--minimap" || k == "--big-map" || k == "--help-panel" || k == "--places" || k == "--guided" || k == "--bench-walk" || k == "--sync-tiles" || k == "--bench-unpaced";
        if (!flag && k.rfind("--", 0) == 0 && i + 1 >= argc) {
            std::fprintf(stderr, "ponderosa: %s needs a value (--help lists the options)\n", k.c_str());
            return false;
        }
        auto val = [&]() -> const char* { return argv[++i]; };
        // A value that is not a number is refused, not read as 0 (which would start somewhere nobody asked for).
        bool notNumber = false;
        auto number = [&](const std::string& option, const char* text) {
            char* end = nullptr;
            const double v = std::strtod(text, &end);
            if (end == text || *end != '\0') {
                std::fprintf(stderr, "ponderosa: %s takes a number, not \"%s\" (--help lists the options)\n", option.c_str(), text);
                notNumber = true;
                return 0.0;
            }
            return v;
        };
        if (k == "--tiles") a.tiles = val();
        else if (k == "--time") a.time = static_cast<float>(number(k, val()));
        else if (k == "--yaw") {
            a.yaw = static_cast<float>(number(k, val()));
            a.startGiven = true;
        }
        else if (k == "--pitch") {
            a.pitch = static_cast<float>(number(k, val()));
            a.startGiven = true;
        }
        else if (k == "--fly") {
            a.fly = true;
            a.startGiven = true;
        }
        else if (k == "--altitude") a.altitude = static_cast<float>(number(k, val()));
        else if (k == "--radius") {
            a.radius = static_cast<float>(number(k, val()));
            a.radiusGiven = true;
        }
        else if (k == "--east") {
            a.east = static_cast<float>(number(k, val()));
            a.startGiven = true;
        }
        else if (k == "--north") {
            a.north = static_cast<float>(number(k, val()));
            a.startGiven = true;
        }
        else if (k == "--pass-east") a.passEast = static_cast<float>(number(k, val()));
        else if (k == "--pass-north") a.passNorth = static_cast<float>(number(k, val()));
        else if (k == "--walk-ahead") a.walkAhead = static_cast<float>(number(k, val()));
        else if (k == "--width") a.width = static_cast<int>(number(k, val()));
        else if (k == "--height") a.height = static_cast<int>(number(k, val()));
        else if (k == "--upload-budget") a.uploadBudget = std::max(0.0, number(k, val()));
        else if (k == "--terrain-bands") a.terrainBands = std::max(1, static_cast<int>(number(k, val())));
        else if (k == "--mesh-chunk") a.meshChunk = std::max(0, static_cast<int>(number(k, val())));
        else if (k == "--cascades") a.cascades = std::clamp(static_cast<int>(number(k, val())), 0, 4);
        else if (k == "--bench-walk") a.benchWalk = true;
        else if (k == "--bench-unpaced") a.benchUnpaced = true;
        else if (k == "--sync-tiles") a.syncTiles = true;
        else if (k == "--bench") a.bench = static_cast<int>(number(k, val()));
        else if (k == "--headless") a.headless = true;
        else if (k == "--run") a.run = true;
        else if (k == "--hud") a.hud = true;
        else if (k == "--start-screen") a.startScreen = true;
        else if (k == "--minimap") a.minimap = true;
        else if (k == "--places") a.places = true;
        else if (k == "--big-map") a.bigMap = true;
        else if (k == "--help-panel") a.helpPanel = true;
        else if (k == "--ui-scale") a.uiScale = static_cast<float>(number(k, val()));
        else if (k == "--guided") a.guided = true;
        else if (k == "--start-pick") a.startPick = static_cast<int>(number(k, val()));
        else if (k == "--screenshot") a.screenshot = val();
        else if (k == "--script") a.script = val();
        else if (k == "--settings") a.settings = val();
        else {
            std::fprintf(stderr, "ponderosa: unknown option %s (--help lists the options)\n", k.c_str());
            return false;
        }
        if (notNumber) return false;
    }
    if (a.width <= 0 || a.height <= 0) {
        std::fprintf(stderr, "ponderosa: --width and --height take a whole number of pixels above 0\n");
        return false;
    }
    if (!a.script.empty() && a.headless) {
        std::fprintf(stderr, "ponderosa: --script replaces --headless\n");
        return false;
    }
    return true;
}

std::string gSettingsFile;  // --settings FILE
bool gKeepSettings = false;  // a scripted run leaves the settings as they were, so a test can start from them again

// %APPDATA%/ponderosa, or the XDG config folder. Outside the program's own folder, so a rebuild cannot lose it.
std::filesystem::path settingsPath() {
    if (!gSettingsFile.empty()) return gSettingsFile;
    if (const char* d = std::getenv("APPDATA")) return std::filesystem::path(d) / "ponderosa" / "settings.txt";
    if (const char* d = std::getenv("XDG_CONFIG_HOME")) return std::filesystem::path(d) / "ponderosa" / "settings.txt";
    if (const char* d = std::getenv("HOME")) return std::filesystem::path(d) / ".config" / "ponderosa" / "settings.txt";
    return {};
}

ponderosa::Settings loadSettings() {
    std::ifstream in(settingsPath());
    std::ostringstream text;
    text << in.rdbuf();
    return ponderosa::parseSettings(text.str());
}

void saveSettings(const ponderosa::Settings& s) {
    if (gKeepSettings) return;
    const std::filesystem::path path = settingsPath();
    if (path.empty()) return;
    std::error_code ignored;  // settings are a convenience: failing to keep them must not stop anything
    std::filesystem::create_directories(path.parent_path(), ignored);
    std::ofstream(path) << ponderosa::formatSettings(s);
}

// The landmarks file beside the tiles (see data/start-landmarks.csv), as UTM metres for the manifest's zone. Missing is fine.
std::vector<ponderosa::Landmark> loadLandmarks(const std::string& tilesDir) {
    std::ifstream in(tilesDir + "/start-landmarks.csv");
    std::ostringstream text;
    text << in.rdbuf();
    std::ifstream manifest(tilesDir + "/manifest.txt");
    std::string word;
    int epsg = 0;
    for (std::string line; std::getline(manifest, line);) {
        std::istringstream words(line);
        if (words >> word && word == "epsg") words >> epsg;
    }
    const int zone = ponderosa::utmZoneOfEpsg(epsg);
    return zone == 0 ? std::vector<ponderosa::Landmark>{} : ponderosa::landmarksFromCsv(text.str(), zone);
}

bool check(StrataStatus s, const char* what) {
    if (s == STRATA_OK) return true;
    std::fprintf(stderr, "ponderosa: %s: %s (%s)\n", what, strata_status_string(s), strata_last_error());
    return false;
}


// Says why the program cannot go on. On Windows a window that was double-clicked has no console to read, so a window
// that was asked for gets a message box too.
void fatal(const std::string& what, bool popup) {
    std::fprintf(stderr, "ponderosa: %s\n", what.c_str());
#ifdef _WIN32
    if (popup) MessageBoxA(nullptr, what.c_str(), "Ponderosa", MB_OK | MB_ICONERROR);
#else
    (void)popup;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    Args a;
    if (!parse(argc, argv, a)) return 2;
    const bool scripted = !a.script.empty();  // no window, but the interactive loop, a frame at a time
    gSettingsFile = a.settings;
    gKeepSettings = scripted;
    std::vector<ponderosa::ScriptStep> steps;
    if (scripted) {
        std::ifstream in(a.script);
        std::ostringstream text;
        text << in.rdbuf();
        std::string why;
        if (!in || !ponderosa::parseScript(text.str(), steps, &why)) {
            std::fprintf(stderr, "ponderosa: %s: %s\n", a.script.c_str(), in ? why.c_str() : "cannot read it");
            return 2;
        }
    }
    // A render has to come out the same for everyone, so only a window reads or writes saved settings.
    const ponderosa::Settings saved = a.headless || (scripted && a.settings.empty()) ? ponderosa::Settings{} : loadSettings();
    if (!a.radiusGiven && !a.headless) a.radius = saved.viewRadius;
    const bool tilesGiven = !a.tiles.empty();
    if (a.tiles.empty()) a.tiles = streetkit::findTiles(argc > 0 ? argv[0] : "");
    if (a.tiles.empty()) {
        fatal("There is no map beside the program. Unzip the whole download, or pass --tiles DIR.", !a.headless);
        return 1;
    }
    ponderosa::Manifest manifest;
    std::string err;
    if (!ponderosa::loadManifest(a.tiles, manifest, &err)) {
        fatal(tilesGiven ? "There is no map in " + a.tiles + " (from --tiles). Check the folder, or leave --tiles out to use the map beside the program."
                         : "The map could not be read (" + err + "). Unzip the download again.", !a.headless);
        return 1;
    }
    if (manifest.tiles.empty()) {
        fatal("The map has no tiles. Unzip the download again.", !a.headless);
        return 1;
    }
    if (strata_abi_version() != STRATA_ABI_VERSION || strata_abi_minor() < 11) {
        std::fprintf(stderr, "ponderosa: Strata %s is too old (needs ABI 1.11 for the status panel)\n", strata_version_string());
        return 1;
    }
    StrataEngineDesc desc{};
    desc.struct_size = sizeof desc;
    desc.abi_version = STRATA_ABI_VERSION;
    desc.surface = a.headless || scripted ? STRATA_SURFACE_HEADLESS : STRATA_SURFACE_WINDOW;
    desc.width = a.width;
    desc.height = a.height;
    desc.flags = a.headless || scripted ? 0u : static_cast<uint32_t>(STRATA_FLAG_VSYNC);
    desc.title = "ponderosa";
    StrataEngine* engine = nullptr;
    const StrataStatus created = strata_create(&desc, &engine);
    if (created != STRATA_OK) {
        // A PC with no OpenGL 4.5 (an old card or driver, a remote desktop) would otherwise close the window of a double-clicked program without a word.
        fatal(std::string("The graphics could not be started: ") + strata_status_string(created) + " (" + strata_last_error() +
              "). Ponderosa needs a graphics card with OpenGL 4.5; updating its driver often helps.", !a.headless && !scripted);
        return 1;
    }
    std::printf("Strata %s on %s\n", strata_version_string(), strata_gpu_description(engine));

    // The start every run can come back to with R, and where this one begins: the saved spot, if there is one, no
    // start option was given, and the map has a tile there.
    const double startEast = manifest.startEast + a.east, startNorth = manifest.startNorth + a.north;
    const bool continuing = !a.headless && !a.startGiven && saved.hasSpot &&
        manifest.has({static_cast<int>(std::floor((manifest.startEast + saved.spotEast) / manifest.tileSize)),
                      static_cast<int>(std::floor((manifest.startNorth + saved.spotNorth) / manifest.tileSize))});
    const double beginEast = continuing ? manifest.startEast + saved.spotEast : startEast;
    const double beginNorth = continuing ? manifest.startNorth + saved.spotNorth : startNorth;
    const float startYaw = a.yaw, startPitch = a.pitch;  // what R faces
    if (continuing) {
        a.yaw = saved.spotYaw;
        a.pitch = saved.spotPitch;
        a.fly = saved.spotFlying;
        a.altitude = saved.spotAltitude;
    }
    const ponderosa::TileKey origin{static_cast<int>(std::floor(beginEast / manifest.tileSize)),
                                static_cast<int>(std::floor(beginNorth / manifest.tileSize))};
    ponderosa::StreamConfig config;
    config.loadRadius = a.radius;
    config.unloadRadius = a.radius + 200;
    config.uploadBudgetMs = a.uploadBudget;
    config.terrainBands = a.terrainBands;
    config.meshChunkTriangles = a.meshChunk;
    // A window keeps going without a tile it cannot read: the area stays empty and this is shown on screen, for good.
    // A render has nothing to show for it, so it stops.
    std::string problem;
    std::set<std::pair<int, int>> unreadable;
    // Tiles are read on a worker thread once the walk begins. Until then (the first screen, a jump, a headless render) the
    // ground has to be there when update returns, so the read happens on the spot.
    ponderosa::TileReader reader(manifest);
    bool blockingReads = true;
    streetkit::Stream stream(engine, manifest, origin, config, [&](streetkit::TileKey k, streetkit::Tile& t, std::string* why) {
        if (unreadable.count({k.ix, k.iy})) return streetkit::TileFetch::Pending;  // not read again, every frame
        const streetkit::TileFetch got = reader.fetch(k, t, why, blockingReads);
        if (got != streetkit::TileFetch::Failed) return got;
        const std::string name = std::filesystem::path(manifest.path(k)).filename().string();
        problem = "A map tile could not be read: " + name + ".\nUnzip the download again.";
        std::fprintf(stderr, "ponderosa: A map tile could not be read: %s. Unzip the download again.\n", name.c_str());
        if (a.headless) return streetkit::TileFetch::Failed;
        unreadable.insert({k.ix, k.iy});
        return streetkit::TileFetch::Pending;
    });

    auto settle = [&](float x, float z) {  // all of it now, so the ground is there to stand on
        blockingReads = true;
        const bool done = stream.update(x, z, 1000, 0);  // no budget: every tile whole before the first frame
        blockingReads = a.syncTiles;
        return done;
    };
    const std::vector<ponderosa::Landmark> landmarks = loadLandmarks(manifest.dir);
    if (!landmarks.empty()) std::printf("%zu landmarks\n", landmarks.size());
    ponderosa::Walker walker;
    walker.x = static_cast<float>(beginEast - origin.ix * static_cast<double>(manifest.tileSize));
    walker.z = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - beginNorth);
    walker.yawDeg = ponderosa::wrapDegrees(a.yaw);
    walker.pitchDeg = a.pitch;
    ponderosa::Overview overview;
    bool ok = true;
    if (!manifest.overview.empty() && !ponderosa::loadOverview(manifest.dir + "/" + manifest.overview, overview, &err)) {
        std::fprintf(stderr, "ponderosa: the overview could not be read (%s); going on without it\n", err.c_str());
        overview = ponderosa::Overview{};  // it is only the far view and the start map
    }
    if (ok && !overview.empty()) ok = stream.showOverview(overview);
    ok = ok && settle(walker.x, walker.z);
    if (ok) {
        // A start point inside a building moves to open ground.
        for (float r = 0; r < 60 && stream.solids().inside(walker.x, walker.z); r += 1.0f) walker.x += 1.0f;
        walker.eyeY = stream.groundAt(walker.x, walker.z) + ponderosa::kEyeHeight;
    }

    StrataLighting light{};
    strata_lighting_defaults(STRATA_LIGHTING_SUN, &light);
    light.latitude_degrees = static_cast<float>(manifest.latitude);
    light.time_of_day = a.time;
    light.cascade_count = a.cascades;
    light.shadow_map_size = 2048;
    light.shadow_distance = 300.0f;
    light.split_lambda = 0.8f;
    light.fog = 1;

    int w = a.width, h = a.height;
    const float uiSetting = a.uiScale > 0 ? std::clamp(a.uiScale, ponderosa::kMinUiScale, ponderosa::kMaxUiScale) : saved.uiScale;  // 0: follow the window
    ponderosa::UiMetrics ui = ponderosa::uiMetrics(ponderosa::uiScaleFor(uiSetting, w, h));
    bool flying = a.fly, hud = a.hud || (!a.headless && saved.panel);
    float flySpeed = saved.flySpeed, walkSpeed = saved.walkSpeed, sensitivity = saved.sensitivity, fov = saved.fov, zoom = 1, fps = 60;
    bool invertLook = saved.invertLook, minimap = a.headless ? a.minimap : saved.minimap;
    bool helpOpen = !a.headless || a.helpPanel, helpAtStart = helpOpen, mouseHeld = false, hurrying = false;
    std::string note;  // a passing message: what just happened, or why it did not
    float noteLeft = 0;
    auto say = [&](const std::string& text) {
        std::puts(text.c_str());
        note = text;
        noteLeft = 3;
    };
    // One StrataText a line, because a '\n' inside one leaves no gap between lines.
    auto writeLines = [&](float x, float y, const std::string& text, const float color[4]) -> bool {
        std::vector<std::string> lines(1);
        for (char c : text) {
            if (c == '\n') lines.emplace_back();
            else lines.back() += c;
        }
        std::vector<StrataText> labels;
        for (size_t i = 0; i < lines.size(); ++i)
            labels.push_back({x, y + static_cast<float>(i) * ui.lineGap, ui.glyph, STRATA_TEXT_SHADOW, {color[0], color[1], color[2], color[3]}, lines[i].c_str()});
        return check(strata_submit_text(engine, labels.data(), static_cast<int32_t>(labels.size())), "text");
    };

    // ---- The start screen: the whole city as a map, with the landmarks pinned on it. ----
    struct StartRow {
        std::string label;
        double east, north;
        int number;  // the key that picks it, or 0
        bool here;   // Continue: the player is already standing there
        int bookmark = 0;  // the number of a bookmark row, or 0
        float yaw = 0;     // the way a bookmark faces, or the way a street runs
        bool none = false; // a note in the street search where a street would be: it goes nowhere
        bool inert() const { return here || none; }
    };
    std::vector<StartRow> rows;
    bool hereKnown = a.headless ? a.startScreen && (a.east != 0 || a.north != 0) : saved.hasSpot;
    double hereEast = a.headless ? startEast : manifest.startEast + saved.spotEast;
    double hereNorth = a.headless ? startNorth : manifest.startNorth + saved.spotNorth;
    auto hasTileAt = [&](double e, double n) {
        return manifest.has({static_cast<int>(std::floor(e / manifest.tileSize)), static_cast<int>(std::floor(n / manifest.tileSize))});
    };
    if (continuing || (a.headless && hereKnown)) rows.push_back({"Continue where you left off", hereEast, hereNorth, 0, true});
    rows.push_back({"Old Town (the usual start)", manifest.startEast, manifest.startNorth, 0, false});
    size_t firstLandmark = rows.size();
    for (const auto& m : landmarks) {
        if (!overview.covers(m.east, m.north) || !hasTileAt(m.east, m.north)) continue;
        const int number = static_cast<int>(rows.size() - firstLandmark) + 1;
        rows.push_back({m.name, m.east, m.north, number <= 9 ? number : 0, false});
    }
    size_t landmarkEnd = rows.size();
    std::vector<ponderosa::MapPlace> mapPlaces;  // the landmarks of the start screen, for the large map in play
    for (size_t i = firstLandmark; i < landmarkEnd; ++i) mapPlaces.push_back({rows[i].label, rows[i].east, rows[i].north});
    // The Places panel (G) and the guided walk (T): the landmarks the tiles cover, numbered as on the start screen.
    std::vector<ponderosa::Landmark> places;
    for (const auto& m : landmarks)
        if (overview.covers(m.east, m.north) && hasTileAt(m.east, m.north)) places.push_back(m);
    ponderosa::GuidedWalk walk;
    bool placesOpen = a.places && !places.empty(), placesMouseWas = false;
    size_t placeSel = 0;  // the highlighted row of the Places panel
    // Street search (/) and the bookmark list (K) in play: the streets that have a tile, and the player's bookmarks.
    std::vector<ponderosa::StreetSpot> playStreets;
    ponderosa::SpotPanels spotPanels;
    bool spotMouseWas = false;
    std::vector<ponderosa::Bookmark> bookmarks = a.headless ? std::vector<ponderosa::Bookmark>{} : saved.bookmarks;
    // The bookmarks come after the landmarks, and are cut again whenever one is saved or deleted.
    auto bookmarkRows = [&]() {
        rows.resize(landmarkEnd);
        for (const auto& b : bookmarks) {
            const double east = manifest.startEast + static_cast<double>(b.east), north = manifest.startNorth + static_cast<double>(b.north);
            // Named for the street it is on, when the tiles carry names, so the list says where each one is.
            const int street = manifest.streets.streetAt(east, north, 60);
            const std::string onStreet = street >= 0 ? " near " + manifest.streets.names[static_cast<size_t>(street)] : "";
            rows.push_back({"Bookmark " + std::to_string(b.number) + onStreet, east, north, 0, false, b.number, b.yaw});
        }
    };
    bookmarkRows();
    bool startScreen = (a.headless ? a.startScreen : !a.startGiven) && !overview.empty() && ok;
    int picked = std::clamp(a.startPick, 0, static_cast<int>(rows.size()) - 1);
    // Street search: / on the start screen. While it is open the list holds the streets that match what was typed, and
    // the rows the start screen began with wait in `plainRows`.
    const std::vector<ponderosa::StreetSpot> streetSpots = ponderosa::streetSpots(manifest.streets);
    for (const auto& st : streetSpots)
        if (hasTileAt(st.east, st.north)) playStreets.push_back(st);
    bool searching = false;
    std::string query;
    std::vector<StartRow> plainRows;
    int plainPicked = 0;
    auto searchRows = [&]() {
        rows.clear();
        for (size_t i : ponderosa::matchStreets(streetSpots, query, 400)) {
            if (rows.size() < 60 && hasTileAt(streetSpots[i].east, streetSpots[i].north)) rows.push_back({streetSpots[i].name, streetSpots[i].east, streetSpots[i].north, 0, false, 0, streetSpots[i].yawDeg});
        }
        if (rows.empty()) {
            StartRow note{query.empty() ? "Type part of a street name" : "No street matches", 0, 0, 0, false};
            note.none = true;
            rows.push_back(note);
        }
        picked = 0;
    };
    float mouseX = -1, mouseY = -1;
    ponderosa::StartLayout startPlan;
    std::vector<StrataRect> mapRects;
    std::pair<int, int> mapFor{-1, -1};
    auto linear = [](uint8_t c) { return static_cast<float>(c) / 255.0f; };  // rectangles are shown as given, not re-encoded
    // The map cells depend on the window, so they are cut again only when it changes size.
    auto planStart = [&]() {
        startPlan = ponderosa::startLayout(w, h, ponderosa::overviewBox(overview));
        if (mapFor != std::make_pair(w, h)) {
            mapFor = {w, h};
            mapRects.clear();
            for (const auto& c : ponderosa::mapCells(overview, startPlan.map, 4))
                mapRects.push_back({c.x, c.y, c.w, c.h, {linear(c.r), linear(c.g), linear(c.b), 1}});
        }
    };
    auto rowTop = [&](int row, int first) { return startPlan.listY + static_cast<float>(row - first) * startPlan.gap; };
    auto firstShown = [&]() {
        const int fit = startPlan.listRows(), count = static_cast<int>(rows.size());
        return std::clamp(picked - fit / 2, 0, std::max(0, count - fit));  // keeps the chosen row in view
    };
    // Stands the player on the ground at a spot, facing a way. False when no tile is there.
    auto placeWalker = [&](double east, double north, float yaw, float pitch) -> bool {
        if (!hasTileAt(east, north)) return false;
        walker.x = static_cast<float>(east - origin.ix * static_cast<double>(manifest.tileSize));
        walker.z = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - north);
        settle(walker.x, walker.z);
        for (float r = 0; r < 60 && stream.solids().inside(walker.x, walker.z); r += 1.0f) walker.x += 1.0f;
        walker.yawDeg = ponderosa::wrapDegrees(yaw);
        walker.pitchDeg = pitch;
        walker.eyeY = stream.groundAt(walker.x, walker.z) + ponderosa::kEyeHeight;
        walker.hop = walker.hopSpeed = 0;
        flying = false;
        return true;
    };
    auto startAt = [&](double east, double north, const std::string& what, float yaw) {
        if (!placeWalker(east, north, yaw, startPitch)) {
            say("There is no map there");
            return;
        }
        startScreen = false;
        say(what);
    };
    auto startRow = [&](int row) {
        const StartRow& r = rows[static_cast<size_t>(row)];
        if (r.none) {
            say("Type part of a street name");
        } else if (r.here) {
            startScreen = false;
            say("Continuing where you left off");
        } else {
            startAt(r.east, r.north, "Starting at " + r.label, r.bookmark || searching ? r.yaw : startYaw);  // a street: facing along it
        }
    };
    auto fitText = [&](const std::string& text, int chars) {
        return static_cast<int>(text.size()) <= chars ? text : text.substr(0, static_cast<size_t>(std::max(0, chars - 3))) + "...";
    };
    auto startOverlay = [&]() -> bool {
        planStart();
        const ponderosa::StartLayout& L = startPlan;
        const float white[4] = {1, 1, 1, 1}, yellow[4] = {1, 0.9f, 0.5f, 1};
        std::vector<StrataRect> shapes;
        shapes.push_back({0, 0, static_cast<float>(w), static_cast<float>(h), {0.01f, 0.012f, 0.02f, 1}});
        if (!check(strata_submit_rects(engine, shapes.data(), 1), "start background") ||
            !check(strata_submit_rects(engine, mapRects.data(), static_cast<int32_t>(mapRects.size())), "start map"))
            return false;
        shapes.clear();
        auto box = [&](float cx, float cy, float half, const float c[4]) { shapes.push_back({cx - half, cy - half, 2 * half, 2 * half, {c[0], c[1], c[2], c[3]}}); };
        const float pin[4] = {0.9f, 0.55f, 0.1f, 1}, ring[4] = {0.02f, 0.02f, 0.02f, 1}, hot[4] = {1, 0.95f, 0.4f, 1}, red[4] = {1, 0.1f, 0.1f, 1}, cyan[4] = {0.3f, 0.85f, 1, 1};
        const auto& map = L.map;
        // Landmarks first, so the marker for where the player was lies over them.
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].inert()) continue;
            const bool chosen = static_cast<int>(i) == picked;
            const float px = map.toX(rows[i].east), py = map.toY(rows[i].north), half = chosen ? 6.0f : (!searching && i < firstLandmark ? 5.0f : 4.0f);
            box(px, py, half + 2, ring);
            box(px, py, half, chosen ? hot : searching ? pin : i < firstLandmark ? white : rows[i].bookmark ? cyan : pin);
        }
        if (hereKnown) {
            const float px = map.toX(hereEast), py = map.toY(hereNorth);
            shapes.push_back({px - 10, py - 2, 20, 4, {red[0], red[1], red[2], 1}});
            shapes.push_back({px - 2, py - 10, 4, 20, {red[0], red[1], red[2], 1}});
        }
        const bool overMap = map.contains(mouseX, mouseY);
        if (overMap) {
            shapes.push_back({mouseX - 8, mouseY - 1, 16, 2, {1, 1, 1, 0.9f}});
            shapes.push_back({mouseX - 1, mouseY - 8, 2, 16, {1, 1, 1, 0.9f}});
        }
        // The list: a panel, and the chosen row lit.
        shapes.push_back({L.listX, L.listY - 2, L.listW, L.listH + 4, {0.05f, 0.06f, 0.09f, 1}});
        const int first = firstShown(), shown = std::min(static_cast<int>(rows.size()) - first, L.listRows());
        shapes.push_back({L.listX, rowTop(picked, first) - 2, L.listW, L.gap, {0.2f, 0.25f, 0.4f, 1}});
        const std::string chosenName = rows[static_cast<size_t>(picked)].label;
        const float labelW = static_cast<float>(chosenName.size() + 2) * 8;
        const float lx = std::clamp(map.toX(rows[static_cast<size_t>(picked)].east) + 12, map.x, std::max(map.x, map.x + map.w - labelW));
        const float ly = std::clamp(map.toY(rows[static_cast<size_t>(picked)].north) - 4, map.y, map.y + map.h - 12);
        if (!rows[static_cast<size_t>(picked)].inert()) shapes.push_back({lx - 4, ly - 2, labelW + 8, 12, {0, 0, 0, 0.8f}});
        if (hereKnown) shapes.push_back({map.toX(hereEast) + 12, map.toY(hereNorth) - 12, 13 * 8 + 8, 12, {0, 0, 0, 0.8f}});
        if (!check(strata_submit_rects(engine, shapes.data(), static_cast<int32_t>(shapes.size())), "start shapes")) return false;
        if (!writeLines(10, L.titleY, searching ? "Streets: " + query + "_" : "Ponderosa: where to?", white)) return false;
        std::vector<StrataText> labels;
        std::vector<std::string> keep;  // the labels point into these
        keep.reserve(static_cast<size_t>(shown) * 2 + 4);
        for (int i = first; i < first + shown; ++i) {
            const StartRow& r = rows[static_cast<size_t>(i)];
            std::string head = r.here ? "Enter " : r.number ? std::to_string(r.number) + "     " : "      ";
            if (!searching && !r.here && static_cast<size_t>(i) == firstLandmark - 1) head = "S     ";
            keep.push_back(fitText(head + r.label, L.listChars()));
            labels.push_back({L.listX + 8, rowTop(i, first), L.glyph, STRATA_TEXT_SHADOW, {i == picked ? 1.0f : 0.85f, i == picked ? 1.0f : 0.88f, i == picked ? 0.7f : 0.9f, 1}, keep.back().c_str()});
        }
        keep.push_back(chosenName);
        if (!rows[static_cast<size_t>(picked)].inert()) labels.push_back({lx, ly, 8, STRATA_TEXT_SHADOW, {1, 1, 1, 1}, keep.back().c_str()});
        keep.push_back("you were here");
        if (hereKnown) labels.push_back({map.toX(hereEast) + 16, map.toY(hereNorth) - 10, 8, STRATA_TEXT_SHADOW, {1, 0.6f, 0.6f, 1}, keep.back().c_str()});
        // The longest hint that fits at the smallest text size.
        const char* more = streetSpots.empty() ? "" : "/ streets   ";
        std::string hint = overMap ? (searching ? "Click to start here   Esc back" : std::string("Click to start here   Enter go   ") + more + "Esc quit")
            : searching ? "Type a street name   Enter go   Up/Down choose   Esc back"
            : rows[static_cast<size_t>(picked)].bookmark ? "Enter go   Up/Down choose   Delete removes this bookmark   Esc quit"
            : std::string("Enter go   Up/Down choose   S Old Town   1-9 pick   ") + more + "click the map   Esc quit";
        if (static_cast<float>(hint.size()) * 8 > static_cast<float>(w) - 20) hint = overMap ? (searching ? "Click to start here" : "Click to start here   Esc quit") : "Enter go   S Old Town   click the map   Esc quit";
        if (static_cast<float>(hint.size()) * 8 > static_cast<float>(w) - 20) hint = overMap ? "Click to start here" : "Enter go   click map   Esc quit";
        const float fg = std::min(L.footerGlyph, std::max(8.0f, std::floor((static_cast<float>(w) - 20) / static_cast<float>(hint.size()) / 4) * 4));
        keep.push_back(hint);
        labels.push_back({10, L.footerY, fg, STRATA_TEXT_SHADOW, {yellow[0], yellow[1], yellow[2], 1}, keep.back().c_str()});
        if (noteLeft > 0) {
            keep.push_back(note);
            labels.push_back({10, L.footerY - 16, 8, STRATA_TEXT_SHADOW, {1, 0.9f, 0.5f, 1}, keep.back().c_str()});
        }
        return check(strata_submit_text(engine, labels.data(), static_cast<int32_t>(labels.size())), "start text");
    };

    // ---- The corner minimap: the land around the player, the landmarks near, and an arrow for the way they face. ----
    std::vector<StrataRect> miniRects;
    ponderosa::MapView miniFor;
    float miniSize = 0;
    auto drawMinimap = [&]() -> bool {
        if (!minimap || overview.empty()) return true;
        const float size = ponderosa::minimapSize(w, h, ui.scale), margin = 10 * ui.scale;
        const double east = origin.ix * static_cast<double>(manifest.tileSize) + walker.x;
        const double north = (origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z;
        const ponderosa::MapView view = ponderosa::minimapView(static_cast<float>(w) - size - margin, static_cast<float>(h) - size - margin, size, east, north, 3);
        if (size != miniSize || view.west != miniFor.west || view.north != miniFor.north || view.x != miniFor.x || view.y != miniFor.y) {
            miniSize = size;
            miniFor = view;
            miniRects.clear();
            for (const auto& c : ponderosa::mapCells(overview, view, 3, 24))
                miniRects.push_back({c.x, c.y, c.w, c.h, {static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f, 1}});
        }
        std::vector<StrataRect> shapes;
        shapes.push_back({view.x - 2, view.y - 2, size + 4, size + 4, {0, 0, 0, 0.85f}});
        if (!check(strata_submit_rects(engine, shapes.data(), 1), "minimap frame") ||
            !check(strata_submit_rects(engine, miniRects.data(), static_cast<int32_t>(miniRects.size())), "minimap"))
            return false;
        shapes.clear();
        for (const auto& m : landmarks) {
            const float px = view.toX(m.east), py = view.toY(m.north);
            if (px < view.x + 3 || py < view.y + 3 || px > view.x + size - 3 || py > view.y + size - 3) continue;
            shapes.push_back({px - 3, py - 3, 6, 6, {0.02f, 0.02f, 0.02f, 1}});
            shapes.push_back({px - 2, py - 2, 4, 4, {0.9f, 0.55f, 0.1f, 1}});
        }
        for (const auto& c : ponderosa::headingArrow(view.toX(east), view.toY(north), walker.yawDeg))
            shapes.push_back({c.x, c.y, c.w, c.h, {static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f, 1}});
        if (!check(strata_submit_rects(engine, shapes.data(), static_cast<int32_t>(shapes.size())), "minimap marks")) return false;
        const StrataText north8{view.x + size / 2 - 4 * ui.scale, view.y + 3 * ui.scale, ui.small * 2 / 3, STRATA_TEXT_SHADOW, {1, 1, 1, 1}, "N"};
        return check(strata_submit_text(engine, &north8, 1), "minimap north");
    };
    // ---- The large map (Shift+M, or a click on the minimap): the start screen's map, with the player on it. ----
    bool bigMap = a.bigMap && a.headless && !overview.empty(), mapMouseWas = false, mapPressed = false, mapDragging = false;
    float mapPressX = 0, mapPressY = 0;
    ponderosa::BigMapCamera mapCam;
    const ponderosa::WorldBox bigBox = ponderosa::overviewBox(overview);
    if (bigMap) mapCam = {1, bigBox.west + bigBox.spanEast / 2, bigBox.north - bigBox.spanNorth / 2};  // a --big-map render: the whole city
    size_t longestPlace = 0;
    for (const auto& p : mapPlaces) longestPlace = std::max(longestPlace, p.name.size());
    std::vector<StrataRect> bigRects;
    std::vector<double> bigFor;  // what bigRects were built for: window, zoom and centre
    auto bigLayout = [&]() { return ponderosa::bigMapLayout(w, h, longestPlace, ui.scale); };
    auto bigView = [&]() {
        ponderosa::clampCamera(mapCam, bigLayout(), bigBox);
        return ponderosa::cameraView(mapCam, bigLayout(), bigBox);
    };
    auto drawBigMap = [&]() -> bool {
        const ponderosa::BigMapLayout lay = bigLayout();
        const ponderosa::MapView view = bigView();
        const std::vector<double> key = {static_cast<double>(w), static_cast<double>(h), mapCam.zoom, mapCam.east, mapCam.north};
        if (bigFor != key) {
            bigFor = key;
            bigRects.clear();
            for (const auto& c : ponderosa::mapCells(overview, view, 4)) bigRects.push_back({c.x, c.y, c.w, c.h, {linear(c.r), linear(c.g), linear(c.b), 1}});
        }
        const StrataRect background{0, 0, static_cast<float>(w), static_cast<float>(h), {0.01f, 0.012f, 0.02f, 1}};
        if (!check(strata_submit_rects(engine, &background, 1), "big map background") ||
            !check(strata_submit_rects(engine, bigRects.data(), static_cast<int32_t>(bigRects.size())), "big map"))
            return false;
        const double east = origin.ix * static_cast<double>(manifest.tileSize) + walker.x;
        const double north = (origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z;
        // The landmark under the mouse: its pin, or its row in the list beside the map.
        const int legendHover = ponderosa::legendRowAt(lay, mapPlaces.size(), mouseX, mouseY);
        const int hover = legendHover >= 0 ? legendHover : ponderosa::placeAt(view, mapPlaces, mouseX, mouseY);
        std::vector<StrataRect> shapes;
        std::vector<ponderosa::LabelPin> labelPins;
        std::vector<size_t> labelled;  // which landmark each of labelPins is
        for (size_t i = 0; i < mapPlaces.size(); ++i) {
            const float px = view.toX(mapPlaces[i].east), py = view.toY(mapPlaces[i].north);
            if (!view.contains(px, py)) continue;  // zoomed past it
            const bool lit = static_cast<int>(i) == hover;
            const float half = lit ? 6.0f : 5.0f;
            if (lit) shapes.push_back({px - half - 4, py - half - 4, 2 * half + 8, 2 * half + 8, {1, 1, 1, 1}});
            shapes.push_back({px - half - 2, py - half - 2, 2 * half + 4, 2 * half + 4, {0.02f, 0.02f, 0.02f, 1}});
            shapes.push_back({px - half, py - half, 2 * half, 2 * half, {lit ? 1.0f : 0.9f, lit ? 0.95f : 0.55f, lit ? 0.4f : 0.1f, 1}});
            const float digits = static_cast<float>(std::to_string(i + 1).size());
            labelPins.push_back({px, py, digits * ui.small + 2, ui.small});
            labelled.push_back(i);
        }
        // Numbers that crowd each other are moved apart and joined to their pins by a line.
        const std::vector<ponderosa::LabelSpot> spots = ponderosa::layoutLabels(labelPins, lay.x, lay.y, lay.w, lay.h, std::round(8 * ui.scale));
        for (size_t k = 0; k < spots.size(); ++k) {
            if (!spots[k].leader) continue;
            const float tx = std::clamp(labelPins[k].x, spots[k].x, spots[k].x + labelPins[k].w), ty = std::clamp(labelPins[k].y, spots[k].y, spots[k].y + labelPins[k].h);
            const float dx = tx - labelPins[k].x, dy = ty - labelPins[k].y, len = std::max(1.0f, std::hypot(dx, dy));
            for (float t = 6; t < len; t += 2) shapes.push_back({labelPins[k].x + dx / len * t - 1, labelPins[k].y + dy / len * t - 1, 2, 2, {1, 0.85f, 0.35f, 1}});
        }
        for (const auto& c : ponderosa::headingArrow(view.toX(east), view.toY(north), walker.yawDeg))
            shapes.push_back({c.x, c.y, c.w, c.h, {linear(c.r), linear(c.g), linear(c.b), 1}});
        // The list of names beside the map, the hovered one lit.
        if (lay.legend) {
            shapes.push_back({lay.legendX, lay.legendY, lay.legendW, lay.legendH, {0, 0, 0, 0.7f}});
            if (hover >= 0 && hover < lay.legendRows())
                shapes.push_back({lay.legendX + 2, lay.legendY + 6 + static_cast<float>(hover) * lay.legendGap, lay.legendW - 4, lay.legendGap, {1, 0.8f, 0.2f, 0.4f}});
        }
        if (!check(strata_submit_rects(engine, shapes.data(), static_cast<int32_t>(shapes.size())), "big map marks")) return false;
        const float white[4] = {1, 1, 1, 1}, gold[4] = {1, 0.85f, 0.35f, 1}, yellow[4] = {1, 0.9f, 0.5f, 1};
        const std::string title = lay.w < 520 ? "Click a spot to go there" : "Click a place or a spot on the map to go there";
        const std::string shownTitle = ponderosa::fitText(title, ui.cols(static_cast<float>(w)));
        if (!writeLines(std::max(8.0f, (static_cast<float>(w) - static_cast<float>(shownTitle.size()) * ui.glyph) / 2), std::round(10 * ui.scale), shownTitle, white)) return false;
        std::vector<std::string> numbers, rowsText;
        for (size_t i = 0; i < mapPlaces.size(); ++i) numbers.push_back(std::to_string(i + 1));
        std::vector<StrataText> labels;
        for (size_t k = 0; k < spots.size(); ++k)
            labels.push_back({spots[k].x, spots[k].y, ui.small, STRATA_TEXT_SHADOW, {gold[0], gold[1], gold[2], 1}, numbers[labelled[k]].c_str()});
        if (!labels.empty() && !check(strata_submit_text(engine, labels.data(), static_cast<int32_t>(labels.size())), "big map numbers")) return false;
        if (lay.legend) {
            std::vector<StrataText> rowsOut;
            rowsText.reserve(mapPlaces.size());
            for (size_t i = 0; i < mapPlaces.size() && static_cast<int>(i) < lay.legendRows(); ++i) {
                std::string name = mapPlaces[i].name;
                const size_t room = static_cast<size_t>(std::max(4, lay.legendChars() - 4));
                if (name.size() > room) name = name.substr(0, room - 2) + "..";
                char line[160];
                std::snprintf(line, sizeof line, "%2zu  %s", i + 1, name.c_str());
                rowsText.push_back(line);
                const bool lit = static_cast<int>(i) == hover;
                const float g = lit ? 1.0f : 0.85f, b = lit ? 1.0f : 0.35f;
                rowsOut.push_back({lay.legendX + 8, lay.legendY + 8 + static_cast<float>(i) * lay.legendGap, lay.legendGlyph, STRATA_TEXT_SHADOW, {1, g, b, 1},
                                   rowsText.back().c_str()});
            }
            if (!rowsOut.empty() && !check(strata_submit_text(engine, rowsOut.data(), static_cast<int32_t>(rowsOut.size())), "big map list")) return false;
        }
        // The hovered name, large and on a dark strip, so it reads over any ground.
        if (hover >= 0) {
            const std::string name = ponderosa::fitText(std::to_string(hover + 1) + "  " + mapPlaces[static_cast<size_t>(hover)].name, ui.cols(lay.w));
            const float tw = ui.boxWidth(name.size()), th = ui.glyph + 12 * ui.scale;
            // At a fixed spot along the top of the map, so it never hides the crowded pins it names.
            const float tx = lay.x + 4, ty = lay.y + 4;
            const StrataRect strip{tx, ty, tw, th, {0, 0, 0, 0.88f}};
            if (!check(strata_submit_rects(engine, &strip, 1), "big map name strip") || !writeLines(tx + ui.pad, ty + 6 * ui.scale, name, gold)) return false;
        }
        const std::string hint0 = w < 760 ? "Wheel zooms. Drag moves. Esc closes"
            : w < 1150 ? "Mouse wheel or + - zooms. Drag or arrow keys move. 0 resets. Esc or M closes"
                       : "Mouse wheel or + - zooms. Drag or arrow keys move. 0 resets. 1-9 go to a landmark. Esc or M closes";
        const std::string hint = ponderosa::fitText(hint0, ui.cols(static_cast<float>(w)) * ui.glyph / ui.small);
        const StrataText hintText{std::max(4.0f, (static_cast<float>(w) - static_cast<float>(hint.size()) * ui.small) / 2), static_cast<float>(h) - std::round(24 * ui.scale), ui.small, STRATA_TEXT_SHADOW, {0.8f, 0.85f, 0.9f, 1}, hint.c_str()};
        if (!check(strata_submit_text(engine, &hintText, 1), "big map hint")) return false;
        if (noteLeft > 0) {
            const std::string shown = ponderosa::wrapText(note, ui.cols(static_cast<float>(w)));
            if (!writeLines((static_cast<float>(w) - static_cast<float>(ponderosa::longestLine(shown)) * ui.glyph) / 2, static_cast<float>(h) - std::round(56 * ui.scale) - static_cast<float>(ponderosa::lineCount(shown) - 1) * ui.lineGap, shown, yellow)) return false;
        }
        return true;
    };
    // The Places panel: the landmarks in a list, the highlighted one's kind beneath.
    auto drawPlacesPanel = [&]() -> bool {
        const ponderosa::PlacesPanel panel = ponderosa::placesPanel(static_cast<float>(w), static_cast<float>(h), places.size(), ui.scale);
        const float white[4] = {1, 1, 1, 1}, gold[4] = {1, 0.85f, 0.35f, 1};
        std::vector<StrataRect> rects = {{0, 0, static_cast<float>(w), static_cast<float>(h), {0, 0, 0, 0.6f}},
                                         {panel.x, panel.y, panel.w, panel.h, {0, 0, 0, 0.75f}}};
        if (placeSel < places.size()) rects.push_back({panel.x + 4, panel.rowsTop + static_cast<float>(placeSel) * panel.rowHeight - 2, panel.w - 8, panel.rowHeight, {1, 0.85f, 0.35f, 0.3f}});
        if (!check(strata_submit_rects(engine, rects.data(), static_cast<int32_t>(rects.size())), "places panel")) return false;
        std::vector<StrataText> texts;
        const std::string title = "Go to: a number key (0 is 10), a click or Enter. Esc closes";
        const std::string heading = title.size() <= panel.columns ? title : "Go to: a click or Enter. Esc closes";
        texts.push_back({panel.x + 8, panel.y + 8, panel.glyph, STRATA_TEXT_SHADOW, {gold[0], gold[1], gold[2], 1}, heading.c_str()});
        // The row under the title says how to see them all, which the panel would otherwise keep quiet about.
        const std::string tour = walk.active() ? "T skips to the next stop of the guided walk" : "T starts a guided walk through them all";
        if (tour.size() <= panel.columns) texts.push_back({panel.x + 8, panel.y + 8 + panel.rowHeight, panel.glyph, STRATA_TEXT_SHADOW, {white[0], white[1], white[2], 0.7f}, tour.c_str()});
        std::vector<std::string> rows;
        for (size_t i = 0; i < places.size(); ++i) rows.push_back(ponderosa::placeRow(i, places[i].name));
        for (size_t i = 0; i < rows.size(); ++i)
            texts.push_back({panel.x + 8, panel.rowsTop + static_cast<float>(i) * panel.rowHeight, panel.glyph, STRATA_TEXT_SHADOW,
                             {white[0], white[1], white[2], i == placeSel ? 1.0f : 0.85f}, rows[i].c_str()});
        const std::string kind = placeSel < places.size() ? places[placeSel].kind : "";
        if (!kind.empty()) texts.push_back({panel.x + 8, panel.kindTop, panel.glyph, STRATA_TEXT_SHADOW, {gold[0], gold[1], gold[2], 1}, kind.c_str()});
        return check(strata_submit_text(engine, texts.data(), static_cast<int32_t>(texts.size())), "places text");
    };
    // The street search and the bookmark list share the Places panel's frame: a title, a hint, then the rows.
    auto drawSpotPanel = [&]() -> bool {
        const std::vector<ponderosa::SpotRow> rows = spotPanels.rows();
        const ponderosa::PlacesPanel panel = ponderosa::placesPanel(static_cast<float>(w), static_cast<float>(h), rows.size(), ui.scale);
        const float white[4] = {1, 1, 1, 1}, gold[4] = {1, 0.85f, 0.35f, 1};
        std::vector<StrataRect> rects = {{0, 0, static_cast<float>(w), static_cast<float>(h), {0, 0, 0, 0.6f}},
                                         {panel.x, panel.y, panel.w, panel.h - panel.rowHeight, {0, 0, 0, 0.75f}}};
        if (spotPanels.selected() < rows.size()) rects.push_back({panel.x + 4, panel.rowsTop + static_cast<float>(spotPanels.selected()) * panel.rowHeight - 2, panel.w - 8, panel.rowHeight, {1, 0.85f, 0.35f, 0.3f}});
        if (!check(strata_submit_rects(engine, rects.data(), static_cast<int32_t>(rects.size())), "spot panel")) return false;
        std::vector<std::string> lines = {spotPanels.title(), spotPanels.hint()};
        for (const auto& r : rows) lines.push_back(r.text.size() > panel.columns ? r.text.substr(0, panel.columns) : r.text);
        std::vector<StrataText> texts;
        texts.push_back({panel.x + 8, panel.y + 8, panel.glyph, STRATA_TEXT_SHADOW, {gold[0], gold[1], gold[2], 1}, lines[0].c_str()});
        texts.push_back({panel.x + 8, panel.y + 8 + panel.rowHeight, panel.glyph, STRATA_TEXT_SHADOW, {white[0], white[1], white[2], 0.7f}, lines[1].c_str()});
        for (size_t i = 0; i < rows.size(); ++i)
            texts.push_back({panel.x + 8, panel.rowsTop + static_cast<float>(i) * panel.rowHeight, panel.glyph, STRATA_TEXT_SHADOW,
                             {white[0], white[1], white[2], i == spotPanels.selected() ? 1.0f : 0.85f}, lines[i + 2].c_str()});
        return check(strata_submit_text(engine, texts.data(), static_cast<int32_t>(texts.size())), "spot panel text");
    };
    // The HUD: the status panel, the guided walk's panel, the help, the minimap and the messages. ponderosa::hudLayout puts
    // them where they do not run into each other at any window size.
    auto overlay = [&]() -> bool {
        if (bigMap) return drawBigMap();
        const float white[4] = {1, 1, 1, 1}, yellow[4] = {1, 0.9f, 0.5f, 1}, orange[4] = {1, 0.55f, 0.3f, 1};
        std::string status, walkLine, walkProgress;
        float walkTurn = 0;
        if (hud) {
            // Shift's speed while it is held and the player is moving, the cruising speed otherwise.
            const float cruise = flying ? flySpeed : walkSpeed;
            const float shown = hurrying ? cruise * (flying ? streetkit::kFlyFastSpeed / streetkit::kFlySpeed : streetkit::kRunSpeed / streetkit::kWalkSpeed) : cruise;
            // A tile that cannot be read is not coming: it is counted apart, not as "loading" for ever.
            int unreadableNear = 0;
            for (const auto& k : unreadable) {
                const float cx = static_cast<float>((k.first + 0.5) * manifest.tileSize - origin.ix * static_cast<double>(manifest.tileSize)) - walker.x;
                const float cz = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - (k.second + 0.5) * manifest.tileSize) - walker.z;
                if (std::hypot(cx, cz) <= stream.viewRadius() + static_cast<float>(manifest.tileSize)) ++unreadableNear;
            }
            const ponderosa::HudState state{flying, shown, stream.viewRadius(),
                                            walker.eyeY + walker.hop - stream.groundAt(walker.x, walker.z), walker.yawDeg, fps, stream.tileCount(), std::max(0, stream.waiting() - unreadableNear), light.time_of_day, unreadableNear};
            status = ponderosa::hudText(state);
        }
        const bool spotOpen = spotPanels.open() != ponderosa::SpotKind::None;
        const bool listOpen = placesOpen || spotOpen;  // a full-screen list: the HUD is not drawn under it
        const bool walking = walk.active() && !listOpen;
        if (walking) {
            const ponderosa::Landmark& target = places[walk.next()];
            const double east = origin.ix * static_cast<double>(manifest.tileSize) + walker.x;
            const double north = (origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z;
            walkTurn = ponderosa::turnToFace(walker.yawDeg, east, north, target.east, target.north);
            walkLine = ponderosa::nextText(target.name, ponderosa::placeDistance(target, east, north), walkTurn);
            walkProgress = "Stop " + std::to_string(walk.position() + 1) + " of " + std::to_string(walk.count()) + ": T skips, Shift+T stops";
        }
        const std::string freed = helpOpen ? "Click to look around. Esc closes the help." : "Click to look around. Esc again quits.";
        const char* helpPage = ponderosa::kHelpText;
        ponderosa::HudWants want;
        want.status = hud && !listOpen;
        want.help = helpOpen && !listOpen;
        want.minimap = minimap && !overview.empty() && !listOpen;
        want.walk = walking;
        want.statusRows = ponderosa::lineCount(status);
        want.statusCols = std::max<size_t>(24, ponderosa::longestLine(status));  // "tiles   123 +45 loading" fits
        want.helpCols = ponderosa::longestLine(helpPage);
        want.helpRows = ponderosa::lineCount(helpPage);
        want.walkChars = std::max(walkLine.size(), walkProgress.size());
        want.hintChars = !a.headless && !mouseHeld && !listOpen ? freed.size() : 0;
        if (noteLeft > 0) want.note = note;
        want.problem = problem;
        const ponderosa::HudLayout lay = ponderosa::hudLayout(w, h, ui.scale, want);
        if (!lay.note.empty() && !writeLines(lay.note.x, lay.note.y, lay.noteShown, yellow)) return false;
        if (!lay.problem.empty()) {  // stays up: the tile is not coming back
            const StrataRect strip{lay.problem.x - ui.pad, lay.problem.y - 6 * ui.scale, lay.problem.w + 2 * ui.pad, lay.problem.h + 10 * ui.scale, {0, 0, 0, 0.75f}};
            if (!check(strata_submit_rects(engine, &strip, 1), "problem strip") || !writeLines(lay.problem.x, lay.problem.y, lay.problemShown, orange)) return false;
        }
        if (!lay.hint.empty() && !writeLines(lay.hint.x, lay.hint.y, ponderosa::wrapText(freed, lay.hintCols), yellow)) return false;
        if (placesOpen) return drawPlacesPanel();
        if (spotOpen) return drawSpotPanel();
        if (!lay.help.empty()) {
            const StrataRect panel{lay.help.x, lay.help.y, lay.help.w, lay.help.h, {0, 0, 0, 0.72f}};
            const ponderosa::UiMetrics& hm = lay.helpMetrics;
            std::vector<std::string> lines(1);
            for (const char* c = helpPage; *c; ++c) {
                if (*c == '\n') lines.emplace_back();
                else lines.back().push_back(*c);
            }
            std::vector<StrataText> labels;
            for (size_t i = 0; i < lines.size(); ++i)
                labels.push_back({panel.x + hm.pad, panel.y + 6 * hm.scale + static_cast<float>(i) * hm.lineGap, hm.glyph, STRATA_TEXT_SHADOW, {1, 1, 1, 1}, lines[i].c_str()});
            if (!check(strata_submit_rects(engine, &panel, 1), "help panel") || !check(strata_submit_text(engine, labels.data(), static_cast<int32_t>(labels.size())), "help text")) return false;
        }
        if (!lay.minimap.empty() && !drawMinimap()) return false;
        if (!lay.walk.empty()) {
            const StrataRect panel{lay.walk.x, lay.walk.y, lay.walk.w, lay.walk.h, {0, 0, 0, 0.5f}};
            if (!check(strata_submit_rects(engine, &panel, 1), "walk panel") ||
                !writeLines(lay.walk.x + ui.pad, lay.walk.y + 6 * ui.scale, ponderosa::fitText(walkLine, lay.walkCols) + "\n" + ponderosa::fitText(walkProgress, lay.walkCols), white))
                return false;
        }
        if (lay.status.empty()) return true;
        const StrataRect panel{lay.status.x, lay.status.y, lay.status.w, lay.status.h, {0, 0, 0, 0.5f}};
        return check(strata_submit_rects(engine, &panel, 1), "status panel") && writeLines(panel.x + ui.pad, panel.y + 6 * ui.scale, status, white);
    };
    auto draw = [&]() -> bool {
        float ahead[3];
        walker.forward(ahead);
        const float eye[3] = {walker.x, walker.eyeY + walker.hop, walker.z};
        const float look[3] = {eye[0] + ahead[0], eye[1] + ahead[1], eye[2] + ahead[2]};
        const float up[3] = {0, 1, 0};
        StrataCamera c{};
        float nearPlane, farPlane;
        const float aboveGround = walker.eyeY - stream.groundAt(walker.x, walker.z);
        ponderosa::clipPlanes(aboveGround, nearPlane, farPlane);
        light.shadow_distance = std::max(300.0f, aboveGround * 3.0f);
        strata_camera_look_at(eye, look, up, fov * zoom, static_cast<float>(w) / static_cast<float>(std::max(1, h)), nearPlane, farPlane, &c);
        StrataFrameDesc fd{};
        fd.clear_flags = STRATA_CLEAR_COLOR | STRATA_CLEAR_DEPTH | STRATA_CLEAR_SKY;
        // Every tree in every loaded tile is tens of thousands of instances, each drawn again into every shadow cascade; far
        // ones are a few pixels. Those near are all drawn, and further out one in three, picked by where they stand.
        const auto& trees = stream.treesNear(walker.x, walker.z, ponderosa::treeReach(aboveGround));
        return check(strata_set_camera(engine, &c), "camera") && check(strata_set_lighting(engine, &light), "lighting") &&
               check(strata_begin_frame(engine, &fd), "begin_frame") &&
               check(strata_submit_primitives(engine, trees.data(), static_cast<int32_t>(trees.size())), "trees") &&
               (startScreen ? startOverlay() : overlay()) &&
               check(strata_end_frame(engine), "end_frame");
    };
    auto walkableHere = [&](float x, float z) { return stream.walkable(x, z); };
    auto flyableHere = [&](float x, float z) { return stream.flyable(x, z); };
    auto groundHere = [&](float x, float z) { return stream.groundAt(x, z); };
    if (flying) walker.eyeY = stream.groundAt(walker.x, walker.z) + a.altitude;
    auto toggleFlight = [&] {
        if (flying && !stream.walkable(walker.x, walker.z)) {
            // Over a tile that has not loaded yet, there may well be streets in a moment.
            say(stream.overTile(walker.x, walker.z) ? "The streets here are still loading. Try F again in a moment" : "No streets here to land on");
            return;
        }
        flying = !flying;
        walker.hop = walker.hopSpeed = 0;
        if (flying) walker.eyeY += ponderosa::kFlyClearance;  // lift off at once
        else walker.clearOfBuildings(stream.solids(), walkableHere);
        say(flying ? "Flying: E climbs, Q descends, F lands" : "Landed");
    };
    auto stepWalker = [&](float ahead, float right, bool run, float dt, float up = 0) {
        if (flying) {
            walker.fly(flyableHere, groundHere, ahead, right, up, run, dt, flySpeed);
            return;
        }
        walker.step(stream.solids(), [&](float x, float z) { return stream.walkable(x, z); }, ahead, right, run, dt, walkSpeed);
        const float target = stream.groundAt(walker.x, walker.z) + ponderosa::kEyeHeight;
        walker.eyeY += (target - walker.eyeY) * std::min(1.0f, dt * 10.0f);
        walker.stepHop(dt);
    };

    if (a.guided) walk.start(places, origin.ix * static_cast<double>(manifest.tileSize) + walker.x, (origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z);
    if (a.headless) {
        const float dt = 1.0f / 60.0f;
        for (int i = 0, steps = static_cast<int>(a.walkAhead * 60.0f); ok && i < steps; ++i) {
            stepWalker(1, 0, a.run, dt);
            ok = stream.update(walker.x, walker.z, 1, 0);  // untimed: whole tiles, as a screenshot expects
        }
        const float passLength = std::hypot(a.passEast, a.passNorth);
        if (ok && passLength > 0) {
            const int steps = static_cast<int>(passLength * 2);  // half a metre at a time, a tile at most per step
            const float x0 = walker.x, z0 = walker.z;
            for (int i = 1; ok && i <= steps; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(steps);
                walker.x = x0 + a.passEast * u;
                walker.z = z0 - a.passNorth * u;
                ok = stream.update(walker.x, walker.z, 1, 0);
            }
            walker.eyeY = stream.groundAt(walker.x, walker.z) + ponderosa::kEyeHeight;
            if (stream.unloads() == 0 || stream.peakMeshes() > STRATA_MAX_MESHES) {
                std::fprintf(stderr, "ponderosa: the pass did not stream (%d unloads, peak %d meshes)\n", stream.unloads(), stream.peakMeshes());
                ok = false;
            }
        }
        if (ok && a.bench > 0) {
            // Each frame does what the window's loop does: move, stream one tile at most, build the frame.
            blockingReads = a.syncTiles || !a.benchWalk;
            std::vector<double> frame, update, cpu;
            ponderosa::LoadPacer benchPacer;  // the walk bench spaces its loads as the window does, at a nominal 60 fps
            double benchLoaded = stream.readMs() + stream.uploadMs();
            double draws = 0, instances = 0, shadow = 0, opaque = 0;
            const auto t0 = Clock::now();
            for (int i = 0; ok && i < a.bench; ++i) {
                const auto f0 = Clock::now();
                walker.look(360.0f / static_cast<float>(a.bench), 0);
                if (a.benchWalk) stepWalker(1, 0, a.run, 0.2f);  // a long stride a frame, so a short run crosses several tiles
                benchPacer.tick(1.0f / 60.0f);
                const int loadsThen = stream.loads();
                const bool missingNow = stream.overTile(walker.x, walker.z) && !stream.walkable(walker.x, walker.z);
                ok = stream.update(walker.x, walker.z, a.syncTiles || !a.benchWalk || a.benchUnpaced || benchPacer.due(missingNow) ? 1 : 0);
                if (stream.loads() != loadsThen) {
                    const double total = stream.readMs() + stream.uploadMs();
                    benchPacer.loaded(total - benchLoaded);
                    benchLoaded = total;
                }
                update.push_back(ms(f0));
                ok = ok && draw();
                StrataFrameStats fs{};
                strata_get_frame_stats(engine, &fs);
                draws += fs.draw_calls;
                instances += fs.instances;
                shadow += fs.cpu_ms_shadow;
                opaque += fs.cpu_ms_opaque;
                cpu.push_back(fs.cpu_ms_frame);
                frame.push_back(ms(f0));
            }
            auto pct = [](std::vector<double> v, double q) {
                if (v.empty()) return 0.0;
                std::sort(v.begin(), v.end());
                return v[std::min(v.size() - 1, static_cast<size_t>(q * static_cast<double>(v.size())))];
            };
            auto mean = [](const std::vector<double>& v) { return v.empty() ? 0.0 : std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size()); };
            const double n = a.bench;
            std::printf("bench: %.1f ms a frame over %d frames, a full turn%s\n", ms(t0) / n, a.bench, a.benchWalk ? " walking ahead" : "");
            std::printf("bench: frame ms mean %.2f p50 %.2f p95 %.2f max %.2f; stream+move mean %.2f max %.2f; Strata end_frame cpu mean %.2f p95 %.2f "
                        "(shadow %.2f, opaque %.2f); %.0f draw calls and %.0f instances a frame; %d loads, %d unloads, worst load %.1f ms in a frame (longest step %.1f ms)\n",
                        mean(frame), pct(frame, 0.5), pct(frame, 0.95), pct(frame, 1.0), mean(update), pct(update, 1.0), mean(cpu), pct(cpu, 0.95),
                        shadow / n, opaque / n, draws / n, instances / n, stream.loads(), stream.unloads(), stream.worstLoadMs(), stream.worstStepMs());
        }
        if (ok && !a.screenshot.empty()) ok = draw() && check(strata_save_screenshot_png(engine, a.screenshot.c_str()), "screenshot");
        StrataFrameStats st{};
        strata_get_frame_stats(engine, &st);
        std::printf("at %.1f, %.1f (tile %d %d); %d tiles held, %d meshes, peak %d of %d; %d loads, %d unloads, read %.1f ms, upload "
                    "%.1f ms each, worst %.1f ms; %d draw calls; ground in %d pieces\n",
                    static_cast<double>(walker.x), static_cast<double>(walker.z), stream.keyAt(walker.x, walker.z).ix,
                    stream.keyAt(walker.x, walker.z).iy, stream.tileCount(), stream.meshes(), stream.peakMeshes(),
                    STRATA_MAX_MESHES, stream.loads(), stream.unloads(), stream.readMs() / std::max(1, stream.loads()),
                    stream.uploadMs() / std::max(1, stream.loads()), stream.worstLoadMs(), st.draw_calls, stream.bandsInView());
        strata_destroy(engine);
        return ok ? 0 : 1;
    }

    if (!ok) {
        fatal("The map could not be shown. Unzip the download again, or update your graphics driver.", true);
        strata_destroy(engine);
        return 1;
    }
    blockingReads = a.syncTiles;
    std::puts("H shows the controls");
    bool running = ok, failed = false;
    // R goes to the start point, which is not where a continued run began.
    const float startX = static_cast<float>(startEast - origin.ix * static_cast<double>(manifest.tileSize));
    const float startZ = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - startNorth);
    auto changeSpeed = [&](int notches) {
        const float before = flying ? flySpeed : walkSpeed;
        if (flying) flySpeed = ponderosa::stepSpeed(flySpeed, notches, ponderosa::kMinFlySpeed, ponderosa::kMaxFlySpeed);
        else walkSpeed = ponderosa::stepSpeed(walkSpeed, notches, ponderosa::kMinWalkSpeed, ponderosa::kMaxWalkSpeed);
        const float now = flying ? flySpeed : walkSpeed;
        if (now == before) say(notches > 0 ? "That is the top speed" : "That is the lowest speed");
        else {
            char text[40];
            std::snprintf(text, sizeof text, "%s %.*f m/s", flying ? "Flying speed" : "Walking speed", now < 10 ? 1 : 0, static_cast<double>(now));
            say(text);
        }
    };
    auto changeView = [&](int steps) {
        const float before = stream.viewRadius(), radius = ponderosa::stepViewRadius(before, steps);
        stream.setLoadRadius(radius);
        if (radius == before) say(steps > 0 ? "That is the longest view" : "That is the shortest view");
        else say("View " + std::to_string(static_cast<int>(radius)) + " m");
    };
    // A scripted run has no window to capture the mouse, so it only keeps the flag the loop reads.
    auto holdMouse = [&](bool hold) { mouseHeld = (scripted || check(strata_set_relative_mouse_mode(engine, hold ? 1 : 0), "mouse look")) && hold; };
    auto playerEast = [&]() { return origin.ix * static_cast<double>(manifest.tileSize) + walker.x; };
    auto playerNorth = [&]() { return (origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z; };
    auto openPlaces = [&] {
        placesMouseWas = mouseHeld;
        holdMouse(false);
        placesOpen = true;
        helpOpen = helpAtStart = false;
    };
    // N in play: the start screen again, on the same city. Its first row, Continue, keeps the player where they stand.
    auto openStartScreen = [&] {
        hereKnown = true;
        hereEast = playerEast();
        hereNorth = playerNorth();
        if (rows.empty() || !rows[0].here) {
            rows.insert(rows.begin(), StartRow{"Continue where you left off", hereEast, hereNorth, 0, true});
            ++firstLandmark;
            ++landmarkEnd;
        } else {
            rows[0].east = hereEast;
            rows[0].north = hereNorth;
        }
        searching = false;
        query.clear();
        picked = 0;
        helpOpen = helpAtStart = false;
        holdMouse(false);
        startScreen = true;
        say("Start screen: Enter continues here, Esc quits");
    };
    auto closePlaces = [&] {
        placesOpen = false;
        if (placesMouseWas) holdMouse(true);
    };
    // Goes to a landmark: on foot, to the ground beside it; flying, to the same height above the ground there.
    auto goToPlace = [&](size_t i) -> bool {
        const ponderosa::Landmark& p = places[i];
        if (!hasTileAt(p.east, p.north)) {
            say("There is no map there");
            return false;
        }
        const float height = flying ? walker.eyeY - stream.groundAt(walker.x, walker.z) : ponderosa::kEyeHeight;
        walker.x = static_cast<float>(p.east - origin.ix * static_cast<double>(manifest.tileSize));
        walker.z = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - p.north);
        settle(walker.x, walker.z);
        if (!flying) for (float r = 0; r < 60 && stream.solids().inside(walker.x, walker.z); r += 1.0f) walker.x += 1.0f;
        walker.eyeY = stream.groundAt(walker.x, walker.z) + height;
        walker.hop = walker.hopSpeed = 0;
        say("At " + p.name);
        return true;
    };
    // The street search and the bookmark list: open like Places (the mouse is let go), close and give it back.
    auto openSpotPanel = [&](ponderosa::SpotKind kind) {
        if (kind == ponderosa::SpotKind::Streets) {
            if (playStreets.empty()) {
                say("These tiles carry no street names to search");
                return;
            }
            spotPanels.openStreets(&playStreets);
        } else {
            spotPanels.openBookmarks(&bookmarks, [&](const ponderosa::Bookmark& b) {
                const int street = manifest.streets.streetAt(manifest.startEast + static_cast<double>(b.east), manifest.startNorth + static_cast<double>(b.north), 60);
                return "Bookmark " + std::to_string(b.number) + (street >= 0 ? " near " + manifest.streets.names[static_cast<size_t>(street)] : "");
            });
        }
        spotMouseWas = mouseHeld;
        holdMouse(false);
        helpOpen = helpAtStart = false;
    };
    auto closeSpotPanel = [&] {
        spotPanels.close();
        if (spotMouseWas) holdMouse(true);
    };
    // Goes to a spot facing a way: on foot to the ground beside it, flying at the same height above the ground there.
    auto goToSpot = [&](double east, double north, float yaw) -> bool {
        if (!hasTileAt(east, north)) {
            say("There is no map there");
            return false;
        }
        const float height = flying ? walker.eyeY - stream.groundAt(walker.x, walker.z) : ponderosa::kEyeHeight;
        walker.x = static_cast<float>(east - origin.ix * static_cast<double>(manifest.tileSize));
        walker.z = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - north);
        settle(walker.x, walker.z);
        if (!flying) for (float r = 0; r < 60 && stream.solids().inside(walker.x, walker.z); r += 1.0f) walker.x += 1.0f;
        walker.yawDeg = ponderosa::wrapDegrees(yaw);
        walker.eyeY = stream.groundAt(walker.x, walker.z) + height;
        walker.hop = walker.hopSpeed = 0;
        return true;
    };
    auto startOrSkipWalk = [&] {
        if (places.empty()) {
            say("There are no landmarks to walk to");
        } else if (!walk.active()) {
            walk.start(places, playerEast(), playerNorth());
            say("Guided walk: " + std::to_string(places.size()) + " landmarks, nearest first. T skips one, Shift+T stops");
        } else if (walk.skip()) {
            say("Skipped to " + places[walk.next()].name);
        } else {
            say("That was the last landmark: the guided walk is over");
        }
    };
    holdMouse(!startScreen);
    // The large map needs the cursor, so it takes the mouse and gives it back; nothing moves while it is open.
    auto openBigMap = [&] {
        if (overview.empty()) {
            say("There is no map to open");
            return;
        }
        mapMouseWas = mouseHeld;
        holdMouse(false);
        mapCam = {1, bigBox.west + bigBox.spanEast / 2, bigBox.north - bigBox.spanNorth / 2};  // the whole city
        mapPressed = mapDragging = false;
        bigMap = true;
        helpOpen = helpAtStart = false;
    };
    auto closeBigMap = [&] {
        bigMap = false;
        if (mapMouseWas) holdMouse(true);
    };
    // Everything kept between runs, as it stands: the view, where the player is, and the bookmarks.
    auto currentSettings = [&]() {
        ponderosa::Settings now{{flySpeed, walkSpeed, stream.viewRadius(), sensitivity, fov, hud, invertLook}, minimap};
        now.hasSpot = true;
        now.spotEast = static_cast<float>(origin.ix * static_cast<double>(manifest.tileSize) + walker.x - manifest.startEast);
        now.spotNorth = static_cast<float>((origin.iy + 1) * static_cast<double>(manifest.tileSize) - walker.z - manifest.startNorth);
        now.spotYaw = walker.yawDeg;
        now.spotPitch = walker.pitchDeg;
        now.spotFlying = flying;
        now.spotAltitude = std::max(1.0f, walker.eyeY - stream.groundAt(walker.x, walker.z));
        now.bookmarks = bookmarks;
        now.uiScale = saved.uiScale;
        return now;
    };
    // Carries out what a key or click in either panel meant.
    auto spotAction = [&](const ponderosa::SpotAction& act) {
        using K = ponderosa::SpotAction;
        switch (act.kind) {
        case K::Close: closeSpotPanel(); break;
        case K::GoStreet: {
            const ponderosa::StreetSpot& st = playStreets[act.index];
            if (goToSpot(st.east, st.north, st.yawDeg)) {
                closeSpotPanel();
                say("At " + st.name);
            }
            break;
        }
        case K::GoBookmark: {
            const ponderosa::Bookmark& b = bookmarks[act.index];
            if (goToSpot(manifest.startEast + static_cast<double>(b.east), manifest.startNorth + static_cast<double>(b.north), b.yaw)) {
                closeSpotPanel();
                say("At Bookmark " + std::to_string(b.number));
            }
            break;
        }
        case K::Save: {
            const int number = ponderosa::freeBookmarkNumber(bookmarks);
            const ponderosa::Settings now = currentSettings();
            bookmarks.push_back({number, now.spotEast, now.spotNorth, now.spotYaw});
            std::sort(bookmarks.begin(), bookmarks.end(), [](const ponderosa::Bookmark& x, const ponderosa::Bookmark& y) { return x.number < y.number; });
            bookmarkRows();
            spotPanels.saved();
            saveSettings(currentSettings());
            say("Saved as Bookmark " + std::to_string(number));
            break;
        }
        case K::Deleted:
            bookmarkRows();
            saveSettings(currentSettings());
            say("Deleted " + act.name + ": U puts it back");
            break;
        case K::Undone:
            bookmarkRows();
            saveSettings(currentSettings());
            say("Put back " + act.name);
            break;
        case K::Full: say("Bookmarks are full: delete one to make room"); break;
        case K::None: break;
        }
    };
    ponderosa::Settings beforeReset;
    ponderosa::UndoWindow undoSettings, undoStart;  // a second Backspace undoes the first, and a second R the first
    struct Spot { float x, z, yaw, pitch, eyeY; bool flying; } beforeStart{};
    bool held[256] = {};
    // A game controller: the real one (not in a script), or what a script's `pad` steps set. See gamepad.h.
    std::unique_ptr<ponderosa::SdlPad> padDevice;
    if (!scripted && !a.headless) padDevice = std::make_unique<ponderosa::SdlPad>();
    ponderosa::PadState scriptPad;
    uint32_t scriptTapped = 0;
    std::string scriptPadNote, scriptPadName;
    ponderosa::PadEdges padEdges;
    bool padJumpHeldOver = false;  // A that picked a row must not also jump when the game starts under it
    int shots = 0;
    auto last = Clock::now();
    ponderosa::LoadPacer pacer;
    double loadedMs = 0;  // what the stream has spent loading so far
    // SDL reports the mouse in window points and the screen is drawn in pixels: they differ on a scaled display.
    float mouseScale = 1;
    if (!a.headless) {
        int dw = 0, dh = 0;
        strata_get_drawable_size(engine, &dw, &dh);
        mouseScale = ponderosa::mouseScaleFor(dw, a.width);
        if (dw > 0 && dh > 0) {
            w = dw;
            h = dh;
        }
    }
    long frame = 0;  // a scripted run counts frames, 60 a second, in place of the clock
    int failures = 0;
    size_t nextStep = 0;
    using Fields = std::vector<std::pair<std::string, std::string>>;
    // Everything a script can check, and what --script prints. Strings that are numbers or true/false print bare.
    auto stateFields = [&]() -> Fields {
        const double east = playerEast(), north = playerNorth();
        char buf[32];
        auto f = [&](double v) { std::snprintf(buf, sizeof buf, "%.2f", v); return std::string(buf); };
        auto yes = [](bool b) { return std::string(b ? "true" : "false"); };
        int nearest = 0;
        double nearestM = 0;
        for (size_t i = 0; i < places.size(); ++i) {
            const double d = ponderosa::placeDistance(places[i], east, north);
            if (i == 0 || d < nearestM) nearestM = d, nearest = static_cast<int>(i) + 1;
        }
        const int street = manifest.streets.streetAt(east, north, 60);
        std::string rowList;
        for (const StartRow& r : rows) rowList += (rowList.empty() ? "" : " | ") + r.label;
        auto panelRowText = [&]() {
            std::string joined;
            for (const auto& r : spotPanels.rows()) joined += (joined.empty() ? "" : " | ") + r.text;
            return joined;
        };
        const char* panel = bigMap ? "bigmap" : spotPanels.open() == ponderosa::SpotKind::Streets ? "streets" : spotPanels.open() == ponderosa::SpotKind::Bookmarks ? "bookmarks" : placesOpen ? "places" : helpOpen ? "help" : "none";
        std::string settingsText = ponderosa::formatSettings(currentSettings());
        std::replace(settingsText.begin(), settingsText.end(), '\n', ' ');
        return {{"frame", std::to_string(frame)},
                {"screen", startScreen ? "start" : "play"}, {"searching", yes(searching)}, {"query", query},
                {"rows", rowList}, {"row_count", std::to_string(rows.size())}, {"picked", std::to_string(picked)},
                {"picked_label", rows.empty() ? "" : rows[static_cast<size_t>(picked)].label},
                {"east", f(east - manifest.startEast)}, {"north", f(north - manifest.startNorth)},
                {"yaw", f(walker.yawDeg)}, {"pitch", f(walker.pitchDeg)},
                {"height", f(std::max(0.0f, walker.eyeY - stream.groundAt(walker.x, walker.z)))},
                {"from_start_m", f(std::hypot(east - startEast, north - startNorth))},
                {"mode", flying ? "fly" : "walk"}, {"time", f(light.time_of_day)}, {"panel", panel},
                {"minimap", yes(minimap)}, {"hud", yes(hud)}, {"mouse_held", yes(mouseHeld)},
                {"walk_active", yes(walk.active())}, {"walk_next", std::to_string(walk.active() ? static_cast<int>(walk.next()) : -1)},
                {"walk_stop", std::to_string(walk.active() ? static_cast<int>(walk.position()) : -1)}, {"walk_count", std::to_string(walk.count())}, {"place_sel", std::to_string(placeSel)}, {"panel_query", spotPanels.query()}, {"panel_row", std::to_string(spotPanels.selected())}, {"panel_undo", yes(spotPanels.canUndo())}, {"panel_rows", panelRowText()},
                {"place_count", std::to_string(places.size())}, {"nearest_place", std::to_string(nearest)}, {"nearest_place_m", f(nearestM)},
                {"street", street >= 0 ? manifest.streets.names[static_cast<size_t>(street)] : ""},
                {"status", note}, {"status_visible", yes(noteLeft > 0)},
                {"settings_undo", yes(undoSettings.open())}, {"start_undo", yes(undoStart.open())},
                {"bookmarks", std::to_string(bookmarks.size())}, {"settings", settingsText},
                {"walk_speed", f(walkSpeed)}, {"fly_speed", f(flySpeed)}, {"view_radius", f(stream.viewRadius())},
                {"fov", f(fov)}, {"sensitivity", f(sensitivity)}, {"invert_look", yes(invertLook)},
                {"pad", scriptPadName}};
    };
    auto dumpJson = [&]() {
        std::string out = "{";
        for (const auto& [k, v] : stateFields()) {
            double n;
            std::string value = v;
            if (!(ponderosa::asNumber(v, n) || v == "true" || v == "false")) {
                value = "\"";
                for (char c : v) {
                    if (c == '"' || c == '\\') value += '\\', value += c;
                    else if (c == '\n') value += "\\n";
                    else value += c;
                }
                value += '"';
            }
            out += (out.size() > 1 ? ",\"" : "\"") + k + "\":" + value;
        }
        std::puts((out + "}").c_str());
    };
    auto make = [](int32_t type, int32_t scancode = 0, int32_t button = 0) {
        StrataEvent ev{};
        ev.type = type, ev.scancode = scancode, ev.button = button;
        return ev;
    };
    auto push = [&](const StrataEvent& ev) { check(strata_push_event(engine, &ev), "scripted input"); };
    auto pushKey = [&](const std::string& names, bool down, bool up) {  // "shift+m": every key down, then up in reverse
        std::vector<int> codes;
        for (size_t from = 0, plus = 0; plus != std::string::npos; from = plus + 1) {
            plus = names.find('+', from);
            codes.push_back(ponderosa::scancodeForName(names.substr(from, plus == std::string::npos ? plus : plus - from)));
        }
        for (size_t i = 0; down && i < codes.size(); ++i) push(make(STRATA_EVENT_KEY_DOWN, codes[i]));
        for (size_t i = codes.size(); up && i-- > 0;) push(make(STRATA_EVENT_KEY_UP, codes[i]));
    };
    auto runStep = [&](const ponderosa::ScriptStep& st) {
        const std::string& v = st.verb;
        if (v == "key" || v == "down" || v == "up") {
            pushKey(st.args[0], v != "up", v != "down");
        } else if (v == "type") {
            std::string text;
            for (const std::string& word : st.args) text += (text.empty() ? "" : " ") + word;
            for (size_t i = 0; i < text.size(); ++i) {  // one character a event, as a keyboard types
                StrataEvent ev = make(STRATA_EVENT_TEXT_INPUT);
                ev.text[0] = text[i];
                push(ev);
            }
        } else if (v == "click" || v == "move") {
            float x = 0, y = 0;
            int button = 1;
            // `map` is the map that is up: the start screen's, or the large map's.
            const ponderosa::MapView view = startScreen ? startPlan.map : bigView();
            if (v == "click" && st.args[0] == "place") {
                const size_t i = static_cast<size_t>(std::atoi(st.args[1].c_str()));
                if (i < 1 || i > mapPlaces.size()) std::fprintf(stderr, "script line %d: no place %zu\n", st.line, i), ++failures;
                else x = bigView().toX(mapPlaces[i - 1].east), y = bigView().toY(mapPlaces[i - 1].north);
            } else if (v == "click" && st.args[0] == "row") {
                const int row = std::atoi(st.args[1].c_str());
                if (!startScreen || row < firstShown() || row >= firstShown() + startPlan.listRows() || row >= static_cast<int>(rows.size()))
                    std::fprintf(stderr, "script line %d: row %d is not showing\n", st.line, row), ++failures;
                else x = startPlan.listX + 10, y = rowTop(row, firstShown()) + startPlan.gap / 2 - 2;
            } else if (v == "click" && st.args[0] == "map") {
                x = view.x + static_cast<float>(std::atof(st.args[1].c_str())) * view.w;
                y = view.y + static_cast<float>(std::atof(st.args[2].c_str())) * view.h;
            } else {
                x = static_cast<float>(std::atof(st.args[0].c_str()));
                y = static_cast<float>(std::atof(st.args[1].c_str()));
                if (st.args.size() > 2) button = std::atoi(st.args[2].c_str());
            }
            StrataEvent motion = make(STRATA_EVENT_MOUSE_MOTION);
            motion.x = x, motion.y = y;
            push(motion);
            if (v == "click") {
                StrataEvent down = make(STRATA_EVENT_MOUSE_BUTTON_DOWN, 0, button);
                down.x = x, down.y = y;
                push(down);
                StrataEvent up = down;
                up.type = STRATA_EVENT_MOUSE_BUTTON_UP;
                push(up);
            }
        } else if (v == "wheel") {
            StrataEvent wheel = make(STRATA_EVENT_MOUSE_WHEEL);
            wheel.y = static_cast<float>(std::atof(st.args[0].c_str()));
            push(wheel);
        } else if (v == "pad") {
            const std::string& what = st.args[0];
            if (what == "axis") {
                *ponderosa::padAxisForName(scriptPad, ponderosa::lower(st.args[1])) = static_cast<float>(std::atof(st.args[2].c_str()));
            } else if (what == "connect" || what == "disconnect") {
                std::string name;
                for (size_t i = 1; i < st.args.size(); ++i) name += (name.empty() ? "" : " ") + st.args[i];
                scriptPadName = what == "connect" ? (name.empty() ? "gamepad" : name) : "";
                scriptPadNote = what == "connect" ? "Controller connected: " + scriptPadName : "Controller disconnected";
                if (what == "disconnect") scriptPad = {};
            } else {
                const uint32_t bit = ponderosa::padButtonForName(ponderosa::lower(st.args[1]));
                if (what == "up") scriptPad.buttons &= ~bit;
                else scriptPad.buttons |= bit;
                if (what == "button") scriptTapped |= bit;  // let go after the frame has seen it
            }
        } else if (v == "quit") {
            push(make(STRATA_EVENT_QUIT));
        } else if (v == "dump") {
            dumpJson();
        } else if (v == "expect") {  // the events before it are all handled by now: this is called only with the queue empty
            std::string got, why;
            bool known = false;
            for (const auto& [k, value] : stateFields())
                if (k == st.args[0]) got = value, known = true;
            if (!known) why = "no such field";
            const std::vector<std::string> want(st.args.begin() + 1, st.args.end());
            if (known && ponderosa::expectHolds(got, want, &why)) return;
            std::string wanted;
            for (const std::string& x : want) wanted += (wanted.empty() ? "" : " ") + x;
            std::fprintf(stderr, "script line %d, frame %ld: expected %s %s, got \"%s\" (%s)\n", st.line, frame, st.args[0].c_str(), wanted.c_str(), got.c_str(), why.c_str());
            ++failures;
        }
    };
    // The next event: the engine's own, then (in a script) the steps that are due, each after everything before it was handled.
    auto nextEvent = [&](StrataEvent& ev) -> bool {
        for (;;) {
            if (strata_poll_event(engine, &ev)) return true;
            if (!scripted || nextStep >= steps.size() || steps[nextStep].frame > frame) return false;
            runStep(steps[nextStep++]);
        }
    };
    if (scripted && startScreen) planStart();
    while (running) {
        StrataEvent e;
        while (nextEvent(e)) {
            if (e.type == STRATA_EVENT_MOUSE_MOTION || e.type == STRATA_EVENT_MOUSE_BUTTON_DOWN || e.type == STRATA_EVENT_MOUSE_BUTTON_UP) {
                e.x *= mouseScale;  // to drawable pixels, once, for every use below
                e.y *= mouseScale;
            }
            switch (e.type) {
            case STRATA_EVENT_QUIT: running = false; break;
            case STRATA_EVENT_RESIZED:
                strata_get_drawable_size(engine, &w, &h);
                ui = ponderosa::uiMetrics(ponderosa::uiScaleFor(uiSetting, w, h));
                break;
            case STRATA_EVENT_KEY_DOWN:
                if (e.scancode >= 0 && e.scancode < 256) held[e.scancode] = true;
                if (startScreen && searching) {
                    const int count = static_cast<int>(rows.size());
                    if (e.scancode == kEscape) {
                        searching = false;
                        rows = plainRows;
                        picked = plainPicked;
                    } else if (e.scancode == kDown) picked = (picked + 1) % count;
                    else if (e.scancode == kUp) picked = (picked + count - 1) % count;
                    else if (e.scancode == kEnter || e.scancode == kKeypadEnter) startRow(picked);
                    else if (e.scancode == kBackspace && !query.empty()) {
                        query.pop_back();
                        searchRows();
                    }
                    if (!startScreen) holdMouse(true);
                    break;
                }
                if (startScreen) {
                    const int count = static_cast<int>(rows.size());
                    if (e.scancode == kEscape) running = false;
                    else if (e.scancode == kSlash && !streetSpots.empty() && !e.repeat) {
                        searching = true;
                        plainRows = rows;
                        plainPicked = picked;
                        query.clear();
                        searchRows();
                    }
                    else if (e.scancode == kDown) picked = (picked + 1) % count;
                    else if (e.scancode == kUp) picked = (picked + count - 1) % count;
                    else if (e.scancode == kEnter || e.scancode == kKeypadEnter) startRow(picked);
                    else if (e.scancode == kS && !e.repeat) startRow(static_cast<int>(firstLandmark) - 1);
                    else if (e.scancode >= k1 && e.scancode < k1 + 9 && !e.repeat) {
                        const int row = static_cast<int>(firstLandmark) + (e.scancode - k1);
                        if (row < static_cast<int>(landmarkEnd)) startRow(row);  // the digits pick landmarks only
                    } else if (e.scancode == kDelete && !e.repeat) {
                        const StartRow& r = rows[static_cast<size_t>(picked)];
                        if (r.bookmark) {
                            const int gone = r.bookmark;
                            bookmarks.erase(std::remove_if(bookmarks.begin(), bookmarks.end(), [gone](const ponderosa::Bookmark& b) { return b.number == gone; }), bookmarks.end());
                            bookmarkRows();
                            picked = std::min(picked, static_cast<int>(rows.size()) - 1);
                            saveSettings(currentSettings());
                            say("Deleted Bookmark " + std::to_string(gone));
                        } else {
                            say("Only a bookmark can be deleted");
                        }
                    }
                    if (!startScreen) holdMouse(true);
                    break;
                }
                if (bigMap) {
                    if (!e.repeat && (e.scancode == kEscape || e.scancode == kM)) {
                        closeBigMap();
                        break;
                    }
                    const ponderosa::BigMapLayout lay = bigLayout();
                    const float step = 80, cx = lay.x + lay.w / 2, cy = lay.y + lay.h / 2;
                    // Arrow keys move the map under the window, so the view moves the way the key points.
                    if (e.scancode == kLeft) ponderosa::panCamera(mapCam, lay, bigBox, step, 0);
                    else if (e.scancode == kRight) ponderosa::panCamera(mapCam, lay, bigBox, -step, 0);
                    else if (e.scancode == kUp) ponderosa::panCamera(mapCam, lay, bigBox, 0, step);
                    else if (e.scancode == kDown) ponderosa::panCamera(mapCam, lay, bigBox, 0, -step);
                    else if (e.scancode == kEquals) ponderosa::zoomCameraAt(mapCam, lay, bigBox, cx, cy, 1.5);
                    else if (e.scancode == kMinus) ponderosa::zoomCameraAt(mapCam, lay, bigBox, cx, cy, 1 / 1.5);
                    else if (!e.repeat && e.scancode >= k1 && e.scancode <= k9 && static_cast<size_t>(e.scancode - k1) < mapPlaces.size()) {
                        // The legend numbers its landmarks, so their keys go there as they do on the start screen and in Places (0 stays the zoom reset).
                        const ponderosa::MapPlace& p = mapPlaces[static_cast<size_t>(e.scancode - k1)];
                        if (placeWalker(p.east, p.north, walker.yawDeg, walker.pitchDeg)) {
                            say(p.name);
                            closeBigMap();
                        } else {
                            say("That is off the map");
                        }
                    }
                    else if (!e.repeat && e.scancode == k0) mapCam = {1, bigBox.west + bigBox.spanEast / 2, bigBox.north - bigBox.spanNorth / 2};
                    break;
                }
                if (spotPanels.open() != ponderosa::SpotKind::None) {
                    spotAction(spotPanels.key(e.scancode, e.repeat));
                    break;
                }
                if (placesOpen) {
                    const size_t count = places.size();
                    const int numbered = ponderosa::placeForKey(e.scancode, count);
                    if (e.scancode == kDown || e.scancode == kUp) placeSel = ponderosa::placeStep(placeSel, count, e.scancode == kDown);
                    else if (e.repeat) break;
                    else if (e.scancode == kEscape || e.scancode == kG) closePlaces();
                    else if (e.scancode == kT && !held[225] && !held[229]) {
                        closePlaces();
                        startOrSkipWalk();  // as T does outside, which the panel's second row offers
                    } else if (numbered >= 0 || ((e.scancode == kEnter || e.scancode == kKeypadEnter || e.scancode == kSpace) && placeSel < count)) {
                        if (goToPlace(numbered >= 0 ? static_cast<size_t>(numbered) : placeSel)) closePlaces();
                    }
                    break;
                }
                if (e.scancode == kPageUp) changeSpeed(1);
                else if (e.scancode == kPageDown) changeSpeed(-1);
                else if (e.scancode == kComma || e.scancode == kPeriod) {
                    const float before = sensitivity;
                    sensitivity = ponderosa::stepSpeed(sensitivity, e.scancode == kPeriod ? 1 : -1, ponderosa::kMinSensitivity, ponderosa::kMaxSensitivity);
                    char text[40];
                    std::snprintf(text, sizeof text, "Mouse sensitivity %.2f", static_cast<double>(sensitivity));
                    if (sensitivity == before) say(e.scancode == kPeriod ? "That is the most sensitive" : "That is the least sensitive");
                    else say(text);
                } else if (e.scancode == k9 || e.scancode == k0) {
                    const float before = fov;
                    fov = ponderosa::stepFov(fov, e.scancode == k0 ? 1 : -1);
                    if (fov == before) say(e.scancode == k0 ? "That is the widest view" : "That is the narrowest view");
                    else say("Field of view " + std::to_string(static_cast<int>(fov)));
                } else if (e.scancode == kMinus) changeView(-1);
                else if (e.scancode == kEquals) changeView(1);
                if (e.repeat) break;
                if (helpAtStart && (e.scancode == kW || e.scancode == kA || e.scancode == kS || e.scancode == kD || e.scancode == kF)) {
                    helpOpen = helpAtStart = false;  // it has done its job, and H brings it back
                }
                if (e.scancode == kEscape) {
                    if (helpOpen) helpOpen = helpAtStart = false;  // close what is on top first
                    else if (mouseHeld) holdMouse(false);
                    else running = false;
                } else if (e.scancode == kI) {
                    invertLook = !invertLook;
                    say(invertLook ? "Mouse look inverted" : "Mouse look normal");
                } else if (e.scancode == kBackspace) {
                    const bool undoing = undoSettings.open();
                    if (!undoing) beforeReset = {{flySpeed, walkSpeed, stream.viewRadius(), sensitivity, fov, hud, invertLook}, minimap};
                    const ponderosa::Settings d = undoing ? beforeReset : ponderosa::Settings{};
                    if (undoing) undoSettings.close();
                    else undoSettings.arm();
                    flySpeed = d.flySpeed;
                    walkSpeed = d.walkSpeed;
                    sensitivity = d.sensitivity;
                    fov = d.fov;
                    invertLook = d.invertLook;
                    minimap = d.minimap;
                    hud = d.panel;
                    stream.setLoadRadius(d.viewRadius);
                    say(undoing ? "Your settings are back" : "Settings back to the defaults: Backspace again to undo");
                } else if (e.scancode == kR && undoStart.open()) {
                    undoStart.close();
                    walker.x = beforeStart.x;
                    walker.z = beforeStart.z;
                    walker.yawDeg = ponderosa::wrapDegrees(beforeStart.yaw);
                    walker.pitchDeg = beforeStart.pitch;
                    walker.eyeY = beforeStart.eyeY;
                    walker.hop = walker.hopSpeed = 0;
                    settle(walker.x, walker.z);  // the spot may be far from here
                    flying = beforeStart.flying;
                    say("Back where you were");
                } else if (e.scancode == kR) {
                    beforeStart = {walker.x, walker.z, walker.yawDeg, walker.pitchDeg, walker.eyeY, flying};
                    undoStart.arm();
                    walker.x = startX;
                    walker.z = startZ;
                    settle(walker.x, walker.z);  // the start may be far from here
                    walker.yawDeg = ponderosa::wrapDegrees(startYaw);
                    walker.pitchDeg = startPitch;
                    flying = false;
                    walker.hop = walker.hopSpeed = 0;
                    walker.eyeY = stream.groundAt(startX, startZ) + ponderosa::kEyeHeight;
                    say("Back at the start: R again to go back");
                } else if (e.scancode == kN) {
                    openStartScreen();
                } else if (e.scancode == kG && !places.empty()) {
                    openPlaces();
                } else if (e.scancode == kT) {
                    if (held[225] || held[229]) {
                        say(walk.active() ? "Guided walk stopped" : "No guided walk: T starts one");
                        walk.stop();
                    } else {
                        startOrSkipWalk();
                    }
                } else if (e.scancode == kH) {
                    helpOpen = !helpOpen;
                    helpAtStart = false;
                } else if (e.scancode >= k1 && e.scancode <= k1 + 3) {
                    const ponderosa::TimePreset preset = ponderosa::timePreset(e.scancode - k1 + 1);
                    light.time_of_day = preset.fraction;
                    say(std::string(preset.name) + ": [ ] change the time");
                } else if (e.scancode == kSlash && !e.repeat) {
                    openSpotPanel(ponderosa::SpotKind::Streets);
                } else if (e.scancode == kK && !e.repeat) {
                    openSpotPanel(ponderosa::SpotKind::Bookmarks);
                } else if (e.scancode == kB) {
                    const int number = ponderosa::freeBookmarkNumber(bookmarks);
                    if (!number) {
                        say("Bookmarks are full: Delete removes one on the start screen");
                    } else {
                        const ponderosa::Settings now = currentSettings();
                        bookmarks.push_back({number, now.spotEast, now.spotNorth, now.spotYaw});
                        std::sort(bookmarks.begin(), bookmarks.end(), [](const ponderosa::Bookmark& x, const ponderosa::Bookmark& y) { return x.number < y.number; });
                        bookmarkRows();
                        saveSettings(currentSettings());
                        say("Saved as Bookmark " + std::to_string(number) + ": N shows the start screen, where it is listed");
                    }
                } else if (e.scancode == kM) {
                    if (held[225] || held[229]) {
                        openBigMap();
                    } else {
                        minimap = !minimap;
                        say(minimap ? "Minimap on: M hides it, Shift+M opens it large" : "Minimap hidden: M brings it back");
                    }
                } else if (e.scancode == kTab) {
                    hud = !hud;
                    if (!hud) say("Panel hidden: Tab brings it back");
                } else if (e.scancode == kF) {
                    toggleFlight();
                } else if (e.scancode == kP) {
                    char name[64];
                    do std::snprintf(name, sizeof name, "ponderosa-%03d.png", shots++);  // never over an earlier run's
                    while (std::filesystem::exists(name));
                    if (check(strata_save_screenshot_png(engine, name), "screenshot")) say(std::string("Saved ") + name);
                    else {
                        std::error_code ignored;
                        say(std::string("Could not save ") + name + " in " + std::filesystem::current_path(ignored).string());
                    }
                }
                break;
            case STRATA_EVENT_TEXT_INPUT:
                if (spotPanels.open() == ponderosa::SpotKind::Streets) spotPanels.text(e.text);
                if (startScreen && searching) {
                    for (const char* c = e.text; *c; ++c) {
                        const unsigned char ch = static_cast<unsigned char>(*c);
                        if ((std::isalnum(ch) || ch == ' ' || ch == '-' || ch == '\'' || ch == '.') && query.size() < 40) query += *c;
                    }
                    searchRows();
                }
                break;
            case STRATA_EVENT_KEY_UP:
                if (e.scancode >= 0 && e.scancode < 256) held[e.scancode] = false;
                break;
            case STRATA_EVENT_MOUSE_BUTTON_DOWN:
                if (spotPanels.open() != ponderosa::SpotKind::None) {
                    if (e.button == 1) {
                        const int row = ponderosa::placeRowAt(ponderosa::placesPanel(static_cast<float>(w), static_cast<float>(h), spotPanels.rows().size(), ui.scale), e.x, e.y);
                        if (row >= 0) spotAction(spotPanels.click(static_cast<size_t>(row)));
                    }
                    break;
                }
                if (placesOpen) {
                    const int row = e.button == 1 ? ponderosa::placeRowAt(ponderosa::placesPanel(static_cast<float>(w), static_cast<float>(h), places.size(), ui.scale), e.x, e.y) : -1;
                    if (row >= 0 && goToPlace(static_cast<size_t>(row))) closePlaces();
                    break;
                }
                if (startScreen) {
                    if (e.button != 1) break;
                    const ponderosa::StartLayout& L = startPlan;
                    if (L.map.contains(e.x, e.y)) {
                        startAt(L.map.toEast(e.x), L.map.toNorth(e.y), "Starting where you clicked", startYaw);
                    } else if (e.x >= L.listX && e.x < L.listX + L.listW) {
                        const int first = firstShown(), row = first + static_cast<int>(std::floor((e.y - L.listY + 2) / L.gap));
                        if (e.y >= L.listY - 2 && row >= first && row < static_cast<int>(rows.size())) startRow(row);
                    }
                    if (!startScreen) holdMouse(true);
                    break;
                }
                if (bigMap) {
                    // A click acts on release, so a drag can move the map instead.
                    if (e.button == 1) {
                        mapPressed = true;
                        mapDragging = false;
                        mapPressX = mouseX = e.x;
                        mapPressY = mouseY = e.y;
                    }
                } else if (!mouseHeld && minimap && miniFor.contains(e.x, e.y)) {
                    openBigMap();  // a click on the corner map opens it large
                } else if (!mouseHeld) {
                    holdMouse(true);
                }
                break;
            case STRATA_EVENT_MOUSE_BUTTON_UP:
                if (bigMap && e.button == 1 && mapPressed) {
                    mapPressed = false;
                    if (mapDragging) {
                        mapDragging = false;
                        break;
                    }
                    const ponderosa::BigMapLayout lay = bigLayout();
                    const int row = ponderosa::legendRowAt(lay, mapPlaces.size(), e.x, e.y);
                    ponderosa::MapTarget t;
                    if (row >= 0) t = {true, mapPlaces[static_cast<size_t>(row)].east, mapPlaces[static_cast<size_t>(row)].north, row};
                    else t = ponderosa::mapClick(bigView(), mapPlaces, e.x, e.y);
                    if (t.ok && placeWalker(t.east, t.north, walker.yawDeg, walker.pitchDeg)) {
                        say(t.place >= 0 ? mapPlaces[static_cast<size_t>(t.place)].name : "Went where you clicked");
                        closeBigMap();
                    } else {
                        say("That is off the map");
                    }
                }
                break;
            case STRATA_EVENT_MOUSE_WHEEL:
                if (bigMap) {
                    const float notches = std::clamp(e.y, -3.0f, 3.0f);  // the wheel zooms the map about the cursor
                    if (notches != 0) ponderosa::zoomCameraAt(mapCam, bigLayout(), bigBox, mouseX, mouseY, std::pow(1.3, static_cast<double>(notches)));
                } else if (e.y != 0) {
                    changeSpeed(e.y > 0 ? 1 : -1);
                }
                break;
            case STRATA_EVENT_MOUSE_MOTION:
                if (startScreen) {
                    mouseX = e.x;
                    mouseY = e.y;
                    const ponderosa::StartLayout& L = startPlan;
                    // Hovering a pin, or a row of the list, chooses it.
                    float best = 9;
                    for (size_t i = 0; i < rows.size(); ++i) {
                        if (rows[i].inert()) continue;
                        const float d = std::hypot(L.map.toX(rows[i].east) - e.x, L.map.toY(rows[i].north) - e.y);
                        if (d < best) {
                            best = d;
                            picked = static_cast<int>(i);
                        }
                    }
                    if (e.x >= L.listX && e.x < L.listX + L.listW && e.y >= L.listY - 2) {
                        const int first = firstShown(), row = first + static_cast<int>(std::floor((e.y - L.listY + 2) / L.gap));
                        if (row >= first && row < std::min(static_cast<int>(rows.size()), first + L.listRows())) picked = row;
                    }
                    break;
                }
                if (bigMap) {
                    if (mapPressed && !mapDragging && std::hypot(e.x - mapPressX, e.y - mapPressY) > 5) {
                        mapDragging = true;  // the map follows the cursor from where it was pressed
                        ponderosa::panCamera(mapCam, bigLayout(), bigBox, e.x - mapPressX, e.y - mapPressY);
                    } else if (mapDragging) {
                        ponderosa::panCamera(mapCam, bigLayout(), bigBox, e.x - mouseX, e.y - mouseY);
                    }
                    mouseX = e.x;
                    mouseY = e.y;
                    break;
                }
                if (mouseHeld) walker.look(e.dx * sensitivity * zoom, (invertLook ? e.dy : -e.dy) * sensitivity * zoom);
                break;
            default: break;
            }
        }
        const auto now = Clock::now();
        const float elapsed = scripted ? 1.0f / 60.0f : std::chrono::duration<float>(now - last).count(), dt = ponderosa::frameStep(elapsed);
        last = now;
        if (elapsed > 0) fps += (1.0f / elapsed - fps) * std::min(1.0f, elapsed * 2);  // about half a second of smoothing
        noteLeft -= dt;
        undoSettings.tick(dt);
        undoStart.tick(dt);
        // The controller: read now, and every button press becomes the key that does the job (gamepad.h), handled with the next
        // frame's events. Sticks and held buttons are read below, where the keys' movement is.
        std::string padNote;
        ponderosa::PadState padNow;
        if (scripted) {
            padNow = scriptPad;
            padNote = scriptPadNote;
            scriptPadNote.clear();
            scriptPad.buttons &= ~scriptTapped;
            scriptTapped = 0;
        } else if (padDevice) {
            padNow = padDevice->read(padNote);
        }
        if (!padNote.empty()) say(padNote);
        const ponderosa::PadScreen padScreen = startScreen ? (searching ? ponderosa::PadScreen::StartSearch : ponderosa::PadScreen::Start)
                                               : bigMap ? ponderosa::PadScreen::BigMap
                                               : placesOpen ? ponderosa::PadScreen::Places
                                               : helpOpen ? ponderosa::PadScreen::PlayHelp : ponderosa::PadScreen::Play;
        const bool padPlaying = padScreen == ponderosa::PadScreen::Play || padScreen == ponderosa::PadScreen::PlayHelp;
        const uint32_t padFresh = padEdges.pressed(padPlaying ? padNow.buttons : ponderosa::menuButtons(padNow), dt);
        for (int bit = 0; bit < 14; ++bit) {
            ponderosa::PadKey key;
            if (!(padFresh & (1u << bit)) || !ponderosa::padKeyFor(padScreen, static_cast<ponderosa::PadButton>(1u << bit), key)) continue;
            if (key.shift) push(make(STRATA_EVENT_KEY_DOWN, ponderosa::kKeyShift));
            push(make(STRATA_EVENT_KEY_DOWN, key.scancode));
            push(make(STRATA_EVENT_KEY_UP, key.scancode));
            if (key.shift) push(make(STRATA_EVENT_KEY_UP, ponderosa::kKeyShift));
        }
        if ((padFresh & ponderosa::kPadA) && !padPlaying) padJumpHeldOver = true;
        if (!(padNow.buttons & ponderosa::kPadA)) padJumpHeldOver = false;
        zoom += ((held[kZ] ? 0.3f : 1.0f) - zoom) * std::min(1.0f, dt * 12);
        if (startScreen || bigMap || placesOpen) std::fill(std::begin(held), std::end(held), false);  // the keys on the start screen are not movement
        ponderosa::PadFrame pad;  // the sticks and held buttons: only while playing, like the keys' movement
        if (padPlaying && !startScreen && !bigMap && !placesOpen) pad = ponderosa::padFrame(padNow, sensitivity, invertLook);
        if (padJumpHeldOver) pad.jump = false;
        walker.look(((held[kRight] ? 1.0f : 0.0f) - (held[kLeft] ? 1.0f : 0.0f)) * 90.0f * dt + pad.yawRate * dt,
                    ((held[kUp] ? 1.0f : 0.0f) - (held[kDown] ? 1.0f : 0.0f)) * 60.0f * dt + pad.pitchRate * dt);
        if (!flying && (held[kSpace] || pad.jump)) walker.jump();
        const float ahead = std::clamp((held[kW] ? 1.0f : 0.0f) - (held[kS] ? 1.0f : 0.0f) + pad.ahead, -1.0f, 1.0f);
        const float right = std::clamp((held[kD] ? 1.0f : 0.0f) - (held[kA] ? 1.0f : 0.0f) + pad.right, -1.0f, 1.0f);
        const float rise = (held[kE] || held[kSpace] || pad.jump || pad.climb ? 1.0f : 0.0f) - (held[kQ] || held[kLeftCtrl] || held[kRightCtrl] || pad.descend ? 1.0f : 0.0f);
        const bool shift = held[225] || held[229] || pad.run;
        hurrying = shift && (ahead != 0 || right != 0 || (flying && rise != 0));
        stepWalker(ahead, right, shift, dt, rise);
        if (noteLeft <= 0 && flying && rise > 0 && walker.eyeY - stream.groundAt(walker.x, walker.z) >= ponderosa::kFlyCeiling - 0.5f) {
            say("Highest you can fly: " + std::to_string(static_cast<int>(ponderosa::kFlyCeiling)) + " m above the ground");
        }
        // Say why a move stopped. Looks further than a frame's travel, or fast flight stops short of the edge and never sees it.
        if (noteLeft <= 0 && (ahead != 0 || right != 0)) {
            const float yaw = walker.yawDeg * 3.14159265f / 180.0f, fx = std::sin(yaw), fz = -std::cos(yaw);
            const float reach = std::max(10.0f, (flying ? flySpeed : walkSpeed) * 4 * dt * 2);
            const float nextX = walker.x + (ahead * fx - right * fz) * reach, nextZ = walker.z + (ahead * fz + right * fx) * reach;
            if (flying && !stream.flyable(nextX, nextZ)) say("The map ends here");
            else if (!flying && !stream.overTile(nextX, nextZ)) say("The streets end here. F flies on.");
        }
        if (walk.active() && !startScreen) {
            const int reached = walk.update(places, playerEast(), playerNorth());
            if (reached >= 0) say(walk.active() ? "Arrived: " + places[static_cast<size_t>(reached)].name : "Arrived: " + places[static_cast<size_t>(reached)].name + ". That was the last stop");
        }
        if (held[kLeftBracket]) light.time_of_day -= dt * 0.05f;
        if (held[kRightBracket]) light.time_of_day += dt * 0.05f;
        light.time_of_day -= std::floor(light.time_of_day);
        pacer.tick(dt);
        const int loadsBefore = stream.loads();
        const bool missing = stream.overTile(walker.x, walker.z) && !stream.walkable(walker.x, walker.z);
        // A scripted run checks what the loop does, not how it looks: no frame is drawn, but the start screen's layout is
        // planned, which is what its clicks are read against.
        if (scripted) {
            if (!stream.update(walker.x, walker.z, pacer.due(missing) ? 1 : 0)) running = false, failed = true;
            if (startScreen) planStart();
        } else if (!stream.update(walker.x, walker.z, pacer.due(missing) ? 1 : 0) || !draw() ||
                   !check(strata_present(engine), "present")) {
            running = false, failed = true;
        }
        if (stream.loads() != loadsBefore) {
            const double total = stream.readMs() + stream.uploadMs();
            pacer.loaded(total - loadedMs);
            loadedMs = total;
        }
        ++frame;
        if (scripted && nextStep >= steps.size()) running = false;
    }
    if (scripted) {
        if (!failed && nextStep < steps.size()) {  // the run ended (Esc on the start screen, a quit) before the script did
            std::fprintf(stderr, "script line %d: the program ended first (%zu steps never ran)\n", steps[nextStep].line, steps.size() - nextStep);
            ++failures;
        }
        dumpJson();
        strata_destroy(engine);
        if (failures) std::fprintf(stderr, "ponderosa: %d scripted check%s failed\n", failures, failures == 1 ? "" : "s");
        return failures || failed ? 1 : 0;
    }
    saveSettings(currentSettings());
    strata_destroy(engine);
    if (failed) {
        fatal("The viewer stopped because the renderer failed. Details are in the console.", true);
        return 1;
    }
    return 0;
}
