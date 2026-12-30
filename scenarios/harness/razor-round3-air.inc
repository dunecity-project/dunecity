#include <units/MCV.h>
#include <units/Carryall.h>
#include <units/Harvester.h>
#include <units/Ornithopter.h>
#include <structures/Refinery.h>

namespace RazorAirProbe {
inline void require(bool value, const std::string& message) {
    if(!value) throw std::runtime_error("Razor air: " + message);
}
inline void step(Game& game, int cycles) {
    for(int i = 0; i < cycles; ++i) game.updateGameState();
}
inline std::unique_ptr<Game> field(bool robot = false, bool allied = false) {
    std::ostringstream map;
    map << "[BASIC]\nVersion=2\nWinFlags=0\nLoseFlags=0\n[MAP]\nSizeX=64\nSizeY=64\n";
    for(int y = 0; y < 64; ++y)
        map << std::setw(3) << std::setfill('0') << y << '=' << std::string(64, '%') << '\n';
    map << "[Atreides]\nCredits=0\nBrain=" << (robot ? "CPU" : "Human")
        << "\n[Harkonnen]\nCredits=0\nBrain=Human\n[UNITS]\n"
        << "ID001=Atreides,MCV,256," << 2*64+2 << ",64,Guard\n"
        << "ID002=Harkonnen,MCV,256," << 60*64+60 << ",64,Guard\n";
    if(allied) map << "ID003=Fremen,MCV,256," << 60*64+2 << ",64,Guard\n[Fremen]\nCredits=0\nBrain=CPU\n";
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = false; options.startWithExploredMap = true;
    GameInitSettings init("razor-air.ini", map.str(), "Razor air", true, options);
    init.randomSeed = 4242;
    GameInitSettings::HouseInfo own(HOUSE_ATREIDES, 1);
    own.addPlayerInfo({robot ? "Air AI" : settings.general.playerName,
                      robot ? "razorNormal" : HUMANPLAYERCLASS});
    GameInitSettings::HouseInfo enemy(HOUSE_HARKONNEN, 2);
    enemy.addPlayerInfo({robot ? settings.general.playerName : "Air enemy", HUMANPLAYERCLASS});
    init.addHouseInfo(own); init.addHouseInfo(enemy);
    if(allied) {
        GameInitSettings::HouseInfo ally(HOUSE_FREMEN, 1);
        ally.addPlayerInfo({"Air ally", "razorNormal"}); init.addHouseInfo(ally);
    }
    auto game = std::make_unique<Game>(); currentGame = game.get();
    game->bReplay = true; game->initGame(init); game->bReplay = false; game->initializeGameLoop();
    pLocalHouse = game->getHouse(robot ? HOUSE_HARKONNEN : HOUSE_ATREIDES);
    pLocalPlayer = dynamic_cast<HumanPlayer*>(pLocalHouse->getPlayerList().front().get());
    step(*game, 1);
    return game;
}
inline void finish(std::unique_ptr<Game>& game) {
    game.reset(); currentGame = nullptr; currentGameMap = nullptr; pLocalHouse = nullptr; pLocalPlayer = nullptr;
}
inline Refinery* refinery(Game& game, HOUSETYPE house, Coord at) {
    auto* result = static_cast<Refinery*>(game.getHouse(house)->placeStructure(
        NONE_ID, Structure_Refinery, at.x, at.y, true, true));
    require(result != nullptr, "refinery placement failed");
    return result;
}
inline Carryall* carrier(Game& game, HOUSETYPE house, Coord at) {
    auto* result = static_cast<Carryall*>(game.getHouse(house)->createUnit(Unit_Carryall, true));
    result->deploy(at); return result;
}
inline void check() {
    // B4/B5: the flight destination is the bottom-right pad; a captured/deviated target or cargo
    // must be rejected before unloading, including when the carrier's old target still resolves.
    {
        auto game = field(false, true);
        auto* own = refinery(*game, HOUSE_ATREIDES, Coord(35,35));
        auto* enemy = refinery(*game, HOUSE_HARKONNEN, Coord(45,35));
        auto* worker = static_cast<Harvester*>(RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Harvester, Coord(12,12)));
        auto* lift = carrier(*game, HOUSE_ATREIDES, Coord(12,12));
        worker->setTarget(own); worker->setPickedUp(lift); lift->giveCargo(worker); lift->setTarget(own);
        step(*game, 1);
        require(lift->getDestination() == Coord(37,36), "B4 refinery delivery uses the wrong pad");
        require(!worker->isHarvesting(), "B2 carried worker is harvesting");
        lift->setTarget(enemy); step(*game, 1);
        require(lift->getTarget() != enemy && lift->hasCargo(), "B5 enemy refinery accepted allied cargo");
        lift->setTarget(own); own->setOwner(game->getHouse(HOUSE_HARKONNEN)); step(*game, 1);
        require(lift->getTarget() != own && lift->hasCargo(), "B5 stale captured refinery target accepted");
        own->setOwner(game->getHouse(HOUSE_ATREIDES));
        lift->setTarget(own); worker->setOwner(game->getHouse(HOUSE_HARKONNEN)); step(*game, 1);
        require(lift->getTarget() != own && lift->hasCargo(), "B5 deviated cargo delivered to its enemy");
        worker->setOwner(game->getHouse(HOUSE_ATREIDES));
        auto* alliedLift = carrier(*game, HOUSE_FREMEN, Coord(14,14));
        auto* alliedWorker = RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Harvester, Coord(14,14));
        alliedWorker->setPickedUp(alliedLift); alliedLift->giveCargo(alliedWorker); alliedLift->setTarget(enemy);
        step(*game, 1);
        require(alliedLift->getTarget() != enemy
                && (alliedLift->hasCargo() || (alliedWorker->isActive() && alliedWorker->getLocation() == Coord(14,14))), "B5 allied AI carrier accepted enemy refinery");
        finish(game);
    }
    // B6: an isolated human/AI worker calls exactly one temporary aircraft and completes delivery.
    for(bool robot : {false, true}) {
        auto game = field(robot);
        auto* ref = refinery(*game, HOUSE_ATREIDES, Coord(30,15));
        auto* worker = static_cast<Harvester*>(RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Harvester, Coord(15,15)));
        const Uint32 workerID = worker->getObjectID();
        for(int y = 14; y <= 16; ++y) for(int x = 14; x <= 16; ++x)
            if(x != 15 || y != 15) currentGameMap->getTile(x,y)->setType(Terrain_Mountain);
        worker->setAmountOfSpice(100); worker->doReturn();
        std::set<Uint32> helpers;
        bool rescued = false;
        for(int i = 0; i < 1800; ++i) {
            step(*game, 1);
            for(const auto* unit : unitList)
                if(unit->getOwner() == game->getHouse(HOUSE_ATREIDES) && unit->getItemID() == Unit_Carryall)
                    helpers.insert(unit->getObjectID());
            const auto* current = game->getObjectManager().getObject(workerID);
            if(current && (current->getLocation().x >= 25 || ref->getHarvester() == current)) rescued = true;
        }
        require(helpers.size() == 1 && rescued, robot ? "B6 AI unreachable return failed/repeated" : "B6 human unreachable return failed/repeated");
        finish(game);
    }
    // B7: harvesting preserves sixfold supply, with a thick-to-thin change and no random refill.
    {
        auto game = field(); auto* tile = currentGameMap->getTile(20,20);
        tile->setType(Terrain_ThickSpice);
        require(tile->getSpice() >= RANDOMTHICKSPICEMIN*6 && tile->getSpice() <= RANDOMTHICKSPICEMAX*6,
                "B7 thick spice supply is not sixfold");
        tile->setSpice(RANDOMTHICKSPICEMIN*6 + 1);
        const auto before = tile->getSpice(); tile->harvestSpice(2);
        require(tile->getType() == Terrain_Spice && tile->getSpice() == before-2, "B7 thick/thin threshold refills or loses spice");
        tile->setSpice(6); FixPoint income = 0;
        while(tile->hasSpice()) income += tile->harvestSpice(1);
        require(income == 6, "B7 sixfold tile income is not conserved");
        finish(game);
    }
    // B8: capturing with no workers creates one, counts its in-flight worker, and never duplicates it.
    {
        auto game = field(); auto* first = refinery(*game, HOUSE_ATREIDES, Coord(25,25));
        first->setOriginalHouseID(HOUSE_HARKONNEN);
        auto* second = refinery(*game, HOUSE_ATREIDES, Coord(35,25));
        second->setOriginalHouseID(HOUSE_HARKONNEN);
        step(*game, 1);
        require(game->getHouse(HOUSE_ATREIDES)->getNumItems(Unit_Harvester) == 1, "B8 capture omitted or duplicated incoming worker");
        step(*game, 40);
        require(game->getHouse(HOUSE_ATREIDES)->getNumItems(Unit_Harvester) == 1, "B8 pending capture delivery duplicated");
        finish(game);
        game = field(); refinery(*game, HOUSE_ATREIDES, Coord(25,25));
        refinery(*game, HOUSE_ATREIDES, Coord(35,25))->setOriginalHouseID(HOUSE_HARKONNEN);
        step(*game, 2);
        require(game->getHouse(HOUSE_ATREIDES)->getNumItems(Unit_Harvester) == 0, "B8 own-built refinery incorrectly triggered capture gift");
        finish(game);
    }
    // B12: the same real blast kills an enemy aircraft but cannot hurt either ground army or own air.
    {
        auto game = field();
        auto* shooter = RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Launcher, Coord(15,15));
        auto* ground = RazorCombatProbe::place(*game, HOUSE_HARKONNEN, Unit_Tank, Coord(20,20));
        auto* friendly = RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_Tank, Coord(21,20));
        auto* air = carrier(*game, HOUSE_HARKONNEN, Coord(20,20));
        auto* ownAir = carrier(*game, HOUSE_ATREIDES, Coord(20,20));
        const auto gh = ground->getHealth(), fh = friendly->getHealth(), ah = air->getHealth(), oh = ownAir->getHealth();
        currentGameMap->damage(shooter->getObjectID(), shooter->getOwner(), air->getCenterPoint(), Bullet_Rocket, 100, 64, true, false);
        require(air->getHealth() < ah && ownAir->getHealth() == oh && ground->getHealth() == gh && friendly->getHealth() == fh,
                "B12 anti-air blast damaged the ground or friendly air");
        finish(game);
    }
    // B13: no early yard, orders cancel, and a partially elapsed deployment survives a real save/load.
    {
        auto game = field();
        auto* mcv = static_cast<MCV*>(RazorCombatProbe::place(*game, HOUSE_ATREIDES, Unit_MCV, Coord(20,20)));
        const Uint32 id = mcv->getObjectID(); require(mcv->doDeploy(), "B13 deploy order rejected");
        step(*game, 100);
        require(mcv->getDeploymentTimer() > 0 && game->getHouse(HOUSE_ATREIDES)->getNumItems(Structure_ConstructionYard) == 0,
                "B13 MCV deployed instantly");
        mcv->doMove2Pos(25,25,true); require(mcv->getDeploymentTimer() == 0, "B13 move did not cancel deployment");
        mcv->doSetAttackMode(STOP); require(mcv->doDeploy(), "B13 restarted deploy rejected");
        step(*game, 40); const auto remaining = mcv->getDeploymentTimer();
        OMemoryStream saved; game->saveGame(saved); finish(game);
        game = std::make_unique<Game>(); currentGame = game.get();
        IMemoryStream input(saved.getData(), saved.getDataLength()); game->loadSaveGame(input); game->initializeGameLoop(); game->bReplay = false;
        mcv = dynamic_cast<MCV*>(game->getObjectManager().getObject(id));
        require(mcv && mcv->getDeploymentTimer() == remaining, "B13 deployment timer lost across save/load");
        step(*game, remaining-1);
        require(game->getObjectManager().getObject(id) != nullptr, "B13 deployment finished before five seconds");
        step(*game, 1);
        require(game->getObjectManager().getObject(id) == nullptr && game->getHouse(HOUSE_ATREIDES)->getNumItems(Structure_ConstructionYard) == 1,
                "B13 deployment did not finish after five seconds");
        finish(game);
    }
}
}
