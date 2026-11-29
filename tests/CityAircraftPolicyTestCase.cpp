// The Micropolis helicopter/airplane arithmetic and the shipped original art.
//
// The direction and turn tables are checked against the original's own data,
// transcribed from MicropolisCore/MicropolisEngine/src/sprite.cpp rather than
// from our port, so a regression in the port cannot agree with itself.
#include <catch2/catch_test_macros.hpp>

#include <dunecity/CityAircraftPolicy.h>
#include <FileClasses/INIFile.h>
#include <FileClasses/lodepng.h>

#include <cstdlib>
#include <set>
#include <string>
#include <vector>

using namespace DuneCity::CityAircraft;

namespace {

// sprite.cpp:698 doCopterSprite and :803 doAirplaneSprite step tables.
// Index 0 is the inactive frame; 1..8 are the headings.
const int kCopterDx[9] = { 0,  0,  3,  5,  3,  0, -3, -5, -3 };
const int kCopterDy[9] = { 0, -5, -3,  0,  3,  5,  3,  0, -3 };
const int kPlaneDx[12] = { 0,  0,  6, 8, 6, 0, -6, -8, -6, 8, 8, 8 };
const int kPlaneDy[12] = { 0, -8, -6, 0, 6, 8,  6,  0, -6, 0, 0, 0 };

/// sprite.cpp:396 turnTo, transcribed independently of our port.
int originalTurnTo(int p, int d) {
    if (p == d) return p;
    if (p < d) { if (d - p < 4) p++; else p--; }
    else       { if (p - d < 4) p--; else p++; }
    if (p > 8) p = 1;
    if (p < 1) p = 8;
    return p;
}

/// sprite.cpp:477 getDir, transcribed independently of our port.
int originalGetDir(int orgX, int orgY, int desX, int desY, int* absDist) {
    static const int Gdtab[13] = { 0, 3, 2, 1, 3, 4, 5, 7, 6, 5, 7, 8, 1 };
    int dispX = desX - orgX, dispY = desY - orgY, z;
    if (dispX < 0) z = (dispY < 0) ? 11 : 8;
    else           z = (dispY < 0) ? 2 : 5;
    if (dispX < 0) dispX = -dispX;
    if (dispY < 0) dispY = -dispY;
    *absDist = dispX + dispY;
    if (dispX * 2 < dispY) z++;
    else if (dispY * 2 < dispY) z--;
    if (z < 0 || z > 12) z = 0;
    return Gdtab[z];
}

struct Sheet {
    std::vector<unsigned char> rgba;
    unsigned w = 0, h = 0;
    explicit Sheet(const std::string& name) {
        const char* root = std::getenv("DUNE_CITY_SOURCE_DIR");
        REQUIRE(root != nullptr);
        const auto path = std::string(root) + "/imported_sprites/micropolis/aircraft/" + name + ".png";
        REQUIRE(lodepng::decode(rgba, w, h, path) == 0);
    }
    std::vector<unsigned char> cell(int col, int row, int size) const {
        std::vector<unsigned char> out;
        REQUIRE((col + 1) * size <= static_cast<int>(w));
        REQUIRE((row + 1) * size <= static_cast<int>(h));
        for (int y = row * size; y < (row + 1) * size; ++y) {
            auto start = rgba.begin() + (y * w + col * size) * 4;
            out.insert(out.end(), start, start + size * 4);
        }
        return out;
    }
    bool opaquePixels(int col, int row, int size) const {
        const auto pixels = cell(col, row, size);
        for (size_t i = 3; i < pixels.size(); i += 4) if (pixels[i] != 0) return true;
        return false;
    }
};

std::string manifestText() {
    const char* root = std::getenv("DUNE_CITY_SOURCE_DIR");
    REQUIRE(root != nullptr);
    const auto path = std::string(root) + "/imported_sprites/micropolis/aircraft/manifest.json";
    std::vector<unsigned char> bytes;
    REQUIRE(lodepng::load_file(bytes, path) == 0);
    return std::string(bytes.begin(), bytes.end());
}

} // namespace

TEST_CASE("Micropolis turnTo is reproduced for every direction pair", "[city][aircraft]") {
    for (int present = 1; present <= 8; ++present) {
        for (int destination = 1; destination <= 8; ++destination) {
            INFO("present " << present << " destination " << destination);
            const int ported = turnTo(present, destination);
            CHECK(ported == originalTurnTo(present, destination));
            CHECK(ported >= 1);
            CHECK(ported <= 8);
            // One step at a time, and never away from the destination forever:
            // repeating the turn has to arrive within four steps.
            int heading = present;
            int steps = 0;
            while (heading != destination && steps < 8) { heading = turnTo(heading, destination); ++steps; }
            CHECK(heading == destination);
            CHECK(steps <= 4);
        }
    }
}

TEST_CASE("Micropolis getDir is reproduced over a dense displacement grid", "[city][aircraft]") {
    for (int dx = -40; dx <= 40; ++dx) {
        for (int dy = -40; dy <= 40; ++dy) {
            int expectedDistance = 0;
            const int expected = originalGetDir(0, 0, dx, dy, &expectedDistance);
            const auto bearing = getDir(0, 0, dx, dy);
            INFO("dx " << dx << " dy " << dy);
            CHECK(bearing.direction == expected);
            CHECK(bearing.distance == expectedDistance);
        }
    }
    // The vertical axis resolves cleanly, because getDir's only surviving
    // correction is the `dispX * 2 < dispY` one.
    CHECK(getDir(0, 0, 0, -100).direction == 1);   // north
    CHECK(getDir(0, 0, 0, 100).direction == 5);    // south
    // The horizontal axis does not: `dispY < 0` is a strict test, so dy == 0
    // lands in the southern bucket, and the correction that would pull it back
    // is upstream's `dispY * 2 < dispY`, which never holds (sprite.cpp:505,
    // marked "XXX This never holds!!"). Due east therefore reports
    // east-south-east and due west west-south-west in the original too. The
    // port reproduces the bug rather than fixing it, so headings and the
    // helicopter's approach wobble stay identical to Micropolis.
    CHECK(getDir(0, 0, 100, 0).direction == 4);    // east -> south-east
    CHECK(getDir(0, 0, -100, 0).direction == 6);   // west -> south-west
    CHECK(getDir(0, 0, 100, -1).direction == 2);   // a single unit up flips it
    CHECK(getDir(0, 0, -100, -1).direction == 8);
}

TEST_CASE("Direction/angle mapping matches the original step tables", "[city][aircraft]") {
    // A heading's DuneCity angle must point the same way as Micropolis's own
    // per-direction step vector for that heading.
    for (int direction = 1; direction <= 8; ++direction) {
        const ANGLETYPE angle = directionToAngle(direction);
        CHECK(angleToDirection(static_cast<int>(angle)) == direction);

        // DuneCity angles run counter-clockwise from east; y grows downwards,
        // which is also how the Micropolis tables are written.
        const int expectedX = (kCopterDx[direction] > 0) - (kCopterDx[direction] < 0);
        const int expectedY = (kCopterDy[direction] > 0) - (kCopterDy[direction] < 0);
        static const int angleX[NUM_ANGLES] = {  1,  1,  0, -1, -1, -1,  0,  1 };
        static const int angleY[NUM_ANGLES] = {  0, -1, -1, -1,  0,  1,  1,  1 };
        INFO("direction " << direction);
        CHECK(angleX[angle] == expectedX);
        CHECK(angleY[angle] == expectedY);

        // The plane uses the same eight headings as the helicopter.
        CHECK(((kPlaneDx[direction] > 0) - (kPlaneDx[direction] < 0)) == expectedX);
        CHECK(((kPlaneDy[direction] > 0) - (kPlaneDy[direction] < 0)) == expectedY);
    }
    // Every angle is reachable; the mapping is a bijection.
    std::set<int> angles;
    for (int direction = 1; direction <= 8; ++direction) angles.insert(directionToAngle(direction));
    CHECK(angles.size() == 8);
}

TEST_CASE("Take-off runs the original frame sequence exactly once", "[city][aircraft]") {
    // doAirplaneSprite: z-- while z > 8, and `if (z < 9) z = 3`.
    int frame = kAirplaneFirstTakeoffFrame;
    std::vector<int> sequence;
    for (int step = 0; step < 10 && frame > 0; ++step) {
        sequence.push_back(frame);
        frame = nextTakeoffFrame(frame);
    }
    CHECK(sequence == std::vector<int>{11, 10, 9});
    CHECK(frame == 0);
    // Frames 9..11 are the only take-off frames; the cruise heading after the
    // run is east, as in `z = 3`.
    CHECK(nextTakeoffFrame(kAirplaneLastTakeoffFrame) == 0);
    CHECK(directionToAngle(kAirplaneAfterTakeoffDirection) == RIGHT);
    // Plane take-off frames step due east in the original table.
    for (int takeoff = 9; takeoff <= 11; ++takeoff) {
        CHECK(kPlaneDx[takeoff] == kAirplaneStep);
        CHECK(kPlaneDy[takeoff] == 0);
    }
}

TEST_CASE("Heavy-traffic reporting follows the original gate and cooldown", "[city][aircraft]") {
    // doCopterSprite: density > 170, one random draw in eight, and nothing at
    // all while the 200-tick cooldown is running.
    CHECK_FALSE(shouldReportTraffic(kHeavyTrafficThreshold, 0, 0));
    CHECK(shouldReportTraffic(kHeavyTrafficThreshold + 1, 0, 0));
    CHECK(shouldReportTraffic(240, 0, 8));
    int accepted = 0;
    for (uint32_t bits = 0; bits < 64; ++bits) if (shouldReportTraffic(255, 0, bits)) ++accepted;
    CHECK(accepted == 8);                       // exactly one draw in eight
    for (uint32_t bits = 0; bits < 64; ++bits) CHECK_FALSE(shouldReportTraffic(255, 1, bits));
    CHECK(kReportCooldown == 200);
    CHECK(kHeavyTrafficSteerThreshold == 240);  // traffic.cpp's saturated cell
}

TEST_CASE("Off-map detection matches spriteNotInBounds", "[city][aircraft]") {
    const int w = 64, h = 64;
    CHECK_FALSE(notInBounds(0, 0, w, h));
    CHECK_FALSE(notInBounds(w * 16 - 1, h * 16 - 1, w, h));
    CHECK(notInBounds(-1, 0, w, h));
    CHECK(notInBounds(0, -1, w, h));
    CHECK(notInBounds(w * 16, 0, w, h));
    CHECK(notInBounds(0, h * 16, w, h));
}

TEST_CASE("Outside waypoints and the departure route", "[city][aircraft]") {
    const int w = 64, h = 48;

    // doAirplaneSprite draws destinations from [-50, size*16 + 50], so an
    // ordinary cruise waypoint is regularly off the map; that is the original's
    // only way of ending a flight.
    CHECK_FALSE(isOutsideMap(0, 0, w, h));
    CHECK_FALSE(isOutsideMap(w - 1, h - 1, w, h));
    CHECK(isOutsideMap(-1, 0, w, h));
    CHECK(isOutsideMap(0, -1, w, h));
    CHECK(isOutsideMap(w, 0, w, h));
    CHECK(isOutsideMap(0, h, w, h));

    // The departure waypoint must sit outside the map, past the arrival radius
    // so the plane keeps heading out, and past the notInBounds edge so the plane
    // is always retired at the boundary before it could reach the waypoint.
    CHECK(kAirplaneDepartureMarginTiles * kMicropolisUnitsPerTile > kAirplaneArriveDistance);
    CHECK(kAirplaneDepartureMarginTiles * kMicropolisUnitsPerTile > kAirplaneDestinationMargin);

    // Nearest edge, with a deterministic tie order (west, east, north, south)
    // so every peer and every reload derives the same route.
    CHECK(departureWaypoint(3, h / 2, w, h) == Coord(-kAirplaneDepartureMarginTiles, h / 2));
    CHECK(departureWaypoint(w - 4, h / 2, w, h)
          == Coord(w - 1 + kAirplaneDepartureMarginTiles, h / 2));
    CHECK(departureWaypoint(w / 2, 3, w, h) == Coord(w / 2, -kAirplaneDepartureMarginTiles));
    CHECK(departureWaypoint(w / 2, h - 4, w, h)
          == Coord(w / 2, h - 1 + kAirplaneDepartureMarginTiles));
    // A corner is a tie between two edges; west wins, and the same input always
    // gives the same answer.
    CHECK(departureWaypoint(0, 0, w, h) == Coord(-kAirplaneDepartureMarginTiles, 0));
    CHECK(departureWaypoint(0, 0, w, h) == departureWaypoint(0, 0, w, h));

    // Every route leads out, from every tile of a map of each supported scale.
    for (const int size : {51, 64, 128, 192, 384}) {
        for (int tile = 0; tile < size; tile += 7) {
            for (const Coord probe : {Coord(tile, 0), Coord(tile, size - 1), Coord(0, tile),
                                      Coord(size - 1, tile), Coord(tile, size / 2),
                                      Coord(size / 2, tile)}) {
                const Coord out = departureWaypoint(probe.x, probe.y, size, size);
                CHECK(isOutsideMap(out.x, out.y, size, size));
                // Never the (-1, -1) "no destination" sentinel on either axis.
                CHECK(out.x != INVALID_POS);
                CHECK(out.y != INVALID_POS);
            }
        }
    }
}

TEST_CASE("Sprite clock keeps the original 50ms cadence without drift", "[city][aircraft]") {
    CHECK(kMicropolisSpriteIntervalMs == 50);          // sim.c:70 sim_delay
    CHECK(isSpriteTick(0));
    int ticks = 0;
    // One in-game minute: 60 000 ms must be 1200 sprite ticks, not 1199/1201.
    const uint32_t cycles = 60000 / GAMESPEED_DEFAULT;
    for (uint32_t cycle = 1; cycle <= cycles; ++cycle) if (isSpriteTick(cycle)) ++ticks;
    CHECK(ticks == 60000 / kMicropolisSpriteIntervalMs);
    // spriteCycle is monotonic and never skips a value, so `% 4` and `% 5`
    // gates fire on every fourth and fifth tick exactly as upstream.
    uint32_t previous = spriteCycle(0);
    for (uint32_t cycle = 1; cycle <= cycles; ++cycle) {
        const uint32_t current = spriteCycle(cycle);
        CHECK(current - previous <= 1u);
        previous = current;
    }
}

TEST_CASE("Shipped ObjectData speeds equal the original sprite steps", "[city][aircraft][assets]") {
    const char* root = std::getenv("DUNE_CITY_SOURCE_DIR");
    REQUIRE(root != nullptr);
    INIFile data(std::string(root) + "/config/ObjectData.ini.default");
    // ObjectData stores tiles-per-cycle style world speed; the original covers
    // one axis step of its table per 50 ms sprite tick.
    const int helicopterMilli = static_cast<int>(
        data.getDoubleValue("Ambient Helicopter", "MaxSpeed", 0.0) * 1000.0 + 0.5);
    const int airplaneMilli = static_cast<int>(
        data.getDoubleValue("Ambient Airplane", "MaxSpeed", 0.0) * 1000.0 + 0.5);
    CHECK(helicopterMilli == worldSpeedMilli(kHelicopterStep, TILESIZE));
    CHECK(airplaneMilli == worldSpeedMilli(kAirplaneStep, TILESIZE));
    CHECK(helicopterMilli == 6400);
    CHECK(airplaneMilli == 10240);
    // Civilian aircraft never leave infantry behind when they are shot down.
    CHECK(data.getIntValue("Ambient Helicopter", "InfSpawnProp", -1) == 0);
    CHECK(data.getIntValue("Ambient Airplane", "InfSpawnProp", -1) == 0);
}

TEST_CASE("Shipped Micropolis aircraft art has every original frame", "[city][aircraft][assets]") {
    Sheet helicopter("city_helicopter");
    REQUIRE(helicopter.w == 8 * 32);
    REQUIRE(helicopter.h == 1 * 32);

    std::set<std::vector<unsigned char>> copterFrames;
    for (int angle = 0; angle < 8; ++angle) {
        INFO("helicopter angle " << angle);
        CHECK(helicopter.opaquePixels(angle, 0, 32));
        copterFrames.insert(helicopter.cell(angle, 0, 32));
    }
    CHECK(copterFrames.size() == 8);   // eight distinct original headings

    Sheet airplane("city_airplane");
    REQUIRE(airplane.w == 8 * 48);
    REQUIRE(airplane.h == kAirplaneSheetRows * 48);

    std::set<std::vector<unsigned char>> cruiseFrames;
    for (int angle = 0; angle < 8; ++angle) {
        INFO("airplane angle " << angle);
        CHECK(airplane.opaquePixels(angle, 0, 48));
        cruiseFrames.insert(airplane.cell(angle, 0, 48));
    }
    CHECK(cruiseFrames.size() == 8);

    // Row 1: the eight in-between headings, each rotated from an axis-aligned
    // original frame (east, north, west, south) and made of its colours only.
    const int inBetweenSource[8] = {0, 2, 2, 4, 4, 6, 6, 0};
    const auto colours = [](const std::vector<unsigned char>& rgba) {
        std::set<std::vector<unsigned char>> found;
        for (size_t i = 0; i + 3 < rgba.size(); i += 4)
            if (rgba[i + 3] != 0) found.insert({rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]});
        return found;
    };
    for (int angle = 0; angle < 8; ++angle) {
        INFO("airplane in-between heading " << angle);
        const auto cell = airplane.cell(angle, 1, 48);
        CHECK(airplane.opaquePixels(angle, 1, 48));
        cruiseFrames.insert(cell);
        const auto source = colours(airplane.cell(inBetweenSource[angle], 0, 48));
        for (const auto& colour : colours(cell)) CHECK(source.count(colour) == 1);
    }
    CHECK(cruiseFrames.size() == kAirplaneHeadingFrames);   // sixteen distinct headings

    // Rows 2..4 are take-off frames 9, 10 and 11: real, distinct artwork, and
    // repeated across the columns so angle indexing is harmless.
    std::set<std::vector<unsigned char>> takeoffFrames;
    for (int frame = kAirplaneLastTakeoffFrame; frame <= kAirplaneFirstTakeoffFrame; ++frame) {
        const int row = airplaneTakeoffRow(frame);
        const auto reference = airplane.cell(0, row, 48);
        CHECK(airplane.opaquePixels(0, row, 48));
        takeoffFrames.insert(reference);
        for (int angle = 1; angle < 8; ++angle) CHECK(airplane.cell(angle, row, 48) == reference);
        CHECK(reference != airplane.cell(0, 0, 48));
    }
    CHECK(takeoffFrames.size() == 3);

    // Both sheets stay inside the renderer's zoom-3 texture budget.
    CHECK(helicopter.w * 3 <= 2048);
    CHECK(airplane.w * 3 <= 2048);
    CHECK(airplane.h * 3 <= 2048);
}

TEST_CASE("Airplane steering turns onto the bearing and then holds it", "[city][aircraft]") {
    const FixPoint tolerance = airplaneAimTolerance();
    // Far from the waypoint with no cross-track allowance: pure aiming.
    const auto steer = [](FixPoint heading, FixPoint bearing) {
        return airplaneSteer(heading, bearing, FixPoint(100000), FixPoint(0));
    };
    // Within the original 45-degree step it turns exactly onto the bearing...
    CHECK(steer(FixPoint(0), FixPoint(1) / 2) == FixPoint(1) / 2);
    CHECK(steer(FixPoint(0), FixPoint(15) / 2) == FixPoint(15) / 2);   // across east, right
    // ...and beyond it, turns one step towards it, the shorter way round.
    CHECK(steer(FixPoint(0), FixPoint(3)) == FixPoint(1));
    CHECK(steer(FixPoint(1), FixPoint(6)) == FixPoint(0));
    CHECK(steer(FixPoint(7), FixPoint(2)) == FixPoint(0));
    // Straight behind: left, deterministically.
    CHECK(steer(FixPoint(0), FixPoint(4)) == FixPoint(1));
    // On course (rounding noise along a straight leg) it does not turn at all.
    CHECK(steer(FixPoint(2), FixPoint(2) + tolerance) == FixPoint(2));
    CHECK(steer(FixPoint(2), FixPoint(2) - tolerance) == FixPoint(2));
    CHECK(steer(FixPoint(0), FixPoint(8) - tolerance / 2) == FixPoint(0));

    // Near the waypoint it holds a course that already passes close enough:
    // 0.2 eighths (9 degrees) off at 200 world units misses by ~31 units.
    const FixPoint off = FixPoint(1) / 5;
    CHECK(airplaneSteer(FixPoint(0), off, FixPoint(200), FixPoint(100)) == FixPoint(0));
    CHECK(airplaneSteer(FixPoint(0), FixPoint(8) - off, FixPoint(200), FixPoint(100)) == FixPoint(0));
    // ...but not one that misses by more, and never a waypoint abeam or behind.
    CHECK(airplaneSteer(FixPoint(0), off, FixPoint(2000), FixPoint(100)) == off);
    CHECK(airplaneSteer(FixPoint(0), FixPoint(2), FixPoint(10), FixPoint(100)) == FixPoint(1));
    CHECK(airplaneSteer(FixPoint(0), FixPoint(5), FixPoint(10), FixPoint(100)) == FixPoint(7));

    // Every bearing on a fine grid from every heading: never overshoots, never
    // turns more than the original step, and arrives within the tolerance.
    for (int h = 0; h < 64; ++h) {
        for (int b = 0; b < 64; ++b) {
            FixPoint heading = FixPoint(h) / 8;
            const FixPoint bearing = FixPoint(b) / 8;
            int steps = 0;
            int lastSign = 0;
            for (; steps < 8; ++steps) {
                const FixPoint next = steer(heading, bearing);
                if (next == heading) break;
                FixPoint turn = next - heading;
                while (turn > 4) turn -= 8;
                while (turn <= -4) turn += 8;
                CHECK(FixPoint::abs(turn) <= kAirplaneMaxTurn);
                const int sign = turn > 0 ? 1 : -1;
                if (lastSign != 0) CHECK(sign == lastSign);   // no left-right
                lastSign = sign;
                CHECK(next >= 0);
                CHECK(next < 8);
                heading = next;
            }
            CHECK(steps <= 4);
            FixPoint error = bearing - heading;
            while (error > 4) error -= 8;
            while (error <= -4) error += 8;
            CHECK(FixPoint::abs(error) <= tolerance);
        }
    }
}

TEST_CASE("Airplane is drawn on sixteen headings at the original speeds", "[city][aircraft]") {
    for (int frame = 0; frame < kAirplaneHeadingFrames; ++frame) {
        const FixPoint heading = FixPoint(frame) / 2;
        CHECK(airplaneHeadingFrame(heading) == frame);
        // Within a quarter of an eighth either way it is still the same frame.
        CHECK(airplaneHeadingFrame(heading + FixPoint(1) / 5) == frame);
        CHECK(airplaneHeadingFrame(heading - FixPoint(1) / 5 + (frame == 0 ? 8 : 0)) == frame);
        CHECK(airplaneCruiseColumn(frame) == frame / 2);
        CHECK(airplaneCruiseRow(frame) == frame % 2);
    }
    CHECK(airplaneHeadingFrame(FixPoint(8) - FixPoint(1) / 8) == 0);   // wraps to east
    CHECK(airplaneTakeoffRow(9) == 2);
    CHECK(airplaneTakeoffRow(10) == 3);
    CHECK(airplaneTakeoffRow(11) == 4);

    // The eight original headings keep the original table speeds.
    const FixPoint axis = FixPoint(10240) / 1000;
    for (int angle = 0; angle < 8; ++angle)
        CHECK(airplaneHeadingSpeed(axis, 2 * angle)
              == headingSpeed(axis, angle, kAirplaneStep, kAirplaneDiagonalStep));
    // In between, the mean of the axis and diagonal magnitudes.
    const FixPoint diagonal = headingSpeed(axis, RIGHTUP, kAirplaneStep, kAirplaneDiagonalStep);
    CHECK(airplaneHeadingSpeed(axis, 1) == (axis + diagonal) / 2);
    CHECK(airplaneHeadingSpeed(axis, 15) == (axis + diagonal) / 2);
}

TEST_CASE("Aircraft art provenance records the original XPM sources", "[city][aircraft][assets]") {
    const std::string manifest = manifestText();
    // Every original frame file has to be named, so a silently redrawn sheet
    // cannot pass as imported art.
    for (int index = 0; index <= 7; ++index)
        CHECK(manifest.find("obj2-" + std::to_string(index) + ".xpm") != std::string::npos);
    for (int index = 0; index <= 10; ++index)
        CHECK(manifest.find("obj3-" + std::to_string(index) + ".xpm") != std::string::npos);
    // The in-between headings say what they were rotated from and how.
    CHECK(manifest.find("rotated_degrees_ccw") != std::string::npos);
    CHECK(manifest.find("Scale2x x3, nearest rotation, centre sample") != std::string::npos);
    CHECK(manifest.find("scripts/import-micropolis-aircraft.py") != std::string::npos);
    CHECK(manifest.find("GPL-3.0-or-later") != std::string::npos);
}

TEST_CASE("A computer player buys planes only when its own planes have paid", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // No evidence yet: the free plane flies first.
    CHECK_FALSE(purchasePays(1000000, 0));
    CHECK_FALSE(purchasePays(1000000, kPurchaseEvidenceFlights - 1));
    CHECK(purchasePays(kPlanePrice, 1));
    CHECK_FALSE(purchasePays(kPlanePrice - 1, 1));
    // Three flights ended: they must have destroyed 4500 credits between them.
    CHECK_FALSE(purchasePays(3 * kPlanePrice - 1, 3));
    CHECK(purchasePays(3 * kPlanePrice, 3));
    // A defended city (391 credits a flight in the first AI matches) does not pay; an open one does.
    CHECK_FALSE(purchasePays(391 * 100, 100));
    CHECK(purchasePays(5600 * 100, 100));
}

TEST_CASE("A computer player with heaps of money buys planes that do not pay", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // Twice a full ten planes' price beyond its reserves, and for as long as that lasts.
    CHECK(kRichSurplus == 30000);
    // Stefan, 2026-11-24: "maybe you get one free plane every 5 mins".
    CHECK(kFreePlaneMs == 300000);
    CHECK_FALSE(richBuys(kRichSurplus - 1));
    CHECK(richBuys(kRichSurplus));
    CHECK(richBuys(1000000));
}

TEST_CASE("Another Airport is built only when its free planes repay its price in 20 minutes", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // 5,000 over 20 minutes with a free plane every five minutes: 1,250 a flight.
    CHECK_FALSE(extraAirportPays(1000000, kAirportEvidenceFlights - 1, 5000));
    CHECK(extraAirportPays(1250, kAirportEvidenceFlights, 5000));
    CHECK_FALSE(extraAirportPays(1249, kAirportEvidenceFlights, 5000));
    // A two-minute clock (an experiment) halves the bar's flights: 500 a flight.
    CHECK(extraAirportPays(500, 10, 5000, 120000));
    CHECK_FALSE(extraAirportPays(499, 10, 5000, 120000));
    CHECK_FALSE(extraAirportPays(1000000, 10, 5000, 0));
    // (The production-line arms of protocols 137-201 went with City Plane Build Time; Stefan, 2026-11-29:
    // "revert planes so that they take no build time so you can spam them when you have excess money".)
}

TEST_CASE("PlaneSpam buys only from cash beyond twice the spending reserve", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // Stefan, 2026-11-29: "the ai cant break the gridlock ... mass airplanes will too". After paying,
    // the house still holds its reserve twice over.
    CHECK(planeSpamBuys(2 * 8000 + kPlanePrice, 8000));
    CHECK_FALSE(planeSpamBuys(2 * 8000 + kPlanePrice - 1, 8000));
    CHECK(planeSpamBuys(kPlanePrice, 0));
    CHECK_FALSE(planeSpamBuys(kPlanePrice - 1, 0));
    CHECK_FALSE(planeSpamBuys(1000000, -1));
    // Ten planes from 3,000 of reserve need 21,000 for the last one: 6,000 kept plus 15,000 spent.
    int64_t money = 21000;
    int planes = 0;
    while (planes < kMaxPlanesPerHouse && planeSpamBuys(money, 3000)) { money -= kPlanePrice; ++planes; }
    CHECK(planes == 10);
    CHECK(money == 6000);
}

TEST_CASE("PlaneSpam waits ten minutes and spends at most 30% of a window's income", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // Main, 2026-11-29, from Stefan's Alkozeltser game: "Starting cash isn't 'excess'".
    CHECK(kPlaneOpeningCycles == 37500);   // ten minutes at 16 ms a cycle
    CHECK_FALSE(planeOpeningOver(0));
    CHECK_FALSE(planeOpeningOver(kPlaneOpeningCycles - 1));
    CHECK(planeOpeningOver(kPlaneOpeningCycles));

    // A fresh game: no income, no budget, whatever the starting cash.
    PlaneSpamWindow window;
    window.roll(100, 0);
    CHECK(window == PlaneSpamWindow{});
    CHECK(window.allowance(0) == 0);
    CHECK_FALSE(window.allows(0));
    // Within the first window the budget is 30% of what has come in so far.
    CHECK(window.allowance(10000) == 3000);
    CHECK(window.allows(10000));
    CHECK_FALSE(window.allows(4999));
    // At ten minutes the window rolls: 20,000 earned is the last window's income; nothing spent yet.
    window.spent = 3000;
    window.roll(kPlaneSpamWindowCycles, 20000);
    CHECK(window.start == kPlaneSpamWindowCycles);
    CHECK(window.incomeAtStart == 20000);
    CHECK(window.previousIncome == 20000);
    CHECK(window.spent == 0);
    // 30% of 20,000 is four planes; the fifth would be 7,500.
    int planes = 0;
    while (window.allows(20000)) { window.spent += kPlanePrice; ++planes; }
    CHECK(planes == 4);
    // A better current window raises the budget: 30,000 earned so far allows 9,000.
    CHECK(window.allowance(20000 + 30000) == 9000);
    CHECK(window.allows(20000 + 30000));
    // A late roll scales to ten minutes: 60,000 over twenty minutes is 30,000 a window.
    window.roll(3 * kPlaneSpamWindowCycles, 80000);
    CHECK(window.previousIncome == 30000);
    CHECK(window.spent == 0);
    // A save from before the window starts at cycle 0: its first roll averages the whole game.
    PlaneSpamWindow legacy;
    legacy.roll(10 * kPlaneSpamWindowCycles, 500000);
    CHECK(legacy.previousIncome == 50000);
    CHECK(legacy.allowance(500000) == 15000);
}

TEST_CASE("Money at five times the reserve is abundant", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // Main, 2026-11-29: "an AI with credits >= 5x its reserve after the 10-minute mark must not wait more
    // than about 1 minute for planes (the built-out or 30% cap must not hold it)".
    CHECK(kPlaneAbundantReserves == 5);
    CHECK(planeMoneyAbundant(16500, 3300));
    CHECK_FALSE(planeMoneyAbundant(16499, 3300));
    CHECK(planeMoneyAbundant(800000, 3300));
    CHECK_FALSE(planeMoneyAbundant(1000000, 0));
    CHECK_FALSE(planeMoneyAbundant(1000000, -1));
}

TEST_CASE("The city airplane is scored like a unit and bought against the army's score", "[city][aircraft]") {
    using namespace DuneCity::CityAircraft;
    // Value destroyed (milli credits) per price of the flights that ended, plus one price of prior.
    CHECK(planePerformanceScore(0, 0) == 0);
    CHECK(planePerformanceScore(int64_t(kPlanePrice) * 1000 * 2, 1) == 1000000);      // 3000 destroyed, one flight: x1.0
    CHECK(planePerformanceScore(int64_t(606) * 1000 * 10, 10) == 367272);            // an ordinary AI city: x0.37
    // Bought at the army's own score, between x0.5 and x1.0.
    CHECK(planeBuyScore(0) == kPlaneBuyScoreCeiling);
    CHECK(planeBuyScore(300000) == kPlaneBuyScoreFloor);
    CHECK(planeBuyScore(700000) == 700000);
    CHECK(planeBuyScore(2500000) == kPlaneBuyScoreCeiling);
    CHECK_FALSE(planeWorthBuying(int64_t(100000) * 1000, 0, 700000));                // no flight has ended
    CHECK_FALSE(planeWorthBuying(int64_t(606) * 1000 * 10, 10, 700000));             // x0.37 against x0.7
    CHECK(planeWorthBuying(int64_t(5746) * 1000 * 10, 10, 700000));                  // a thin city: x3.5
}

