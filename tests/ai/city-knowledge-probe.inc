// Native FogHonestSightings city targets, bloom resources and Palace prey. Fixtures use natural sight
// and actually issued orders only; hidden world changes never write vision, ledger or authority.
#include <players/QuantBotBuildPass.h>
#include <structures/ZoneStructure.h>
namespace CityKnowledgeProbe {
using namespace TeamKnowledgeProbe;
using MissionKnowledgeProbe::NativeWorld;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::orderBytes;
using MissionKnowledgeProbe::until;

// 0: captures; sand row 20 splits the rock into our formation (yard at 8,8) and the target's.
// 1/2: one autonomous bot seat against one human seat, a 32x32 sand field (16..47) holding a
// bloom at (24,36) (1) or scenario spice in rows 16-17 (2, which the duel opening requires).
GameInitSettings cityInit(int kind) {
    auto init = MissionKnowledgeProbe::specializedInit("dunecity", HOUSE_HARKONNEN, false);
    auto options = init.getGameOptions();
    options.garrisoningAndCapturing = true;
    auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
    for (int y = kind ? 16 : 20; y <= (kind ? 47 : 20); ++y) {
        char row[16]; std::snprintf(row, sizeof(row), "%03d=", y);
        map.replace(map.find(row) + 4 + (kind ? 16 : 0), kind ? 32 : 64,
                    std::string(kind ? 32 : 64, kind == 2 && y < 18 ? '~' : '-'));
    }
    if (kind == 0) { init.setScenarioData(map); init.setGameOptions(options); return init; }
    if (kind == 1) map[map.find("036=") + 4 + 24] = 'O';
    options.immortalHumanPlayer = false;
    GameInitSettings custom("city-knowledge.ini", map, true, options);
    custom.randomSeed = 42;
    GameInitSettings::HouseInfo own(HOUSE_HARKONNEN, 1), enemy(HOUSE_ATREIDES, 2);
    own.addPlayerInfo({"Autonomous city bot", "qBotHard"});
    enemy.addPlayerInfo({settings.general.playerName, HUMANPLAYERCLASS});
    custom.addHouseInfo(enemy); custom.addHouseInfo(own);
    return custom;
}

void captures(bool beachhead, bool remembered) {
    NativeWorld w(cityInit(0), HOUSE_HARKONNEN);
    auto config = std::make_shared<QuantBotConfig>(w.bot->botConfig());
    config->force.infantryBeachhead = beachhead; w.bot->configOverride = config;
    const int team = w.own->getTeamID();
    auto* scout = spawn(*w.own, Unit_MCV, Coord(30, 30));
    auto* zone = static_cast<ZoneStructure*>(place(*w.enemy, Structure_ZoneResidential, Coord(30, 32)));
    auto* crew = w.own->createUnit(Unit_Trooper);
    require(crew, "City crew creation failed");
    crew->deploy(Coord(24, 26));
    // A completed genuine bot rally is the crew's actual bot authority; nothing is tagged.
    w.bot->doMove2Pos(crew, 26, 27, true);
    until(*w.game, 10000, [&] { return crew->getLocation() == Coord(26, 27); }, "Native city rally never arrived");
    MissionKnowledgeProbe::claimed(*w.game, *crew, *w.bot);
    auto* human = spawn(*w.own, Unit_Soldier, Coord(10, 14));
    auto* unknown = spawn(*w.own, Unit_Soldier, Coord(10, 16));
    auto& player = MissionKnowledgeProbe::humanFor(*w.own);
    MissionKnowledgeProbe::moveCommand(player, *human, Coord(14, 14));
    MissionKnowledgeProbe::queueMove(player, *human, Coord(16, 14));
    unknown->doMove2Pos(14, 16, true);
    until(*w.game, 2000, [&] { return observes(*zone, team); }, "City scout did not naturally reveal its zone");
    const Uint32 id = contact(w.bot->knownEnemyKnowledge(), zone->getObjectID()).id;
    require(ZoneStructure::garrisonsEnabled(), "City fixture lost the native capture rule");
    const auto tick = [&] {
        w.bot->setRole(AIRole::Both);
        if (beachhead) w.bot->updateInfantryBeachhead(); else w.bot->updateZoneGarrisons();
        w.bot->setRole(AIRole::Off);
    };
    const auto edge = [&] {
        QuantBot::BuildPass pass(0);
        w.bot->scanTurretFront(pass, false, false, false, false, false);
        return w.bot->turretFrontPlan.edge;
    };
    Coord goal = Coord::Invalid();
    if (remembered) {
        move(*w.game, *scout, Coord(34, 24));
        until(*w.game, 30000, [&] { return !observes(*zone, team); }, "City zone did not enter natural fog");
        goal = contact(w.bot->knownEnemyKnowledge(), id).location;
        require(goal == Coord(30, 32) && edge() == 24, "Remembered city front did not use the known footprint");
    }
    const auto humanOrder = orderBytes(*human), unknownOrder = orderBytes(*unknown);
    tick();
    require(orderBytes(*human) == humanOrder && orderBytes(*unknown) == unknownOrder,
            "City controllers commandeered human/Unknown orders");
    if (!remembered) {
        require(crew->getAttackMode() == CAPTURE && crew->target.getObjectID() == id,
                "Freshly seen city zone received no native capture");
        until(*w.game, 30000, [&] { tick(); return zone->getOwner() == w.own; }, "Native city capture never changed ownership");
    } else {
        const auto saved = contact(w.bot->knownEnemyKnowledge(), id);
        const auto walking = [&] { return crew->target.getObjectID() == NONE_ID && crew->getDestination() == goal; };
        require(walking(), "Remembered city zone received a live lock or no recon walk");
        const auto reconOrder = orderBytes(*crew);
        w.bot->doMove2Pos(crew, 2, 2, true, "unrelated_wave");
        require(orderBytes(*crew) == reconOrder, "Another controller stole a remembered-zone recon walk");
        zone->setHealth(zone->getMaxHealth() / 2); // Hidden HP: a world change, never observation state.
        tick();
        require(walking() && edge() == 24, "Hidden zone HP changed capture/front planning");
        zone->destroy();
        advance(*w.game, 32);
        tick();
        frozen(w.bot->knownEnemyKnowledge(), saved);
        require(walking() && edge() == 24, "Hidden zone death pruned a city goal");
        until(*w.game, 30000, [&] { tick(); return !w.bot->knownEnemyKnowledge().contacts.count(id); },
              "Native recon walk never disproved the empty footprint");
        require(edge() != 24, "Disproved city building continued to define the turret front");
    }
    SDL_Log("CITY_KNOWLEDGE_CASE: phase=capture beachhead=%d remembered=%d native_progress=1 human_unknown_preserved=1",
            int(beachhead), int(remembered));
}

void raids() {
    NativeWorld w(cityInit(2), HOUSE_HARKONNEN);
    const int team = w.own->getTeamID();
    auto* actor = w.own->createUnit(Unit_Quad);
    require(actor, "Raid actor creation failed");
    actor->deploy(Coord(20, 40));
    w.bot->doMove2Pos(actor, 21, 40, false);
    until(*w.game, 10000, [&] { return actor->getLocation() == Coord(21, 40); }, "Raid actor never completed its genuine bot rally");
    auto* unknown = spawn(*w.own, Unit_Quad, Coord(20, 44));
    auto* held = spawn(*w.own, Unit_Quad, Coord(18, 44));
    auto* worker = spawn(*w.enemy, Unit_Harvester, Coord(36, 40));
    auto* scout = spawn(*w.own, Unit_MCV, Coord(36, 38));
    until(*w.game, 2000, [&] { return observes(*worker, team); }, "Raid harvester was never naturally seen");
    const Coord last = contact(w.bot->knownEnemyKnowledge(), worker->getObjectID()).location;
    move(*w.game, *scout, Coord(44, 24));
    until(*w.game, 30000, [&] { return !observes(*worker, team); }, "Raid harvester did not enter natural fog");
    advance(*w.game, 4 * 60000); // The duel opening's raid window; the sighting is still within its TTL.
    unknown->doMove2Pos(20, 46, true);
    const auto unknownOrder = orderBytes(*unknown), heldOrder = orderBytes(*held);
    w.bot->setRole(AIRole::Both);
    require(w.bot->duelOpeningRaider(actor) && !w.bot->raidWithStyle(unknown) && !w.bot->raidWithStyle(held)
        && orderBytes(*unknown) == unknownOrder && orderBytes(*held) == heldOrder,
            "Duel raid fixture missed its policy or commandeered moving/HOLD Unknown orders");
    require(w.bot->raidWithStyle(actor) && actor->target.getObjectID() == NONE_ID && actor->getDestination() == last,
            "Remembered economic goal received a live lock or no recon walk");
    w.bot->setRole(AIRole::Off);
    const auto health = worker->getHealth();
    until(*w.game, 30000, [&] { w.bot->raidWithStyle(actor); return worker->getHealth() < health; },
          "Native economic raid never reacquired and damaged its goal");
    require(actor->target.getObjectID() == worker->getObjectID(), "Raid damage did not follow the reacquired native attack");
    SDL_Log("CITY_KNOWLEDGE_CASE: phase=raid remembered_walk=1 fresh_attack_damage=1 unknown_preserved=1");
}

void blooms() {
    const Coord bloom(24, 36), old(31, 36); // old: inside the waste disc, genuinely seen zero, then fogged.
    const std::string path = "city-knowledge-bloom-roundtrip.dls";
    const auto fire = [&](Game& game, QuantBot& bot, Uint32 shooterID) {
        auto* shooter = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(shooterID));
        require(shooter && !tileSeen(old, bot.getHouse()->getTeamID()) && bot.knownSpiceAmount(old) == 0,
                "Bloom continuation lost its genuinely remembered zero");
        MissionKnowledgeProbe::claimed(game, *shooter, bot);
        const Uint32 start = game.getGameCycleCount();
        bot.setRole(AIRole::Both);
        require(bot.spiceBloomHarvestScope() && bot.orderSpiceBloomShot({}) && shooter->getAttackPos() == bloom,
                "Hidden old-fog spice changed a freshly seen bloom dispatch");
        bot.setRole(AIRole::Off);
        const auto order = orderBytes(*shooter);
        until(game, 30000, [&] { return !currentGameMap->getTile(bloom)->isSpiceBloom(); }, "Native shot never burst the bloom");
        require(shooter->getHealth() > 0 && currentGameMap->getTile(bloom)->isSpice(), "Native burst left no spice or lost its shooter");
        return std::tuple{order, game.getGameCycleCount() - start, shooter->getHealth().lround(),
                          currentGameMap->getTile(bloom)->getSpice().lround()};
    };
    for (const bool spice : {false, true}) {
        Uint32 shooterID;
        std::string memory;
        std::tuple<std::string, Uint32, int, int> live;
        {
            NativeWorld w(cityInit(1), HOUSE_HARKONNEN);
            auto config = std::make_shared<QuantBotConfig>(w.bot->botConfig());
            config->force.spiceBloomHarvest = 1; w.bot->configOverride = config;
            const int team = w.own->getTeamID();
            spawn(*w.own, Unit_Harvester, Coord(10, 33));
            place(*w.own, Structure_Refinery, Coord(12, 35));
            for (const Coord at : {Coord(22, 33), Coord(22, 39)}) spawn(*w.own, Unit_Launcher, at);
            auto* scout = spawn(*w.own, Unit_MCV, Coord(33, 36));
            until(*w.game, 10000, [&] {
                if (!tileSeen(bloom, team) || !tileSeen(old, team)) return false;
                const auto& seen = w.bot->knownEnemyKnowledge();
                return seen.observedBlooms().size() == 1 && seen.spiceAmount(old, w.game->getGameCycleCount()) == 0;
            }, "Bounded terrain observation never recorded the naturally seen bloom/zero");
            w.bot->setRole(AIRole::Both);
            require(w.bot->spiceBloomHarvestScope() && !w.bot->orderSpiceBloomShot({})
                    && w.bot->knownEnemyKnowledge().observedBlooms().size() == 1 && w.bot->knownSpiceAmount(old) == 0,
                    "Seen bloom/zero was not remembered, or was shot without a shooter");
            w.bot->setRole(AIRole::Off);
            move(*w.game, *scout, Coord(40, 24));
            until(*w.game, 30000, [&] { return !tileSeen(old, team); }, "Seen spice tile did not enter natural fog");
            currentGameMap->getTile(old)->setSpice(spice ? 10000 : 0); // Hidden world change, never a sight/authority write.
            auto* shooter = w.own->createUnit(Unit_Soldier);
            require(shooter, "Bloom shooter creation failed");
            shooter->deploy(Coord(14, 36));
            w.bot->doMove2Pos(shooter, 16, 36, true); // An actual completed bot rally, not inferred idle ownership.
            until(*w.game, 10000, [&] {
                return shooter->getLocation() == Coord(16, 36) && !shooter->isMoving() && !shooter->wasForced();
            }, "Native bloom rally never arrived");
            advance(*w.game, 100);
            shooterID = shooter->getObjectID();
            memory = ledgerBytes(*w.game);
            require(w.game->saveGame(path), "Real Game save failed for remembered bloom/spice");
            live = fire(*w.game, *w.bot, shooterID);
        }
        {
            Fixture loaded{GameInitSettings(path)};
            require(ledgerBytes(*loaded.game) == memory, "Native load changed saved bloom/spice observations");
            auto* bot = botFor(*loaded.game->getHouse(HOUSE_HARKONNEN));
            configure(*bot, true);
            auto config = std::make_shared<QuantBotConfig>(bot->botConfig());
            config->force.spiceBloomHarvest = 1; bot->configOverride = config;
            require(fire(*loaded.game, *bot, shooterID) == live,
                    "Save-to-continue changed the native bloom order, burst timing, survivor or spice yield");
        }
        SDL_Log("CITY_KNOWLEDGE_CASE: phase=bloom hidden_spice=%d remembered_zero=1 native_burst=1 save_continue_equal=1", int(spice));
    }
}

void worms() {
    NativeWorld w(MissionKnowledgeProbe::specializedInit("vanilla", HOUSE_FREMEN, false, true), HOUSE_FREMEN);
    auto config = std::make_shared<QuantBotConfig>(w.bot->botConfig());
    config->force.palaceWorm = 2; w.bot->configOverride = config;
    auto* palace = dynamic_cast<Palace*>(place(*w.own, Structure_Palace, Coord(10, 30)));
    require(palace && palace->usesPalaceWorm(), "Fremen Palace did not use the native worm rule");
    spawn(*w.own, Unit_MCV, Coord(40, 30));
    auto* prey = spawn(*w.enemy, Unit_Tank, Coord(40, 32));
    palace->specialWeaponTimer = 0; // Scenario charge; the summon is the actual bot Command.
    Command(w.bot->getPlayerID(), CMD_PALACE_SPECIALWEAPON, palace->getObjectID()).executeCommand();
    auto* worm = Palace::findPalaceWorm(w.own);
    require(worm && worm->isPalaceWorm(), "Bot Palace Command did not summon its registered worm");
    w.bot->doSetAttackMode(worm, HUNT);
    MissionKnowledgeProbe::claimed(*w.game, *worm, *w.bot);
    until(*w.game, 2000, [&] { return observes(*prey, w.own->getTeamID()); }, "Palace prey was never naturally observed");
    w.bot->managePalaceWorm(worm);
    require(worm->getTarget() == prey, "Palace worm received no fresh native prey order");
    until(*w.game, 60000, [&] { return worm->getKills() > 0; }, "Native Palace worm never ate its legitimate prey");
    SDL_Log("CITY_KNOWLEDGE_CASE: phase=worm native_summon_hunt_meal=1");
}

void legacyScopes() {
    for (const bool fog : {false, true}) {
        World w(fog, !fog);
        auto* actor = spawn(*w.own, Unit_Quad, Coord(10, 20));
        auto* worker = spawn(*w.enemy, Unit_Harvester, Coord(30, 28));
        advance(*w.game, 100);
        require(!w.bot->honestEnemyKnowledgeActive() && w.bot->raidWithStyle(actor)
                && actor->target.getObjectID() == worker->getObjectID() && w.game->getQuantBotKnowledge().empty(),
                "Flag-OFF/fog-OFF lost its legacy raid or did contact work");
        SDL_Log("CITY_KNOWLEDGE_CASE: phase=legacy_scope fog=%d legacy_raid=1 no_contact_work=1", int(fog));
    }
}

void run() {
    for (const bool beachhead : {false, true})
        for (const bool remembered : {false, true}) captures(beachhead, remembered);
    raids(); blooms(); worms(); legacyScopes();
    SDL_Log("CITY_KNOWLEDGE_PASS: cases=10 native capture/recon disproof, raid reacquisition, bloom memory, Palace meal, legacy scopes");
}
} // namespace CityKnowledgeProbe
