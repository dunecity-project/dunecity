#ifndef DUNECITY_CITYTRAFFICVIEW_H
#define DUNECITY_CITYTRAFFICVIEW_H

#include <cstdint>
#include <random>
#include <vector>

class Map;

namespace DuneCity {

class CitySimulation;

/// The cars on the city roads. Purely what you see: it reads the simulation's traffic density and
/// drives cars along the roads to match it, but it has its own random numbers, is never saved and
/// nothing in the game reads it back.
///
/// Every car drives on from tile to tile, takes bends and turnings, keeps its distance and gives way
/// at junctions. When the traffic of a road changes, cars join and leave one at a time.
class CityTrafficView {
public:
    /// Sprite sheet: one column per heading, clockwise from east, and one row per car colour.
    /// A cell is 3/8 of a tile. Must match scripts/draw-city-roads.py.
    static constexpr int headings = 32;
    static constexpr int colours = 7;

    struct Car {
        int tile;           ///< y * map width + x
        int next;           ///< next car on the same tile, or -1
        uint8_t in, out;    ///< direction of travel when entering and when leaving the tile (N, E, S, W)
        uint8_t colour;
        bool leaving;       ///< fading out
        float along;        ///< distance driven on this tile, in tiles
        float speed, cruise;///< tiles per game cycle
        float opacity;      ///< 0 to 1
        float waiting;      ///< cycles spent giving way
    };

    /// Where a car is drawn: position within its tile (0 to 1) and column of the sprite sheet.
    struct Pose { float x, y; int heading; };

    /// Drives the cars up to the given game cycle; the same cycle again (game paused) does nothing.
    void update(const Map& map, const CitySimulation& city, uint32_t cycle);

    /// Calls draw(car, pose) for every car on a tile.
    template<class Draw>
    void forCarsOn(int x, int y, Draw&& draw) const {
        const int tile = y * width + x;
        if(x < 0 || x >= width || tile < 0 || tile >= static_cast<int>(firstCar.size())) return;
        for(int c = firstCar[tile]; c >= 0; c = cars[c].next) draw(cars[c], pose(cars[c]));
    }

    size_t numCars() const { return cars.size(); }

private:
    static Pose pose(const Car& car);
    bool isRoad(const Map& map, int x, int y) const;
    int roadsAround(const Map& map, int tile) const;
    void scanRoads(const Map& map, const CitySimulation& city, bool settled);
    int chooseExit(const Map& map, int tile, int in);
    float gapAhead(const Map& map, int index) const;
    bool mustGiveWay(const Map& map, const Car& car) const;
    void drive(const Map& map, float cycles);
    void join(const Map& map, float carsPerWanted, bool settled);
    void indexCars();
    float chance() { return std::uniform_real_distribution<float>(0.f, 1.f)(random); }

    std::vector<Car> cars;
    std::vector<int> firstCar;      ///< per tile, or -1
    std::vector<int> roads;         ///< tiles with a road
    std::vector<float> wanted;      ///< cars each tile should have, following the traffic density gradually
    std::vector<float> target;      ///< cars each tile should have by the latest traffic density
    float totalWanted = 0;
    int width = 0, height = 0;
    uint32_t lastCycle = 0, lastRoadScan = 0;
    std::minstd_rand random{20261227};
};

} // namespace DuneCity
#endif
