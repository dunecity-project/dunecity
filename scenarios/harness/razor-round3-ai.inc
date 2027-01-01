#include <Trigger/ReinforcementTrigger.h>
#include <units/Saboteur.h>
#include <units/Carryall.h>
#include <players/CampaignAIPlayer.h>
#include <structures/TurretBase.h>
#include <set>

namespace RazorRound3AIProbe {
using RazorCombatProbe::require;

inline RazorAIPlayer* controller(House* house) {
    for(const auto& player : house->getPlayerList())
        if(auto* ai = dynamic_cast<RazorAIPlayer*>(player.get())) return ai;
    return nullptr;
}

inline std::unique_ptr<Game> field() {
    std::string map = "[BASIC]\nVersion=2\nWinFlags=0\nLoseFlags=0\nTechLevel=9\n[MAP]\nSizeX=64\nSizeY=64\n";
    for(int y = 0; y < 64; ++y) map += fmt::sprintf("%03d=", y) + std::string(64, '%') + "\n";
    map += "[Fremen]\nCredits=5000\nMaxUnit=1\n[Atreides]\nCredits=0\nMaxUnit=1\n[Harkonnen]\nCredits=0\nMaxUnit=1\n[Ordos]\nCredits=0\nMaxUnit=1\n"
           "[UNITS]\nID001=Fremen,MCV,256,2080,64,Stop\nID002=Atreides,Tank,256,65,64,Stop\n"
           "ID003=Harkonnen,Tank,256,126,64,Stop\nID004=Ordos,Tank,256,4033,64,Stop\n";
    auto opts = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    opts.fogOfWar = false;
    opts.startWithExploredMap = true;
    opts.concreteRequired = false;
    GameInitSettings init("razor-round3-ai.ini", map, "Razor AI", true, opts);
    init.randomSeed = 419;
    for(const auto house : {HOUSE_FREMEN, HOUSE_ATREIDES, HOUSE_HARKONNEN, HOUSE_ORDOS}) {
        GameInitSettings::HouseInfo info(house, house == HOUSE_FREMEN ? 1 : 2);
        info.addPlayerInfo({house == HOUSE_FREMEN ? settings.general.playerName : getHouseNameByNumber(house),
                            house == HOUSE_FREMEN ? HUMANPLAYERCLASS : "razorHard"});
        init.addHouseInfo(info);
    }
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    return game;
}

inline std::unique_ptr<Game> campaign(HOUSETYPE chosen, int mission, int set = 0, const char* enemy = "razorHard") {
    auto opts = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    opts.fogOfWar = false;
    auto init = GameInitSettings::razorMissionsCampaign(chosen, mission, false, opts, set);
    init.randomSeed = 777;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        if(!isHouseAvailable(static_cast<HOUSETYPE>(h))) continue;
        GameInitSettings::HouseInfo info(static_cast<HOUSETYPE>(h), h == chosen ? 1 : 2);
        info.addPlayerInfo({h == chosen ? settings.general.playerName : getHouseNameByNumber(static_cast<HOUSETYPE>(h)),
                            h == chosen ? HUMANPLAYERCLASS : enemy});
        init.addHouseInfo(info);
    }
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;
    game->initGame(init);
    game->bReplay = false;
    game->initializeGameLoop();
    return game;
}

/// The credits \a houseID gets for one full Harvester.
inline int harvestIncome(Game& game, HOUSETYPE houseID, Coord at) {
    House* house = game.getHouse(houseID);
    for(int y = at.y - 1; y < at.y + 5; ++y) for(int x = at.x - 1; x < at.x + 5; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Rock);
    auto* refinery = dynamic_cast<Refinery*>(house->placeStructure(NONE_ID, Structure_Refinery, at.x, at.y, true, true));
    auto* harvester = dynamic_cast<Harvester*>(house->createUnit(Unit_Harvester, true));
    require(refinery && harvester, "No Refinery/Harvester fixture");
    harvester->deploy(Coord(at.x, at.y + 3));
    harvester->spice = Harvester::normalCapacity();
    harvester->setTarget(refinery);
    harvester->setReturned();
    FixPoint income = 0;
    for(int cycle = 0; cycle < 3000 && harvester->getAmountOfSpice() > 0; ++cycle) {
        house->storedCredits = 0;                   // keeps clear of the storage limit
        refinery->setHealth(refinery->getMaxHealth());
        refinery->updateStructureSpecificStuff();
        income += house->storedCredits;
    }
    return lround(income);
}

/// A campaign house with two Construction Yards rebuilds what it loses on the mission's own sites and nowhere else, also
/// when the player has taken one of its buildings or parks on a site for a while.
inline void checkMissionSites() {
    auto game = campaign(HOUSE_FREMEN, 4, 0, "razorNormal");
    House* enemy = game->getHouse(HOUSE_HARKONNEN);
    House* human = game->getHouse(HOUSE_FREMEN);
    const auto standing = [&] {
        std::set<std::tuple<int, int, int>> sites;
        for(const StructureBase* s : structureList)
            if(s->getOwner() == enemy && s->getItemID() != Structure_Wall) sites.emplace(s->getItemID(), s->getX(), s->getY());
        return sites;
    };
    const auto authored = standing();
    require(enemy->getNumItems(Structure_ConstructionYard) == 2, "RAZOR_F04 no longer has two Harkonnen yards");
    // Nobody may interfere: this is about what the yards do.
    const auto clearUnits = [&](const House* keep, const House* only) {
        // By id: a Carryall takes its cargo with it.
        std::vector<Uint32> ids;
        for(const UnitBase* unit : unitList)
            if(unit->getOwner() != keep && (only == nullptr || unit->getOwner() == only)) ids.push_back(unit->getObjectID());
        for(const Uint32 id : ids) if(auto* unit = game->getObjectManager().getObject(id)) unit->destroy();
    };
    clearUnits(human, nullptr);
    enemy->activateAI();

    // Three Windtraps and a turret are lost; one more building is lost to the player, who keeps it.
    std::vector<StructureBase*> lost;
    StructureBase* taken = nullptr;
    int windtraps = 0, turrets = 0;
    for(StructureBase* s : structureList) {
        if(s->getOwner() != enemy) continue;
        if(s->getItemID() == Structure_WindTrap && windtraps++ < 3) lost.push_back(s);
        else if((s->getItemID() == Structure_RocketTurret || s->getItemID() == Structure_GunTurret) && turrets++ < 2) lost.push_back(s);
        else if(taken == nullptr && (s->getItemID() == Structure_Silo || s->getItemID() == Structure_Radar)) taken = s;
    }
    require(lost.size() >= 3 && taken != nullptr, "RAZOR_F04 fixture lacks buildings to lose");
    const int takenItem = taken->getItemID();
    const Coord takenAt = taken->getLocation(), parkedAt = lost[0]->getLocation(), walledAt = lost[1]->getLocation();
    for(StructureBase* s : lost) s->destroy();
    taken->destroy();
    require(human->placeStructure(NONE_ID, takenItem, takenAt.x, takenAt.y, true, true) != nullptr, "Could not hand the building over");

    // The player's tank on one of the sites and his walls on another do not keep the computer from rebuilding there.
    Uint32 parked = RazorCombatProbe::place(*game, HOUSE_FREMEN, Unit_Tank, parkedAt)->getObjectID();
    require(human->placeStructure(NONE_ID, Structure_Wall, walledAt.x, walledAt.y, true, true) != nullptr, "Could not wall off a site");
    std::set<std::tuple<int, int, int>> extra;
    size_t rebuilt = 0;
    for(int cycle = 0; cycle < 30000; ++cycle) {
        if(cycle % 200 == 0) {
            enemy->storedCredits = 3000;
            for(StructureBase* s : structureList) s->setHealth(s->getMaxHealth());
            clearUnits(nullptr, enemy);
            if(auto* tank = game->getObjectManager().getObject(parked)) tank->setHealth(tank->getMaxHealth());
        }
        game->updateGameState();
        if(cycle % 50 != 0) continue;
        const auto now = standing();
        rebuilt = now.size();
        for(const auto& site : now) if(!authored.count(site)) extra.insert(site);
    }
    for(const auto& [item, x, y] : extra) SDL_Log("RAZOR_SITES: extra %s at %d,%d", resolveItemName(item).c_str(), x, y);
    const auto restored = [&](const Coord& at) {
        const auto* object = currentGameMap->getTile(at)->getGroundObject();
        return object && object->isAStructure() && object->getItemID() != Structure_Wall && object->getOwner() == enemy;
    };
    SDL_Log("RAZOR_SITES: authored=%zu lost=%zu standing=%zu extra=%zu tank_site=%d wall_site=%d", authored.size(), lost.size() + 1,
            rebuilt, extra.size(), restored(parkedAt), restored(walledAt));
    require(restored(parkedAt) && !game->getObjectManager().getObject(parked), "A parked tank keeps the campaign AI from rebuilding");
    require(restored(walledAt), "A wall keeps the campaign AI from rebuilding");
    require(extra.empty(), "The campaign AI put up a building the mission does not have");
    require(rebuilt == authored.size() - 1, "The campaign AI did not rebuild what it lost");
    game.reset(); currentGame = nullptr;
}

// Action 11 is an explicit opening attack, even before a base wakes.
inline void checkHunters(int set, const char* enemy, size_t expected) {
    auto game = campaign(HOUSE_ATREIDES, 1, set, enemy);
    std::set<Uint32> hunters;
    for(const auto* unit : unitList)
        if(unit->getOwner() == game->getHouse(HOUSE_ORDOS) && unit->getAttackMode() == HUNT)
            hunters.insert(unit->getObjectID());
    for(int i = 0; i < MILLI2CYCLES(1000); ++i) game->updateGameState();
    size_t attacking = 0;
    for(const auto* unit : unitList)
        if(hunters.count(unit->getObjectID()) && unit->hasATarget()) ++attacking;
    SDL_Log("MD_OPEN: enemy=%s A01 hunters=%zu attacking=%zu", enemy, hunters.size(), attacking);
    require(hunters.size() == expected && attacking == expected, "Scripted A01 hunters failed to attack");
    game.reset(); currentGame = nullptr;
}

inline void check() {
    require(ModManager::instance().setActiveMod("Razor"), "Razor AI mod unavailable");
    checkHunters(0, "razorNormal", 2);
    checkMissionSites();
    for(const auto* difficulty : {"razorEasy", "razorNormal", "razorHard", "razorBrutal"}) {
        auto game = campaign(HOUSE_ATREIDES, 3, 0, difficulty);
        House* enemy = game->getHouse(HOUSE_HARKONNEN);
        require(enemy && controller(enemy), "RAZOR_A03 missing Harkonnen AI");
        for(int i = 0; i < MILLI2CYCLES(10000); ++i) game->updateGameState();
        const bool early = enemy->isAIActivated();
        for(const auto* u : unitList) {
            if(u->getOwner() != enemy || !u->isAGroundUnit()) continue;
            currentGameMap->viewMap(HOUSE_ATREIDES, u->getLocation(), 1);
            break;
        }
        for(int i = 0; i < 90; ++i) game->updateGameState();
        SDL_Log("MD_OPEN: RAZOR_A03 enemy=%s early=%d seen=%d", difficulty, early, enemy->isAIActivated());
        require(!early && enemy->isAIActivated(), "Razor factories must wake on ground contact");
        game.reset(); currentGame = nullptr;
    }
    {
        // A1-A3: an authored allied base, real cash, real spice and both of its factories.
        auto game = campaign(HOUSE_FREMEN, 4);
        House* house = game->getHouse(HOUSE_ATREIDES);
        require(house && controller(house), "RAZOR_F04 missing Atreides AI");
        INIFile mission(pFileManager->openCampaignFile("RAZOR_F04.INI").get());
        const int authoredCash = mission.getIntValue("Atreides", "Credits", 0);
        require(house->getStartingCredits() == authoredCash, "AI starting credits were clamped or lost");
        std::set<Uint32> initial, produced;
        std::vector<UnitBase*> harvesters;
        for(UnitBase* unit : unitList) {
            initial.insert(unit->getObjectID());
            if(unit->getOwner() == house && unit->getItemID() == Unit_Harvester) harvesters.push_back(unit);
        }
        require(harvesters.size() >= 2, "Authored base lacks its initial refinery Harvesters");
        for(size_t i = 1; i < harvesters.size(); ++i) harvesters[i]->destroy();
        house->activateAI();
        int factories = 0;
        for(const StructureBase* structure : structureList) {
            if(structure->getOwner() != house || !structure->isABuilder() || structure->getItemID() == Structure_ConstructionYard) continue;
            const auto* builder = static_cast<const BuilderBase*>(structure);
            ++factories;
            SDL_Log("RAZOR_AI_FACTORY: mission=F04 item=%d hp=%.0f upgrade=%d harvester=%d", structure->getItemID(),
                    structure->getHealth().toDouble(), builder->getCurrentUpgradeLevel(), builder->isAvailableToBuild(Unit_Harvester));
        }
        const int tankTime = game->objectData.data[Unit_Tank][HOUSE_ATREIDES].buildtime;
        require(game->productionCycles(tankTime) == tankTime * 125 / 4, "Mega Drive build timing differs from ROM half-seconds");
        SDL_Log("RAZOR_AI_START: authored=%d capacity=%d refineries=%d factories=%d units=%d max=%d power=%d/%d planned=%zu tank_raw=%d tank_cycles=%d",
                authoredCash, house->getCapacity(), house->getNumItems(Structure_Refinery), factories, house->getNumUnits(), house->getMaxUnits(),
                house->getProducedPower(), house->getPowerRequirement(), controller(house)->getRebuildQueueSize(), tankTime, game->productionCycles(tankTime));
        bool restored = false;
        for(int cycle = 0; cycle < 12000; ++cycle) {
            game->updateGameState();
            if(cycle % 30 != 0) continue;
            restored |= house->getNumItems(Unit_Harvester) >= 2;
            for(UnitBase* unit : unitList) {
                if(unit->getOwner() != house || initial.count(unit->getObjectID()) || unit->isByScenario()) continue;
                const int item = unit->getItemID();
                if(item != Unit_Harvester && item != Unit_Carryall && item != Unit_MCV && item != Unit_Frigate)
                    produced.insert(unit->getObjectID());
            }
        }
        SDL_Log("RAZOR_AI_ECONOMY: cycles=12000 harvesters=%d restored=%d combat_produced=%zu cash=%.0f starting_left=%.0f",
                house->getNumItems(Unit_Harvester), restored, produced.size(), static_cast<double>(house->getCredits()), house->getStartingCredits().toDouble());
        require(restored, "AI stayed at one Harvester despite refinery income and an available factory");
        require(house->getStartingCredits() < authoredCash, "AI did not spend its authored starting cash");
        // The Harvester destroyed above is paid for first.
        require(produced.size() >= 2, "Two authored factories did not produce a combat unit each in 192 seconds");
        game.reset(); currentGame = nullptr;
    }
    {
        // ROM 0x00820e: Mega Drive AI is not clamped to spice storage capacity, while the human still is.
        // ROM 0x009d4c / 0x24e3c: destroyed Razor AI buildings refund 64/256 (25%) of their price.
        // Sibling factories count in-production Harvesters so they never overshoot harvesterTarget().
        auto game = field();
        House* hum = game->getHouse(HOUSE_FREMEN);
        House* ai = game->getHouse(HOUSE_ATREIDES);
        hum->placeStructure(NONE_ID, Structure_Refinery, 10, 10, true, true);
        auto* aiRef = ai->placeStructure(NONE_ID, Structure_Refinery, 30, 10, true, true);
        require(aiRef != nullptr && hum->getCapacity() == 1000 && ai->getCapacity() == 1000, "Storage cap fixture failed");
        hum->addCredits(2500, true);
        ai->addCredits(2500, true);
        require(hum->getStoredCredits() == 1000, "Human house was not clamped to spice storage capacity");
        require(ai->getStoredCredits() == 2500, "Mega Drive AI house lost earned spice to storage capacity");
        const int beforeLoss = ai->getCredits();
        const int refPrice = game->objectData.data[Structure_Refinery][HOUSE_ATREIDES].price;
        aiRef->destroy();
        require(ai->getCredits() - beforeLoss == (refPrice * 64) / 256,
                "Destroyed Razor AI building did not refund 64/256 of its price");
        // Two Moto-Factories with 1 Refinery (harvesterTarget == 2) and 1 existing Harvester:
        // sibling factory tracking must queue at most 1 Harvester, never 2.
        ai->placeStructure(NONE_ID, Structure_Refinery, 30, 16, true, true);
        ai->placeStructure(NONE_ID, Structure_LightFactory, 34, 16, true, true);
        ai->placeStructure(NONE_ID, Structure_LightFactory, 38, 16, true, true);
        while(ai->getNumItems(Unit_Harvester) > 1) {
            for(UnitBase* u : unitList)
                if(u->getOwner() == ai && u->getItemID() == Unit_Harvester) { u->destroy(); break; }
        }
        ai->activateAI();
        for(int c = 0; c < 180; ++c) game->updateGameState();
        int harvQueued = 0;
        for(const StructureBase* s : structureList) {
            if(s->getOwner() == ai && s->isABuilder()
               && static_cast<const BuilderBase*>(s)->getCurrentProducedItem() == Unit_Harvester) ++harvQueued;
        }
        require(ai->getNumItems(Unit_Harvester) + harvQueued <= controller(ai)->harvesterTarget(),
                "Sibling Razor AI factories overshot harvesterTarget()");
        game.reset(); currentGame = nullptr;
    }
    {
        // Production parity: equal-footing Human vs razorNormal at TechLevel 4 (1.0x harvest rate each),
        // identical bases, starting credits and thick spice over 192 seconds.
        std::ostringstream map;
        map << "[BASIC]\nVersion=2\nWinFlags=0\nLoseFlags=0\nTechLevel=4\n[MAP]\nSizeX=64\nSizeY=64\n";
        for(int y = 0; y < 64; ++y) {
            std::string row(64, '-');
            if(y >= 4 && y <= 14) for(int x = 4; x <= 22; ++x) row[x] = '%';
            if(y >= 48 && y <= 58) for(int x = 40; x <= 58; ++x) row[x] = '%';
            if(y >= 17 && y <= 26) for(int x = 4; x <= 24; ++x) row[x] = '+';
            if(y >= 36 && y <= 45) for(int x = 38; x <= 58; ++x) row[x] = '+';
            map << std::setw(3) << std::setfill('0') << y << '=' << row << '\n';
        }
        map << "[Atreides]\nCredits=2500\nMaxUnit=50\nBrain=Team1\n[Harkonnen]\nCredits=2500\nMaxUnit=50\nBrain=Team2\n"
            << "[UNITS]\nID001=Atreides,Harvester,256," << 15*64+6 << ",64,Harvest\n"
            << "ID002=Atreides,Harvester,256," << 15*64+10 << ",64,Harvest\n"
            << "ID003=Harkonnen,Harvester,256," << 47*64+42 << ",64,Harvest\n"
            << "ID004=Harkonnen,Harvester,256," << 47*64+46 << ",64,Harvest\n"
            << "[STRUCTURES]\nID001=Atreides,Windtrap,256," << 5*64+5 << "\nID002=Atreides,Windtrap,256," << 5*64+8 << "\n"
            << "ID003=Atreides,Refinery,256," << 11*64+5 << "\nID004=Atreides,Refinery,256," << 11*64+10 << "\n"
            << "ID005=Atreides,Light Factory,256," << 8*64+5 << "\nID006=Atreides,Heavy Factory,256," << 8*64+10 << "\n"
            << "ID007=Atreides,Barracks,256," << 5*64+14 << "\n"
            << "ID008=Harkonnen,Windtrap,256," << 55*64+55 << "\nID009=Harkonnen,Windtrap,256," << 55*64+52 << "\n"
            << "ID010=Harkonnen,Refinery,256," << 49*64+42 << "\nID011=Harkonnen,Refinery,256," << 49*64+47 << "\n"
            << "ID012=Harkonnen,Light Factory,256," << 52*64+42 << "\nID013=Harkonnen,Heavy Factory,256," << 52*64+47 << "\n"
            << "ID014=Harkonnen,WOR,256," << 55*64+45 << "\n";
        auto opts = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
        opts.fogOfWar = false; opts.startWithExploredMap = true; opts.concreteRequired = false;
        GameInitSettings init("razor-parity.ini", map.str(), "Razor parity", true, opts);
        init.randomSeed = 1234;
        GameInitSettings::HouseInfo hA(HOUSE_ATREIDES, 1), hH(HOUSE_HARKONNEN, 2);
        hA.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
        hH.addPlayerInfo({"Harkonnen", "razorNormal"});
        init.addHouseInfo(hA); init.addHouseInfo(hH);
        auto game = std::make_unique<Game>(); currentGame = game.get();
        game->bReplay = true; game->initGame(init); game->bReplay = false; game->initializeGameLoop();
        House* hum = game->getHouse(HOUSE_ATREIDES);
        House* ai = game->getHouse(HOUSE_HARKONNEN);
        ai->activateAI();
        for(House* h : {hum, ai}) {
            std::vector<UnitBase*> hs;
            for(UnitBase* u : unitList) if(u->getOwner() == h && u->getItemID() == Unit_Harvester) hs.push_back(u);
            for(size_t i = 2; i < hs.size(); ++i) hs[i]->destroy();
        }
        std::set<Uint32> initial, humSeen, aiSeen;
        for(const UnitBase* u : unitList) initial.insert(u->getObjectID());
        int humVal = 0, aiVal = 0;
        for(int c = 0; c < 12000; ++c) {
            if(c % 30 == 0) {
                for(StructureBase* s : structureList) {
                    if(s->getOwner() != hum || !s->isABuilder()) continue;
                    auto* b = static_cast<BuilderBase*>(s);
                    if(b->getProductionQueueSize() > 0) continue;
                    if(s->getItemID() == Structure_LightFactory && hum->getNumItems(Unit_Harvester) < 4 && b->isAvailableToBuild(Unit_Harvester))
                        b->doProduceItem(Unit_Harvester);
                    else if(s->getItemID() == Structure_HeavyFactory && b->isAvailableToBuild(Unit_Tank)) b->doProduceItem(Unit_Tank);
                    else if(s->getItemID() == Structure_LightFactory && b->isAvailableToBuild(Unit_Quad)) b->doProduceItem(Unit_Quad);
                    else if(s->getItemID() == Structure_Barracks && b->isAvailableToBuild(Unit_Troopers)) b->doProduceItem(Unit_Troopers);
                }
            }
            if(c % 15 == 0) {
                for(UnitBase* u : unitList)
                    if(u->getItemID() != Unit_Harvester && u->getAttackMode() != STOP) u->doSetAttackMode(STOP);
            }
            game->updateGameState();
            if(c % 30 == 0) {
                for(const UnitBase* u : unitList) {
                    if(initial.count(u->getObjectID()) || u->isByScenario()) continue;
                    if(u->getOwner() == hum && humSeen.insert(u->getObjectID()).second)
                        humVal += game->objectData.data[u->getItemID()][HOUSE_ATREIDES].price;
                    else if(u->getOwner() == ai && aiSeen.insert(u->getObjectID()).second)
                        aiVal += game->objectData.data[u->getItemID()][HOUSE_HARKONNEN].price;
                }
            }
        }
        SDL_Log("RAZOR_AI_PARITY: hum_units=%zu hum_val=%d ai_units=%zu ai_val=%d ai_harv=%d",
                humSeen.size(), humVal, aiSeen.size(), aiVal, ai->getNumItems(Unit_Harvester));
        require(aiSeen.size() >= 10 && aiVal >= (humVal * 8) / 10,
                "Razor Normal AI failed equal-footing production parity with a continuously building player");
        game.reset(); currentGame = nullptr;
    }
    {
        // A4: acquisition, retaliation and explicit human force-attack are different paths.
        auto game = field();
        auto* carryall = dynamic_cast<Carryall*>(game->getHouse(HOUSE_HARKONNEN)->createUnit(Unit_Carryall, true));
        require(carryall, "No Carryall for target check");
        carryall->deploy(Coord(30, 30));
        auto* rocket = RazorCombatProbe::place(*game, HOUSE_FREMEN, Unit_Trooper, Coord(29, 30));
        rocket->doSetAttackMode(HUNT);
        require(rocket->findTargetForTeam(-1) != carryall, "Hunt automatically selected a Carryall");
        rocket->doAutoAttackObject(carryall, false);
        require(rocket->getTarget() != carryall, "Retaliation automatically selected a Carryall");
        auto* turret = dynamic_cast<TurretBase*>(game->getHouse(HOUSE_FREMEN)->placeStructure(NONE_ID, Structure_RocketTurret, 27, 30, true, true));
        require(turret && turret->findTargetForTeam(-1) != carryall, "Turret automatically selected a Carryall");
        rocket->doAttackObject(carryall, true);
        require(rocket->getTarget() == carryall, "Human force-attack of Carryall was forbidden");
        auto* aiRocket = RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Trooper, Coord(29, 31));
        aiRocket->doAttackObject(carryall, true);
        require(aiRocket->getTarget() != carryall, "AI force flag bypassed Carryall protection");
        aiRocket->destroy();  // up close the squad's guns, not its rockets, choose the target
        // A7: a light rocket chooses armour over a similarly close, resistant infantryman.
        auto* armour = RazorCombatProbe::place(*game, HOUSE_HARKONNEN, Unit_Tank, Coord(29, 25));
        RazorCombatProbe::place(*game, HOUSE_HARKONNEN, Unit_Soldier, Coord(32, 30));
        require(rocket->findTargetForTeam(-1) == armour, "Rocket infantry ignored its damage multiplier against armour");
        int saboteurs = 0, fighters = 0;
        for(int i = 0; i < 24; ++i) {
            auto* raider = RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Soldier, Coord(4 + i * 2, 20));
            controller(game->getHouse(HOUSE_ATREIDES))->onObjectWasBuilt(raider);
            saboteurs += raider->getAttackMode() == SABOTAGE;
            fighters += raider->getAttackMode() != SABOTAGE;
        }
        require(saboteurs > 0 && fighters > 0, "Produced Raiders never receive mixed sabotage/combat orders");
        game.reset(); currentGame = nullptr;
    }
    {
        auto imported = campaign(HOUSE_HARKONNEN, 4, 3);
        House* reinforcementOnly = imported->getHouse(HOUSE_SARDAUKAR);
        require(reinforcementOnly, "RAZORD_H04 reinforcement-only Sardaukar house was omitted by the importer");
        const int tanksBefore = reinforcementOnly->getNumItems(Unit_Tank);
        ReinforcementTrigger authoredWave(HOUSE_SARDAUKAR, Unit_Tank, Drop_Enemybase, false, imported->getGameCycleCount());
        authoredWave.trigger();
        require(reinforcementOnly->getNumItems(Unit_Tank) == tanksBefore + 1, "Reinforcement-only owner's authored wave was discarded");
        imported.reset(); currentGame = nullptr;
        // A8: a blocked requested tile and even a completely blocked map cannot consume the wave.
        auto game = field();
        for(int y = 0; y < 64; ++y) for(int x = 0; x < 64; ++x) currentGameMap->getTile(x, y)->setType(Terrain_Mountain);
        House* house = game->getHouse(HOUSE_ATREIDES);
        const int before = house->getNumItems(Unit_Tank);
        std::set<Uint32> existing;
        for(const UnitBase* unit : unitList) existing.insert(unit->getObjectID());
        ReinforcementTrigger wave(HOUSE_ATREIDES, Unit_Tank, static_cast<DropLocation>(Drop_FirstCell + 32 * 64 + 32), false, game->getGameCycleCount());
        wave.trigger();
        require(house->getNumItems(Unit_Tank) == before, "Blocked wave created a stranded unit");
        currentGameMap->getTile(60, 60)->setType(Terrain_Rock);
        bool delivered = false;
        for(int cycle = 0; cycle < 4000; ++cycle) {
            game->updateGameState();
            for(const UnitBase* unit : unitList)
                if(unit->getOwner() == house && unit->getItemID() == Unit_Tank && !existing.count(unit->getObjectID())
                   && unit->isActive() && unit->getLocation() == Coord(60, 60)) delivered = true;
        }
        require(delivered && house->getNumItems(Unit_Tank) == before + 1, "Retried reinforcement was lost, duplicated or blocked by the unit limit");
        SDL_Log("RAZOR_AI_REINFORCEMENT: delivered=%d units=%d max=%d", delivered, house->getNumUnits(), house->getMaxUnits());
        game.reset(); currentGame = nullptr;
    }
    {
        // A9/A10: all three AI Palaces charge and fire independently, even at the unit cap.
        auto game = field();
        for(int y = 24; y < 40; ++y) for(int x = 24; x < 40; ++x)     // where the Atreides' squads arrive
            currentGameMap->getTile(x, y)->setType(Terrain_Sand);
        std::array<Palace*, 3> palaces{};
        const std::array<HOUSETYPE, 3> houses{HOUSE_ATREIDES, HOUSE_HARKONNEN, HOUSE_ORDOS};
        const std::array<Coord, 3> sites{Coord(5, 5), Coord(50, 5), Coord(5, 50)};
        int deadline = 0;
        for(size_t i = 0; i < houses.size(); ++i) {
            House* house = game->getHouse(houses[i]);
            palaces[i] = dynamic_cast<Palace*>(house->placeStructure(NONE_ID, Structure_Palace, sites[i].x, sites[i].y, true, true));
            require(palaces[i] && controller(house), "Missing AI Palace/controller");
            deadline = std::max(deadline, palaces[i]->getSpecialWeaponTimer());
            require(house->isUnitLimitReached(Unit_Saboteur), "Palace fixture did not reach its unit limit");
        }
        std::array<bool, 3> fired{};
        for(int cycle = 0; cycle < deadline + 180 && !(fired[0] && fired[1] && fired[2]); ++cycle) {
            // Keep several separated mobile enemies, so one missile cannot end the fixture.
            for(const Coord at : {Coord(20, 20), Coord(44, 20), Coord(20, 44), Coord(44, 44)}) {
                if(game->getHouse(HOUSE_FREMEN)->getNumUnits() >= 4) break;
                if(!currentGameMap->getTile(at)->hasAGroundObject())
                    RazorCombatProbe::place(*game, HOUSE_FREMEN, Unit_MCV, at);
            }
            std::array<int, 3> timers{};
            for(size_t i = 0; i < palaces.size(); ++i) timers[i] = palaces[i]->getSpecialWeaponTimer();
            game->updateGameState();
            for(size_t i = 0; i < palaces.size(); ++i) fired[i] |= palaces[i]->getSpecialWeaponTimer() > timers[i];
        }
        for(size_t i = 0; i < houses.size(); ++i) {
            SDL_Log("RAZOR_AI_PALACE: house=%d fired=%d timer=%d", houses[i], fired[i], palaces[i]->getSpecialWeaponTimer());
            require(fired[i], "One AI house's Palace failed to fire/release independently");
        }
        auto* building = game->getHouse(HOUSE_FREMEN)->placeStructure(NONE_ID, Structure_WindTrap, 36, 36, true, true);
        auto* saboteur = dynamic_cast<Saboteur*>(game->getHouse(HOUSE_ORDOS)->createUnit(Unit_Saboteur, false));
        require(building && saboteur, "No Saboteur target fixture");
        saboteur->deploy(Coord(45, 45));
        saboteur->doSetAttackMode(HUNT);
        RazorCombatProbe::place(*game, HOUSE_FREMEN, Unit_Tank, Coord(44, 45));
        const auto* target = saboteur->findTargetForTeam(-1);
        require(target && target->isAStructure(), "AI Saboteur prefers shooting the nearby tank over sabotaging a building");
        for(int cycle = 0; cycle < 90; ++cycle) game->updateGameState();
        require(saboteur->getTarget() && saboteur->getTarget()->isAStructure(), "AI orders replaced the Saboteur's building target with gunfighting");
        game.reset(); currentGame = nullptr;
    }
    {
        // The Raiders that Full Version's mission files place with order 9 go for buildings, not for units.
        require(ModManager::instance().setActiveMod("FullVersion"), "Full Version mod unavailable");
        for(const auto& [house, mission, placed] : {std::tuple{HOUSE_ATREIDES, 7, size_t{2}}, {HOUSE_FREMEN, 6, size_t{4}}, {HOUSE_SARDAUKAR, 1, size_t{1}}}) {
            auto game = campaign(house, mission, 5);
            std::set<Uint32> raiders, aimed;
            for(const UnitBase* unit : unitList)
                if(unit->getAttackMode() == SABOTAGE) raiders.insert(unit->getObjectID());
            const size_t squads = raiders.size();
            for(int cycle = 0; cycle < 3000 && aimed.size() < squads; ++cycle) {
                game->updateGameState();
                for(const UnitBase* unit : unitList)
                    if(raiders.count(unit->getObjectID()) && unit->hasATarget() && unit->getTarget()->isAStructure()) aimed.insert(unit->getObjectID());
            }
            SDL_Log("FULLV_SABOTAGE: house=%d mission=%d placed=%zu aimed=%zu", house, mission, squads, aimed.size());
            require(squads == placed && aimed.size() == placed, "Full Version's placed Raiders do not go for buildings");
            game.reset(); currentGame = nullptr;
        }
        // Atreides mission 6: the Fremen build the base the mission plans for them, once their MCV has come.
        auto game = campaign(HOUSE_ATREIDES, 6, 5);
        std::vector<std::pair<int, Coord>> planned;
        for(int h = 0; h < NUM_HOUSES; ++h)
            if(auto* house = game->getHouse(h); house && controller(house))
                for(const auto& entry : controller(house)->rebuildQueue) planned.emplace_back(entry.itemID, entry.location);
        const size_t before = planned.size();
        for(int h = 0; h < NUM_HOUSES; ++h) if(House* house = game->getHouse(h)) house->activateAI();      // the sides have met
        for(int cycle = 0; cycle < MILLI2CYCLES(600000) && !game->hasFinished(); ++cycle) game->updateGameState();
        const auto built = std::count_if(planned.begin(), planned.end(), [](const auto& entry) {
            return std::any_of(structureList.begin(), structureList.end(), [&](const StructureBase* structure) {
                return static_cast<int>(structure->getItemID()) == entry.first && structure->getLocation() == entry.second; });
        });
        SDL_Log("FULLV_PLANNED: planned=%zu built=%d", before, static_cast<int>(built));
        require(before == 15 && built >= 8, "Full Version's computers do not build their planned bases");
        game.reset(); currentGame = nullptr;
    }
    {
        // The unmodified 1993 game: Dune II's computer player, with the attack teams its missions list.
        require(ModManager::instance().setActiveMod("SegaOriginal"), "Sega Original mod unavailable");
        checkHunters(6, "CampaignAIPlayer", 3);
        auto game = campaign(HOUSE_ATREIDES, 5, 6, "CampaignAIPlayer");
        House* ordos = game->getHouse(HOUSE_ORDOS);
        CampaignAIPlayer* ai = nullptr;
        for(const auto& player : ordos->getPlayerList()) ai = dynamic_cast<CampaignAIPlayer*>(player.get());
        require(ai && ai->originalRules, "Sega Original's enemy is not Dune II's computer player");
        ordos->activateAI();                            // the two sides have met
        size_t largest = 0;
        bool recruitedGuard = false;
        for(int cycle = 0; cycle < MILLI2CYCLES(600000) && !game->hasFinished(); ++cycle) {
            game->updateGameState();
            for(const auto& team : ai->scenarioTeams) {
                largest = std::max(largest, team.members.size());
                for(auto id : team.members) {
                    const auto* member = game->getObjectManager().getObject(id);
                    if(member && member->isByScenario()) recruitedGuard = true;
                }
            }
        }
        SDL_Log("MD_OPEN: SEGA_A05 recruitedGuard=%d largest=%zu", recruitedGuard, largest);
        require(!recruitedGuard, "Sega team recruited a mission-placed defender");
        const int human = harvestIncome(*game, HOUSE_ATREIDES, Coord(20, 20)), computer = harvestIncome(*game, HOUSE_ORDOS, Coord(30, 20));
        const int cash = ordos->getCredits(), price = game->objectData.data[Structure_WindTrap][HOUSE_ORDOS].price;
        ai->onDecrementStructures(Structure_WindTrap, Coord(20, 20));
        SDL_Log("SEGA_ORIGINAL_AI: teams=%zu largest=%zu human=%d computer=%d refund=%d/%d", ai->scenarioTeams.size(), largest,
                human, computer, ordos->getCredits() - cash, price);
        require(ai->scenarioTeams.size() == 6 && largest >= 3, "Sega Original's attack teams do not form");
        require(human == 700 && std::abs(computer - 750) <= 1, "A Harvester load does not pay what the 1993 game pays");
        require(ordos->getCredits() - cash == price, "Sega Original does not pay a computer house for a lost building");
        // Its own house table, not a hack's: the Palace's wait and how easily a Deviator turns a unit.
        const auto chance = [&](HOUSETYPE house) {
            return static_cast<int>(lround(RazorMissionRules::gasChance(*game->getHouse(house)->createUnit(Unit_Tank, true))*256));
        };
        const int mine = chance(HOUSE_ATREIDES), theirs = chance(HOUSE_ORDOS);
        const int wait = Palace::getSpecialWeaponCooldownForHouse(HOUSE_ORDOS);
        SDL_Log("SEGA_ORIGINAL_HOUSES: gas=%d/%d palace=%d", mine, theirs, wait);
        require(mine == 77 && theirs == 112 && wait == MILLI2CYCLES(125000), "Sega Original does not use the 1993 house table");
        game.reset(); currentGame = nullptr;
        require(ModManager::instance().setActiveMod("Razor"), "Razor AI mod unavailable");
    }
    pLocalHouse = nullptr; pLocalPlayer = nullptr;
    SDL_Log("RAZOR_ROUND3_AI: passed");
}
}
