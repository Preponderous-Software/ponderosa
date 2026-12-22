// Ponderosa in a browser: a streetkit tile format v2 set (levels of detail, zstd, files named by their hash) streamed over
// HTTP and drawn on Strata's web kit. The page (web/page.js) owns the input and calls in here once a frame; the engine
// downloads the set itself, through the page's own fetch (Emscripten's fetch API), so a city is fetched on demand.
#define STRATA_KIT_MAIN
#include "ponderosa.h"
#include "strata_kit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "emscripten_fetch_transport.h"
#include "http_tile_source.h"
#include "landmarks.h"
#include "night_view.h"
#include "places_walk.h"
#include "set_loading.h"
#include "sign_view.h"
#include "stream_v2.h"
#include "street_index.h"
#include "tile.h"
#include "label_declutter.h"
#include "trees_near.h"
#include "walker.h"

namespace {

// Where the page keeps the set (tile format v2: manifest2.txt, t/, m/, w/), relative to the page.
constexpr const char* kSetUrl = "tiles";
// A view distance is a screen-space error: the tile detail the stream refines to. 400 m is the 16 px of streetkit's default.
constexpr double kDefaultPx = 16, kDefaultReach = 400, kLeastPx = 5, kMostPx = 64;
constexpr double kUploadBudgetMs = 3;
constexpr int kTerrainBands = 2;

struct Game {
    // The set: the root manifest and the world file arrive first (a few frames), then the stream starts.
    streetkit::v2::EmscriptenFetchTransport transport;
    streetkit::v2::HttpTileSource source{transport, kSetUrl};
    streetkit::v2::RootManifest root;
    streetkit::World world;
    bool haveRoot = false, loadFailed = false;
    ponderosa::TileKey origin;
    std::unique_ptr<streetkit::StreamV2> stream;
    ponderosa::Walker walker;
    // The level 0 tiles the maps cover (map.txt's `tile` lines): where a landmark or a street is worth going to.
    std::set<ponderosa::TileKey> covered;
    double coverSize = 0;   // their side, metres
    bool placed = false, flying = false, ready = false;
    float startX = 0, startZ = 0;
    float camera[6] = {};
    std::string status, nightStatus;
    std::string street;
    int signFrames = 0;
    ponderosa::SignView signs;
    streetkit::NightView night;
    float startYaw = 90;
    float reach = static_cast<float>(kDefaultReach);
    // The Places panel (G) and the guided walk (T), as on the desktop: the landmarks the tiles cover, and the walk's logic.
    std::vector<ponderosa::Landmark> places;
    ponderosa::GuidedWalk walk;
    std::string placesJson, walkJson, message, event;
    std::vector<StrataRenderItem> treesInReach;
    // Street search: the named streets of the map, found once, and the answer to the last query.
    std::vector<ponderosa::StreetSpot> streetSpots;
    std::vector<size_t> found;
    bool spotsMade = false;
    std::string foundJson;
    bool settling = false;  // just moved to a place: stand on the ground once its tile has arrived
    float settleHeight = 0;
};

std::string jsonText(const std::string& in) {
    std::string out;
    for (char c : in) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 32) out += c;
    }
    return out;
}

Game* game = nullptr;

bool coveredAt(double east, double north) {
    const double size = game->coverSize;
    return size > 0 && game->covered.count({static_cast<int>(std::floor(east / size)), static_cast<int>(std::floor(north / size))}) != 0;
}

double sseFor(double reach) { return std::clamp(kDefaultPx * kDefaultReach / reach, kLeastPx, kMostPx); }

// Asks for the root manifest and then the world file, a frame at a time, and starts the stream when both are in.
// Returns whether the stream is running.
bool loadSet() {
    Game& g = *game;
    if (g.stream) return true;
    if (g.loadFailed) return false;
    std::string why;
    streetkit::v2::Fetch got = g.haveRoot ? streetkit::v2::Fetch::Ready : streetkit::v2::fetchRootManifest(g.source, g.root, &why);
    g.haveRoot = got == streetkit::v2::Fetch::Ready;
    if (g.haveRoot) got = streetkit::v2::fetchWorld(g.source, g.root, g.world, &why);
    if (got == streetkit::v2::Fetch::Failed) {
        std::fprintf(stderr, "ponderosa: the map: %s\n", why.c_str());
        g.loadFailed = true;
    }
    if (got != streetkit::v2::Fetch::Ready) return false;
    const double size = g.root.tileSize;
    double east = g.world.startEast, north = g.world.startNorth;
    // The map's start point can be inside a building: begin a little way down the nearest street, facing along it.
    ponderosa::startAlongStreet(g.world.streets, east, north, g.startYaw);
    g.origin = {static_cast<int>(std::floor(east / size)), static_cast<int>(std::floor(north / size))};
    g.startX = static_cast<float>(east - g.origin.ix * size);
    g.startZ = static_cast<float>((g.origin.iy + 1) * size - north);
    g.walker.x = g.startX;
    g.walker.z = g.startZ;
    g.walker.yawDeg = ponderosa::wrapDegrees(g.startYaw);
    streetkit::LodStreamConfig config;
    config.sseThresholdPx = sseFor(g.reach);
    config.terrainBands = kTerrainBands;
    config.uploadBudgetMs = kUploadBudgetMs;
    config.loadOrder = streetkit::LoadOrder::NearestFirst;   // the start is on foot: its own street first, while the loading screen is up
    g.stream = std::make_unique<streetkit::StreamV2>(strata_kit::host().engine, g.root, g.origin, config, g.source);
    g.stream->setWorld(g.world);   // its streets give the lamps
    return true;
}

// The kit's camera orbits a target; one metre out, looking back through the target, it is an eye.
void aimCamera() {
    const ponderosa::Walker& w = game->walker;
    float ahead[3];
    w.forward(ahead);
    game->camera[0] = std::atan2(-ahead[2], -ahead[0]);
    game->camera[1] = std::asin(std::clamp(-ahead[1], -1.0f, 1.0f));
    game->camera[2] = 1.0f;
    game->camera[3] = w.x + ahead[0];
    game->camera[4] = w.eyeY + w.hop + ahead[1];
    game->camera[5] = w.z + ahead[2];
}

// The street under the player, or empty.
std::string streetNameAt(const streetkit::StreamV2& s, const ponderosa::Walker& w) {
    const streetkit::Streets& streets = game->world.streets;
    const int id = streets.streetAt(s.east(w.x), s.north(w.z), streetkit::kStreetReach);
    return id >= 0 ? streets.names[static_cast<size_t>(id)] : "";
}

// Tells the stream where the camera points, so that tiles out of sight are not refined.
void aimStream(streetkit::StreamV2& s) {
    float forward[3];
    game->walker.forward(forward);
    float up[3] = {-forward[1] * forward[0], 1 - forward[1] * forward[1], -forward[1] * forward[2]};   // the world's up, taken square to the way it looks
    const float length = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    for (float& u : up) u /= length;
    s.setLook(forward, up);
}

// Whether the view's tiles are in and the ground at (x, z) has its full detail: the buildings there can be walked into or around.
bool groundReady(const streetkit::StreamV2& s, float x, float z) { return s.waiting() == 0 && s.levelAt(x, z) == 0; }

}  // namespace

void strata_kit_configure(strata_kit::Options& o) {
    o.name = "ponderosa";
    o.fovDegrees = 70.0f;
    o.nearPlane = 0.2f;
    o.farPlane = 9000.0f;   // the coarse tiles of the cut reach this far
    o.shadowDistanceMin = 220.0f;
    o.shadowDistancePerDist = 0.0f;
    o.tiers[0] = {0, 1024, 3, false};
    o.tiers[1] = {1, 1024, 4, false};
    o.tiers[2] = {3, 2048, 8, false};
}

// Runs at the start and again after a lost context: nothing survives on the new one, so tiles load again.
void strata_kit_engine_ready(strata_kit::Host& h) {
    if (game && game->stream) game->stream->restart(h.engine);
}

void strata_kit_build(strata_kit::Host& h, double) {
    if (!game || !game->stream) return;
    const ponderosa::Walker& viewer = game->walker;
    const float above = viewer.eyeY - game->stream->groundAt(viewer.x, viewer.z);
    // A low quality tier is a weak GPU or a slow device: trees cost the most there, so fewer of them are drawn.
    const float share = h.quality == 0 ? 0.4f : h.quality == 1 ? 0.7f : 1.0f;
    ponderosa::appendTreesNear(game->stream->trees(), viewer.x, viewer.z, ponderosa::treeReach(above) * share, h.items);
    const auto& signs = game->signs.items();
    h.items.insert(h.items.end(), signs.begin(), signs.end());
    {
        std::vector<ponderosa::LabelAt> all;
        for (const ponderosa::SignView::Label& l : game->signs.labels()) all.push_back({{l.at[0], l.at[1], l.at[2]}, l.text});
        ponderosa::LabelView view{{viewer.x, viewer.eyeY + viewer.hop, viewer.z}, {0, 0, 0}, h.opts.fovDegrees, static_cast<float>(h.width),
                                  static_cast<float>(h.height), above, ponderosa::kSignPixels};
        viewer.forward(view.forward);
        for (size_t i : ponderosa::visibleLabels(all, view)) h.label(all[i].at[0], all[i].at[1], all[i].at[2], all[i].text.c_str(), ponderosa::kSignPixels);
    }
    const streetkit::NightView& night = game->night;
    h.items.insert(h.items.end(), night.items().begin(), night.items().end());
    h.points.insert(h.points.end(), night.points().begin(), night.points().end());
    for (const StrataPointLight& l : night.lights()) h.light(l);
    float moonlight[3];
    night.lift(moonlight);
    // Dusk reads as dusk and not as night: while the lamps come on the sky still gives light, and the ground is not black.
    const float twilight = 1.0f + 28.0f * night.level() * (1.0f - night.level());   // 1 by day and at night, 8 near a third of the way
    for (float& m : moonlight) m *= twilight;
    h.ambientLift = {moonlight[0], moonlight[1], moonlight[2]};
    h.meshes = game->stream->meshes();
}

extern "C" {

// Starts the game; the set itself arrives over the next frames (loadSet). `reach` is the view distance in metres.
EMSCRIPTEN_KEEPALIVE int pon_start(float reach) {
    game = new Game;
    game->reach = reach;
    return 1;
}

// Whether the root manifest or the world file could not be had: the page then says so, in place of an empty view.
EMSCRIPTEN_KEEPALIVE int pon_failed() { return game && game->loadFailed ? 1 : 0; }

// The tiles the maps cover, as the `tile_size` and `tile ix iy` lines of map.txt. Returns how many.
EMSCRIPTEN_KEEPALIVE int pon_set_coverage(const char* mapText) {
    if (!game) return 0;
    std::istringstream lines(mapText);
    std::string word;
    for (std::string line; std::getline(lines, line);) {
        std::istringstream fields(line);
        ponderosa::TileKey key;
        if (!(fields >> word)) continue;
        if (word == "tile_size") fields >> game->coverSize;
        else if (word == "tile" && (fields >> key.ix >> key.iy)) game->covered.insert(key);
    }
    return static_cast<int>(game->covered.size());
}

// Streets whose names hold every word of the query, best first, as JSON ["Mountain Ave", ...]. At most 30.
EMSCRIPTEN_KEEPALIVE const char* pon_search_streets(const char* query) {
    if (!game || !game->stream) return "[]";
    if (!game->spotsMade) {
        game->streetSpots = ponderosa::streetSpots(game->world.streets);
        game->spotsMade = true;
    }
    game->found.clear();
    for (size_t i : ponderosa::matchStreets(game->streetSpots, query, 400)) {
        const ponderosa::StreetSpot& s = game->streetSpots[i];
        if (coveredAt(s.east, s.north) && game->found.size() < 30) game->found.push_back(i);
    }
    game->foundJson = "[";
    for (size_t k = 0; k < game->found.size(); ++k) game->foundJson += (k ? ",\"" : "\"") + jsonText(game->streetSpots[game->found[k]].name) + "\"";
    game->foundJson += "]";
    return game->foundJson.c_str();
}

// Puts the player at a spot in the map's eastings and northings; the ground under it is found once its tile has arrived.
void moveTo(double east, double north) {
    ponderosa::Walker& w = game->walker;
    const double size = game->root.tileSize;
    game->settleHeight = game->flying ? w.eyeY - game->stream->groundAt(w.x, w.z) : ponderosa::kEyeHeight;
    w.x = static_cast<float>(east - game->origin.ix * size);
    w.z = static_cast<float>((game->origin.iy + 1) * size - north);
    w.hop = w.hopSpeed = 0;
    game->settling = true;
}

// Goes to the k-th street of the last search, facing along it. Returns its name.
EMSCRIPTEN_KEEPALIVE const char* pon_go_to_street(int k) {
    if (!game || !game->stream || k < 0 || static_cast<size_t>(k) >= game->found.size()) return "";
    const ponderosa::StreetSpot& p = game->streetSpots[game->found[static_cast<size_t>(k)]];
    moveTo(p.east, p.north);
    game->walker.yawDeg = ponderosa::wrapDegrees(p.yawDeg);
    game->message = "On " + p.name;
    return game->message.c_str();
}

// Stands the player on the finest ground there is under them, and out of any building.
void settle(const streetkit::StreamV2& s) {
    ponderosa::Walker& w = game->walker;
    if (!game->flying) w.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
    w.eyeY = s.groundAt(w.x, w.z) + game->settleHeight;
    game->settling = false;
}

// Brings the player along: ground height from the finest tile loaded, walls from the level 0 tiles.
void movePlayer(const streetkit::StreamV2& s, float dt, float ahead, float right, float up, bool run) {
    ponderosa::Walker& w = game->walker;
    if (!s.walkable(w.x, w.z)) return;   // for a moment after a lost context, while tiles come back
    auto walkable = [&](float x, float z) { return s.walkable(x, z); };
    if (game->flying) {
        w.fly(walkable, [&](float x, float z) { return s.groundAt(x, z); }, ahead, right, up, run, dt, ponderosa::kFlySpeed);
        return;
    }
    w.step(s.solids(), walkable, ahead, right, run, dt, ponderosa::kWalkSpeed);
    const float target = s.groundAt(w.x, w.z) + ponderosa::kEyeHeight;
    w.eyeY += (target - w.eyeY) * std::min(1.0f, dt * 10.0f);
    w.stepHop(dt);
}

void updateGuidedWalk(const streetkit::StreamV2& s) {
    if (!game->walk.active() || game->settling) return;
    const ponderosa::Walker& w = game->walker;
    const int reached = game->walk.update(game->places, s.east(w.x), s.north(w.z));
    if (reached < 0) return;
    game->event = "Reached " + game->places[static_cast<size_t>(reached)].name;
    if (game->walk.active()) game->event += ". Next: " + game->places[game->walk.next()].name;
    else game->event += ": the guided walk is over";
}

// One frame of play. Returns the six floats the kit's camera takes, or null while the set is still coming.
EMSCRIPTEN_KEEPALIVE const float* pon_step(float dt, float ahead, float right, float up, int run, float dyaw, float dpitch) {
    if (!game || !loadSet()) return nullptr;
    streetkit::StreamV2& s = *game->stream;
    ponderosa::Walker& w = game->walker;
    const strata_kit::Host& h = strata_kit::host();
    s.setLens(h.opts.fovDegrees * 3.14159265358979 / 180.0, h.height, static_cast<double>(h.width) / h.height);
    aimStream(s);
    if (!s.update(w.x, w.eyeY, w.z)) return nullptr;
    if (!game->placed && groundReady(s, game->startX, game->startZ)) {
        // Only once everything nearby has loaded: a building in a tile still on its way cannot be stepped out of.
        w.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
        w.eyeY = s.groundAt(w.x, w.z) + ponderosa::kEyeHeight;
        game->startX = w.x;  // R comes back here
        game->startZ = w.z;
        game->placed = game->ready = true;
        s.setLoadOrder(streetkit::LoadOrder::CoarsestFirst);   // from here on the view has no holes while it fills in
    }
    w.look(dyaw, dpitch);
    if (game->settling && s.levelAt(w.x, w.z) == 0) settle(s);
    movePlayer(s, dt, ahead, right, up, run != 0);
    updateGuidedWalk(s);
    game->street = streetNameAt(s, w);
    if (game->placed && game->signFrames % streetkit::kNightLooks == 0) {
        game->night.setSun(h.sunElevation);  // the page moves the sun through the kit
        game->night.update(s, w, game->flying, static_cast<size_t>(h.tier().maxLights));
    }
    game->night.tick(dt);
    if (game->placed && game->signFrames++ % 15 == 0) game->signs.update(game->world.streets, s, w, game->flying);
    aimCamera();
    return game->camera;
}

// The landmarks file (data/start-landmarks.csv) and the map's EPSG code. Keeps the ones the maps cover. Returns how many.
EMSCRIPTEN_KEEPALIVE int pon_set_landmarks(const char* csv, int epsg) {
    if (!game) return 0;
    game->places.clear();
    game->walk.stop();
    const int zone = ponderosa::utmZoneOfEpsg(epsg);
    if (zone == 0) return 0;
    for (const ponderosa::Landmark& m : ponderosa::landmarksFromCsv(csv, zone))
        if (coveredAt(m.east, m.north)) game->places.push_back(m);
    return static_cast<int>(game->places.size());
}

// The landmarks in the order of the file, as JSON: [{"name":..., "kind":..., "east":..., "north":...}, ...] (UTM metres, for the map).
EMSCRIPTEN_KEEPALIVE const char* pon_places() {
    if (!game) return "[]";
    game->placesJson = "[";
    for (size_t i = 0; i < game->places.size(); ++i) {
        if (i) game->placesJson += ",";
        game->placesJson += "{\"name\":\"" + jsonText(game->places[i].name) + "\",\"kind\":\"" + jsonText(game->places[i].kind) + "\",\"east\":" + std::to_string(std::llround(game->places[i].east * 10) / 10.0) + ",\"north\":" + std::to_string(std::llround(game->places[i].north * 10) / 10.0) + "}";
    }
    game->placesJson += "]";
    return game->placesJson.c_str();
}

// Goes to landmark i: on foot, to the ground beside it; flying, to the same height above the ground there. Returns its name.
EMSCRIPTEN_KEEPALIVE const char* pon_go_to_place(int i) {
    if (!game || !game->stream || i < 0 || static_cast<size_t>(i) >= game->places.size()) return "";
    const ponderosa::Landmark& p = game->places[static_cast<size_t>(i)];
    moveTo(p.east, p.north);
    game->message = "At " + p.name;
    return game->message.c_str();
}

// T (action 0) starts the guided walk, or skips to the next landmark; Shift+T (action 1) stops it. Returns what to tell the player.
EMSCRIPTEN_KEEPALIVE const char* pon_walk(int action) {
    if (!game || !game->stream) return "";
    ponderosa::GuidedWalk& walk = game->walk;
    const ponderosa::Walker& w = game->walker;
    const streetkit::StreamV2& s = *game->stream;
    if (action == 1) {
        if (!walk.active()) return "";
        walk.stop();
        game->message = "Guided walk stopped";
    } else if (game->places.empty()) {
        game->message = "There are no landmarks to walk to";
    } else if (!walk.active()) {
        walk.start(game->places, s.east(w.x), s.north(w.z));
        game->message = "Guided walk: " + std::to_string(game->places.size()) + " landmarks, nearest first. T skips one, Shift+T stops";
    } else if (walk.skip()) {
        game->message = "Skipped to " + game->places[walk.next()].name;
    } else {
        game->message = "That was the last landmark: the guided walk is over";
    }
    return game->message.c_str();
}

// The walk now, as JSON: whether it runs, "Next: <name>, 240 m ahead-left", and a one-off event (a landmark reached), cleared on read.
EMSCRIPTEN_KEEPALIVE const char* pon_walk_state() {
    if (!game || !game->stream) return "{}";
    std::string text;
    const bool active = game->walk.active();
    if (active) {
        const ponderosa::Walker& w = game->walker;
        const streetkit::StreamV2& s = *game->stream;
        const ponderosa::Landmark& target = game->places[game->walk.next()];
        const double east = s.east(w.x), north = s.north(w.z);
        text = ponderosa::nextText(target.name, ponderosa::placeDistance(target, east, north), ponderosa::turnToFace(w.yawDeg, east, north, target.east, target.north));
    }
    game->walkJson = std::string("{\"active\":") + (active ? "1" : "0") + ",\"text\":\"" + jsonText(text) + "\",\"event\":\"" + jsonText(game->event) + "\"}";
    game->event.clear();
    return game->walkJson.c_str();
}

// Moves the player to a spot, in the map's eastings and northings, for the page's bookmarks. flying is 0 on foot, 1 in the
// air, height metres above the ground. Returns 0 for a spot off the map. The tile may still have to arrive, so the player
// is set down on its ground a few frames later, as for a landmark or a street.
EMSCRIPTEN_KEEPALIVE int pon_travel(double east, double north, float yaw, float pitch, int flying, float height) {
    if (!game || !game->stream || !coveredAt(east, north)) return 0;
    ponderosa::Walker& w = game->walker;
    game->flying = flying != 0;
    moveTo(east, north);
    w.yawDeg = ponderosa::wrapDegrees(yaw);
    w.pitchDeg = std::clamp(pitch, -85.0f, 85.0f);
    game->settleHeight = game->flying ? std::max(height, 1.0f) : ponderosa::kEyeHeight;
    return 1;
}

EMSCRIPTEN_KEEPALIVE void pon_jump() {
    if (game && !game->flying) game->walker.jump();
}

EMSCRIPTEN_KEEPALIVE void pon_go_to_start() {
    if (!game || !game->stream) return;
    ponderosa::Walker& w = game->walker;
    w.x = game->startX;
    w.z = game->startZ;
    w.yawDeg = ponderosa::wrapDegrees(game->startYaw);
    w.pitchDeg = 0;
    w.hop = w.hopSpeed = 0;
    game->flying = false;
    w.eyeY = game->stream->groundAt(w.x, w.z) + ponderosa::kEyeHeight;
}

EMSCRIPTEN_KEEPALIVE int pon_toggle_fly() {
    if (!game || !game->stream) return 0;
    const streetkit::StreamV2& s = *game->stream;
    game->flying = !game->flying;
    if (game->flying) {
        game->walker.hop = game->walker.hopSpeed = 0;
        game->walker.eyeY += ponderosa::kFlyClearance;  // lift off at once
    } else {
        game->walker.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
    }
    return game->flying ? 1 : 0;
}

// The view distance, as the detail the stream refines to; it applies from the next frame.
EMSCRIPTEN_KEEPALIVE void pon_set_radius(float reach) {
    if (!game) return;
    game->reach = reach;
    if (game->stream) game->stream->setSseThreshold(sseFor(reach));
}

// The lamps, off for a comparison. Takes effect at the next look, a few frames on.
EMSCRIPTEN_KEEPALIVE void pon_set_lamps(int on) {
    if (game) game->night.setOn(on != 0);
}

// For the page's tests: how far night has come, and what the lamps put in a frame.
EMSCRIPTEN_KEEPALIVE const char* pon_night() {
    if (!game || !game->stream) return "{}";
    char text[200];
    std::snprintf(text, sizeof text, "{\"level\":%.3f,\"lamps\":%d,\"posts\":%d,\"points\":%d,\"lights\":%d}", static_cast<double>(game->night.level()),
                  static_cast<int>(game->stream->lamps().size()), static_cast<int>(game->night.items().size()),
                  static_cast<int>(game->night.points().size()), static_cast<int>(game->night.lights().size()));
    game->nightStatus = text;
    return game->nightStatus.c_str();
}

// For the page and its tests: where the player is and what is loaded.
EMSCRIPTEN_KEEPALIVE const char* pon_status() {
    if (!game || !game->stream) return "{}";
    const streetkit::StreamV2& s = *game->stream;
    const ponderosa::Walker& w = game->walker;
    char text[900];
    std::snprintf(text, sizeof text,
                  "{\"ready\":%d,\"x\":%.2f,\"y\":%.2f,\"z\":%.2f,\"yaw\":%.1f,\"pitch\":%.1f,\"flying\":%d,\"tiles\":%d,"
                  "\"meshes\":%d,\"loads\":%d,\"waiting\":%d,\"height\":%.1f,\"east\":%.2f,\"north\":%.2f,\"peakMeshes\":%d,"
                  "\"signs\":%d,\"failed\":%d,\"drawn\":%d,\"capacity\":%d,\"level\":%d,\"bytes\":%zu,\"subtrees\":%d,\"street\":\"",
                  game->ready ? 1 : 0, static_cast<double>(w.x), static_cast<double>(w.eyeY), static_cast<double>(w.z),
                  static_cast<double>(w.yawDeg), static_cast<double>(w.pitchDeg), game->flying ? 1 : 0, s.tileCount(), s.meshes(),
                  s.tilesFetched(), s.waiting(), static_cast<double>(w.eyeY + w.hop - s.groundAt(w.x, w.z)), s.east(w.x), s.north(w.z),
                  s.peakMeshes(), static_cast<int>(game->signs.labels().size()), s.failedTiles(), static_cast<int>(s.drawn().size()), s.drawCapacity(), s.levelAt(w.x, w.z), s.bytesFetched(), s.subtreesLoaded());
    game->status = text;
    game->status += jsonText(game->street) + "\"}";
    return game->status.c_str();
}

}  // extern "C"
