// Actual air chooser/dispatch, native flight/combat, natural ground-scout vision only.
namespace AirKnowledgeProbe {
using FogHonestProbe::World;
using FogHonestProbe::spawn;
using FogHonestProbe::require;
using TeamKnowledgeProbe::advance;
using TeamKnowledgeProbe::move;
using TeamKnowledgeProbe::place;
using TeamKnowledgeProbe::contact;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::until;

UnitBase* ralliedAircraft(World& w, Coord at = Coord(24, 20), UnitBase* air = nullptr) {
    if (!air) air = spawn(*w.own, Unit_Ornithopter, at);
    MissionKnowledgeProbe::completedBotMove(*w.game, *w.bot, *air, at + Coord(8, 0));
    require(w.bot->defenceOrdersAllowed(air), "Rallied aircraft retained a queued or Human order");
    return air;
}

void strike(World& w) {
    const auto& config = w.bot->botConfig();
    w.bot->tryLaunchOrnithopterStrike(config.getSettings(int(w.bot->difficulty)), config);
}

void visibleSortie() {
    World w(true, true);
    const int team = w.own->getTeamID();
    auto* unknown = spawn(*w.enemy, Unit_Tank, Coord(18, 16));
    auto* air = ralliedAircraft(w);
    const Coord start = air->getLocation();
    const Uint32 prey = w.tracked->getObjectID();
    until(*w.game, 2000, [&] { return observes(*w.tracked, team); }, "Sortie positive control never became visible");
    require(!observes(*unknown, team), "Unknown sortie control was already observed");
    auto* unclaimed = spawn(*w.own, Unit_Ornithopter, Coord(8, 16));
    auto* queued = spawn(*w.own, Unit_Ornithopter, Coord(8, 18));
    MissionKnowledgeProbe::moveCommand(*w.bot, *queued, Coord(14, 18));
    MissionKnowledgeProbe::queueMove(*w.bot, *queued, Coord(16, 18));
    MissionKnowledgeProbe::unclaimed(*w.game, *unclaimed);
    MissionKnowledgeProbe::claimed(*w.game, *queued, *w.bot);
    require(queued->getOrderQueue().size() == 2, "Queued aircraft control has no accepted native route");
    const auto unknownOrders = MissionKnowledgeProbe::orderBytes(*unclaimed);
    const auto queuedOrders = MissionKnowledgeProbe::orderBytes(*queued);
    strike(w);
    require(air->target.getObjectID() == prey && air->getAttackMode() == STOP && air->wasForced(),
            "Actual chooser failed to dispatch an explicit sortie at observed prey");
    require(MissionKnowledgeProbe::orderBytes(*unclaimed) == unknownOrders
        && MissionKnowledgeProbe::orderBytes(*queued) == queuedOrders,
        "Air chooser replaced an Unknown aircraft or its accepted queued flight");
    auto* nearer = spawn(*w.enemy, Unit_Tank, Coord(29, 30));
    advance(*w.game, 32);
    require(observes(*nearer, team), "Held-sortie competing prey was not visible");
    strike(w);
    require(air->target.getObjectID() == prey, "Equal-rank prey replaced the accepted held sortie");
    const int health = w.tracked->getHealth().lround();
    until(*w.game, 30000, [&] { return w.tracked->getHealth().lround() < health; },
          "Chooser-dispatched aircraft never damaged its actual native prey");
    require(air->getLocation() != start && !w.bot->knownEnemyKnowledge().contacts.count(unknown->getObjectID()),
            "Sortie never flew or included unknown prey");
    MissionKnowledgeProbe::moveCommand(MissionKnowledgeProbe::humanFor(*w.own), *air, air->getLocation() + Coord(2, 0));
    MissionKnowledgeProbe::unclaimed(*w.game, *air);
    const auto human = MissionKnowledgeProbe::orderBytes(*air);
    strike(w);
    require(MissionKnowledgeProbe::orderBytes(*air) == human, "Air planner replaced a human aircraft order");
    SDL_Log("AIR_KNOWLEDGE_CASE: phase=visible_sortie unknown_excluded=1 unknown_queued_orders_preserved=1 held=1 flight_damage=1 human_preserved=1");
}

void intentAndConfirmedHit() {
    World w(true, true);
    w.bot->difficulty = QuantBot::Difficulty::Easy;
    auto* base = place(*w.own, Structure_ConstructionYard, Coord(27, 27));
    auto* air = ralliedAircraft(w);
    until(*w.game, 2000, [&] { return observes(*w.tracked, w.own->getTeamID()); }, "Intent control was not seen");
    w.tracked->doAttackObject(base, true);
    strike(w);
    require(air->target.getObjectID() == NONE_ID, "A seen enemy's private attack intention authorized a restricted sortie");
    const auto before = MissionKnowledgeProbe::orderBytes(*air);
    w.tracked->doSetAttackMode(STOP);
    strike(w);
    require(MissionKnowledgeProbe::orderBytes(*air) == before, "Changing only enemy orders changed the air decision");
    // This case needs positive native damage, not the scout fixture's invulnerability.
    auto options = w.game->getGameInitSettings().getGameOptions();
    options.immortalHumanPlayer = false;
    w.game->gameInitSettings.setGameOptions(options);
    const auto health = base->getHealth();
    w.bot->setRole(AIRole::Fighter);
    base->handleDamage(1, w.tracked->getObjectID(), w.enemy);
    w.bot->setRole(AIRole::Off);
    require(base->getHealth() < health, "Owned-asset damage control did not actually take damage");
    require(air->target.getObjectID() == w.tracked->getObjectID(), "Real owned-asset damage did not dispatch defensive air");
    strike(w);
    require(air->target.getObjectID() == w.tracked->getObjectID(), "Confirmed-hit grace lost its held sortie between volleys");
    SDL_Log("AIR_KNOWLEDGE_CASE: phase=private_intent_and_hit intent_ignored=1 actual_asset_hit_dispatched=1");
}

void rememberedLauncher() {
    World w(true, true);
    place(*w.own, Structure_WindTrap, Coord(8, 12)); // An inland return point keeps the native loitering flight on-map.
    const int team = w.own->getTeamID();
    auto* launcher = spawn(*w.enemy, Unit_Launcher, Coord(30, 32));
    auto* air = ralliedAircraft(w);
    until(*w.game, 2000, [&] { return observes(*launcher, team); }, "Launcher positive control was never seen");
    strike(w);
    require(air->target.getObjectID() == NONE_ID, "A lone aircraft entered observed launcher cover");
    const auto remembered = contact(w.bot->knownEnemyKnowledge(), launcher->getObjectID());
    move(*w.game, *w.scout, Coord(38, 4));
    until(*w.game, 30000, [&] { return !observes(*launcher, team) && !observes(*w.tracked, team); },
          "Launcher memory control did not naturally enter fog");
    strike(w);
    require(air->target.getObjectID() == NONE_ID, "Remembered launcher cover became free passage");
    move(*w.game, *launcher, Coord(18, 30));
    launcher->setHealth(launcher->getMaxHealth() / 2); // Hidden scenario mutation, not vision.
    strike(w);
    TeamKnowledgeProbe::frozen(w.bot->knownEnemyKnowledge(), remembered);
    require(!observes(*launcher, team) && air->target.getObjectID() == NONE_ID,
            "Hidden launcher movement/HP opened an unsafe sortie");
    const auto held = MissionKnowledgeProbe::orderBytes(*air);
    launcher->destroy(); launcher = nullptr;
    strike(w);
    require(MissionKnowledgeProbe::orderBytes(*air) == held, "Hidden launcher death erased remembered safety cover");
    ralliedAircraft(w, Coord(24, 20), air);
    require(air->isActive() && currentGameMap->tileExists(air->getLocation()), "Recon control aircraft left the world before wing assembly");
    const Coord join = air->getLocation();
    const std::array<Coord, 8> forward = {Coord(4, 0), Coord(4, -4), Coord(0, -4), Coord(-4, -4),
        Coord(-4, 0), Coord(-4, 4), Coord(0, 4), Coord(4, 4)};
    std::array<UnitBase*, 3> escorts;
    for (int i = 0; i < 3; ++i) {
        escorts[i] = spawn(*w.own, Unit_Ornithopter, join + Coord(i, 0));
        const Coord goal = escorts[i]->getLocation() + forward[escorts[i]->getAngle()];
        w.bot->doMove2Pos(escorts[i], goal.x, goal.y, false);
    }
    until(*w.game, 5000, [&] { return std::all_of(escorts.begin(), escorts.end(),
        [](const auto* escort) { return blockDistance(escort->getLocation(), escort->getGuardPoint()) <= 2; }); },
        "Escort wing never completed its simultaneous accepted native rallies");
    for (const auto* escort : escorts) {
        MissionKnowledgeProbe::claimed(*w.game, *escort, *w.bot);
        require(w.bot->defenceOrdersAllowed(escort), "Wing assembly retained a Human or queued flight");
    }
    strike(w);
    require(air->target.getObjectID() == NONE_ID && air->getDestination() == remembered.location,
        ("Affordable wing did not recon the remembered launcher; target=" + std::to_string(air->target.getObjectID())
            + " goal=" + std::to_string(air->getDestination().x) + "," + std::to_string(air->getDestination().y)
            + " remembered=" + std::to_string(remembered.location.x) + "," + std::to_string(remembered.location.y)
            + " position=" + std::to_string(air->getX()) + "," + std::to_string(air->getY())
            + " forced=" + std::to_string(air->wasForced())).c_str());
    const Coord flight = air->getLocation();
    until(*w.game, 10000, [&] { return air->getLocation() != flight; }, "Remembered sortie never made native flight progress");
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    strike(w);
    require(!w.bot->knownEnemyKnowledge().contacts.count(remembered.id) && air->target.getObjectID() == NONE_ID
        && air->getDestination() != remembered.location, "Expired mobile memory kept a sortie or a hidden target alive");
    SDL_Log("AIR_KNOWLEDGE_CASE: phase=remembered_launcher hidden_live_dead_equal=1 wing_escort_recon=1 flight=1 expired_released=1");
}

void rememberedBuilding() {
    World w(true, true);
    place(*w.own, Structure_WindTrap, Coord(8, 12));
    const int team = w.own->getTeamID();
    auto* rocket = place(*w.enemy, Structure_RocketTurret, Coord(29, 31));
    auto* target = place(*w.enemy, Structure_WindTrap, Coord(31, 31));
    auto* unknown = place(*w.enemy, Structure_WindTrap, Coord(17, 16));
    auto* air = ralliedAircraft(w);
    until(*w.game, 2000, [&] { return observes(*rocket, team) && observes(*target, team); }, "Building positive controls were not seen");
    strike(w);
    const Uint32 rocketID = rocket->getObjectID(), targetID = target->getObjectID();
    const Coord aim = w.bot->findBestDeathHandTarget(w.enemy->getHouseID());
    require(aim.isValid() && aim != unknown->getLocation() && air->target.getObjectID() == NONE_ID,
            "Air/Death Hand planner used unknown buildings or ignored observed fixed AA");
    move(*w.game, *w.scout, Coord(38, 4));
    // AA fire reveals the turret; take the control flight around the outside of its reach.
    for (const Coord at : {Coord(3, 3), Coord(60, 3), Coord(60, 60)})
        MissionKnowledgeProbe::completedBotMove(*w.game, *w.bot, *air, at);
    until(*w.game, 30000, [&] { return !observes(*rocket, team) && !observes(*target, team); }, "Buildings did not naturally enter fog");
    rocket->destroy(); rocket = nullptr;
    target->destroy(); target = nullptr;
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    air = ralliedAircraft(w);
    strike(w);
    require(air->target.getObjectID() == NONE_ID && contact(w.bot->knownEnemyKnowledge(), rocketID).structure
        && w.bot->findBestDeathHandTarget(w.enemy->getHouseID()) == aim,
        "Hidden building death or mobile TTL erased fixed AA/Death Hand memory");
    move(*w.game, *w.scout, Coord(31, 31));
    until(*w.game, 5000, [&] { const auto& known = w.bot->knownEnemyKnowledge().contacts;
        return !known.count(rocketID) && !known.count(targetID); },
        "Observed empty footprints did not disprove both remembered AA and the economic decoy");
    auto* positive = spawn(*w.enemy, Unit_Tank, Coord(31, 30));
    until(*w.game, 2000, [&] { return observes(*positive, team); }, "Disproved-AA release control has no naturally observed prey");
    ralliedAircraft(w, Coord(24, 20), air);
    require(air->isActive() && currentGameMap->tileExists(air->getLocation()), "Disproved-AA release control has no live on-map aircraft");
    strike(w);
    require(air->target.getObjectID() != NONE_ID && observes(*air->getTarget(), team),
            "Disproved fixed AA kept the observed positive prey permanently grounded");
    SDL_Log("AIR_KNOWLEDGE_CASE: phase=remembered_building fixed_cover_retained=1 missile_memory=1 empty_footprint_released=1");
}

void antiAirAndLegacy() {
    {
        World w(true, true);
        auto* base = place(*w.own, Structure_ConstructionYard, Coord(27, 27));
        auto* defender = spawn(*w.own, Unit_Launcher, Coord(26, 30));
        w.bot->doSetAttackMode(defender, STOP);
        MissionKnowledgeProbe::completedBotMove(*w.game, *w.bot, *defender, Coord(26, 29));
        auto* air = spawn(*w.enemy, Unit_Ornithopter, Coord(30, 32));
        air->doSetAttackMode(STOP);
        const Uint32 id = air->getObjectID();
        until(*w.game, 2000, [&] { return observes(*air, w.own->getTeamID()); }, "AA aircraft was not seen");
        require(!air->getTarget() && defender->primaryWeaponTimer == 0,
                "Proximity-only AA control had private intent or fired before dispatch");
        w.bot->defendStructuresFromAircraft();
        require(w.bot->defenceAssignments[defender->getObjectID()] == id && defender->target.getObjectID() == id,
                "Observed aircraft proximity did not dispatch real building AA defence");
        until(*w.game, 5000, [&] { return defender->primaryWeaponTimer > 0; }, "Dispatched AA defender never fired a native rocket");
        require(base->getHealth() > 0, "AA control lost its protected building");
        SDL_Log("AIR_KNOWLEDGE_CASE: phase=anti_air proximity_dispatch=1 native_fire=1");
    }
    for (const bool fog : {false, true}) {
        World w(fog, !fog);
        auto* base = place(*w.own, Structure_ConstructionYard, Coord(27, 27));
        auto* air = spawn(*w.own, Unit_Ornithopter, Coord(8, 14));
        w.bot->difficulty = QuantBot::Difficulty::Easy;
        w.tracked->doAttackObject(base, true);
        strike(w);
        require(air->target.getObjectID() == w.tracked->getObjectID() && w.game->getQuantBotKnowledge().empty(),
                "Flag-OFF/fog-OFF legacy decision changed or did contact work");
        SDL_Log("AIR_KNOWLEDGE_CASE: phase=legacy_scope fog=%d legacy_intent=1 no_contact_work=1", int(fog));
    }
}

void run() {
    visibleSortie(); intentAndConfirmedHit(); rememberedLauncher(); rememberedBuilding(); antiAirAndLegacy();
    SDL_Log("AIR_KNOWLEDGE_PASS: cases=7");
}
} // namespace AirKnowledgeProbe
