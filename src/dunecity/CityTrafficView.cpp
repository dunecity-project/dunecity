#include <dunecity/CityTrafficView.h>

#include <Map.h>
#include <Tile.h>
#include <dunecity/CitySimulation.h>

#include <algorithm>
#include <bitset>
#include <cmath>

namespace DuneCity {

namespace {

constexpr int stepX[4] = {0, 1, 0, -1};     // N, E, S, W, the order of the road connection mask
constexpr int stepY[4] = {-1, 0, 1, 0};

constexpr float pi = 3.14159265f;
constexpr float laneOffset = 6.f / 32;      // lane centre from the middle of the road, keeping right
constexpr float rightRadius = .5f - laneOffset, leftRadius = .5f + laneOffset;

constexpr float cruiseSpeed = 1.f / 56;     // tiles per game cycle: a tile in about 0.9 s
constexpr float acceleration = cruiseSpeed / 40, braking = cruiseSpeed / 14;
constexpr float closest = .30f;             // between the middles of two cars, in tiles
constexpr float easeOff = .45f;             // distance over which a car slows down behind another
constexpr float fadeCycles = 45;
constexpr float journeyCycles = 1200;       // how long a car stays on busy roads
constexpr float joinCycles = 120;           // how fast missing cars turn up
constexpr float patience = 110;             // cycles a car gives way before it goes anyway
constexpr uint32_t roadScanCycles = 60;
constexpr uint32_t resetCycles = 250;       // after such a jump the roads are filled afresh
constexpr size_t mostCars = 4000;

int right(int direction) { return (direction + 1) & 3; }
int left(int direction) { return (direction + 3) & 3; }
int back(int direction) { return (direction + 2) & 3; }

float pathLength(int in, int out) {
    return out == right(in) ? pi / 2 * rightRadius : out == left(in) ? pi / 2 * leftRadius : 1.f;
}

} // namespace

CityTrafficView::Pose CityTrafficView::pose(const Car& car) {
    const float dx = stepX[car.in], dy = stepY[car.in];
    const float rx = stepX[right(car.in)], ry = stepY[right(car.in)];
    float x, y, turned = 0;
    if(car.out == car.in) {
        x = .5f + rx * laneOffset + dx * (car.along - .5f);
        y = .5f + ry * laneOffset + dy * (car.along - .5f);
    } else {
        // A quarter circle around the corner of the tile on the side the car turns to.
        const float side = car.out == right(car.in) ? 1.f : -1.f;
        const float radius = side > 0 ? rightRadius : leftRadius;
        const float angle = car.along / radius;
        const float across = .5f * side - side * radius * std::cos(angle), ahead = radius * std::sin(angle) - .5f;
        x = .5f + rx * across + dx * ahead;
        y = .5f + ry * across + dy * ahead;
        turned = side * angle;
    }
    const float angle = (car.in - 1) * (pi / 2) + turned;
    return {x, y, static_cast<int>(std::lround(angle * headings / (2 * pi))) & (headings - 1)};
}

bool CityTrafficView::isRoad(const Map& map, int x, int y) const {
    return map.tileExists(x, y) && map.getTile(x, y)->isRoad();
}

int CityTrafficView::roadsAround(const Map& map, int tile) const {
    int mask = 0;
    for(int d = 0; d < 4; ++d)
        if(isRoad(map, tile % width + stepX[d], tile / width + stepY[d])) mask |= 1 << d;
    return mask;
}

/// Works out how many cars each road tile should have.
void CityTrafficView::scanRoads(const Map& map, const CitySimulation& city, bool settled) {
    roads.clear();
    std::fill(target.begin(), target.end(), 0.f);
    for(int y = 0; y < height; ++y)
        for(int x = 0; x < width; ++x) {
            const int tile = y * width + x;
            if(!map.getTile(x, y)->isRoad()) {
                wanted[tile] = 0;
                continue;
            }
            roads.push_back(tile);
            // Density runs from 0 to 240, and Micropolis drew light traffic from 64 and heavy traffic from 192.
            target[tile] = std::clamp((city.getTrafficDensityMap().worldGet(x, y) - 24) / 100.f, 0.f, 1.8f);
        }
    // The density map marks short, busy stretches with nothing between them. Their cars come from
    // somewhere and go somewhere, so let traffic thin out along the roads around them.
    for(int pass = 0; pass < 7; ++pass)
        for(const int tile : roads)
            for(int d = 0; d < 4; ++d) {
                const int x = tile % width + stepX[d], y = tile / width + stepY[d];
                if(isRoad(map, x, y)) target[tile] = std::max(target[tile], target[y * width + x] * .72f - .03f);
            }
    totalWanted = 0;
    for(const int tile : roads) {
        wanted[tile] += (target[tile] - wanted[tile]) * (settled ? 1.f : .2f);
        totalWanted += wanted[tile];
    }
}

int CityTrafficView::chooseExit(const Map& map, int tile, int in) {
    float weight[4] = {}, total = 0;
    for(const int d : {in, left(in), right(in)}) {
        const int x = tile % width + stepX[d], y = tile / width + stepY[d];
        if(!isRoad(map, x, y)) continue;
        weight[d] = (.04f + wanted[y * width + x]) * (d == in ? 2.5f : 1.f);
        total += weight[d];
    }
    float pick = chance() * total;
    for(int d = 0; d < 4; ++d)
        if(weight[d] > 0 && (pick -= weight[d]) <= 0) return d;
    return in;      // the end of the road
}

void CityTrafficView::indexCars() {
    std::fill(firstCar.begin(), firstCar.end(), -1);
    for(size_t c = 0; c < cars.size(); ++c) {
        cars[c].next = firstCar[cars[c].tile];
        firstCar[cars[c].tile] = static_cast<int>(c);
    }
}

/// Distance to the next car on the same way: on this tile, or just past its edge.
float CityTrafficView::gapAhead(const Map& map, int index) const {
    const Car& car = cars[index];
    const float remaining = pathLength(car.in, car.out) - car.along;
    float gap = 9;
    const auto consider = [&](float distance, int other) {
        if(distance > 0 || (distance == 0 && other > index)) gap = std::min(gap, distance);
    };
    for(int c = firstCar[car.tile]; c >= 0; c = cars[c].next) {
        if(c == index) continue;
        const Car& other = cars[c];
        if(other.in == car.in) consider(other.along - car.along, c);
        else if(other.out == car.out) consider(remaining - (pathLength(other.in, other.out) - other.along), c);
    }
    const int x = car.tile % width + stepX[car.out], y = car.tile / width + stepY[car.out];
    if(map.tileExists(x, y))
        for(int c = firstCar[y * width + x]; c >= 0; c = cars[c].next)
            if(cars[c].in == car.out) consider(remaining + cars[c].along, c);
    return gap;
}

/// A car reaching a junction waits for the cars crossing it.
bool CityTrafficView::mustGiveWay(const Map& map, const Car& car) const {
    const int x = car.tile % width + stepX[car.out], y = car.tile / width + stepY[car.out];
    if(!isRoad(map, x, y)) return false;
    const auto isJunction = [&](int tile) { return std::bitset<4>(roadsAround(map, tile)).count() > 2; };
    const int ahead = y * width + x;
    bool crossing = false;
    for(int c = firstCar[ahead]; c >= 0; c = cars[c].next)
        crossing |= ((cars[c].in ^ car.out) & 1) && !cars[c].leaving;
    return crossing && isJunction(ahead) && !isJunction(car.tile);
}

void CityTrafficView::drive(const Map& map, float cycles) {
    const bool tooMany = cars.size() > totalWanted * 1.1f + 1;
    for(size_t c = 0; c < cars.size(); ++c) {
        Car& car = cars[c];
        float length = pathLength(car.in, car.out);
        const float gap = gapAhead(map, static_cast<int>(c));
        float room = gap - closest;
        const float toEdge = length - car.along;
        if(toEdge < .5f && car.waiting < patience && mustGiveWay(map, car)) {
            room = std::min(room, toEdge - .12f);
            if(car.speed < cruiseSpeed / 4) car.waiting += cycles;
        }
        const float wish = car.cruise * (car.out == car.in ? 1.f : .75f) * std::clamp(room / easeOff, 0.f, 1.f);
        car.speed += std::clamp(wish - car.speed, -braking * cycles, acceleration * cycles);
        car.along += std::min(car.speed * cycles, std::max(0.f, room));

        // Cars leave a busy road now and then and an empty one soon, so traffic thins out gradually.
        const float stay = wanted[car.tile] < .1f ? journeyCycles / 6 : tooMany ? journeyCycles / 3 : journeyCycles;
        if(chance() < cycles / stay) car.leaving = true;
        const int x = car.tile % width, y = car.tile / width;
        if(!isRoad(map, x + stepX[car.out], y + stepY[car.out]) && car.along > .25f) car.leaving = true;
        car.opacity = std::clamp(car.opacity + (car.leaving ? -cycles : cycles) / fadeCycles, 0.f, 1.f);

        if(!isRoad(map, x, y)) {
            car.opacity = 0;
            car.leaving = true;
        } else if(car.along >= length) {
            const int nextX = x + stepX[car.out], nextY = y + stepY[car.out];
            if(isRoad(map, nextX, nextY)) {
                car.tile = nextY * width + nextX;
                car.along = std::min(car.along - length, .4f);
                car.in = car.out;
                car.out = static_cast<uint8_t>(chooseExit(map, car.tile, car.in));
                car.waiting = 0;
            } else {
                car.along = length;
                car.leaving = true;
            }
        }
    }
    cars.erase(std::remove_if(cars.begin(), cars.end(), [](const Car& car) { return car.leaving && car.opacity <= 0; }), cars.end());
    indexCars();
}

/// Lets cars join the busy roads. Settled: they have been driving there for a while.
void CityTrafficView::join(const Map& map, float carsPerWanted, bool settled) {
    for(const int tile : roads) {
        if(wanted[tile] <= 0 || !isRoad(map, tile % width, tile / width)) continue;
        for(float expected = wanted[tile] * carsPerWanted; expected > 0; expected -= 1) {
            if(chance() >= expected || cars.size() >= mostCars) continue;
            const int around = roadsAround(map, tile);
            if(!around) continue;
            int from;
            do from = static_cast<int>(random() >> 8) & 3; while(!(around & (1 << from)));
            Car car{};
            car.tile = tile;
            car.in = static_cast<uint8_t>(back(from));
            car.out = static_cast<uint8_t>(chooseExit(map, tile, car.in));
            if(!(around & (1 << car.out))) {        // pull out of the end of the road, not into it
                car.in = car.out = static_cast<uint8_t>(from);
                car.along = .5f + chance() * .3f;
            } else {
                car.along = chance() * pathLength(car.in, car.out);
            }
            bool clear = true;
            for(int c = firstCar[tile]; c >= 0; c = cars[c].next)
                clear &= (cars[c].in != car.in && cars[c].out != car.out) || std::abs(cars[c].along - car.along) > closest * 1.3f;
            if(!clear) continue;
            car.colour = static_cast<uint8_t>(static_cast<int>(chance() * colours) % colours);
            car.cruise = cruiseSpeed * (.88f + .24f * chance());
            car.speed = settled ? car.cruise : car.cruise / 3;
            car.opacity = settled ? 1.f : 0.f;
            car.next = firstCar[tile];
            firstCar[tile] = static_cast<int>(cars.size());
            cars.push_back(car);
        }
    }
}

void CityTrafficView::update(const Map& map, const CitySimulation& city, uint32_t cycle) {
    const bool restart = map.getSizeX() != width || map.getSizeY() != height
                      || cycle < lastCycle || cycle - lastCycle > resetCycles;
    if(cycle == lastCycle && !restart) return;
    if(restart) {
        width = map.getSizeX();
        height = map.getSizeY();
        cars.clear();
        firstCar.assign(static_cast<size_t>(width) * height, -1);
        wanted.assign(firstCar.size(), 0.f);
        target.assign(firstCar.size(), 0.f);
    }
    if(restart || cycle - lastRoadScan >= roadScanCycles) {
        lastRoadScan = cycle;
        scanRoads(map, city, restart);
    }
    const uint32_t elapsed = restart ? 0 : cycle - lastCycle;
    lastCycle = cycle;
    if(restart) {
        join(map, 1, true);
        return;
    }
    const int steps = std::clamp(static_cast<int>(elapsed + 3) / 4, 1, 10);
    for(int s = 0; s < steps; ++s) drive(map, static_cast<float>(elapsed) / steps);
    const float missing = totalWanted - cars.size();
    if(missing > 0) join(map, missing / totalWanted * elapsed / joinCycles, false);
}

} // namespace DuneCity
