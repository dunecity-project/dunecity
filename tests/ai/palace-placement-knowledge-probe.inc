// Native Palace commands and paid colony placement; no vision, contact or authority writes.
#include <structures/ConstructionYard.h>
namespace PalacePlacementKnowledgeProbe {
using namespace TeamKnowledgeProbe;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::until;
GameInitSettings scenario(const char* mod, bool fog) {
    auto init = MissionKnowledgeProbe::specializedInit(mod, HOUSE_HARKONNEN, false);
    auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
    map.replace(map.find("000=") + 4, 8, "~~~~~~~~"); // Authored spice, not a private scope override.
    map.replace(map.find("020=") + 4, 64, std::string(64, '-')); // A real separate colony formation.
    map.insert(map.find("[STRUCTURES]"), "[ordos]\nCredits=100000\nBrain=Team3\n");
    map += "ID002=ordos,Const Yard,256," + std::to_string(56 + 8 * 64) + "\n";
    init.setScenarioData(map);
    auto options = init.getGameOptions();
    options.fogOfWar = fog; options.startWithExploredMap = !fog; options.concreteRequired = false;
    options.rocketTurretsNeedPower = false; options.manualCarryallDrops = false;
    options.maximumNumberOfConstructionYardsOverride = -1; init.setGameOptions(options);
    GameInitSettings::HouseInfo third(HOUSE_ORDOS, 3);
    third.addPlayerInfo({"Passive Palace count control", HUMANPLAYERCLASS}); init.addHouseInfo(third);
    return init;
}
struct PalaceWorld : MissionKnowledgeProbe::NativeWorld {
    std::shared_ptr<QuantBotConfig> config;
    PalaceWorld(const char* mod = "vanilla", bool fog = true, bool honest = true)
        : NativeWorld(scenario(mod, fog), HOUSE_HARKONNEN) {
        config = std::make_shared<QuantBotConfig>(bot->botConfig());
        config->force.fogHonestSightings = honest; config->force.palaceValueTarget = 1;
        config->force.palaceWaveTiming = 0; config->force.airliftColonists = true; bot->configOverride = config;
        require(bot->palaceExperimentScope(), "Palace fixture did not naturally satisfy its public experiment scope");
        require(game->getHouse(HOUSE_ORDOS), "Palace fixture did not instantiate its named third house");
    }
};
Coord launch(PalaceWorld& w, Palace& palace, Coord explicitAim = Coord::Invalid()) {
    palace.specialWeaponTimer = 0; w.game->randomGen.setSeed(73);
    const auto before = bulletList.size();
    if (explicitAim.isValid()) Command(MissionKnowledgeProbe::humanFor(*w.own).getPlayerID(), CMD_PALACE_DEATHHAND,
        palace.getObjectID(), Uint32(explicitAim.x), Uint32(explicitAim.y)).executeCommand();
    else w.bot->firePalaceWeapon(&palace);
    require(bulletList.size() == before + 1 && !palace.isSpecialWeaponReady()
        && bulletList.back()->getBulletID() == Bullet_LargeRocket, "Actual Palace launch did not create its charged native missile");
    return bulletList.back()->destination;
}
void targets() {
    for (int arm = 0; arm < 3; ++arm) {
        PalaceWorld w; const int team = w.own->getTeamID();
        auto* palace = static_cast<Palace*>(place(*w.own, Structure_Palace, Coord(10, 30)));
        auto* scout = spawn(*w.own, Unit_MCV, Coord(30, 30));
        auto* rivalScout = spawn(*w.own, Unit_MCV, Coord(33, 28));
        auto* goal = place(*w.enemy, Structure_Refinery, Coord(30, 32));
        auto* second = place(*w.enemy, Structure_WindTrap, Coord(28, 30));
        auto* worker = spawn(*w.enemy, Unit_Harvester, Coord(29, 29));
        auto* rival = place(*w.game->getHouse(HOUSE_ORDOS), Structure_Refinery, Coord(33, 29));
        auto* unknown = place(*w.enemy, Structure_Refinery, Coord(16, 16));
        until(*w.game, 2000, [&] { return observes(*goal, team) && observes(*second, team) && observes(*rival, team); }, "Palace controls were not naturally seen");
        const auto valued = w.bot->palaceValueTarget(); const auto saved = contact(w.bot->knownEnemyKnowledge(), goal->getObjectID());
        require(valued.id == goal->getObjectID() && !observes(*unknown, team), "Investment AoE chose an unknown or inferior economic goal");
        const Coord counted = w.bot->findBestDeathHandTarget(w.enemy->getHouseID());
        if (arm) {
            move(*w.game, *scout, Coord(38, 4));
            move(*w.game, *rivalScout, Coord(40, 6));
            until(*w.game, 30000, [&] { return !observes(*goal, team) && !observes(*worker, team) && !observes(*rival, team); }, "Palace goals never entered natural fog");
            if (arm == 2) {
                move(*w.game, *worker, Coord(18, 30)); goal->setHealth(goal->getMaxHealth() / 2);
                require(w.bot->palaceValueTarget().id == valued.id, "Hidden movement/HP changed Palace investment aim");
                const Uint32 workerID = worker->getObjectID(); goal->destroy(); second->destroy(); worker->destroy(); advance(*w.game, 32);
                advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
                require(!w.bot->knownEnemyKnowledge().contacts.count(workerID), "Expired mobile investment remained known");
                for (int i = 0; i < 4; ++i) place(*w.game->getHouse(HOUSE_ORDOS), Structure_WindTrap, Coord(8 + 4*i, 50));
            }
            frozen(w.bot->knownEnemyKnowledge(), saved);
            require(w.bot->palaceValueTarget().location == valued.location, "Hidden live/dead goals changed remembered AoE coordinates");
        }
        require(launch(w, *palace) == launch(w, *palace, valued.location), "Native AI missile did not aim at its visible/remembered economic goal");
        w.config->force.palaceValueTarget = 0;
        require(launch(w, *palace) == launch(w, *palace, counted), "Hidden true structure counts changed native Palace preselection");
        const auto* missile = bulletList.back(); const Coord start(missile->getRealX().lround(), missile->getRealY().lround());
        until(*w.game, 2000, [&] { return std::find(bulletList.begin(), bulletList.end(), missile) == bulletList.end() || Coord(missile->getRealX().lround(), missile->getRealY().lround()) != start; }, "Launched native Palace missile made no projectile progress");
        if (arm == 2) {
            move(*w.game, *scout, Coord(31, 32));
            until(*w.game, 5000, [&] { return !w.bot->knownEnemyKnowledge().contacts.count(saved.id); }, "Observed empty Palace footprint did not disprove the goal");
            w.config->force.palaceValueTarget = 1;
            require(w.bot->palaceValueTarget().id != saved.id, "Disproved Palace investment remained selected");
        }
        SDL_Log("PALACE_PLACEMENT_KNOWLEDGE_CASE: phase=palace_targets arm=%d native_launch=1 unknown_excluded=1 known_counts=1", arm);
    }
}
void summons() {
    for (int arm = 0; arm < 8; ++arm) {
        const int spell = arm % 4; const bool remembered = arm >= 4;
        PalaceWorld w(spell == 3 ? "Tornie" : "vanilla"); const int team = w.own->getTeamID();
        auto* palace = static_cast<Palace*>(place(*w.own, Structure_Palace, Coord(10, 30)));
        if (spell == 3) palace->setProductionHouseID(HOUSE_WILDSPADE);
        else palace->setOriginalHouseID(spell == 0 ? HOUSE_ATREIDES : spell == 1 ? HOUSE_ORDOS : HOUSE_NEUTRAL);
        require(spell != 3 || palace->usesGuestWildspadeOrnithopterStrike(), "Ornithopter control did not activate its real native Palace spell");
        auto* scout = spawn(*w.own, Unit_MCV, Coord(30, 30));
        auto* target = place(*w.enemy, Structure_Refinery, Coord(30, 32));
        place(*w.enemy, Structure_Refinery, Coord(16, 16));
        until(*w.game, 2000, [&] { return observes(*target, team); }, "Summon positive goal was not naturally observed");
        const auto known = w.bot->palaceValueTarget();
        if (remembered) {
            move(*w.game, *scout, Coord(38, 4));
            until(*w.game, 30000, [&] { return !observes(*target, team); }, "Summon goal never entered natural fog");
            target->destroy(); advance(*w.game, 32);
            require(w.bot->palaceValueTarget().id == known.id && w.bot->palaceValueTarget(false).id != known.id, "Summon controls did not separate remembered and legacy goals");
        }
        Uint32 moving = NONE_ID; Coord start;
        for (int origin = 0; origin < 4; ++origin) {
            const auto expected = origin == 0 ? known : w.bot->palaceValueTarget(false);
            std::set<Uint32> before; for (const auto* unit : unitList) before.insert(unit->getObjectID());
            palace->specialWeaponTimer = 0;
            const Command command(origin == 1 ? MissionKnowledgeProbe::humanFor(*w.own).getPlayerID() : w.bot->getPlayerID(), CMD_PALACE_SPECIALWEAPON, palace->getObjectID());
            if (origin == 2) {
                OMemoryStream out; out.open(); out.writeUint32(w.game->getGameCycleCount()); command.save(out);
                IMemoryStream in(out.getData(), out.getDataLength()); CommandManager legacy; legacy.load(in); legacy.executeCommands(w.game->getGameCycleCount());
            } else if (origin == 3) palace->doSpecialWeapon();
            else command.executeCommand();
            int spawned = 0;
            for (const auto* unit : unitList) if (unit->getOwner() == w.own && !before.count(unit->getObjectID())) {
                ++spawned; require(unit->getAttackMode() == HUNT && unit->getDestination() == expected.closestPoint(unit->getLocation()), "Native summon lost its issuer-specific coordinate goal");
                require(spell == 2 ? (unit->getItemID() == Unit_Trike || unit->getItemID() == Unit_Quad) : unit->getItemID() == (spell == 0 ? Unit_Trooper : spell == 1 ? Unit_Saboteur : Unit_Ornithopter), "Palace control exercised the wrong native summon family");
                if (origin == 0) { MissionKnowledgeProbe::claimed(*w.game, *unit, *w.bot); moving = unit->getObjectID(); start = unit->getLocation(); }
                else MissionKnowledgeProbe::unclaimed(*w.game, *unit);
            }
            require(spawned > 0 && !palace->isSpecialWeaponReady(), "Real Palace spell produced no native units or retained its charge");
        }
        until(*w.game, 20000, [&] { const auto* unit = w.game->getObjectManager().getObject(moving); return unit && unit->getLocation() != start; }, "Known-goal Palace summon made no native movement progress");
        SDL_Log("PALACE_PLACEMENT_KNOWLEDGE_CASE: phase=summons spell=%d remembered=%d native_spawn_move=1 human_unknown_unclaimed_legacy=1", spell, int(remembered));
    }
}
void placement() {
    for (const bool observed : {false, true}) {
        PalaceWorld w("dunecity"); const Coord colony(30, 30); ConstructionYard* supplier = nullptr;
        for (auto* structure : structureList) if (structure->getOwner() == w.own && structure->getItemID() == Structure_ConstructionYard) supplier = static_cast<ConstructionYard*>(structure);
        require(supplier && w.game->isCitySimEnabled(), "Colony fixture lacks its native city yard");
        place(*w.own, Structure_WindTrap, Coord(8, 12)); place(*w.own, Structure_Radar, Coord(12, 8));
        while (!supplier->isAvailableToBuild(Structure_RocketTurret)) {
            require(w.bot->doUpgrade(supplier), "Native colony supplier upgrade was refused");
            until(*w.game, 180000, [&] { return !supplier->isUpgrading(); }, "Paid colony supplier upgrade did not finish");
        }
        auto* mcv = static_cast<MCV*>(spawn(*w.own, Unit_MCV, colony - Coord(1, 0))); const Uint32 mission = mcv->getObjectID();
        MissionKnowledgeProbe::completedBotMove(*w.game, *w.bot, *mcv, colony);
        require(w.bot->prepareColonistTrip(mcv, colony), "Native colonist preparation did not claim the separate formation trip");
        w.bot->build(0);
        require(supplier->getProductionQueueSize() == 1 && supplier->getCurrentProducedItem() == Structure_RocketTurret, "Colony planner did not queue real paid turret material");
        until(*w.game, 180000, [&] { return supplier->isWaitingToPlace(); }, "Native colony material never finished");
        // Definitions.h:426 / Map.cpp:686 give reach 2; Saboteur.cpp:149-158 reveals within 2.
        // An unseen blocker beside the settled yard is unreachable: compare planning before settlement.
        move(*w.game, *mcv, Coord(40, 40));
        until(*w.game, 30000, [&] { return !tileSeen(colony, w.own->getTeamID()); }, "Future colony did not naturally fog over");
        const Coord absent = w.bot->colonistTurretSite(colony, supplier->getObjectID()); require(absent.isValid(), "Colony planner found no known build site");
        auto* blocker = spawn(*w.enemy, Unit_Saboteur, Coord(20, 20));
        advance(*w.game, 32); // Let the real cloak update outside either owned formation's sight.
        move(*w.game, *blocker, absent);
        blocker->doSetAttackMode(STOP);
        require(!observes(*blocker, w.own->getTeamID()) && w.bot->colonistTurretSite(colony, supplier->getObjectID()) == absent, "Hidden occupancy changed preselection");
        if (!observed) {
            blocker->destroy();
            require(w.bot->colonistTurretSite(colony, supplier->getObjectID()) == absent, "Hidden-live/absent blockers chose different known sites");
        }
        move(*w.game, *mcv, colony);
        Command(w.bot->getPlayerID(), CMD_MCV_DEPLOY, mission).executeCommand();
        require(!w.game->getObjectManager().getObject(mission) && w.own->getNumItems(Structure_ConstructionYard) == 2, "Real colony MCV deployment failed");
        w.bot->colonistDeployed(mission, colony);
        const int before = w.own->getNumItems(Structure_RocketTurret);
        if (observed) {
            until(*w.game, 2000, [&] { return observes(*blocker, w.own->getTeamID()); }, "Native proximity did not reveal the occupied-site control");
            require(!w.bot->doPlaceStructure(supplier, absent.x, absent.y)
                && supplier->isWaitingToPlace() && w.own->getNumItems(Structure_RocketTurret) == before,
                "Genuinely blocked native placement consumed material or claimed success");
            require(w.bot->colonistTurretSite(colony, supplier->getObjectID()) != absent, "Observed blocker did not change construction selection");
        }
        const Coord selected = w.bot->colonistTurretSite(colony, supplier->getObjectID());
        w.bot->build(0);
        require(!supplier->isWaitingToPlace()
            && w.own->getNumItems(Structure_RocketTurret) == before + 1, "Valid unblocked known site never built its real paid turret");
        const auto* built = currentGameMap->getTile(selected)->getObject(); require(built && built->getOwner() == w.own && built->getItemID() == Structure_RocketTurret, "Native turret appeared somewhere other than the known selected site");
        SDL_Log("PALACE_PLACEMENT_KNOWLEDGE_CASE: phase=placement observed=%d planning_hidden_equal=1 blocked_rejected=%d real_turret_built=1", int(observed), int(observed));
    }
}
void legacy() {
    for (const bool fog : {false, true}) {
        PalaceWorld w("vanilla", fog, !fog);
        auto* palace = static_cast<Palace*>(place(*w.own, Structure_Palace, Coord(10, 30)));
        const auto expected = w.bot->palaceValueTarget(false);
        require(expected.id != NONE_ID && w.bot->palaceValueTarget().id == expected.id
            && launch(w, *palace) == launch(w, *palace, expected.location) && w.game->getQuantBotKnowledge().empty(), "OFF/fog-OFF Palace changed its legacy aim or observed contacts");
        SDL_Log("PALACE_PLACEMENT_KNOWLEDGE_CASE: phase=legacy fog=%d unchanged_aim=1 no_knowledge_work=1", int(fog));
    }
}
void run() {
    targets(); summons(); placement(); legacy();
    SDL_Log("PALACE_PLACEMENT_KNOWLEDGE_PASS: cases=15");
}
} // namespace PalacePlacementKnowledgeProbe
