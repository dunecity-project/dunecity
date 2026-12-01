// Launcher rockets against static targets (Stefan, 2026-11-30: "launcher missiles they just seem way less
// good compared to original dune legacy ones ... double check against dune dynasty and open dune").
//
// Launch-heading check first: real Launchers, Deviators and a Combat Tank (control) fire through
// UnitBase::attack at every target from 8 directions and 3 ranges. Each new Launcher and Deviator
// rocket must leave heading at the target's centre (protocol 255, as Dynasty and OpenDUNE aim with
// Tools_Index_GetTile); the Tank's shell must still fly to the nearest footprint tile.
//
// Engine arms fire real Launcher pairs through UnitBase::attack, production Bullet flight and Map::damage:
//   now        the shipped rules (City ground damage, centre aim at buildings)
//   original   the "Original Dune II damage" match option (Dynasty's full centre payload)
//   nearest    a rocket aimed at a building's nearest footprint tile, as before protocol 255; production
//              Bullet constructed with the arguments UnitBase::attack passed, that tile as destination
// Legacy arms re-run the pre-Dynasty rocket on the same geometry with the engine's own FixPoint
// arithmetic, because that code is no longer in the binary:
//   legacy     upstream Dune Legacy 3f68ac17 (src/Bullet.cpp, src/Map.cpp): uniform radius in
//              [0, TILESIZE/2 + tiles] world units, speed 17.5, 22-cycle fuse, 4.5/256 turn per cycle,
//              half-tile Euclidean blast, payload >> (distance/16 + 1)
//   city758    DuneCity 1.0.758 (873c130ef^): Dynasty's limit/halving radius in world units (a quarter
//              of Dynasty's scale), speed 19.2, otherwise as legacy
// Per rocket: impact, damage (validated against the target's measured health loss), flight cycles.
// Kill runs: four real Launchers at the four sides, real hit points, natural cadence.
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <Bullet.h>
#include <Explosion.h>
#include <DynastyProjectile.h>
#include <OrdinaryDamagePolicy.h>
#include <mod/ModManager.h>
#include <units/UnitBase.h>
#include <structures/StructureBase.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace launcher_accuracy {

void require(bool ok, const std::string& why) {
    if(!ok) throw std::runtime_error(why);
}

constexpr int kAnchor = 32;
const int kRanges[] = {3, 6, 9};
const int kTargets[] = {Unit_Tank, Structure_RocketTurret, Structure_WindTrap, Structure_HeavyFactory};
const Coord kDirections[] = {Coord(1, 0), Coord(1, 1), Coord(0, 1), Coord(-1, 1),
                             Coord(-1, 0), Coord(-1, -1), Coord(0, -1), Coord(1, -1)};

std::string fixtureMap() {
    std::string data = "[BASIC]\nVersion=2\nWinFlags=3\nLoseFlags=1\nTechLevel=8\n[MAP]\nSizeX=64\nSizeY=64\n";
    for(int row = 0; row < 64; ++row) {
        char key[16];
        std::snprintf(key, sizeof(key), "%03d=", row);
        data += key + std::string(64, '%') + "\n";
    }
    // Two non-combat MCVs keep both houses alive, far from the range.
    data += "[Player1]\nCredits=2000\nBrain=Team1\n[Player2]\nCredits=2000\nBrain=Team2\n"
            "[UNITS]\nID001=Player1,MCV,256,0,64,Area Guard\nID002=Player2,MCV,256,4095,64,Area Guard\n";
    return data;
}

const char* targetName(int itemID) {
    switch(itemID) {
        case Unit_Tank: return "tank";
        case Structure_RocketTurret: return "rocket_turret_1x1";
        case Structure_WindTrap: return "windtrap_2x2";
        case Structure_HeavyFactory: return "heavy_factory_3x2";
        default: return "unknown";
    }
}

struct Match {
    std::unique_ptr<Game> game;
    House* owner = nullptr;
    House* enemy = nullptr;
    ObjectBase* target = nullptr;
};

Match startMatch(const std::string& mapData, int seed, bool originalDamage, int targetItem) {
    Match m;
    auto options = settings.gameOptions;
    options.fogOfWar = false;
    options.rocketTurretsNeedPower = true;  // the target turret has no power and never fires
    options.originalUnitDamage = originalDamage;
    GameInitSettings init("launcher-accuracy.ini", mapData, "Launcher accuracy", true, options);
    init.randomSeed = seed;
    GameInitSettings::HouseInfo shooters(HOUSE_ATREIDES, 1);
    shooters.addPlayerInfo({"Launcher tester", "HumanPlayer"});
    init.addHouseInfo(shooters);
    GameInitSettings::HouseInfo targets(HOUSE_HARKONNEN, 2);
    targets.addPlayerInfo({"Target", "HumanPlayer"});
    init.addHouseInfo(targets);
    m.game = std::make_unique<Game>();
    currentGame = m.game.get();
    m.game->bReplay = true;  // private fixture, never a match-analytics sample
    m.game->initGame(init);
    m.game->bReplay = false;
    m.game->initializeGameLoop();
    require(m.game->getGameInitSettings().getGameOptions().originalUnitDamage == originalDamage,
            "The match did not keep its damage rule");
    m.owner = m.game->getHouse(HOUSE_ATREIDES);
    m.enemy = m.game->getHouse(HOUSE_HARKONNEN);
    require(m.owner && m.enemy, "Launcher fixture houses missing");
    if(targetItem == Unit_Tank) {
        auto& data = m.game->objectData.data[Unit_Tank][HOUSE_HARKONNEN];
        data.maxspeed = 0;
        auto* tank = m.enemy->createUnit(Unit_Tank, true);
        require(tank != nullptr, "Could not create the target Tank");
        tank->deploy(Coord(kAnchor, kAnchor));
        tank->doSetAttackMode(STOP);
        tank->numWeapons = 0;
        m.target = tank;
    } else {
        auto* building = m.enemy->placeStructure(NONE_ID, targetItem, kAnchor, kAnchor, true, true);
        require(building != nullptr, "Could not place the target building");
        // Only rockets may cost it hit points: no power-shortage or foundation decay.
        building->powerDamageTimer = 1 << 30;
        building->foundationDegrades = false;
        m.target = building;
    }
    m.target->setVisible(VIS_ALL, true);
    return m;
}

Coord footprint(const ObjectBase* target) {
    return target->isAStructure() ? static_cast<const StructureBase*>(target)->getStructureSize() : Coord(1, 1);
}

// The launcher's tile `range` tiles beyond the target's footprint edge in direction d; diagonals keep
// the octile distance UnitBase measures (blockDistance) at about `range`.
Coord shooterTile(const ObjectBase* target, Coord d, int range) {
    const Coord size = footprint(target);
    const int step = (d.x != 0 && d.y != 0) ? lround(range / std::sqrt(2.0)) : range;
    auto axis = [&](int dir, int extent) {
        return dir > 0 ? kAnchor + extent - 1 + step : dir < 0 ? kAnchor - step : kAnchor + (extent - 1) / 2;
    };
    return Coord(axis(d.x, size.x), axis(d.y, size.y));
}

UnitBase* placeLauncher(Match& m, Coord tile) {
    auto* launcher = m.owner->createUnit(Unit_Launcher, true);
    require(launcher != nullptr, "Could not create a Launcher");
    launcher->deploy(tile);
    const Coord aim = m.target->isAStructure()
        ? static_cast<StructureBase*>(m.target)->getClosestPoint(tile) : m.target->getLocation();
    const int facing = destinationDrawnAngle(tile, aim);
    launcher->angle = facing;
    launcher->drawnAngle = facing;
    launcher->doSetAttackMode(STOP);
    return launcher;
}

// What the shot does to the target, as Map::damage computes it for the engine arms.
int engineDamage(const Match& m, Coord impact, int payload) {
    if(m.target->isAStructure()) {
        const Coord topLeft = m.target->getLocation() * TILESIZE;
        const Coord bottomRight = topLeft + footprint(m.target) * TILESIZE;
        return impact.x >= topLeft.x && impact.y >= topLeft.y && impact.x < bottomRight.x && impact.y < bottomRight.y
            ? payload : 0;
    }
    const auto mode = OrdinaryDamagePolicy::modeOf(
        currentGame->getGameInitSettings().getGameOptions().originalUnitDamage);
    return OrdinaryDamagePolicy::damageAt(mode, Bullet_Rocket, Unit_Launcher, payload,
                                          OrdinaryDamagePolicy::distance(m.target->getCenterPoint(), impact));
}

// What the pre-Dynasty Map::damage did: whole payload inside a building, half-tile Euclidean blast on units.
int legacyDamage(const Match& m, Coord impact, int payload) {
    if(m.target->isAStructure()) return engineDamage(m, impact, payload);
    const int distance = lround(distanceFrom(m.target->getCenterPoint(), impact));
    return distance <= TILESIZE / 2 ? payload >> (distance / 16 + 1) : 0;
}

struct LegacyRules { const char* name; FixPoint speed; bool cityScatter; };

// The pre-Dynasty Bullet_Rocket from its constructor to Bullet::destroy (upstream Bullet::Bullet,
// Bullet::update; 1.0.758's scatter where cityScatter). Returns the impact; cycles = flight length.
Coord legacyImpact(Coord from, Coord to, const LegacyRules& rules, int& cycles) {
    auto& rng = currentGame->randomGen;
    Coord destination = to;
    const FixPoint distance = distanceFrom(from, to);
    if(!rules.cityScatter) {
        const FixPoint randAngle = 2 * FixPt_PI * rng.randFixPoint();
        const int radius = rng.rand(0, lround(TILESIZE/2 + (distance/TILESIZE)));
        destination.x += lround(FixPoint::cos(randAngle) * radius);
        destination.y -= lround(FixPoint::sin(randAngle) * radius);
    } else {
        const int distanceInTiles = std::max(0, lround(distance / TILESIZE));
        const int scatterLimit = rng.rand(0, 15) != 0 ? distanceInTiles + 8 : rng.rand(0, 255) + 8;
        int radius = rng.rand(0, 255);
        while(radius > scatterLimit) radius /= 2;
        const FixPoint randAngle = 2 * FixPt_PI * rng.randFixPoint();
        destination.x += lround(FixPoint::cos(randAngle) * radius);
        destination.y -= lround(FixPoint::sin(randAngle) * radius);
    }
    FixPoint realX = from.x, realY = from.y;
    FixPoint angle = RadToDeg256(destinationAngleRad(from, to));
    int detonationTimer = 22;
    for(cycles = 1; cycles < 4000; ++cycles) {
        FixPoint angleDifference = RadToDeg256(destinationAngleRad(Coord(lround(realX), lround(realY)), destination)) - angle;
        if(angleDifference > 128) angleDifference -= 256;
        else if(angleDifference < -128) angleDifference += 256;
        static const FixPoint turnSpeed = 4.5_fix;
        if(angleDifference >= turnSpeed) angleDifference = turnSpeed;
        else if(angleDifference <= -turnSpeed) angleDifference = -turnSpeed;
        angle += angleDifference;
        if(angle < 0) angle += 256;
        else if(angle >= 256) angle -= 256;
        const FixPoint xSpeed = rules.speed * FixPoint::cos(Deg256ToRad(angle));
        const FixPoint ySpeed = rules.speed * -FixPoint::sin(Deg256ToRad(angle));
        const FixPoint oldDistance = distanceFrom(realX, realY, destination.x, destination.y);
        realX += xSpeed;
        realY += ySpeed;
        const FixPoint newDistance = distanceFrom(realX, realY, destination.x, destination.y);
        if(detonationTimer > 0) --detonationTimer;
        if((oldDistance < newDistance || newDistance < 4) && detonationTimer == 0)
            return Coord(lround(realX), lround(realY));
    }
    throw std::runtime_error("Legacy rocket never detonated");
}

struct Rocket { int fired; int timer; Coord last; };

struct Sampler {
    std::ofstream& csv;
    std::string mod, arm;
    int targetItem = 0, range = 0, direction = 0, index = 0;
    void write(int fired, int flight, Coord impact, Coord aim, int damage, int selfDamage) {
        const double offX = (impact.x - aim.x) / double(TILESIZE), offY = (impact.y - aim.y) / double(TILESIZE);
        csv << mod << ',' << arm << ',' << targetName(targetItem) << ',' << range << ',' << direction << ','
            << index++ << ',' << fired << ',' << flight << ',' << impact.x << ',' << impact.y << ','
            << offX << ',' << offY << ',' << std::sqrt(offX*offX + offY*offY) << ','
            << DynastyProjectile::distance(impact*4, aim*4) / 4 / double(TILESIZE) << ','
            << damage << ',' << (damage > 0 ? 1 : 0) << ',' << selfDamage << '\n';
    }
};

// Steps the match one cycle and returns the rockets of `shooter` that went off, with their impacts.
// Every vanished rocket must leave one small explosion; the explosions' computed damage must equal
// the target's measured loss, so a per-rocket damage is never a guess.
struct Landing { Rocket rocket; Coord impact; int damage; };

std::vector<Landing> stepAndLand(Match& m, std::map<const Bullet*, Rocket>& live, Uint32 shooterID, int tick,
                                 int payload, int& launched) {
    std::map<const Explosion*, std::pair<Uint32, Coord>> before;
    for(const Explosion* e : m.game->getExplosionList()) before[e] = {e->explosionID, e->getPosition()};
    const FixPoint targetBefore = m.target->getHealth();
    m.game->updateGameState();
    std::map<const Bullet*, Rocket> now;
    std::vector<Rocket> vanished;
    for(const Bullet* b : bulletList) {
        require(b->shooterID == shooterID, "A projectile from another shooter entered the range");
        const auto it = live.find(b);
        if(it == live.end() || b->detonationTimer > it->second.timer) {
            if(it != live.end()) vanished.push_back(it->second);
            now[b] = {tick, b->detonationTimer, Coord(lround(b->realX), lround(b->realY))};
            ++launched;
        } else {
            now[b] = {it->second.fired, b->detonationTimer, Coord(lround(b->realX), lround(b->realY))};
        }
    }
    for(const auto& [b, r] : live)
        if(now.find(b) == now.end()) vanished.push_back(r);  // a reused address was handled above
    live.swap(now);
    std::vector<Coord> impacts;
    for(const Explosion* e : m.game->getExplosionList()) {
        const auto it = before.find(e);
        if(e->explosionID == Explosion_Small
           && (it == before.end() || it->second.first != e->explosionID || it->second.second != e->getPosition()))
            impacts.push_back(e->getPosition());
    }
    require(impacts.size() == vanished.size(), "A rocket vanished without its explosion, or the reverse");
    std::vector<Landing> landed;
    int computed = 0;
    for(const Coord& impact : impacts) {
        size_t best = 0;
        for(size_t i = 1; i < vanished.size(); ++i)
            if(distanceFrom(vanished[i].last, impact) < distanceFrom(vanished[best].last, impact)) best = i;
        landed.push_back({vanished[best], impact, engineDamage(m, impact, payload)});
        computed += landed.back().damage;
        vanished.erase(vanished.begin() + best);
    }
    const int measured = lround(targetBefore - m.target->getHealth());
    require(measured == computed, "Computed rocket damage differs from the target's measured loss");
    m.target->setHealth(m.target->getMaxHealth());
    return landed;
}

// One Launcher per direction around the target, idle until its turn.
std::vector<UnitBase*> ring(Match& m, int range) {
    std::vector<UnitBase*> launchers;
    for(const Coord& d : kDirections) launchers.push_back(placeLauncher(m, shooterTile(m.target, d, range)));
    return launchers;
}

void healAll(const std::vector<UnitBase*>& launchers) {
    for(auto* launcher : launchers) launcher->setHealth(launcher->getMaxHealth());
}

// UnitBase::attack's aim for a Launcher or Deviator rocket (protocol 255): a building's centre, a unit's centre.
Coord rocketAim(const ObjectBase* target) {
    return target->getCenterPoint();
}

void realPairs(const std::string& mapData, Sampler& s, bool originalDamage, int pairsPerDirection, int seed) {
    Match m = startMatch(mapData, seed, originalDamage, s.targetItem);
    const auto launchers = ring(m, s.range);
    const int payload = m.game->objectData.data[Unit_Launcher][HOUSE_ATREIDES].weapondamage;
    std::map<const Bullet*, Rocket> live;
    for(int d = 0; d < 8; ++d) {
        auto* launcher = launchers[d];
        launcher->doAttackObject(m.target, true);
        s.direction = d;
        int launched = 0, landedCount = 0;
        for(int tick = 0; landedCount < 2 * pairsPerDirection; ++tick) {
            require(tick < 400 * pairsPerDirection, "Launcher stopped firing");
            const FixPoint launcherBefore = launcher->getHealth();
            const auto landed = stepAndLand(m, live, launcher->getObjectID(), tick, payload, launched);
            const int selfDamage = lround(launcherBefore - launcher->getHealth());
            healAll(launchers);
            for(const auto& l : landed) {
                const Coord aim = rocketAim(m.target);
                s.write(l.rocket.fired, tick - l.rocket.fired, l.impact, aim, l.damage, selfDamage);
                ++landedCount;
            }
            // Next pair at once: this samples accuracy; the cadence is measured by the kill runs.
            if(live.empty() && launched % 2 == 0 && launched == landedCount && launcher->primaryWeaponTimer > 0)
                launcher->primaryWeaponTimer = 0;
        }
        launcher->doSetAttackMode(STOP);
        launcher->setTarget(nullptr);
    }
    m.game.reset();
    currentGame = nullptr;
}

// The pre-255 aim: a production rocket launched at the building's nearest footprint tile.
void nearestShots(const std::string& mapData, Sampler& s, int shotsPerDirection, int seed) {
    Match m = startMatch(mapData, seed, false, s.targetItem);
    const auto launchers = ring(m, s.range);
    const int payload = m.game->objectData.data[Unit_Launcher][HOUSE_ATREIDES].weapondamage;
    std::map<const Bullet*, Rocket> live;
    for(int d = 0; d < 8; ++d) {
        auto* launcher = launchers[d];
        s.direction = d;
        int launched = 0;
        for(int shot = 0; shot < shotsPerDirection; ++shot) {
            Coord from = launcher->getCenterPoint();
            Coord to = m.target->getClosestCenterPoint(launcher->getLocation());
            bulletList.push_back(new Bullet(launcher->getObjectID(), &from, &to, Bullet_Rocket, payload, false, m.target));
            const int fired = m.game->getGameCycleCount();
            bool done = false;
            for(int tick = 0; !done; ++tick) {
                require(tick < 2000, "Nearest-tile rocket never landed");
                const auto landed = stepAndLand(m, live, launcher->getObjectID(), fired + tick, payload, launched);
                healAll(launchers);
                for(const auto& l : landed) {
                    s.write(fired, tick + 1, l.impact, to, l.damage, 0);
                    done = true;
                }
            }
        }
    }
    m.game.reset();
    currentGame = nullptr;
}

void legacyShots(const std::string& mapData, Sampler& s, const LegacyRules& rules, int shotsPerDirection, int seed) {
    Match m = startMatch(mapData, seed, false, s.targetItem);
    const auto launchers = ring(m, s.range);
    const int payload = m.game->objectData.data[Unit_Launcher][HOUSE_ATREIDES].weapondamage;
    for(int d = 0; d < 8; ++d) {
        s.direction = d;
        for(int shot = 0; shot < shotsPerDirection; ++shot) {
            const Coord from = launchers[d]->getCenterPoint();
            const Coord to = m.target->getClosestCenterPoint(launchers[d]->getLocation());
            int cycles = 0;
            const Coord impact = legacyImpact(from, to, rules, cycles);
            s.write(0, cycles, impact, to, legacyDamage(m, impact, payload), 0);
        }
    }
    m.game.reset();
    currentGame = nullptr;
}

// Every target, range and direction: a Launcher (both rockets of its pair), a Deviator and a Combat Tank
// fire once each through the real UnitBase::attack. The new projectiles are read before any update.
void headingChecks(const std::string& mapData, std::ofstream& csv, const std::string& mod) {
    int rockets = 0, shells = 0, centreNotNearest = 0, shellNotCentre = 0;
    for(const int targetItem : kTargets)
    for(const int range : kRanges) {
        Match m = startMatch(mapData, 60000 + 100 * targetItem + range, false, targetItem);
        for(int d = 0; d < 8; ++d) {
            const Coord tile = shooterTile(m.target, kDirections[d], range);
            for(const int shooterItem : {Unit_Launcher, Unit_Deviator, Unit_Tank}) {
                auto* shooter = m.owner->createUnit(shooterItem, true);
                require(shooter != nullptr, "Could not create a heading-check shooter");
                shooter->deploy(tile);
                require(shooter->getLocation() == tile, "A heading-check shooter was not deployed on its tile");
                shooter->doSetAttackMode(STOP);
                shooter->doAttackObject(m.target, true);
                shooter->primaryWeaponTimer = 0;
                shooter->secondaryWeaponTimer = INVALID;
                const Coord from = shooter->getCenterPoint();
                const Coord nearest = m.target->getClosestCenterPoint(shooter->getLocation());
                const Coord centre = m.target->getCenterPoint();
                const bool launcher = shooterItem == Unit_Launcher;
                for(int round = 0; round < (launcher ? 2 : 1); ++round) {
                    if(round == 1) shooter->secondaryWeaponTimer = 0;  // the pair's second rocket
                    const size_t before = bulletList.size();
                    require(shooter->attack(), "A heading-check shooter did not fire");
                    require(bulletList.size() == before + 1, "One attack must launch exactly one projectile");
                    const Bullet* b = bulletList.back();
                    require(b->shooterID == shooter->getObjectID() && b->source == from,
                            "The new projectile did not leave from its shooter");
                    const bool rocket = b->bulletID == Bullet_Rocket || b->bulletID == Bullet_DRocket;
                    require(rocket == (shooterItem != Unit_Tank), "Unexpected projectile type in the heading check");
                    int heading = -1;
                    Coord expected = nearest;
                    if(rocket) {
                        expected = rocketAim(m.target);
                        heading = b->projectileHeading;
                        const int want = DynastyProjectile::direction(from * 4, expected * 4) & 255;
                        require(heading == want, std::string(launcher ? "A Launcher" : "A Deviator")
                                + " rocket did not launch at the target's centre: " + targetName(targetItem)
                                + " range " + std::to_string(range) + " direction " + std::to_string(d)
                                + " heading " + std::to_string(heading) + " want " + std::to_string(want));
                        if(m.target->isAStructure()
                           && want != (DynastyProjectile::direction(from * 4, nearest * 4) & 255)) ++centreNotNearest;
                        ++rockets;
                    } else {
                        // A shell neither scatters nor steers: its destination is UnitBase::attack's aim.
                        require(b->destination == nearest, "A Combat Tank shell no longer flies to the nearest tile: "
                                + std::string(targetName(targetItem)) + " range " + std::to_string(range)
                                + " direction " + std::to_string(d));
                        if(nearest != centre) ++shellNotCentre;
                        ++shells;
                    }
                    csv << mod << ',' << targetName(targetItem) << ',' << range << ',' << d << ','
                        << shooterItem << ',' << round << ',' << b->bulletID << ',' << heading << ','
                        << expected.x << ',' << expected.y << ',' << nearest.x << ',' << nearest.y << ','
                        << centre.x << ',' << centre.y << '\n';
                }
                // Off the map but alive, so its projectiles keep a live shooter until the match ends.
                shooter->doSetAttackMode(STOP);
                shooter->setTarget(nullptr);
                currentGameMap->removeObjectFromMap(shooter->getObjectID());
            }
        }
        m.game.reset();
        currentGame = nullptr;
    }
    const int cases = 4 * 3 * 8;
    require(rockets == 3 * cases && shells == cases, "The heading check missed shots");
    // Not vacuous: the centre and the nearest tile differ where a building is wider than the line of fire.
    require(centreNotNearest > 0 && shellNotCentre > 0, "The heading check never separated centre from nearest tile");
    SDL_Log("LAUNCHER_HEADING_CHECK: rockets=%d shells=%d centre_not_nearest=%d shell_not_centre=%d",
            rockets, shells, centreNotNearest, shellNotCentre);
}

// Four real Launchers at the four sides, real hit points, the natural pair cadence.
void killRuns(const std::string& mapData, std::ofstream& csv, const std::string& mod, int seeds) {
    for(const bool originalDamage : {false, true})
    for(const int targetItem : kTargets)
    for(const int range : kRanges)
    for(int seed = 1; seed <= seeds; ++seed) {
        // Building damage does not depend on the damage rule.
        if(originalDamage && targetItem != Unit_Tank) continue;
        Match m = startMatch(mapData, 7000 + seed * 10 + range, originalDamage, targetItem);
        const Uint32 targetID = m.target->getObjectID();
        const int hitpoints = m.target->getMaxHealth();
        std::vector<Uint32> launcherIDs;
        for(int d = 0; d < 8; d += 2) {
            auto* launcher = placeLauncher(m, shooterTile(m.target, kDirections[d], range));
            launcher->doAttackObject(m.target, true);
            launcherIDs.push_back(launcher->getObjectID());
        }
        std::map<const Bullet*, int> seen;
        int firstShot = -1, killed = -1, rockets = 0;
        for(int tick = 0; tick < 40000 && killed < 0; ++tick) {
            m.game->updateGameState();
            std::map<const Bullet*, int> current;
            for(const Bullet* b : bulletList) {
                const auto it = seen.find(b);
                if(it == seen.end() || b->detonationTimer > it->second) {
                    ++rockets;
                    if(firstShot < 0) firstShot = tick;
                }
                current[b] = b->detonationTimer;
            }
            seen.swap(current);
            if(m.game->getObjectManager().getObject(targetID) == nullptr) killed = tick;
        }
        int damaged = 0, lost = 0;
        for(const Uint32 id : launcherIDs) {
            const auto* launcher = m.game->getObjectManager().getObject(id);
            if(launcher == nullptr) ++lost;
            else if(launcher->getHealth() < launcher->getMaxHealth()) ++damaged;
        }
        require(firstShot >= 0, "The kill run never fired");
        csv << mod << ',' << (originalDamage ? "original" : "now") << ',' << targetName(targetItem) << ','
            << range << ',' << seed << ',' << hitpoints << ',' << firstShot << ',' << killed << ','
            << (killed >= 0 ? (killed - firstShot) * 0.016 : -1.0) << ',' << rockets << ',' << damaged << ','
            << lost << '\n';
        m.game.reset();
        currentGame = nullptr;
    }
}

} // namespace launcher_accuracy

int runLauncherAccuracyProbe() {
    using namespace launcher_accuracy;
    const std::string mod = std::getenv("LAUNCHER_PROBE_MOD");
    const std::string out = std::getenv("LAUNCHER_PROBE_OUT");
    const int pairs = std::atoi(std::getenv("LAUNCHER_PROBE_PAIRS"));
    const int seeds = std::atoi(std::getenv("LAUNCHER_PROBE_KILL_SEEDS"));
    require(ModManager::instance().setActiveMod(mod), "Missing launcher-probe mod");
    settings.general.playerName = "Launcher tester";
    const std::string mapData = fixtureMap();
    std::ofstream headings(out + "/" + mod + "-headings.csv");
    headings << "mod,target,range,direction,shooter_item,round,bullet,heading,aim_x,aim_y,nearest_x,nearest_y,"
                "centre_x,centre_y\n";
    headingChecks(mapData, headings, mod);
    headings.close();
    std::ofstream rockets(out + "/" + mod + "-rockets.csv");
    rockets << "mod,arm,target,range,direction,rocket,fired_cycle,flight_cycles,impact_x,impact_y,off_x_tiles,"
               "off_y_tiles,off_tiles,off_dynasty_tiles,damage,hit,self_damage\n";
    const LegacyRules legacy{"legacy", 17.5_fix, false};
    const LegacyRules city758{"city758", 19.2_fix, true};
    for(const int targetItem : kTargets)
    for(const int range : kRanges) {
        Sampler s{rockets, mod};
        s.targetItem = targetItem;
        s.range = range;
        const int seed = 100 * targetItem + range;  // each arm and cell its own random stream
        s.arm = "now"; s.index = 0; realPairs(mapData, s, false, pairs, 10000 + seed);
        if(targetItem == Unit_Tank) { s.arm = "original"; s.index = 0; realPairs(mapData, s, true, pairs, 20000 + seed); }
        else { s.arm = "nearest"; s.index = 0; nearestShots(mapData, s, 2 * pairs, 30000 + seed); }
        s.arm = legacy.name; s.index = 0; legacyShots(mapData, s, legacy, 2 * pairs, 40000 + seed);
        s.arm = city758.name; s.index = 0; legacyShots(mapData, s, city758, 2 * pairs, 50000 + seed);
    }
    rockets.close();
    std::ofstream kills(out + "/" + mod + "-kills.csv");
    kills << "mod,arm,target,range,seed,hitpoints,first_shot_cycle,kill_cycle,seconds,rockets,launchers_damaged,"
             "launchers_lost\n";
    killRuns(mapData, kills, mod, seeds);
    kills.close();
    SDL_Log("LAUNCHER_ACCURACY_PROBE_PASS: %s", mod.c_str());
    return -1;
}
