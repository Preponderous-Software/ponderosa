// Ponderosa in a browser: the same tiles, walker and stream as the desktop viewer, on Strata's web kit.
// The page (web/page.js) owns the input and the downloads and calls in here once a frame. Tiles are
// asked for one at a time (Module.onTileWanted) and handed back by pon_tile, so a city is fetched on demand.
#define STRATA_KIT_MAIN
#include "ponderosa.h"
#include "strata_kit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "landmarks.h"
#include "night_view.h"
#include "places_walk.h"
#include "sign_view.h"
#include "street_index.h"
#include "tile.h"
#include "tile_stream.h"
#include "walker.h"

namespace {

// Tiles load at most this often once the player is on the map, so one upload at a time shows as a small hitch.
constexpr double kLoadGapSeconds = 0.12;
// Metres around the start that must be on the GPU before the page shows the map.
constexpr float kReadyRadius = 150.0f;

struct Game {
    ponderosa::Manifest manifest;
    ponderosa::TileKey origin;
    std::unique_ptr<ponderosa::Stream> stream;
    ponderosa::Walker walker;
    std::map<ponderosa::TileKey, ponderosa::Tile> arrived;  // downloaded, not uploaded yet
    std::set<ponderosa::TileKey> asked;
    bool placed = false, flying = false, ready = false;
    double sinceLoad = 1;
    float startX = 0, startZ = 0;
    float camera[6] = {};
    std::string status, nightStatus;
    ponderosa::SignView signs;
    streetkit::NightView night;
    float startYaw = 90;
    float radius = 400;
    int signFrames = 0, pruneFrames = 0;
    // The Places panel (G) and the guided walk (T), as on the desktop: the landmarks the tiles cover, and the walk's logic.
    std::vector<ponderosa::Landmark> places;
    ponderosa::GuidedWalk walk;
    std::string placesJson, walkJson, message, event;
    // The far terrain (overview.bin), drawn under the tiles: it must outlive the stream. Empty on a site without one.
    ponderosa::Overview overview;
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

EM_JS(void, pon_request_tile, (int ix, int iy), { if (Module.onTileWanted) Module.onTileWanted(ix, iy); });

ponderosa::TileFetch fetchTile(ponderosa::TileKey k, ponderosa::Tile& out, std::string*) {
    auto got = game->arrived.find(k);
    if (got != game->arrived.end()) {
        out = std::move(got->second);
        game->arrived.erase(got);
        game->asked.erase(k);
        return ponderosa::TileFetch::Ready;
    }
    if (game->asked.insert(k).second) pon_request_tile(k.ix, k.iy);
    return ponderosa::TileFetch::Pending;
}

// Forgets the tiles asked for or downloaded that the player has since left behind, so they are asked for afresh on the way back.
void pruneAsked() {
    game->pruneFrames = 0;
    const ponderosa::Stream& s = *game->stream;
    const double east = s.east(game->walker.x), north = s.north(game->walker.z);
    const double reach = game->radius + 200;
    for (auto it = game->asked.begin(); it != game->asked.end();) {
        if (ponderosa::tileDistance(*it, east, north, game->manifest.tileSize) > reach) {
            game->arrived.erase(*it);
            it = game->asked.erase(it);
        } else {
            ++it;
        }
    }
}

void makeStream(StrataEngine* engine, float radius) {
    ponderosa::StreamConfig config;
    config.loadRadius = radius;
    config.unloadRadius = radius + 200;
    game->stream = std::make_unique<ponderosa::Stream>(engine, game->manifest, game->origin, config, fetchTile);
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

bool startLoaded() {
    const ponderosa::Stream& s = *game->stream;
    const double east = s.east(game->startX), north = s.north(game->startZ);
    for (const ponderosa::TileKey& k : game->manifest.tiles) {
        if (ponderosa::tileDistance(k, east, north, game->manifest.tileSize) > kReadyRadius) continue;
        const float cx = s.offsetX(k) + game->manifest.tileSize * 0.5f, cz = s.offsetZ(k) + game->manifest.tileSize * 0.5f;
        if (!s.walkable(cx, cz)) return false;
    }
    return true;
}

}  // namespace

void strata_kit_configure(strata_kit::Options& o) {
    o.name = "ponderosa";
    o.fovDegrees = 70.0f;
    o.nearPlane = 0.1f;
    o.farPlane = 1600.0f;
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
    const auto& trees = game->stream->treesNear(viewer.x, viewer.z, ponderosa::treeReach(above) * share);
    h.items.insert(h.items.end(), trees.begin(), trees.end());
    const auto& signs = game->signs.items();
    h.items.insert(h.items.end(), signs.begin(), signs.end());
    for (const ponderosa::SignView::Label& l : game->signs.labels()) h.label(l.at[0], l.at[1], l.at[2], l.text.c_str(), ponderosa::kSignPixels);
    const streetkit::NightView& night = game->night;
    h.items.insert(h.items.end(), night.items().begin(), night.items().end());
    h.points.insert(h.points.end(), night.points().begin(), night.points().end());
    for (const StrataPointLight& l : night.lights()) h.light(l);
    float moonlight[3];
    night.lift(moonlight);
    h.ambientLift = {moonlight[0], moonlight[1], moonlight[2]};
    h.meshes = game->stream->meshes();
}

extern "C" {

// The manifest's text, once the engine exists. Returns 0 when it cannot be read.
EMSCRIPTEN_KEEPALIVE int pon_start(const char* manifestText, float radius) {
    game = new Game;
    if (!ponderosa::parseManifest(manifestText, "tiles", game->manifest)) return 0;
    const ponderosa::Manifest& m = game->manifest;
    double east = m.startEast, north = m.startNorth;
    // The map's start point can be inside a building: begin a little way down the nearest street, facing along it.
    ponderosa::startAlongStreet(m.streets, east, north, game->startYaw);
    game->origin = {static_cast<int>(std::floor(east / m.tileSize)), static_cast<int>(std::floor(north / m.tileSize))};
    game->startX = static_cast<float>(east - game->origin.ix * static_cast<double>(m.tileSize));
    game->startZ = static_cast<float>((game->origin.iy + 1) * static_cast<double>(m.tileSize) - north);
    game->walker.x = game->startX;
    game->walker.z = game->startZ;
    game->walker.yawDeg = ponderosa::wrapDegrees(game->startYaw);
    game->radius = radius;
    makeStream(strata_kit::host().engine, radius);
    return 1;
}

// A tile's bytes, downloaded and unpacked by the page. Returns 0 when they are not a tile.
EMSCRIPTEN_KEEPALIVE int pon_tile(int ix, int iy, const uint8_t* bytes, int size) {
    if (!game) return 0;
    // A tile the player walked away from while it downloaded is not kept: nothing would ever take it out of `arrived`.
    if (!game->asked.count({ix, iy})) return 1;
    ponderosa::Tile tile;
    std::string why;
    if (!ponderosa::parseTile(bytes, static_cast<size_t>(size), tile, &why)) {
        std::fprintf(stderr, "ponderosa: tile %d %d: %s\n", ix, iy, why.c_str());
        return 0;
    }
    game->arrived[{ix, iy}] = std::move(tile);
    return 1;
}

// Whether a tile asked for is still wanted: the player has not moved out of its reach while it waited in the page's queue.
EMSCRIPTEN_KEEPALIVE int pon_tile_wanted(int ix, int iy) {
    if (!game || !game->stream || !game->asked.count({ix, iy})) return 0;
    const ponderosa::Walker& w = game->walker;
    const ponderosa::Stream& s = *game->stream;
    return ponderosa::tileDistance({ix, iy}, s.east(w.x), s.north(w.z), game->manifest.tileSize) <= game->radius + 200 ? 1 : 0;
}

// The overview file's bytes, unpacked by the page. Returns 0 when they are not an overview or Strata refuses them.
EMSCRIPTEN_KEEPALIVE int pon_overview(const uint8_t* bytes, int size) {
    if (!game || !game->stream) return 0;
    std::string why;
    ponderosa::Overview o;
    if (!ponderosa::parseOverview(bytes, static_cast<size_t>(size), o, &why)) {
        std::fprintf(stderr, "ponderosa: overview: %s\n", why.c_str());
        return 0;
    }
    game->overview = std::move(o);
    return game->stream->showOverview(game->overview) ? 1 : 0;
}

// Streets whose names hold every word of the query, best first, as JSON ["Mountain Ave", ...]. At most 30.
EMSCRIPTEN_KEEPALIVE const char* pon_search_streets(const char* query) {
    if (!game) return "[]";
    if (!game->spotsMade) {
        game->streetSpots = ponderosa::streetSpots(game->manifest.streets);
        game->spotsMade = true;
    }
    game->found.clear();
    for (size_t i : ponderosa::matchStreets(game->streetSpots, query, 400)) {
        const ponderosa::StreetSpot& s = game->streetSpots[i];
        const int tx = static_cast<int>(std::floor(s.east / game->manifest.tileSize)), ty = static_cast<int>(std::floor(s.north / game->manifest.tileSize));
        if (game->manifest.has({tx, ty}) && game->found.size() < 30) game->found.push_back(i);
    }
    game->foundJson = "[";
    for (size_t k = 0; k < game->found.size(); ++k) game->foundJson += (k ? ",\"" : "\"") + jsonText(game->streetSpots[game->found[k]].name) + "\"";
    game->foundJson += "]";
    return game->foundJson.c_str();
}

// Goes to the k-th street of the last search, facing along it. Returns its name.
EMSCRIPTEN_KEEPALIVE const char* pon_go_to_street(int k) {
    if (!game || !game->stream || k < 0 || static_cast<size_t>(k) >= game->found.size()) return "";
    const ponderosa::StreetSpot& p = game->streetSpots[game->found[static_cast<size_t>(k)]];
    ponderosa::Walker& w = game->walker;
    game->settleHeight = game->flying ? w.eyeY - game->stream->groundAt(w.x, w.z) : ponderosa::kEyeHeight;
    w.x = static_cast<float>(p.east - game->origin.ix * static_cast<double>(game->manifest.tileSize));
    w.z = static_cast<float>((game->origin.iy + 1) * static_cast<double>(game->manifest.tileSize) - p.north);
    w.yawDeg = ponderosa::wrapDegrees(p.yawDeg);
    w.hop = w.hopSpeed = 0;
    game->settling = true;
    game->message = "On " + p.name;
    return game->message.c_str();
}

// One frame of play. Returns the six floats the kit's camera takes.
EMSCRIPTEN_KEEPALIVE const float* pon_step(float dt, float ahead, float right, float up, int run, float dyaw, float dpitch) {
    if (!game || !game->stream) return nullptr;
    ponderosa::Stream& s = *game->stream;
    ponderosa::Walker& w = game->walker;
    game->sinceLoad += dt;
    if (!game->ready || game->sinceLoad >= kLoadGapSeconds) {
        const int before = s.loads();
        if (!s.update(w.x, w.z, 1)) return nullptr;
        if (s.loads() != before) game->sinceLoad = 0;
    }
    if (++game->pruneFrames >= 60) pruneAsked();
    if (!game->placed && s.walkable(w.x, w.z) && startLoaded()) {
        // Only once everything nearby has loaded: a building in a tile still on its way cannot be stepped out of.
        w.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
        w.eyeY = s.groundAt(w.x, w.z) + ponderosa::kEyeHeight;
        game->startX = w.x;  // R comes back here
        game->startZ = w.z;
        game->placed = true;
    }
    if (!game->ready && game->placed && startLoaded()) game->ready = true;
    w.look(dyaw, dpitch);
    if (game->settling && s.walkable(w.x, w.z)) {  // the tile of a place just gone to has come in: stand on its ground
        if (!game->flying) w.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
        w.eyeY = s.groundAt(w.x, w.z) + game->settleHeight;
        game->settling = false;
    }
    if (s.walkable(w.x, w.z)) {  // false for a moment after a lost context, while tiles come back
        auto walkable = [&](float x, float z) { return s.walkable(x, z); };
        if (game->flying) {
            w.fly(walkable, [&](float x, float z) { return s.groundAt(x, z); }, ahead, right, up, run != 0, dt, ponderosa::kFlySpeed);
        } else {
            w.step(s.solids(), walkable, ahead, right, run != 0, dt, ponderosa::kWalkSpeed);
            const float target = s.groundAt(w.x, w.z) + ponderosa::kEyeHeight;
            w.eyeY += (target - w.eyeY) * std::min(1.0f, dt * 10.0f);
            w.stepHop(dt);
        }
    }
    if (game->placed && game->signFrames % streetkit::kNightLooks == 0) {
        const strata_kit::Host& h = strata_kit::host();
        game->night.setSun(h.sunElevation);  // the page moves the sun through the kit
        game->night.update(s, w, game->flying, static_cast<size_t>(h.tier().maxLights));
    }
    if (game->walk.active() && !game->settling) {
        const int reached = game->walk.update(game->places, s.east(w.x), s.north(w.z));
        if (reached >= 0) {
            game->event = "Reached " + game->places[static_cast<size_t>(reached)].name;
            if (game->walk.active()) game->event += ". Next: " + game->places[game->walk.next()].name;
            else game->event += ": the guided walk is over";
        }
    }
    game->night.tick(dt);
    if (game->placed && game->signFrames++ % 15 == 0) game->signs.update(game->manifest.streets, s, w, game->flying);
    aimCamera();
    return game->camera;
}

// The landmarks file (data/start-landmarks.csv) and the map's EPSG code. Keeps the ones the tiles cover. Returns how many.
EMSCRIPTEN_KEEPALIVE int pon_set_landmarks(const char* csv, int epsg) {
    if (!game) return 0;
    game->places.clear();
    game->walk.stop();
    const int zone = ponderosa::utmZoneOfEpsg(epsg);
    if (zone == 0) return 0;
    const float size = game->manifest.tileSize;
    for (const ponderosa::Landmark& m : ponderosa::landmarksFromCsv(csv, zone))
        if (game->manifest.has({static_cast<int>(std::floor(m.east / size)), static_cast<int>(std::floor(m.north / size))})) game->places.push_back(m);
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
    ponderosa::Walker& w = game->walker;
    ponderosa::Stream& s = *game->stream;
    game->settleHeight = game->flying ? w.eyeY - s.groundAt(w.x, w.z) : ponderosa::kEyeHeight;
    w.x = static_cast<float>(p.east - game->origin.ix * static_cast<double>(game->manifest.tileSize));
    w.z = static_cast<float>((game->origin.iy + 1) * static_cast<double>(game->manifest.tileSize) - p.north);
    w.hop = w.hopSpeed = 0;
    game->settling = true;
    game->message = "At " + p.name;
    return game->message.c_str();
}

// T (action 0) starts the guided walk, or skips to the next landmark; Shift+T (action 1) stops it. Returns what to tell the player.
EMSCRIPTEN_KEEPALIVE const char* pon_walk(int action) {
    if (!game || !game->stream) return "";
    ponderosa::GuidedWalk& walk = game->walk;
    const ponderosa::Walker& w = game->walker;
    const ponderosa::Stream& s = *game->stream;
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
        const ponderosa::Stream& s = *game->stream;
        const ponderosa::Landmark& target = game->places[game->walk.next()];
        const double east = s.east(w.x), north = s.north(w.z);
        text = ponderosa::nextText(target.name, ponderosa::placeDistance(target, east, north), ponderosa::turnToFace(w.yawDeg, east, north, target.east, target.north));
    }
    game->walkJson = std::string("{\"active\":") + (active ? "1" : "0") + ",\"text\":\"" + jsonText(text) + "\",\"event\":\"" + jsonText(game->event) + "\"}";
    game->event.clear();
    return game->walkJson.c_str();
}

// Moves the player to a spot, in manifest eastings and northings, for the page's bookmarks. flying is 0 on foot, 1 in the
// air, height metres above the ground. Returns 0 for a spot off the map. The tile may still have to arrive, so the player
// is set down on its ground a few frames later, as for a landmark or a street.
EMSCRIPTEN_KEEPALIVE int pon_travel(double east, double north, float yaw, float pitch, int flying, float height) {
    if (!game || !game->stream) return 0;
    const double size = game->manifest.tileSize;
    if (!game->manifest.has({static_cast<int>(std::floor(east / size)), static_cast<int>(std::floor(north / size))})) return 0;
    ponderosa::Walker& w = game->walker;
    w.x = static_cast<float>(east - game->origin.ix * size);
    w.z = static_cast<float>((game->origin.iy + 1) * size - north);
    w.yawDeg = ponderosa::wrapDegrees(yaw);
    w.pitchDeg = std::clamp(pitch, -85.0f, 85.0f);
    w.hop = w.hopSpeed = 0;
    game->flying = flying != 0;
    game->settleHeight = game->flying ? std::max(height, 1.0f) : ponderosa::kEyeHeight;
    game->settling = true;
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
    ponderosa::Stream& s = *game->stream;
    game->flying = !game->flying;
    if (game->flying) {
        game->walker.hop = game->walker.hopSpeed = 0;
        game->walker.eyeY += ponderosa::kFlyClearance;  // lift off at once
    } else {
        game->walker.clearOfBuildings(s.solids(), [&](float x, float z) { return s.walkable(x, z); });
    }
    return game->flying ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void pon_set_radius(float radius) {
    if (game && game->stream) {
        game->radius = radius;
        game->stream->setLoadRadius(radius);
    }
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
    const ponderosa::Stream& s = *game->stream;
    const ponderosa::Walker& w = game->walker;
    char text[800];
    std::snprintf(text, sizeof text,
                  "{\"ready\":%d,\"x\":%.2f,\"y\":%.2f,\"z\":%.2f,\"yaw\":%.1f,\"pitch\":%.1f,\"flying\":%d,\"tiles\":%d,"
                  "\"meshes\":%d,\"loads\":%d,\"unloads\":%d,\"waiting\":%d,\"height\":%.1f,\"signs\":%d,\"east\":%.2f,\"north\":%.2f,\"overview\":%d,\"arrived\":%d,\"peakMeshes\":%d,\"street\":\"",
                  game->ready ? 1 : 0, static_cast<double>(w.x), static_cast<double>(w.eyeY), static_cast<double>(w.z),
                  static_cast<double>(w.yawDeg), static_cast<double>(w.pitchDeg), game->flying ? 1 : 0, s.tileCount(), s.meshes(),
                  s.loads(), s.unloads(), s.waiting(), static_cast<double>(w.eyeY + w.hop - s.groundAt(w.x, w.z)),
                  static_cast<int>(game->signs.labels().size()), s.east(w.x), s.north(w.z), game->overview.empty() ? 0 : 1,
                  static_cast<int>(game->arrived.size()), s.peakMeshes());
    game->status = text;
    game->status += game->signs.street() + "\"}";
    return game->status.c_str();
}

}  // extern "C"
