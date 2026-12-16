// Unit tests for everything that needs no GPU: the tile and manifest readers, streaming and walking.
#include <algorithm>
#include <cmath>
#include <set>
#include <vector>
#include <cstdio>
#include <chrono>
#include <string>
#include <thread>

#include <fstream>
#include <sstream>
#include "gamepad.h"
#include "load_pacer.h"
#include "big_map.h"
#include "landmarks.h"
#include "places_walk.h"
#include "ponderosa.h"
#include "script.h"
#include "settings.h"
#include "start_map.h"
#include "spot_panels.h"
#include "street_index.h"
#include "streaming.h"
#include "tile.h"
#include "tile_reader.h"
#include "ui_scale.h"
#include "walker.h"

static int failures = 0;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            ++failures;                                                         \
        }                                                                       \
    } while (0)

using ponderosa::TileKey;

static std::vector<TileKey> grid(int across) {
    std::vector<TileKey> out;
    for (int y = 0; y < across; ++y) {
        for (int x = 0; x < across; ++x) out.push_back({x, y});
    }
    return out;
}

static bool has(const std::vector<TileKey>& v, TileKey k) { return std::find(v.begin(), v.end(), k) != v.end(); }

static void testStreetSearch() {
    streetkit::Streets streets;
    streets.addName(0, "Mountain Ave");
    streets.addName(1, "Mulberry St");
    streets.addName(2, "Old Mountain Rd");
    streets.addName(3, "");
    streets.roads.push_back({0, {0, 0, 100, 0}});            // 100 m long: its middle is at 50, 0
    streets.roads.push_back({0, {0, 500, 0, 700, 100, 700}}); // 300 m, and longer: its middle is 150 m along
    streets.roads.push_back({1, {1000, 1000, 1000, 1100}});
    streets.roads.push_back({2, {5, 5, 9, 9}});
    streets.roads.push_back({3, {1, 1, 2, 2}});               // no name: not offered
    streets.roads.push_back({7, {1, 1, 2, 2}});               // a name that does not exist: not offered
    streets.roads.push_back({1, {3, 3}});                     // too short to be a road
    const std::vector<ponderosa::StreetSpot> spots = ponderosa::streetSpots(streets);
    CHECK(spots.size() == 3 && spots[0].name == "Mountain Ave" && spots[1].name == "Mulberry St" && spots[2].name == "Old Mountain Rd");
    CHECK(std::fabs(spots[0].east - 0) < 1e-9 && std::fabs(spots[0].north - 650) < 1e-9);  // the longer piece, halfway along
    CHECK(std::fabs(spots[1].east - 1000) < 1e-9 && std::fabs(spots[1].north - 1050) < 1e-9);
    CHECK(std::fabs(spots[0].yawDeg) < 1e-4 && std::fabs(spots[2].yawDeg - 45) < 1e-4);  // facing along the street: north, north-east
    CHECK(ponderosa::streetSpots(streetkit::Streets{}).empty());
    // Matching: case does not matter, every word must be in the name, and names that start with it come first.
    CHECK(ponderosa::matchStreets(spots, "", 10).empty() && ponderosa::matchStreets(spots, "   ", 10).empty());
    const std::vector<size_t> m = ponderosa::matchStreets(spots, "MOUNT", 10);
    CHECK(m.size() == 2 && m[0] == 0 && m[1] == 2);
    CHECK(ponderosa::matchStreets(spots, "m", 10) == std::vector<size_t>({0, 1, 2}));  // two start with M, the third only has one inside
    CHECK(ponderosa::matchStreets(spots, "m", 2) == std::vector<size_t>({0, 1}));
    CHECK(ponderosa::matchStreets(spots, "o", 10) == std::vector<size_t>({2, 0}));  // starts with O first, then has one inside
    CHECK(ponderosa::matchStreets(spots, "old rd", 10) == std::vector<size_t>{2});
    CHECK(ponderosa::matchStreets(spots, "mountain zzz", 10).empty() && ponderosa::matchStreets(spots, "nothing", 10).empty());
    const std::vector<size_t> inner = ponderosa::matchStreets(spots, "ntain", 10);
    CHECK(inner.size() == 2);
}

static void testTimePresets() {
    CHECK(std::string(ponderosa::timePreset(1).name) == "Dawn" && std::string(ponderosa::timePreset(4).name) == "Night");
    CHECK(ponderosa::timePreset(2).fraction == 0.5f && ponderosa::timePreset(0).fraction == ponderosa::timePreset(1).fraction);
    for (int k = 1; k <= 4; ++k) CHECK(ponderosa::timePreset(k).fraction >= 0 && ponderosa::timePreset(k).fraction < 1);
    CHECK(ponderosa::timePreset(1).fraction < ponderosa::timePreset(2).fraction && ponderosa::timePreset(2).fraction < ponderosa::timePreset(3).fraction);
    // Every help line fits the fixed panel: 33 characters, and as many lines as the panel is tall.
    int lines = 0;
    std::istringstream help(ponderosa::kHelpText);
    for (std::string line; std::getline(help, line); ++lines) CHECK(line.size() <= 33);
    CHECK(lines == 25);
    CHECK(std::string(ponderosa::kHelpText).find("large map") != std::string::npos);  // Shift+M is listed, not only in a status line
}

// The README's Controls table is the help panel, word for word: a key renamed in one place fails here until the other follows.
static void testSpotPanels() {
    using namespace ponderosa;
    const std::vector<StreetSpot> spots = {{"Linden Court", 1, 2, 0}, {"Linden Street", 3, 4, 90}, {"Mountain Ave", 5, 6, 180}};
    SpotPanels p;
    CHECK(p.open() == SpotKind::None);
    p.openStreets(&spots);
    CHECK(p.open() == SpotKind::Streets && p.rows().size() == 1 && p.rows()[0].kind == SpotRow::Message && p.rows()[0].text == "Type part of a street name");
    CHECK(p.key(kPanelEnter, false).kind == SpotAction::None);  // a message row goes nowhere
    p.text("lin");
    CHECK(p.query() == "lin" && p.rows().size() == 2 && p.title() == "Street: lin_");
    p.text("den st$");  // $ is not kept
    CHECK(p.query() == "linden st" && p.rows().size() == 1 && p.rows()[0].text == "Linden Street");
    SpotAction go = p.key(kPanelEnter, false);
    CHECK(go.kind == SpotAction::GoStreet && go.index == 1 && go.name == "Linden Street");
    p.key(kPanelBackspace, false);
    p.key(kPanelBackspace, false);
    CHECK(p.rows().size() == 2 && p.selected() == 0);
    p.key(kPanelDown, false);
    CHECK(p.selected() == 1 && p.click(0).kind == SpotAction::GoStreet && p.selected() == 0);
    p.text("zzz");
    CHECK(p.rows().size() == 1 && p.rows()[0].text == "No street matches");
    CHECK(p.key(kPanelEscape, false).kind == SpotAction::Close && p.open() == SpotKind::None);
    // Only six are listed, and the hint says how many match.
    std::vector<StreetSpot> many;
    for (int i = 0; i < 9; ++i) many.push_back({"Oak " + std::to_string(i), 0, 0, 0});
    p.openStreets(&many);
    p.text("oak");
    CHECK(p.rows().size() == kStreetRows && p.hint().find("6 of 9 match") == 0);
    p.close();

    // Bookmarks: a Save row first, then each, delete and undo.
    std::vector<Bookmark> marks = {{1, 10, 20, 90}, {3, 30, 40, 180}};
    p.openBookmarks(&marks, [](const Bookmark& b) { return "Bookmark " + std::to_string(b.number) + " near X"; });
    std::vector<SpotRow> rows = p.rows();
    CHECK(rows.size() == 3 && rows[0].kind == SpotRow::Save && rows[1].text == "Bookmark 1 near X" && rows[2].text == "Bookmark 3 near X");
    CHECK(p.title() == "Bookmarks: 2 of 20" && p.key(kPanelEnter, false).kind == SpotAction::Save);
    p.key(kPanelDown, false);
    SpotAction d = p.key(kPanelX, false);
    CHECK(d.kind == SpotAction::Deleted && d.index == 0 && marks.size() == 1 && marks[0].number == 3 && p.canUndo());
    CHECK(p.rows().back().kind == SpotRow::Undo && p.rows().back().text == "Undo: put back Bookmark 1");
    // A clean run of the same: delete one, undo it, order and numbers back.
    marks = {{1, 10, 20, 90}, {3, 30, 40, 180}};
    p.openBookmarks(&marks, nullptr);
    p.key(kPanelDown, false);
    CHECK(p.key(kPanelDelete, false).kind == SpotAction::Deleted && marks.size() == 1);
    SpotAction u = p.key(kPanelU, false);
    CHECK(u.kind == SpotAction::Undone && u.name == "Bookmark 1" && marks.size() == 2 && marks[0].number == 1 && marks[1].number == 3 && !p.canUndo());
    CHECK(p.key(kPanelU, false).kind == SpotAction::None);  // nothing left to undo
    // Closing settles a delete; saving settles it too.
    p.key(kPanelDown, false);
    p.key(kPanelX, false);
    CHECK(p.canUndo());
    p.close();
    CHECK(!p.canUndo());
    p.openBookmarks(&marks, nullptr);
    p.key(kPanelDown, false);
    p.key(kPanelX, false);
    marks.push_back({2, 0, 0, 0});
    p.saved();
    CHECK(!p.canUndo() && p.selected() == marks.size());
    // The list holds twenty: the Save row says so and goes nowhere, and an undo cannot overfill it.
    marks.clear();
    for (int n = 1; n <= kMaxBookmarks; ++n) marks.push_back({n, 0, 0, 0});
    p.openBookmarks(&marks, nullptr);
    CHECK(p.rows()[0].text == "Full: delete one to save another" && p.key(kPanelS, false).kind == SpotAction::Full);
    p.key(kPanelDown, false);
    p.key(kPanelX, false);
    marks.push_back({1, 0, 0, 0});  // the freed number taken again
    CHECK(p.key(kPanelU, false).kind == SpotAction::Full);
    CHECK(p.key(kPanelK, false).kind == SpotAction::Close);
    // A held key does not repeat an action, but an arrow does move.
    p.openBookmarks(&marks, nullptr);
    CHECK(p.key(kPanelEnter, true).kind == SpotAction::None);
    p.key(kPanelDown, true);
    CHECK(p.selected() == 1);
}

static void testReadmeControlsMatchHelp() {
    std::ifstream in(std::string(PONDEROSA_SOURCE_DIR) + "/README.md");
    CHECK(in.good());
    std::vector<std::string> readme;
    bool inside = false;
    for (std::string line; std::getline(in, line);) {
        if (line.find("<!-- controls:end -->") != std::string::npos) inside = false;
        if (inside && line.rfind("| ", 0) == 0 && line != "| Key | What it does |") readme.push_back(line);
        if (line.find("<!-- controls:begin -->") != std::string::npos) inside = true;
    }
    std::vector<std::string> help;
    std::istringstream text(ponderosa::kHelpText);
    for (std::string line; std::getline(text, line);) {
        const size_t gap = line.find("  ");  // the key column ends at the first double space
        CHECK(gap != std::string::npos);
        if (gap == std::string::npos) continue;
        const size_t desc = line.find_first_not_of(' ', gap);
        help.push_back("| " + line.substr(0, gap) + " | " + line.substr(desc) + " |");
    }
    CHECK(readme.size() == help.size());
    for (size_t i = 0; i < std::min(readme.size(), help.size()); ++i) {
        if (readme[i] != help[i]) std::fprintf(stderr, "README controls row %zu: \"%s\" but the help says \"%s\"\n", i + 1, readme[i].c_str(), help[i].c_str());
        CHECK(readme[i] == help[i]);
    }
}

static void testLandmarks() {
    // The projection agrees with the map's own start point (40.5877, -105.0761 is UTM 13N 493560, 4492992).
    double e = 0, n = 0;
    ponderosa::utmForward(40.58770, -105.07610, 13, e, n);
    CHECK(std::fabs(e - 493560.2) < 1.0 && std::fabs(n - 4492992.3) < 1.0);
    ponderosa::utmForward(0, -105, 13, e, n);  // on the zone's central meridian and the equator
    CHECK(std::fabs(e - 500000) < 1e-6 && std::fabs(n) < 1e-6);
    CHECK(ponderosa::utmZoneOfEpsg(32613) == 13 && ponderosa::utmZoneOfEpsg(4326) == 0 && ponderosa::utmZoneOfEpsg(32661) == 0);
    const auto got = ponderosa::landmarksFromCsv(
        "# comment\nname,lat,lon,kind,source\n\nLibrary Park,40.58482,-105.07315,park,OpenStreetMap\r\n"
        "No Kind,40.5,-105.0\nBad Lat,north,-105,park,x\nOff Earth,95,-105,park,x\n,40.5,-105,park,x\nLast,40.59,-105.08,museum,a,b\n", 13);
    CHECK(got.size() == 2 && got[0].name == "Library Park" && got[0].kind == "park" && got[0].source == "OpenStreetMap");
    CHECK(got.size() == 2 && got[1].name == "Last" && got[1].source == "a,b" && got[0].east > 493000 && got[0].east < 494500 && got[0].north > 4492000);
    CHECK(ponderosa::landmarksFromCsv("", 13).empty());
    // The file the repository ships: every row is read, each one a public place with a kind, and all inside the tiled
    // area (UTM 13N 486000..502000 east, 4479500..4499000 north).
    std::ifstream in(std::string(PONDEROSA_SOURCE_DIR) + "/data/start-landmarks.csv");
    std::ostringstream text;
    text << in.rdbuf();
    const auto shipped = ponderosa::landmarksFromCsv(text.str(), 13);
    CHECK(shipped.size() >= 10 && shipped.size() <= 20);
    for (const auto& m : shipped) {
        CHECK(!m.kind.empty() && m.source == "OpenStreetMap");
        CHECK(m.east > 486000 && m.east < 502000 && m.north > 4479500 && m.north < 4499000);
    }
}

static void testStartMap() {
    using namespace ponderosa;
    // The world fits the rectangle whole, centred, with north up and a round trip through the screen.
    const MapView v = fitMap(10, 40, 400, 300, 1000, 5000, 2000, 3000);
    CHECK(v.scale == 0.1f && v.h == 300 && v.w == 200 && v.x == 110 && v.y == 40);
    CHECK(v.toX(1000) == v.x && v.toY(5000) == v.y && v.toY(2000) == v.y + v.h);
    CHECK(std::fabs(v.toEast(v.toX(1500.0)) - 1500) < 1e-3 && std::fabs(v.toNorth(v.toY(3333.0)) - 3333) < 1e-3);
    CHECK(v.contains(110, 40) && !v.contains(109, 100) && !v.contains(310, 100) && !v.contains(200, 340));
    // A two-colour overview: left half red, right half blue, drawn as one wide cell a row and nothing out of bounds.
    streetkit::Overview o;
    o.cols = o.rows = 41;
    o.cell = 10;
    o.east = 0;
    o.north = 400;
    o.heights.assign(41 * 41, 0);
    for (int r = 0; r < 41; ++r)
        for (int c = 0; c < 41; ++c) {
            const size_t i = (static_cast<size_t>(r) * 41 + static_cast<size_t>(c)) * 3;
            o.colors.push_back(c < 20 ? 200 : 10);
            o.colors.push_back(10);
            o.colors.push_back(c < 20 ? 10 : 200);
            (void)i;
        }
    const MapView ov = fitMap(0, 0, 100, 100, 0, 400, 400, 400);
    const auto cells = mapCells(o, ov, 10);
    CHECK(cells.size() == 20);  // ten rows of two runs
    for (const auto& c : cells) CHECK(c.x >= 0 && c.y >= 0 && c.x + c.w <= 100.001f && c.y + c.h <= 100.001f && c.w > 0);
    CHECK(cells[0].r > cells[0].b && cells[1].b > cells[1].r && cells[0].w > 30 && cells[0].w < 60);
    CHECK(mapCells(streetkit::Overview{}, ov, 10).empty());
    // The start screen's parts stay on the screen and clear of each other, wide, narrow and tiny.
    const WorldBox box{486000, 4499000, 16000, 19500};
    const int sizes[][2] = {{1280, 720}, {1920, 1080}, {800, 600}, {640, 360}, {480, 640}, {320, 240}};
    for (const auto& sz : sizes) {
        const StartLayout l = startLayout(sz[0], sz[1], box);
        const float W = static_cast<float>(sz[0]), H = static_cast<float>(sz[1]);
        CHECK(l.map.x >= 0 && l.map.y >= 0 && l.map.x + l.map.w <= W && l.map.y + l.map.h <= H);
        CHECK(l.listX >= 0 && l.listX + l.listW <= W && l.listY + l.listH <= H && l.listH > 0 && l.listRows() >= 1);
        const bool apart = l.map.x + l.map.w <= l.listX || l.map.y + l.map.h <= l.listY;
        CHECK(apart);
        CHECK(l.glyph >= 8 && l.footerGlyph >= 8 && l.footerY + l.footerGlyph <= H);
    }
    // The minimap: a grid-held centre, clamped size, and an arrow that points the way the player faces.
    CHECK(minimapSize(1280, 720) == 180 && minimapSize(320, 240) == 120 && minimapSize(3840, 2160) == 220);
    // A status line or strip wide enough to run under the minimap is lifted clear of it; a narrow one stays put.
    const float guidedNote = 68 * 16, shortNote = 20 * 16;  // "Guided walk: 13 landmarks, ... Shift+T stops" and "Back where you were"
    const float lift = aboveMinimap(1280, 720, (1280 - guidedNote) / 2, guidedNote, 720 - 48, 22);
    CHECK(lift + 22 <= 720 - 180 - 10);  // its bottom edge is above the minimap's top
    CHECK(aboveMinimap(1280, 720, (1280 - shortNote) / 2, shortNote, 720 - 48, 22) == 720 - 48);
    const MapView mv = minimapView(0, 0, 150, 493560.2, 4492992.3, 3);
    CHECK(std::fabs(mv.toX(493560.2) - 75) <= 1.5f && std::fabs(mv.toY(4492992.3) - 75) <= 1.5f);
    const MapView mv2 = minimapView(0, 0, 150, 493560.2 + 10, 4492992.3, 3);  // a few metres on: the same land, same cells
    CHECK(mv2.west == mv.west && mv2.north == mv.north);
    const auto north = headingArrow(100, 100, 0), east = headingArrow(100, 100, 90);
    CHECK(north.back().y < 100 && std::fabs(north.back().x + 2.5f - 100) < 0.01f && east.back().x > 100 && std::fabs(east.back().y + 2.5f - 100) < 0.01f);
    CHECK(startLayout(1280, 720, box).listRows() >= 15);  // Continue, Old Town and every shipped landmark fit at the usual size
}

static void testStreaming() {
    CHECK(ponderosa::tileDistance({0, 0}, 250, 250, 500) == 0);
    CHECK(std::fabs(ponderosa::tileDistance({1, 0}, 250, 250, 500) - 250) < 1e-9);
    CHECK(std::fabs(ponderosa::tileDistance({1, 1}, 400, 400, 500) - std::hypot(100.0, 100.0)) < 1e-9);

    ponderosa::StreamConfig c;
    c.loadRadius = 300;
    c.unloadRadius = 400;
    c.maxTiles = 60;
    const auto all = grid(10);
    // From nothing: the tile underfoot comes first, then only what is in range.
    auto p = ponderosa::planStreaming(all, {}, 2250, 2250, 500, c);
    CHECK(!p.load.empty() && p.load[0] == (TileKey{4, 4}));
    CHECK(p.load.size() == 5 && p.unload.empty());  // the tile and its four sides; corners are 353 m off
    CHECK(!has(p.load, {2, 4}));

    // Loaded tiles are not asked for again.
    std::set<TileKey> loaded(p.load.begin(), p.load.end());
    CHECK(ponderosa::planStreaming(all, loaded, 2250, 2250, 500, c).load.empty());

    // Hysteresis: a tile past the load radius but inside the unload radius stays, so an edge walk does not thrash.
    std::set<TileKey> one{{0, 0}};
    CHECK(ponderosa::planStreaming(all, one, 850, 250, 500, c).unload.empty());
    CHECK(has(ponderosa::planStreaming(all, one, 901, 250, 500, c).unload, {0, 0}));

    // The budget caps what loads, keeps the nearest, and counts tiles being unloaded as free.
    c.maxTiles = 2;
    p = ponderosa::planStreaming(all, {}, 2250, 2250, 500, c);
    CHECK(p.load.size() == 2 && p.load[0] == (TileKey{4, 4}));
    std::set<TileKey> full{{9, 9}, {4, 4}};
    p = ponderosa::planStreaming(all, full, 2250, 2250, 500, c);
    CHECK(p.unload.size() == 1 && p.load.size() == 1);

    // Off the data: nothing to load, and no crash.
    c.maxTiles = 60;
    CHECK(ponderosa::planStreaming(all, {}, -5000, -5000, 500, c).load.empty());
}

static ponderosa::Tile squareTile() {
    ponderosa::Tile t;
    t.key = {3, 7};
    t.size = 20;
    t.cell = 1;
    t.samples = 21;
    for (int r = -1; r <= 21; ++r) {
        for (int c = -1; c <= 21; ++c) t.heights.push_back(static_cast<float>(c) * 0.1f);
    }
    t.footprints.push_back({{8, 8, 12, 8, 12, 12, 8, 12}});
    t.trees.push_back({4, 0, 4, 9, 3, 0, 1, 0});
    return t;
}

static void testWalking() {
    const ponderosa::Tile t = squareTile();
    CHECK(std::fabs(t.heightAt(5, 5) - 0.5f) < 1e-5f);
    CHECK(std::fabs(t.heightAt(5.5f, 2) - 0.55f) < 1e-5f);
    ponderosa::Solids solids;
    solids.add(t, 100, 200);
    CHECK(solids.inside(110, 210) && !solids.inside(107, 210));
    auto anywhere = [](float, float) { return true; };

    {
        // Flight: over walls, toward the view, never into the ground, and only as far as the map goes.
        auto ground = [](float x, float) { return x * 0.01f; };
        auto mapped = [](float x, float) { return x < 1000.0f; };
        ponderosa::Walker f;
        f.x = 100;
        f.z = 210;
        f.eyeY = 50;
        f.yawDeg = 90;
        f.fly(mapped, ground, 1, 0, 0, false, 1.0f);
        CHECK(std::fabs(f.x - (100 + ponderosa::kFlySpeed)) < 1e-3f && std::fabs(f.eyeY - 50) < 1e-3f);
        CHECK(solids.inside(110, 210));  // the flight above went straight through this building
        f.fly(mapped, ground, 1, 0, 0, true, 1.0f);
        CHECK(std::fabs(f.x - (120 + ponderosa::kFlyFastSpeed)) < 1e-3f);
        f.fly(mapped, ground, 0, 1, 0, false, 1.0f);  // right of east is south
        CHECK(std::fabs(f.z - (210 + ponderosa::kFlySpeed)) < 1e-3f);
        f.pitchDeg = -45;  // diving goes down as well as along
        const float before = f.eyeY;
        f.fly(mapped, ground, 1, 0, 0, false, 0.5f);
        CHECK(f.eyeY < before);
        f.pitchDeg = 0;
        f.fly(mapped, ground, 0, 0, -1, true, 100.0f);
        CHECK(std::fabs(f.eyeY - (ground(f.x, f.z) + ponderosa::kFlyClearance)) < 1e-3f);
        f.fly(mapped, ground, 0, 0, 1, true, 100.0f);
        CHECK(std::fabs(f.eyeY - (ground(f.x, f.z) + ponderosa::kFlyCeiling)) < 1e-3f);
        f.fly(mapped, ground, 1, 0, 0, true, 100.0f);
        CHECK(f.x < 1000);  // the edge of the map stops a flight
        const float z0 = f.z;
        f.yawDeg = 135;  // and it can be slid along
        f.fly(mapped, ground, 1, 0, 0, false, 1.0f);
        CHECK(f.z > z0 && f.x < 1000);

        {
            // A jump rises about a metre, comes down, and cannot be repeated in the air.
            ponderosa::Walker j;
            j.jump();
            float top = 0;
            int frames = 0;
            for (; frames < 300 && (frames == 0 || j.hop > 0); ++frames) {
                if (frames == 10) j.jump();
                j.stepHop(1.0f / 60.0f);
                top = std::max(top, j.hop);
            }
            CHECK(top > 1.0f && top < 1.3f);
            CHECK(j.hop == 0 && j.hopSpeed == 0 && frames > 40 && frames < 70);
            j.jump();
            CHECK(j.hopSpeed == ponderosa::kJumpSpeed);
        }
        ponderosa::Walker quick;  // A chosen speed, and Shift scaling it.
        quick.x = 100;
        quick.yawDeg = 90;
        quick.fly(mapped, ground, 1, 0, 0, false, 1.0f, 200.0f);
        CHECK(std::fabs(quick.x - 300) < 1e-2f);
        quick.fly(mapped, ground, 1, 0, 0, true, 1.0f, 100.0f);
        CHECK(std::fabs(quick.x - 700) < 1e-2f);
        CHECK(ponderosa::stepViewRadius(700, 1) == 800.0f && ponderosa::stepViewRadius(700, -1) == 600.0f);
        CHECK(ponderosa::stepViewRadius(1500, 1) == ponderosa::kMaxViewRadius && ponderosa::stepViewRadius(200, -1) == ponderosa::kMinViewRadius);
        CHECK(ponderosa::stepViewRadius(733, 1) == 800.0f);  // a --radius between steps lands on one
        {
            // The longest view fits Strata's mesh limit anywhere on a full map, with nothing dropped by the budget.
            std::vector<ponderosa::TileKey> all;
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 40; ++x) all.push_back({x, y});
            ponderosa::StreamConfig longest;
            longest.loadRadius = ponderosa::kMaxViewRadius;
            longest.unloadRadius = ponderosa::kMaxViewRadius + 200;
            const auto plan = ponderosa::planStreaming(all, {}, 10000, 10000, 500, longest);
            size_t reach = 0;
            for (const auto& k : all) reach += ponderosa::tileDistance(k, 10000, 10000, 500) <= ponderosa::kMaxViewRadius;
            CHECK(reach <= static_cast<size_t>(longest.maxTiles) && plan.load.size() == reach);
        }
        CHECK(ponderosa::stepFov(70, 1) == 75.0f && ponderosa::stepFov(110, 1) == ponderosa::kMaxFov && ponderosa::stepFov(40, -1) == ponderosa::kMinFov);
        {
            // Settings come back as they went in, and a bad file cannot do harm.
            ponderosa::Settings chosen;
            chosen.flySpeed = 152.59f;
            chosen.viewRadius = 1200;
            chosen.sensitivity = 0.075f;
            chosen.fov = 95;
            chosen.panel = false;
            chosen.invertLook = true;
            chosen.minimap = false;
            const ponderosa::Settings back = ponderosa::parseSettings(ponderosa::formatSettings(chosen));
            CHECK(std::fabs(back.flySpeed - chosen.flySpeed) < 0.01f && back.viewRadius == 1200 && back.fov == 95 && !back.panel);
            CHECK(std::fabs(back.sensitivity - chosen.sensitivity) < 0.001f && back.invertLook && !back.minimap);
            CHECK(ponderosa::parseSettings("panel 0\n").minimap);  // an old file keeps the minimap on
            const ponderosa::Settings bad = ponderosa::parseSettings("fly_speed 99999\nfov banana\nmystery 3\nview_radius -5\n");
            CHECK(bad.flySpeed == ponderosa::kMaxFlySpeed && bad.fov == 70 && bad.viewRadius == ponderosa::kMinViewRadius);
            CHECK(ponderosa::parseSettings("").flySpeed == 20);
            // Where the last run ended: kept with the view, absent from old files, and never half a position.
            CHECK(!back.hasSpot && ponderosa::formatSettings(chosen).find("last_") == std::string::npos);
            CHECK(!ponderosa::parseSettings("fly_speed 30\npanel 0\n").hasSpot);
            chosen.hasSpot = true;
            chosen.spotEast = -1234.5f;
            chosen.spotNorth = 987.6f;
            chosen.spotYaw = 271.5f;
            chosen.spotPitch = -12.5f;
            chosen.spotFlying = true;
            chosen.spotAltitude = 85;
            const ponderosa::Settings kept = ponderosa::parseSettings(ponderosa::formatSettings(chosen));
            CHECK(kept.hasSpot && std::fabs(kept.spotEast + 1234.5f) < 0.06f && std::fabs(kept.spotNorth - 987.6f) < 0.06f);
            CHECK(kept.spotYaw == 271.5f && kept.spotPitch == -12.5f && kept.spotFlying && kept.spotAltitude == 85 && kept.fov == 95);
            CHECK(std::fabs(ponderosa::parseSettings("last_east 1\nlast_north 2\nlast_yaw -89.7\n").spotYaw - 270.3f) < 0.01f);  // an old file's negative bearing
            CHECK(!ponderosa::parseSettings("last_east 5\n").hasSpot && !ponderosa::parseSettings("last_east 5\nlast_north x\n").hasSpot);
            CHECK(ponderosa::parseSettings("last_east 1e30\nlast_north -1e30\nlast_pitch 400\n").spotEast == ponderosa::kMaxSpotOffset);
            CHECK(ponderosa::parseSettings("last_east 1\nlast_north 2\nlast_pitch 400\n").spotPitch == 89.0f);
            // Bookmarks: kept in number order, whole or not at all, and absent from old files.
            CHECK(ponderosa::parseSettings("fly_speed 30\nlast_east 1\nlast_north 2\n").bookmarks.empty() && back.bookmarks.empty());
            CHECK(ponderosa::formatSettings(chosen).find("mark") == std::string::npos);
            chosen.bookmarks = {{2, 10.5f, -20.5f, 90}, {7, -300, 400, 359.5f}};
            const ponderosa::Settings marked = ponderosa::parseSettings(ponderosa::formatSettings(chosen));
            CHECK(marked.bookmarks.size() == 2 && marked.bookmarks[0].number == 2 && marked.bookmarks[1].number == 7);
            CHECK(std::fabs(marked.bookmarks[0].east - 10.5f) < 0.06f && std::fabs(marked.bookmarks[0].north + 20.5f) < 0.06f && marked.bookmarks[0].yaw == 90);
            CHECK(std::fabs(marked.bookmarks[1].east + 300) < 0.06f && std::fabs(marked.bookmarks[1].yaw - 359.5f) < 0.06f);
            CHECK(marked.hasSpot && marked.fov == 95);  // the rest of the file is read as before
            const ponderosa::Settings odd = ponderosa::parseSettings(
                "mark1_east 5\nmark2_east 1\nmark2_north 2\nmark3_north 9\nmark0_east 1\nmark0_north 1\nmark21_east 1\nmark21_north 1\nmarkx_east 1\n"
                "mark4_east 1e30\nmark4_north 2\nmark4_yaw 725\nmark4_colour 3\nmark5_east banana\nmark5_north 3\n");
            CHECK(odd.bookmarks.size() == 2 && odd.bookmarks[0].number == 2 && odd.bookmarks[1].number == 4);  // half a mark, or a bad number, is none
            CHECK(odd.bookmarks[1].east == ponderosa::kMaxSpotOffset && odd.bookmarks[1].yaw == 5);
            CHECK(!odd.hasSpot && odd.fov == 70);
            // The next free number fills a gap, and runs out at the limit.
            CHECK(ponderosa::freeBookmarkNumber({}) == 1 && ponderosa::freeBookmarkNumber(marked.bookmarks) == 1);
            std::vector<ponderosa::Bookmark> full;
            for (int n = 1; n <= ponderosa::kMaxBookmarks; ++n) full.push_back({n, 0, 0, 0});
            CHECK(ponderosa::freeBookmarkNumber(full) == 0);
            full.erase(full.begin() + 4);
            CHECK(ponderosa::freeBookmarkNumber(full) == 5);
        }
        CHECK(ponderosa::frameStep(0.016f) == 0.016f && ponderosa::frameStep(0.2f) == 0.2f && ponderosa::frameStep(3.0f) == 0.25f);
        CHECK(std::string(ponderosa::compass(0)) == "N" && std::string(ponderosa::compass(359)) == "N");
        CHECK(std::string(ponderosa::compass(90)) == "E" && std::string(ponderosa::compass(225)) == "SW");
        const std::string panel = ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 0, 0.5f});
        CHECK(panel.find("clock   12:00") != std::string::npos);
        CHECK(ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 0, 0.75f}).find("clock   18:00") != std::string::npos);
        CHECK(panel.find("flying  40 m/s") != std::string::npos && panel.find("view    700 m") != std::string::npos);
        CHECK(panel.find("facing  E") != std::string::npos && panel.find("tiles   11") != std::string::npos);
        CHECK(ponderosa::hudText({false, 1.4f, 700, 1.65f, 0, 60, 4, 0, 0.5f}).find("on foot  1.4 m/s") != std::string::npos);
        CHECK(ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 3, 0.5f}).find("tiles   11 +3 loading") != std::string::npos);
        CHECK(panel.find("loading") == std::string::npos);
        CHECK(ponderosa::stepSpeed(20, 1, 5, 800) == 25.0f);
        CHECK(std::fabs(ponderosa::stepSpeed(25, -1, 5, 800) - 20.0f) < 1e-4f);
        CHECK(ponderosa::stepSpeed(790, 1, 5, 800) == 800.0f && ponderosa::stepSpeed(5, -1, 5, 800) == 5.0f);

        ponderosa::Walker land;  // Landing on a roof steps off it.
        land.x = 110;
        land.z = 210;
        CHECK(solids.inside(land.x, land.z));
        land.clearOfBuildings(solids, anywhere);
        CHECK(!solids.inside(land.x, land.z));
    }

    {
        // A city is not a rectangle: a ring of 1000-odd tiles with a hole and an arm, flown across at full speed.
        std::vector<ponderosa::TileKey> city;
        for (int y = 0; y < 44; ++y) {
            for (int x = 0; x < 44; ++x) {
                const bool hole = x > 18 && x < 26 && y > 18 && y < 26, arm = x > 30 && y < 30;
                if (!hole && !arm) city.push_back({x, y});
            }
        }
        std::sort(city.begin(), city.end());
        CHECK(city.size() > 1000);
        ponderosa::StreamConfig config;
        std::set<ponderosa::TileKey> held;
        size_t peak = 0;
        const double size = 500;
        double far = 0;
        for (double t = 0; t < 280; t += 0.12) {  // one load every 0.12 s, moving 80 m/s, west to east
            const double e = t * 80, n = 11000;
            const ponderosa::StreamPlan plan = ponderosa::planStreaming(city, held, e, n, size, config);
            for (const auto& k : plan.unload) held.erase(k);
            if (!plan.load.empty()) {
                CHECK(std::binary_search(city.begin(), city.end(), plan.load[0]));  // never a tile that is not there
                held.insert(plan.load[0]);
            }
            for (const auto& k : held) far = std::max(far, ponderosa::tileDistance(k, e, n, size));
            peak = std::max(peak, held.size());
            CHECK(4 * held.size() <= 240);  // four meshes a tile, under Strata's 256
        }
        CHECK(peak > 8 && far <= config.unloadRadius + 80);
        {
            ponderosa::LoadPacer p;
            CHECK(p.due(false));  // the first load is not held back
            p.loaded(5);
            CHECK(!p.due(false) && p.due(true));  // rests after a load, unless there is no ground
            p.tick(0.1f);
            CHECK(!p.due(false));
            p.tick(0.03f);
            CHECK(p.due(false));
            p.loaded(80);  // a heavy tile rests longer
            CHECK(p.gap() > ponderosa::LoadPacer::kBaseGap + 0.1f);
            p.tick(0.12f);
            CHECK(!p.due(false));
            CHECK(ponderosa::LoadPacer::gapAfter(1e6) == ponderosa::LoadPacer::kMaxGap);
            CHECK(ponderosa::LoadPacer::gapAfter(-3) == ponderosa::LoadPacer::kBaseGap);
        }
        CHECK(ponderosa::loadDue(0.2f, false) && !ponderosa::loadDue(0.01f, false) && ponderosa::loadDue(0.01f, true));
        float nearPlane, farPlane;
        ponderosa::clipPlanes(1.65f, nearPlane, farPlane);
        CHECK(nearPlane == 0.1f);
        ponderosa::clipPlanes(400, nearPlane, farPlane);
        CHECK(nearPlane == 20.0f && farPlane > 30000);

        // The overview: heights interpolate, and a point only counts as covered inside it.
        ponderosa::Overview o;
        o.cols = 3;
        o.rows = 2;
        o.cell = 20;
        o.east = 1000;
        o.north = 2000;
        o.heights = {0, 10, 20, 30, 40, 50};
        CHECK(std::fabs(o.heightAt(1010, 2000) - 5) < 1e-3f && std::fabs(o.heightAt(1000, 1990) - 15) < 1e-3f);
        CHECK(std::fabs(o.heightAt(9999, 0) - 50) < 1e-3f);
        CHECK(o.covers(1040, 1980) && !o.covers(1041, 1980) && !o.covers(1000, 2001) && !ponderosa::Overview{}.covers(0, 0));
        ponderosa::Overview read;
        std::string overviewError;
        CHECK(!ponderosa::loadOverview("no-such-overview.bin", read, &overviewError) && !overviewError.empty());
    }

    ponderosa::Walker p;
    p.x = 102;
    p.z = 210;
    p.yawDeg = 90;
    float f[3];
    p.forward(f);
    CHECK(f[0] > 0.99f);
    for (int i = 0; i < 60 * 10; ++i) p.step(solids, anywhere, 1, 0, false, 1.0f / 60.0f);
    CHECK(std::fabs(p.x - (108 - ponderosa::kBodyRadius)) < 1e-3f);  // stopped at the wall
    p.step(solids, anywhere, 1, 1, true, 0.3f);                   // a long frame slides along it
    CHECK(p.z > 210.5f && p.x < 108 && !solids.inside(p.x, p.z));

    ponderosa::Walker q;
    q.x = 101;
    q.z = 204;
    q.yawDeg = 90;
    for (int i = 0; i < 60 * 5; ++i) q.step(solids, anywhere, 1, 0, false, 1.0f / 60.0f);
    CHECK(std::fabs(q.x - (104 - ponderosa::kTrunkRadius - ponderosa::kBodyRadius)) < 1e-3f);  // a trunk

    ponderosa::Walker e;  // Pace, and the edge of what is loaded.
    e.x = 0;
    e.yawDeg = 90;
    for (int i = 0; i < 60; ++i) e.step(solids, anywhere, 1, 0, false, 1.0f / 60.0f);
    CHECK(std::fabs(e.x - ponderosa::kWalkSpeed) < 1e-3f);
    for (int i = 0; i < 60; ++i) e.step(solids, [](float x, float) { return x < 2.0f; }, 1, 0, true, 1.0f / 60.0f);
    CHECK(e.x < 2.0f && e.x > 1.8f);

    // A tile's walls leave with it.
    solids.remove(t.key);
    CHECK(!solids.inside(110, 210));
}

static void testFiles() {
    ponderosa::Manifest m;
    std::string err;
    CHECK(!ponderosa::loadManifest("no-such-dir", m, &err) && !err.empty());
    ponderosa::Tile t;
    CHECK(!ponderosa::loadTile("no-such.tile", t, &err));

    const std::string dir = std::string(PONDEROSA_SOURCE_DIR) + "/build/tiles";
    if (!ponderosa::loadManifest(dir, m, &err)) {
        std::puts("build/tiles not built; skipping the real-tile checks");
        return;
    }
    CHECK(m.tileSize == 500 && m.tiles.size() == 16 && std::fabs(m.latitude - 40.6) < 1);
    const TileKey k = m.tiles[5];
    CHECK(ponderosa::loadTile(m.path(k), t, &err));
    CHECK(t.key == k && t.samples == 251 && t.meshes.size() >= 1);
    CHECK(t.heights.size() == 253u * 253u && t.colors.size() == 251u * 251u * 3);

    // A truncated copy is refused.
    std::FILE* in = std::fopen(m.path(k).c_str(), "rb");
    std::fseek(in, 0, SEEK_END);
    std::string bytes(static_cast<size_t>(std::ftell(in)), '\0');
    std::fseek(in, 0, SEEK_SET);
    CHECK(std::fread(&bytes[0], 1, bytes.size(), in) == bytes.size());
    std::fclose(in);
    std::FILE* out = std::fopen("truncated.tile", "wb");
    std::fwrite(bytes.data(), 1, bytes.size() / 2, out);
    std::fclose(out);
    ponderosa::Tile bad;
    CHECK(!ponderosa::loadTile("truncated.tile", bad, &err));
    std::remove("truncated.tile");

    // Neighbours agree along their shared edge, where a seam would show.
    if (m.has({k.ix + 1, k.iy})) {
        ponderosa::Tile east;
        CHECK(ponderosa::loadTile(m.path({k.ix + 1, k.iy}), east, &err));
        float worst = 0;
        for (int r = 0; r < t.samples; ++r) worst = std::max(worst, std::fabs(t.height(t.samples - 1, r) - east.height(0, r)));
        CHECK(worst == 0);
    }
}

static void testBigMap() {
    // A 4 km x 2 km city, fitted whole into an 800 x 600 window below the title and above the name line.
    const ponderosa::WorldBox box{500000, 4500000, 4000, 2000};
    const ponderosa::MapView v = ponderosa::bigMapView(800, 600, box);
    CHECK(v.x >= 0 && v.y >= 36 && v.x + v.w <= 800 && v.y + v.h <= 564);
    CHECK(std::fabs(v.w / v.h - 2.0f) < 1e-3f);  // the shape of the city is kept
    // A click converts to the world position under it, and back.
    const std::vector<ponderosa::MapPlace> places = {{"Library", 501000, 4499000}, {"Park", 503500, 4501500}};
    const ponderosa::MapTarget c = ponderosa::mapClick(v, places, v.toX(502000), v.toY(4499500));
    CHECK(c.ok && c.place < 0 && std::fabs(c.east - 502000) < 0.5 && std::fabs(c.north - 4499500) < 0.5);
    CHECK(ponderosa::mapClick(v, places, v.x + 1, v.y + 1).ok);
    // A click off the city does nothing.
    CHECK(!ponderosa::mapClick(v, places, v.x - 5, v.y + 10).ok && !ponderosa::mapClick(v, places, v.x + v.w + 5, v.y + 10).ok);
    CHECK(!ponderosa::mapClick(v, places, 400, 5).ok);  // the title line
    // A click on a pin goes to the landmark itself, not to where the pixel is; the nearer pin wins.
    const ponderosa::MapTarget p = ponderosa::mapClick(v, places, v.toX(501000) + 4, v.toY(4499000) - 3);
    CHECK(p.ok && p.place == 0 && p.east == 501000 && p.north == 4499000);
    CHECK(ponderosa::mapClick(v, places, v.toX(503500), v.toY(4501500)).place == 1);
    CHECK(ponderosa::placeAt(v, places, v.toX(501000) + 40, v.toY(4499000)) == -1);  // too far from any pin
    CHECK(ponderosa::placeAt(v, {}, 100, 100) == -1);
    // A small window still gives a map, not nothing.
    const ponderosa::MapView tiny = ponderosa::bigMapView(60, 90, box);
    CHECK(tiny.w > 0 && tiny.h > 0);
    // The map uses most of a tall window, not two fifths of it (a tall city: 5 km wide, 9 km high, in 1100 x 700).
    const ponderosa::WorldBox tall{500000, 4500000, 5000, 9000};
    const ponderosa::MapView tv = ponderosa::bigMapView(1100, 700, tall);
    CHECK(tv.h >= 0.88f * 700);
}

static void testBigMapCamera() {
    const ponderosa::WorldBox box{500000, 4500000, 5000, 9000};
    const ponderosa::BigMapLayout lay = ponderosa::bigMapLayout(1100, 700, 32);
    CHECK(lay.legend && lay.legendX >= lay.x + lay.w && lay.legendX + lay.legendW <= 1100);  // list beside the map, clear of it
    CHECK(!ponderosa::bigMapLayout(400, 700, 32).legend);  // too narrow for both
    ponderosa::BigMapCamera cam{1, box.west + box.spanEast / 2, box.north - box.spanNorth / 2};
    ponderosa::MapView v = ponderosa::cameraView(cam, lay, box);
    CHECK(std::fabs(v.w - box.spanEast * v.scale) < 0.01 && std::fabs(v.h - box.spanNorth * v.scale) < 0.01);  // the whole city
    CHECK(v.x >= lay.x - 0.01f && v.y >= lay.y - 0.01f && v.x + v.w <= lay.x + lay.w + 0.01f && v.y + v.h <= lay.y + lay.h + 0.01f);
    // Zooming at the cursor keeps the world point under it where it was (a round trip of the transform).
    const float px = v.x + v.w * 0.3f, py = v.y + v.h * 0.35f;
    const double east = v.toEast(px), north = v.toNorth(py);
    ponderosa::zoomCameraAt(cam, lay, box, px, py, 4);
    CHECK(std::fabs(cam.zoom - 4) < 1e-9);
    v = ponderosa::cameraView(cam, lay, box);
    CHECK(std::fabs(v.toX(east) - px) < 0.05f && std::fabs(v.toY(north) - py) < 0.05f);
    // Zoomed, the map still fills the area (no black beyond the city), and zoom has limits.
    CHECK(std::fabs(v.w - lay.w) < 0.01f && std::fabs(v.h - lay.h) < 0.01f);
    ponderosa::zoomCameraAt(cam, lay, box, px, py, 1e6);
    CHECK(cam.zoom == ponderosa::kMaxMapZoom);
    ponderosa::zoomCameraAt(cam, lay, box, px, py, 1e-9);
    CHECK(cam.zoom == 1);
    // Dragging moves the map with the cursor, and cannot leave the city.
    ponderosa::zoomCameraAt(cam, lay, box, lay.x + lay.w / 2, lay.y + lay.h / 2, 8);
    v = ponderosa::cameraView(cam, lay, box);
    const double e0 = v.toEast(300), n0 = v.toNorth(300);
    ponderosa::panCamera(cam, lay, box, 25, -10);
    v = ponderosa::cameraView(cam, lay, box);
    CHECK(std::fabs(v.toX(e0) - 325) < 0.05f && std::fabs(v.toY(n0) - 290) < 0.05f);
    ponderosa::panCamera(cam, lay, box, 1e7f, 1e7f);
    v = ponderosa::cameraView(cam, lay, box);
    CHECK(std::fabs(v.x - lay.x) < 0.01f && std::fabs(v.y - lay.y) < 0.01f && std::fabs(v.west - box.west) < 0.01);  // stopped at the edge
    // A click on the zoomed map converts to the world point under it.
    const ponderosa::MapTarget t = ponderosa::mapClick(v, {}, 400, 300);
    CHECK(t.ok && std::fabs(v.toX(t.east) - 400) < 0.05f && std::fabs(v.toY(t.north) - 300) < 0.05f);
}

static void testLabelLayout() {
    // Eleven pins piled within a few pixels, as downtown is on the whole-city map: no label covers another or any pin.
    std::vector<ponderosa::LabelPin> pins;
    for (int i = 0; i < 11; ++i) pins.push_back({400.0f + static_cast<float>(i % 4) * 3, 300.0f + static_cast<float>(i / 4) * 2, i >= 9 ? 26.0f : 14.0f, 12});
    const std::vector<ponderosa::LabelSpot> spots = ponderosa::layoutLabels(pins, 0, 0, 800, 600, 8);
    CHECK(spots.size() == pins.size());
    for (size_t i = 0; i < pins.size(); ++i) {
        CHECK(spots[i].x >= 0 && spots[i].y >= 0 && spots[i].x + pins[i].w <= 800 && spots[i].y + pins[i].h <= 600);
        for (size_t j = 0; j < pins.size(); ++j) {
            CHECK(!ponderosa::boxesOverlap(spots[i].x, spots[i].y, pins[i].w, pins[i].h, pins[j].x - 8, pins[j].y - 8, 16, 16));
            if (j > i) CHECK(!ponderosa::boxesOverlap(spots[i].x, spots[i].y, pins[i].w, pins[i].h, spots[j].x, spots[j].y, pins[j].w, pins[j].h));
        }
    }
    // A lone pin keeps its label right beside it, with no line.
    const std::vector<ponderosa::LabelSpot> alone = ponderosa::layoutLabels({{400, 300, 14, 12}}, 0, 0, 800, 600, 8);
    CHECK(!alone[0].leader && std::fabs(alone[0].x - 400) < 30 && std::fabs(alone[0].y - 300) < 30);
    // At the window's edge the label stays inside it.
    const std::vector<ponderosa::LabelSpot> edge = ponderosa::layoutLabels({{796, 4, 14, 12}}, 0, 0, 800, 600, 8);
    CHECK(edge[0].x >= 0 && edge[0].y >= 0 && edge[0].x + 14 <= 800 && edge[0].y + 12 <= 600);
}

static void testMouseScaleAndLegend() {
    CHECK(std::fabs(ponderosa::mouseScaleFor(2880, 1920) - 1.5f) < 1e-6f);  // a 150% display
    CHECK(ponderosa::mouseScaleFor(1100, 1100) == 1.0f);
    CHECK(ponderosa::mouseScaleFor(0, 1100) == 1.0f && ponderosa::mouseScaleFor(1100, 0) == 1.0f);
    // A click at window point (400, 300) on that display is pixel (600, 450): it must hit the pin drawn at (600, 450).
    const ponderosa::MapView v{0, 0, 1000, 1000, 0, 1000, 1.0f};
    const std::vector<ponderosa::MapPlace> places = {{"Pin", 600, 550}};
    const float s = ponderosa::mouseScaleFor(2880, 1920);
    CHECK(ponderosa::placeAt(v, places, 400 * s, 300 * s) == 0 && ponderosa::placeAt(v, places, 400, 300) == -1);
    // Rows of the list beside the map: hit by position, none outside it or past the last name.
    const ponderosa::BigMapLayout lay = ponderosa::bigMapLayout(1100, 700, 20);
    CHECK(ponderosa::legendRowAt(lay, 5, lay.legendX + 5, lay.legendY + 8 + lay.legendGap * 2.5f) == 2);
    CHECK(ponderosa::legendRowAt(lay, 5, lay.legendX + 5, lay.legendY + 8 + lay.legendGap * 5.5f) == -1);
    CHECK(ponderosa::legendRowAt(lay, 5, lay.legendX - 5, lay.legendY + 20) == -1);
    // The status line counts unreadable tiles apart from loading ones.
    CHECK(ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 0, 0.5f, 1}).find("tiles   11 1 unreadable") != std::string::npos);
    CHECK(ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 0, 0.5f, 1}).find("loading") == std::string::npos);
    CHECK(ponderosa::hudText({true, 40, 700, 120, 90, 58, 11, 2, 0.5f, 1}).find("+2 loading") != std::string::npos);
}

static void testUndoWindow() {
    ponderosa::UndoWindow u;
    CHECK(!u.open());  // nothing to undo before the first press
    u.arm();
    CHECK(u.open());
    u.tick(ponderosa::kUndoSeconds - 0.5f);
    CHECK(u.open());  // straight away
    u.tick(1.0f);
    CHECK(!u.open());  // too late: the second press starts afresh
    u.arm();
    u.close();
    CHECK(!u.open());  // the second press spends it, so a third does not undo again
    u.tick(1.0f);
    CHECK(!u.open());
}

void testPlacesWalk() {
    using ponderosa::Landmark;
    auto at = [](const char* name, double e, double n) { Landmark m; m.name = name; m.east = e; m.north = n; return m; };
    // File order is A, B, C, D; walking from the origin the nearest-neighbour order is C, A, D, B.
    const std::vector<Landmark> p = {at("A", 1000, 0), at("B", 3000, 3000), at("C", 0, 400), at("D", 1000, 2000)};
    CHECK(ponderosa::walkOrder(p, 0, 0) == std::vector<size_t>({2, 0, 3, 1}));
    CHECK(ponderosa::walkOrder({}, 0, 0).empty());
    CHECK(ponderosa::walkOrder({at("tie1", 100, 0), at("tie2", -100, 0)}, 0, 0) == std::vector<size_t>({0, 1}));  // a tie keeps file order

    // Direction wording: facing north (yaw 0), then facing east.
    auto word = [](float yaw, double e, double n) { return std::string(ponderosa::sideWord(ponderosa::turnToFace(yaw, 0, 0, e, n))); };
    CHECK(word(0, 0, 100) == "ahead" && word(0, 100, 0) == "to your right" && word(0, 0, -100) == "behind you" && word(0, -100, 0) == "to your left");
    CHECK(word(0, -100, 100) == "ahead-left" && word(0, 100, 100) == "ahead-right" && word(0, 100, -100) == "behind-right" && word(0, -100, -100) == "behind-left");
    CHECK(word(90, 100, 0) == "ahead" && word(90, 0, 100) == "to your left" && word(320, 0, 100) == "ahead-right");
    CHECK(ponderosa::nextText("Library Park", 237, 330) == "Next: Library Park, 240 m ahead-left");
    CHECK(ponderosa::nextText("Library Park", 1520, 0) == "Next: Library Park, 1.5 km ahead");
    CHECK(ponderosa::nextText("X", 4, 0) == "Next: X, 0 m ahead");

    // One way of facing reads as one bearing: 270, never -90 (the status line showed 270.3 and -89.7 for the same view).
    CHECK(ponderosa::wrapDegrees(-90) == 270 && ponderosa::wrapDegrees(270) == 270 && ponderosa::wrapDegrees(450) == 90);
    CHECK(ponderosa::wrapDegrees(0) == 0 && ponderosa::wrapDegrees(360) == 0 && ponderosa::wrapDegrees(-360) == 0);
    CHECK(std::fabs(ponderosa::wrapDegrees(-89.7f) - 270.3f) < 0.01f);
    CHECK(ponderosa::wrapDegrees(-1e-9f) < 360.0f && ponderosa::wrapDegrees(-1e-9f) >= 0);

    // Start, arrive, skip, stop.
    ponderosa::GuidedWalk walk;
    CHECK(!walk.active() && !walk.start({}, 0, 0) && !walk.active());
    CHECK(walk.start(p, 0, 0) && walk.active() && walk.count() == 4 && walk.next() == 2 && walk.position() == 0);
    CHECK(walk.update(p, 0, 0) == -1 && walk.next() == 2);                         // 400 m from C: not there
    CHECK(walk.update(p, 0, 400 - 26) == -1);                                      // just outside 25 m
    CHECK(walk.update(p, 20, 400) == 2 && walk.active() && walk.next() == 0);      // within 25 m: arrived, on to A
    CHECK(walk.update(p, 20, 400) == -1);                                          // standing at C does not count A
    CHECK(walk.skip() && walk.next() == 3 && walk.position() == 2);                // T skips A
    CHECK(walk.update(p, 1000, 2000) == 3 && walk.next() == 1);                    // ground distance only, so flying counts the same
    walk.stop();
    CHECK(!walk.active() && walk.update(p, 3000, 3000) == -1 && !walk.skip());
    CHECK(walk.start(p, 3000, 3000) && walk.next() == 1);                          // a new walk starts from where the player is
    CHECK(walk.update(p, 3000, 3000) == 1 && walk.next() == 3 && walk.skip() && walk.skip() && !walk.skip() && !walk.active());  // the last skip ends it
    CHECK(walk.start(p, 0, 0));
    for (int i = 0; i < 3; ++i) CHECK(walk.skip());
    CHECK(walk.update(p, 3000, 3000) == 1 && !walk.active());                      // arriving at the last stop ends the walk

    // The panel's keys and rows.
    CHECK(ponderosa::placeForKey(30, 13) == 0 && ponderosa::placeForKey(38, 13) == 8 && ponderosa::placeForKey(39, 13) == 9);
    CHECK(ponderosa::placeForKey(39, 5) == -1 && ponderosa::placeForKey(35, 5) == -1 && ponderosa::placeForKey(29, 13) == -1 && ponderosa::placeForKey(40, 13) == -1);
    CHECK(ponderosa::placeStep(0, 13, false) == 12 && ponderosa::placeStep(12, 13, true) == 0 && ponderosa::placeStep(3, 13, true) == 4 && ponderosa::placeStep(0, 0, true) == 0);
    CHECK(ponderosa::placeRow(0, "Library Park") == "1  Library Park" && ponderosa::placeRow(9, "X") == "10 X");
    const ponderosa::PlacesPanel panel = ponderosa::placesPanel(1280, 720, 13);
    CHECK(ponderosa::placeRowAt(panel, panel.x + 20, panel.rowsTop + 1) == 0);
    CHECK(ponderosa::placeRowAt(panel, panel.x + 20, panel.rowsTop + 12 * panel.rowHeight + 1) == 12);
    CHECK(ponderosa::placeRowAt(panel, panel.x + 20, panel.rowsTop + 13 * panel.rowHeight + 1) == -1);  // below the last row
    CHECK(ponderosa::placeRowAt(panel, panel.x + 20, panel.rowsTop - 2) == -1 && ponderosa::placeRowAt(panel, panel.x - 5, panel.rowsTop + 1) == -1);
    CHECK(panel.y + panel.h <= 720);
}

// A walk's tiles are read on a worker thread: Pending until the file is read, then handed over once. A blocking
// ask reads on the spot, and a tile that cannot be read says why instead of staying Pending forever.
static void testTileReader() {
    const auto wait = [](ponderosa::TileReader& r, TileKey k, ponderosa::Tile& t, std::string* why) {
        ponderosa::TileFetch got = ponderosa::TileFetch::Pending;
        for (int i = 0; i < 2000 && got == ponderosa::TileFetch::Pending; ++i) {
            got = r.fetch(k, t, why, false);
            if (got == ponderosa::TileFetch::Pending) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return got;
    };
    ponderosa::Manifest none;
    none.dir = "no-such-dir";
    {
        ponderosa::TileReader r(none);
        ponderosa::Tile t;
        std::string why;
        CHECK(r.fetch({1, 2}, t, &why, true) == ponderosa::TileFetch::Failed && !why.empty());
        why.clear();
        CHECK(wait(r, {1, 2}, t, &why) == ponderosa::TileFetch::Failed && !why.empty());
        CHECK(r.held() == 0 && r.queued() == 0);  // the answer was handed over once
    }
    ponderosa::Manifest m;
    std::string err;
    if (!ponderosa::loadManifest(std::string(PONDEROSA_SOURCE_DIR) + "/build/tiles", m, &err)) return;
    ponderosa::TileReader r(m);
    const TileKey k = m.tiles[5];
    ponderosa::Tile blocking, later;
    CHECK(r.fetch(k, blocking, &err, true) == ponderosa::TileFetch::Ready);
    CHECK(r.fetch(k, later, &err, false) == ponderosa::TileFetch::Pending);  // asked, not here yet
    CHECK(wait(r, k, later, &err) == ponderosa::TileFetch::Ready);
    CHECK(later.key == k && later.heights == blocking.heights && later.meshes.size() == blocking.meshes.size());
    CHECK(r.held() == 0);
}

static void testScript() {
    std::vector<ponderosa::ScriptStep> steps;
    std::string err;
    CHECK(ponderosa::parseScript("# a comment\n0 key m\n  key shift+m  # same frame\n+30 expect panel bigmap\n2000ms click place 3\n  type linden st\n  click row 2\n"
                           "130 click map 0.5 0.25\n130 click 10 20 1\ndump\n", steps, &err));
    CHECK(steps.size() == 9);
    CHECK(steps[0].frame == 0 && steps[1].frame == 0 && steps[1].verb == "key" && steps[1].args[0] == "shift+m");
    CHECK(steps[2].frame == 30 && steps[2].line == 4);
    CHECK(steps[3].frame == 120);  // 2000 ms at 60 a second
    CHECK(steps[4].verb == "type" && steps[4].args.size() == 2 && steps[5].verb == "click" && steps[5].args[0] == "row");
    CHECK(steps[8].verb == "dump" && steps[8].frame == 130);
    for (const char* bad : {"key nonsense", "type", "click row", "click row x", "0 key", "10 key a\n5 key b", "frobnicate", "10", "click 1", "expect panel", "key a+zz"}) {
        std::vector<ponderosa::ScriptStep> none;
        CHECK(!ponderosa::parseScript(bad, none, &err));
        CHECK(err.rfind("line ", 0) == 0);
    }
    CHECK(ponderosa::scancodeForName("a") == 4 && ponderosa::scancodeForName("Z") == 29 && ponderosa::scancodeForName("1") == 30 && ponderosa::scancodeForName("0") == 39);
    CHECK(ponderosa::scancodeForName("slash") == 56 && ponderosa::scancodeForName("delete") == 76 && ponderosa::scancodeForName("shift") == 225 && ponderosa::scancodeForName("backspace") == 42 && ponderosa::scancodeForName("nope") == -1);
    CHECK(ponderosa::expectHolds("12.0", {"12"}) && !ponderosa::expectHolds("12.5", {"12"}));
    CHECK(ponderosa::expectHolds("Back at the start: R", {"Back", "at", "the", "start:", "R"}));
    CHECK(ponderosa::expectHolds("Back at the start", {"~", "at", "the"}) && !ponderosa::expectHolds("Back", {"~", "at"}));
    CHECK(ponderosa::expectHolds("Back at the start", {"!~", "Bookmark"}) && !ponderosa::expectHolds("Bookmark 1", {"!~", "Bookmark"}));
    CHECK(ponderosa::expectHolds("3", {"!=", "4"}) && !ponderosa::expectHolds("4", {"!=", "4"}));
    CHECK(ponderosa::expectHolds("5", {">", "4"}) && ponderosa::expectHolds("5", {"<", "6"}) && !ponderosa::expectHolds("x", {"<", "6"}));
    CHECK(ponderosa::expectHolds("100.4", {"near", "100", "0.5"}) && !ponderosa::expectHolds("101", {"near", "100", "0.5"}));
}

static void testStartAlongStreet() {
    streetkit::Streets streets;
    double east = 100, north = 105;
    float yaw = 0;
    CHECK(!ponderosa::startAlongStreet(streets, east, north, yaw));  // no roads: nothing changes
    CHECK(east == 100 && north == 105);
    streets.addName(0, "Oak St");
    streets.roads.push_back({0, {0, 100, 200, 100}});  // an east-west road, 5 m south of the start
    CHECK(ponderosa::startAlongStreet(streets, east, north, yaw));
    CHECK(std::fabs(east - 120) < 1e-6 && std::fabs(north - 100) < 1e-6);  // on the road, 20 m along
    CHECK(std::fabs(yaw - 90) < 1e-3);  // facing east, down the road
    east = 100; north = 400;
    CHECK(!ponderosa::startAlongStreet(streets, east, north, yaw));  // 300 m from any road: too far to snap
    streets.roads.push_back({0, {100, 390, 100, 300}});  // a road running south
    CHECK(ponderosa::startAlongStreet(streets, east, north, yaw));
    CHECK(std::fabs(yaw - 180) < 1e-3 && std::fabs(north - 390 + 20) < 1e-6);
}

static void testGamepad() {
    using namespace ponderosa;
    // The dead zone: nothing inside it, and the speed starts from zero at its edge (no jump when the stick leaves it).
    CHECK(shapeStick(0.15f, 0.1f).x == 0 && shapeStick(0.15f, 0.1f).y == 0);
    CHECK(shapeStick(0.2f, 0).x == 0);
    CHECK(shapeStick(0.21f, 0).x > 0 && shapeStick(0.21f, 0).x < 0.01f);
    // Full deflection is full speed, in any direction, and a diagonal is never longer than 1 (a square gate's corner).
    CHECK(std::fabs(shapeStick(1, 0).x - 1) < 1e-5f);
    CHECK(std::fabs(shapeStick(0, -1).y + 1) < 1e-5f);
    const Stick corner = shapeStick(1, 1);
    CHECK(std::fabs(std::hypot(corner.x, corner.y) - 1) < 1e-5f);
    // The direction survives the curve.
    const Stick diagonal = shapeStick(0.6f, -0.6f);
    CHECK(std::fabs(diagonal.x + diagonal.y) < 1e-6f && diagonal.x > 0);
    // The curve is gentler than linear in the middle and rises with the stick.
    CHECK(shapeStick(0.6f, 0).x < (0.6f - kStickDeadZone) / (1 - kStickDeadZone));
    CHECK(shapeStick(0.5f, 0).x < shapeStick(0.7f, 0).x);
    // Left stick up is ahead; right is right; a trigger or the stick click runs; A jumps; the shoulders climb and descend.
    PadState s;
    s.leftY = -1;
    CHECK(padFrame(s, 0.15f, false).ahead > 0.99f);
    s = {};
    s.leftX = 0.8f;
    CHECK(padFrame(s, 0.15f, false).right > 0.5f && padFrame(s, 0.15f, false).ahead == 0);
    s = {};
    CHECK(!padFrame(s, 0.15f, false).run);
    s.rightTrigger = 0.9f;
    CHECK(padFrame(s, 0.15f, false).run);
    s = {};
    s.buttons = kPadLeftStick | kPadA | kPadRightShoulder;
    PadFrame f = padFrame(s, 0.15f, false);
    CHECK(f.run && f.jump && f.climb && !f.descend);
    // Look: right turns right, stick up looks up, invert flips the pitch only; the sensitivity setting scales both.
    s = {};
    s.rightX = 1, s.rightY = -1;
    f = padFrame(s, 0.15f, false);
    CHECK(f.yawRate > 90 && f.pitchRate > 50);
    CHECK(padFrame(s, 0.15f, true).pitchRate < -50 && std::fabs(padFrame(s, 0.15f, true).yawRate - f.yawRate) < 1e-4f);
    CHECK(std::fabs(padFrame(s, 0.30f, false).yawRate - 2 * f.yawRate) < 1e-3f);
    // A menu reads the stick as the d-pad.
    s = {};
    s.leftY = 0.9f;
    CHECK((menuButtons(s) & kPadDown) && !(menuButtons(s) & kPadUp));
    s.leftY = 0.3f;
    CHECK(menuButtons(s) == 0);
    // A press is reported once; the d-pad repeats after a pause, other buttons do not.
    PadEdges edges;
    CHECK(edges.pressed(kPadA | kPadDown, 0.016f) == (kPadA | kPadDown));
    CHECK(edges.pressed(kPadA | kPadDown, 0.016f) == 0);
    uint32_t seen = 0;
    int repeats = 0;
    for (int i = 0; i < 90; ++i) {  // 1.5 s more
        const uint32_t p = edges.pressed(kPadA | kPadDown, 1.0f / 60);
        seen |= p;
        repeats += (p & kPadDown) ? 1 : 0;
    }
    CHECK(!(seen & kPadA) && repeats >= 6 && repeats <= 11);
    CHECK(edges.pressed(0, 0.016f) == 0);
    CHECK(edges.pressed(kPadDown, 0.016f) == kPadDown);  // let go and press again: a fresh press
    // Which key a button is, on each screen.
    PadKey key;
    CHECK(padKeyFor(PadScreen::Places, kPadA, key) && key.scancode == kKeyEnter);
    CHECK(padKeyFor(PadScreen::Places, kPadB, key) && key.scancode == kKeyEscape);
    CHECK(padKeyFor(PadScreen::Places, kPadDown, key) && key.scancode == kKeyDown);
    CHECK(padKeyFor(PadScreen::Start, kPadA, key) && key.scancode == kKeyEnter);
    CHECK(!padKeyFor(PadScreen::Start, kPadB, key));  // Esc on the list would quit the program
    CHECK(padKeyFor(PadScreen::StartSearch, kPadB, key) && key.scancode == kKeyEscape);
    CHECK(padKeyFor(PadScreen::Start, kPadX, key) && key.scancode == kKeySlash);
    CHECK(padKeyFor(PadScreen::Play, kPadY, key) && key.scancode == kKeyF && !key.shift);
    CHECK(padKeyFor(PadScreen::Play, kPadBack, key) && key.scancode == kKeyM && key.shift);
    CHECK(padKeyFor(PadScreen::Play, kPadStart, key) && key.scancode == kKeyH);
    CHECK(!padKeyFor(PadScreen::Play, kPadB, key));  // B would be Esc: that frees the mouse, so it does nothing in play
    CHECK(padKeyFor(PadScreen::PlayHelp, kPadB, key) && key.scancode == kKeyEscape);
    CHECK(padKeyFor(PadScreen::BigMap, kPadBack, key) && key.scancode == kKeyEscape);
    CHECK(padKeyFor(PadScreen::BigMap, kPadLeft, key) && key.scancode == kKeyLeft);
    CHECK(padKeyFor(PadScreen::BigMap, kPadRightShoulder, key) && key.scancode == kKeyEquals);
    // Script names.
    CHECK(padButtonForName("a") == kPadA && padButtonForName("dpdown") == kPadDown && padButtonForName("nope") == 0);
    PadState named;
    CHECK(padAxisForName(named, "righty") == &named.rightY && padAxisForName(named, "nope") == nullptr);
    std::vector<ScriptStep> steps;
    std::string err;
    CHECK(parseScript("5 pad axis leftx 0.8\npad button a\n+3 pad down rb\npad up rb\npad connect Pro Controller\npad disconnect\n", steps, &err) && steps.size() == 6);
    for (const char* bad : {"pad axis leftx\n", "pad button zzz\n", "pad axis nothing 1\n", "pad\n", "pad axis leftx lots\n"}) {
        std::vector<ScriptStep> none;
        CHECK(!parseScript(bad, none, &err));
    }
}


// The text size follows the window and the panels keep clear of each other and inside it, from a small window to 4K.
static void testUiScale() {
    CHECK(ponderosa::autoUiScale(1280, 720) == 1.0f && ponderosa::autoUiScale(640, 360) == ponderosa::kMinUiScale && ponderosa::autoUiScale(3840, 2160) == ponderosa::kMaxUiScale);
    CHECK(ponderosa::autoUiScale(1920, 1080) == 1.5f && ponderosa::autoUiScale(400, 2000) == ponderosa::kMinUiScale);  // a tall, thin window follows its width
    CHECK(ponderosa::uiScaleFor(0, 3840, 2160) == 2.0f && ponderosa::uiScaleFor(1.25f, 1280, 720) == 1.25f && ponderosa::uiScaleFor(9, 3840, 2160) == 2.0f && ponderosa::uiScaleFor(0.1f, 1280, 720) == ponderosa::kMinUiScale);
    CHECK(ponderosa::uiScaleFor(2, 800, 600) == 1.25f && ponderosa::uiScaleFor(2, 640, 360) < 1 && ponderosa::uiScaleFor(2, 320, 480) == 0.5f);  // too large for the window: held to what fits
    CHECK(ponderosa::uiMetrics(0.75f).glyph == 12 && ponderosa::uiMetrics(1).glyph == 16 && ponderosa::uiMetrics(2).glyph == 32 && ponderosa::uiMetrics(2).lineGap == 44);
    // The saved setting: 0 follows the window, anything else is held to the range, and it is written back.
    CHECK(ponderosa::parseSettings("").uiScale == 0 && ponderosa::parseSettings("ui_scale 1.5\n").uiScale == 1.5f && ponderosa::parseSettings("ui_scale 9\n").uiScale == 2.0f);
    CHECK(ponderosa::parseSettings("ui_scale 0.2\n").uiScale == ponderosa::kMinUiScale && ponderosa::parseSettings("ui_scale -1\n").uiScale == 0);
    ponderosa::Settings saved;
    saved.uiScale = 1.25f;
    CHECK(ponderosa::parseSettings(ponderosa::formatSettings(saved)).uiScale == 1.25f);

    CHECK(ponderosa::fitText("abcdef", 6) == "abcdef" && ponderosa::fitText("abcdefg", 6) == "abcde~" && ponderosa::fitText("abc", 1) == "a");
    const std::string wrapped = ponderosa::wrapText("Continuing where you left off. R goes to the usual start", 20);
    CHECK(ponderosa::longestLine(wrapped) <= 20 && ponderosa::lineCount(wrapped) == 3 && ponderosa::wrapText("short", 20) == "short");
    CHECK(ponderosa::longestLine(ponderosa::wrapText("aaaaaaaaaaaa", 5)) == 5);

    const int sizes[][2] = {{640, 360}, {800, 600}, {1024, 768}, {1280, 720}, {1920, 1080}, {3840, 2160}, {320, 480}};
    const char* pages[] = {ponderosa::kHelpText};
    for (const auto& size : sizes) {
        const float W = static_cast<float>(size[0]), H = static_cast<float>(size[1]);
        for (const float setting : {0.0f, 0.75f, 1.0f, 2.0f}) {
            const float scale = ponderosa::uiScaleFor(setting, size[0], size[1]);
            for (const char* page : pages) {
                for (const bool help : {false, true}) {
                    ponderosa::HudWants want;
                    want.status = want.walk = want.minimap = true;
                    want.help = help;
                    want.statusRows = 7;
                    want.note = "Guided walk: 13 landmarks, T skips to the next, Shift+T stops";
                    want.problem = "Tile 12 9 could not be read\nIt is damaged or missing";
                    want.helpCols = ponderosa::longestLine(page);
                    want.helpRows = ponderosa::lineCount(page);
                    want.walkChars = 50;  // "Next: Museum of Contemporary Art, 290 m behind you"
                    want.hintChars = 41;
                    const ponderosa::HudLayout l = ponderosa::hudLayout(size[0], size[1], scale, want);
                    const ponderosa::Rect* panels[] = {&l.status, &l.walk, &l.help, &l.minimap, &l.hint, &l.note, &l.problem};
                    for (const ponderosa::Rect* r : panels) {
                        if (r->empty()) continue;
                        CHECK(r->x >= 0 && r->y >= 0 && r->right() <= W && r->bottom() <= H);  // inside the window
                    }
                    for (size_t i = 0; i < 7; ++i)
                        for (size_t j = i + 1; j < 7; ++j) CHECK(!ponderosa::overlaps(*panels[i], *panels[j]));
                    if (!help) {  // nothing gives way when nothing is in the way (no message or report to make room for)
                        ponderosa::HudWants quiet = want;
                        quiet.note.clear();
                        quiet.problem.clear();
                        const ponderosa::HudLayout q = ponderosa::hudLayout(size[0], size[1], scale, quiet);
                        CHECK(!q.status.empty() && !q.walk.empty() && !q.minimap.empty());
                    }
                    CHECK(help == !l.help.empty());  // the help is always there when it is asked for, whole
                    CHECK(!help == !l.minimap.empty());  // and the minimap gives its corner up to it
                    if (!help && setting == 0) CHECK(!l.hint.empty());  // at the window's own size there is room for it, unless the help fills the window
                    CHECK(l.note.bottom() <= H && !l.note.empty() && !l.problem.empty());
                    if (help) CHECK(l.help.w >= static_cast<float>(want.helpCols) * l.helpMetrics.glyph);
                    // The size is the window's: larger on a larger window, and no larger than asked for.
                    CHECK(l.m.glyph == ponderosa::uiMetrics(scale).glyph && l.helpMetrics.scale <= scale);
                }
            }
        }
    }
    // Whole 4K text is larger than the same window at 720p, and a 640x360 window gets the smallest.
    ponderosa::HudWants want;
    want.status = true;
    CHECK(ponderosa::hudLayout(3840, 2160, ponderosa::autoUiScale(3840, 2160), want).status.w > 2 * ponderosa::hudLayout(1280, 720, 1.0f, want).status.w - 20);
    CHECK(ponderosa::hudLayout(640, 360, ponderosa::autoUiScale(640, 360), want).m.glyph == 12);
    // In a window too narrow for the status panel beside the help, the status gives way: the help is the one that was asked for.
    ponderosa::HudWants both;
    both.status = both.help = true;
    both.helpCols = 33;
    both.helpRows = 20;
    CHECK(ponderosa::hudLayout(640, 360, 0.75f, both).status.empty() && !ponderosa::hudLayout(640, 360, 0.75f, both).help.empty());
    CHECK(!ponderosa::hudLayout(1920, 1080, 1.5f, both).status.empty());
    // The large map's margins and list follow the text scale and stay inside the window.
    for (const auto& size : {std::pair<int, int>{640, 360}, {800, 600}, {1280, 720}, {1920, 1080}, {3840, 2160}}) {
        const float sc = ponderosa::uiScaleFor(0, size.first, size.second);
        const ponderosa::BigMapLayout bl = ponderosa::bigMapLayout(size.first, size.second, 32, sc);
        CHECK(bl.x >= 0 && bl.x + bl.w <= static_cast<float>(size.first) && bl.y + bl.h <= static_cast<float>(size.second));
        if (bl.legend) CHECK(bl.legendX + bl.legendW <= static_cast<float>(size.first) && bl.legendX >= bl.x + bl.w);
        const ponderosa::PlacesPanel pp = ponderosa::placesPanel(static_cast<float>(size.first), static_cast<float>(size.second), 13);
        CHECK(pp.x >= 0 && pp.x + pp.w <= static_cast<float>(size.first) && pp.y + pp.h <= static_cast<float>(size.second));
    }
    CHECK(ponderosa::minimapSize(3840, 2160, 2) == 440 && ponderosa::minimapSize(640, 360, 0.75f) == 90);
}

int main() {
    testGamepad();
    testUiScale();
    testScript();
    testBigMap();
    testBigMapCamera();
    testLabelLayout();
    testMouseScaleAndLegend();
    testUndoWindow();
    testStreaming();
    testLandmarks();
    testStreetSearch();
    testSpotPanels();
    testStartAlongStreet();
    testPlacesWalk();
    testTimePresets();
    testReadmeControlsMatchHelp();
    testStartMap();
    testWalking();
    testFiles();
    testTileReader();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::puts("test_app: all checks passed");
    return failures ? 1 : 0;
}
