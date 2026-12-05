// Native damage, mission admission and defence upkeep; no synthetic vision or authority.
namespace DamageKnowledgeProbe {
using FogHonestProbe::World;
using FogHonestProbe::spawn;
using FogHonestProbe::require;
using TeamKnowledgeProbe::advance;
using TeamKnowledgeProbe::move;
using TeamKnowledgeProbe::place;
using MissionKnowledgeProbe::observes;
using MissionKnowledgeProbe::until;
using MissionKnowledgeProbe::orderBytes;

void unknownDamage(bool worker) {
    World w(true, true);
    auto options = w.game->getGameInitSettings().getGameOptions();
    options.immortalHumanPlayer = false; w.game->gameInitSettings.setGameOptions(options);
    auto* base = place(*w.own, Structure_WindTrap, Coord(9, 18));
    auto* victim = worker ? static_cast<ObjectBase*>(spawn(*w.own, Unit_Harvester, Coord(10, 20))) : base;
    auto* source = spawn(*w.enemy, Unit_Tank, Coord(50, 50));
    auto* human = spawn(*w.own, Unit_Quad, Coord(8, 15));
    auto* unknown = spawn(*w.own, Unit_Quad, Coord(7, 15));
    auto& player = MissionKnowledgeProbe::humanFor(*w.own);
    MissionKnowledgeProbe::moveCommand(player, *human, Coord(20, 15));
    MissionKnowledgeProbe::queueMove(player, *human, Coord(24, 15));
    unknown->doMove2Pos(20, 18, true);
    w.bot->doSetAttackMode(w.defender, STOP);
    auto* reserve = spawn(*w.own, Unit_Quad, Coord(4, 12));
    w.bot->doSetAttackMode(reserve, STOP);
    if (worker) w.bot->doSetAttackMode(static_cast<UnitBase*>(victim), STOP);
    const auto humanOrder = orderBytes(*human), unknownOrder = orderBytes(*unknown);
    const auto health = victim->getHealth();
    require(!observes(*source, w.own->getTeamID()), "Unknown damage source was already visible");
    w.bot->setRole(AIRole::Both);
    victim->handleDamage(50, source->getObjectID(), w.enemy);
    w.bot->setRole(AIRole::Off);
    const auto assignment = w.bot->defenceAssignments.find(w.defender->getObjectID());
    require(victim->getHealth() < health && assignment != w.bot->defenceAssignments.end()
        && assignment->second == victim->getObjectID() && w.defender->target.getObjectID() == NONE_ID
        && !w.bot->defenceAssignments.count(reserve->getObjectID()),
        "A real unidentified owned-asset hit did not dispatch local, lock-free defence");
    require(orderBytes(*human) == humanOrder && orderBytes(*unknown) == unknownOrder,
        "Damage commandeered human/queued-human or Unknown-origin orders");
    MissionKnowledgeProbe::unclaimed(*w.game, *human); MissionKnowledgeProbe::unclaimed(*w.game, *unknown);
    require(!w.bot->knownEnemyKnowledge().contacts.count(source->getObjectID())
        && w.defender->getDestination() != source->getLocation(), "Damage disclosed the hidden source");
    if (!worker) require(base->isRepairing(), "Unknown-source building damage did not start its own repair");
    const auto damaged = base->getHealth();
    const Coord start = w.defender->getLocation();
    until(*w.game, 10000, [&] { return w.defender->getLocation() != start; }, "Unknown-source defender never made native progress");
    if (!worker) until(*w.game, 10000, [&] { return base->getHealth() > damaged; }, "Owned building repair never restored native HP");
    advance(*w.game, QuantBot::kLocalDamageResponseMs + 1000);
    require(!w.bot->activeDefenceAssignment(w.defender), "Unknown-source defence exceeded its legitimate time bound");
    const auto humanNow = orderBytes(*human), unknownNow = orderBytes(*unknown);
    w.bot->upkeepKnownDefence();
    require(!w.bot->defenceAssignments.count(w.defender->getObjectID()) && !w.defender->wasForced()
        && orderBytes(*human) == humanNow && orderBytes(*unknown) == unknownNow,
        "Expired local defence kept a forced mission or changed another actor's orders");
    SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=unknown_damage worker=%d native_response=1 bounded_release=1 human_unknown_preserved=1", int(worker));
}

void rememberedDefence(bool muster) {
    World w(true, true);
    auto* base = place(*w.own, Structure_ConstructionYard, Coord(24, 28));
    auto* actor = spawn(*w.own, Unit_Launcher, muster ? Coord(4, 28) : Coord(20, 29));
    auto* source = w.tracked;
    source->doSetAttackMode(STOP);
    w.bot->doSetAttackMode(actor, STOP);
    if (muster) w.bot->forceVariantOverride = QuantBot::kForcePool | QuantBot::kForceMuster;
    else w.bot->difficulty = QuantBot::Difficulty::Easy; // Contact-anchored rather than whole-army defence.
    const int team = w.own->getTeamID();
    until(*w.game, 2000, [&] { return observes(*source, team); }, "Defence positive contact was never observed");
    const auto remembered = TeamKnowledgeProbe::contact(w.bot->knownEnemyKnowledge(), source->getObjectID());
    move(*w.game, *w.scout, Coord(38, 4));
    until(*w.game, 30000, [&] { return !observes(*source, team); }, "Defence contact did not naturally enter fog");
    w.bot->setRole(AIRole::Fighter); w.bot->scrambleKnownContact(remembered.id, false, base); w.bot->setRole(AIRole::Off);
    require(actor->target.getObjectID() == NONE_ID
        && (muster ? w.bot->musterOf(actor->getObjectID()) != nullptr : w.bot->activeDefenceAssignment(actor)),
        "Remembered threat did not dispatch its actual muster/defence without a hidden lock");
    const Coord start = actor->getLocation();
    until(*w.game, 10000, [&] { return actor->getLocation() != start; }, "Known-threat defence never made native progress");
    if (muster) {
        until(*w.game, ForceConcentrationPolicy::kMusterMaxMs + 1000, [&] {
            w.bot->updateMusters(); return !w.bot->musterOf(actor->getObjectID());
        }, "Native defender muster failed to release at its quorum/deadline");
        require(w.bot->defenceAssignments.at(actor->getObjectID()) == base->getObjectID()
            && w.bot->activeDefenceAssignment(actor), "Released muster lost its legitimate local base guard");
        SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=remembered_muster native_progress=1 released_local_guard=1");
        return;
    }
    w.bot->upkeepKnownDefence();
    const auto beforeHP = orderBytes(*actor);
    source->setHealth(source->getMaxHealth() / 2); // Hidden scenario damage, not a ledger edit.
    w.bot->upkeepKnownDefence();
    require(!observes(*source, team) && w.bot->activeDefenceAssignment(actor) && orderBytes(*actor) == beforeHP,
        "Hidden HP changed defence admission/upkeep");
    move(*w.game, *source, Coord(38, 38));
    w.bot->upkeepKnownDefence();
    TeamKnowledgeProbe::frozen(w.bot->knownEnemyKnowledge(), remembered);
    require(!observes(*source, team) && actor->target.getObjectID() == NONE_ID
        && actor->getDestination() != source->getLocation() && w.bot->activeDefenceAssignment(actor),
        "Defence chased hidden movement or lost its remembered admission");
    const auto live = orderBytes(*actor);
    source->destroy(); source = nullptr; w.tracked = nullptr;
    w.bot->upkeepKnownDefence();
    require(w.bot->activeDefenceAssignment(actor) && orderBytes(*actor) == live,
        "Hidden death changed defence admission/upkeep through an object lookup");
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    w.bot->upkeepKnownDefence();
    require(!w.bot->defenceAssignments.count(actor->getObjectID()), "Expired remembered defence did not release");
    SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=remembered_defence native_progress=1 hp_move_death_frozen=1 expired=1");
}

void corePosts() {
    FogHonestProbe::Fixture w;
    require(ModManager::instance().setActiveMod("vanilla"), "Core defence fixture needs vanilla");
    auto options = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    options.fogOfWar = true; options.startWithExploredMap = false; options.researchLab = false;
    auto map = TechProductionProbe::mapText(HOUSE_HARKONNEN);
    map.insert(map.find("[STRUCTURES]"), "[Ordos]\nCredits=100000\nBrain=Team3\n[Fremen]\nCredits=100000\nBrain=Team4\n");
    map += "ID002=Ordos,Const Yard,256,3464\nID003=Fremen,Const Yard,256,568\n";
    map[map.find("020=") + 4 + 10] = '~'; // Authored spice for the bot's own initial spice count.
    GameInitSettings init("damage-core-knowledge.ini", map, true, options); init.randomSeed = 42;
    for (const auto [house, team] : {std::pair{HOUSE_HARKONNEN, 1}, std::pair{HOUSE_ATREIDES, 2},
                                   std::pair{HOUSE_ORDOS, 3}, std::pair{HOUSE_FREMEN, 4}}) {
        GameInitSettings::HouseInfo seat(house, team);
        seat.addPlayerInfo({"Core fixture", house == HOUSE_HARKONNEN ? "qBotBrutal" : HUMANPLAYERCLASS}); init.addHouseInfo(seat);
    }
    w.start(init);
    auto* own = w.game->getHouse(HOUSE_HARKONNEN);
    auto* bot = TeamKnowledgeProbe::botFor(*own);
    TeamKnowledgeProbe::configure(*bot, true);
    auto config = std::make_shared<QuantBotConfig>(bot->botConfig()); config->force.vanillaCoreDefence = true; bot->configOverride = config;
    bot->setRole(AIRole::Both);
    until(*w.game, 2000, [&] { return bot->vanillaFfaTuningGame(); }, "Real FFA/spice production path did not admit core defence");
    bot->setRole(AIRole::Off);
    place(*own, Structure_Refinery, Coord(12, 10));
    for (int x : {9, 10, 11}) bot->doSetAttackMode(spawn(*own, Unit_Quad, Coord(x, 14)), STOP);
    auto* scout = spawn(*own, Unit_MCV, Coord(28, 10));
    auto* source = spawn(*w.game->getHouse(HOUSE_ATREIDES), Unit_Tank, Coord(30, 10));
    until(*w.game, 2000, [&] { return observes(*source, own->getTeamID()); }, "Core threat was never seen");
    bot->setRole(AIRole::Fighter);
    const auto seen = bot->surveyVanillaCoreDefence();
    require(seen.active && !seen.cores.empty() && seen.cores.front().groundThreat > 0, "Observed army never threatened a real core");
    bot->holdVanillaCoreDefence(seen);
    bot->setRole(AIRole::Off);
    require(!bot->defenceAssignments.empty(), "Real core policy never posted a native guard");
    const auto posts = bot->defenceAssignments;
    move(*w.game, *scout, Coord(50, 4));
    until(*w.game, 30000, [&] { return !observes(*source, own->getTeamID()); }, "Core threat did not naturally enter fog");
    source->setHealth(source->getMaxHealth() / 2); source->destroy();
    bot->setRole(AIRole::Fighter);
    const auto hidden = bot->surveyVanillaCoreDefence();
    bot->holdVanillaCoreDefence(hidden);
    bot->setRole(AIRole::Off);
    require(hidden.cores.size() == seen.cores.size() && hidden.cores.front().groundThreat == seen.cores.front().groundThreat
        && hidden.cores.front().approach == seen.cores.front().approach && bot->defenceAssignments == posts,
        "Hidden army HP/death changed core survey or its own saved posts");
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
    bot->setRole(AIRole::Fighter);
    bot->holdVanillaCoreDefence(bot->surveyVanillaCoreDefence());
    bot->setRole(AIRole::Off);
    require(bot->defenceAssignments.empty(), "Expired army memory kept permanent core posts");
    SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=core_posts real_ffa_spice_scope=1 posted=1 hidden_hp_death_frozen=1 expired=1");
}

auto privateIntentChoice(bool attacking) {
    World w(true, true);
    w.bot->doSetAttackMode(w.defender, STOP);
    until(*w.game, 2000, [&] { return observes(*w.tracked, w.own->getTeamID()); }, "Private-intent control was not observed");
    const ObjectBase* base = nullptr;
    for (const auto* structure : structureList) if (structure->getOwner() == w.own) { base = structure; break; }
    require(base, "Private-intent fixture lost its owned base");
    w.bot->knownEnemyKnowledge();
    if (attacking) w.tracked->doAttackObject(base, true); else w.tracked->doSetAttackMode(STOP);
    w.bot->setRole(AIRole::Fighter); w.bot->checkAllUnits(); w.bot->setRole(AIRole::Off);
    return std::pair{orderBytes(*w.defender), w.bot->defenceAssignments};
}

void automaticDefenceLift() {
    World w(true, true);
    for (const auto [item, at] : {std::pair{Structure_WindTrap, Coord(8, 16)}, std::pair{Structure_WindTrap, Coord(12, 16)},
        std::pair{Structure_Refinery, Coord(8, 20)}, std::pair{Structure_Radar, Coord(14, 8)}}) place(*w.own, item, at);
    const auto create = [&](Coord at) {
        auto* carrier = dynamic_cast<Carryall*>(w.own->createUnit(Unit_Carryall));
        require(carrier, "Native automatic-service carrier creation failed"); carrier->deploy(at); return carrier;
    };
    auto* human = create(Coord(5, 26)); auto* unknown = create(Coord(6, 26));
    auto* factory = dynamic_cast<BuilderBase*>(place(*w.own, Structure_HighTechFactory, Coord(8, 26)));
    w.bot->setRole(AIRole::Both); w.bot->doProduceItem(factory, Unit_Carryall); w.bot->setRole(AIRole::Off);
    Carryall* produced = nullptr;
    until(*w.game, 180000, [&] {
        for (const auto* unit : unitList) if (unit->getOwner() == w.own && unit->getItemID() == Unit_Carryall
            && unit != human && unit != unknown) {
            auto* candidate = dynamic_cast<Carryall*>(w.game->getObjectManager().getObject(unit->getObjectID()));
            if (candidate->isOwnedCarrier() && !candidate->isDropOfferer()) produced = candidate;
        }
        return produced != nullptr;
    }, "Normal native factory production never delivered an automatic-service carryall");
    auto config = std::make_shared<QuantBotConfig>(w.bot->botConfig()); config->force.airliftHarvesterDefence = true; w.bot->configOverride = config;
    auto& player = MissionKnowledgeProbe::humanFor(*w.own);
    const auto remembered = TeamKnowledgeProbe::contact(w.bot->knownEnemyKnowledge(), w.tracked->getObjectID());
    move(*w.game, *w.scout, Coord(38, 4));
    until(*w.game, 30000, [&] { return !observes(*w.tracked, w.own->getTeamID()); }, "Defence lift source never entered fog");
    MissionKnowledgeProbe::moveCommand(player, *human, Coord(45, 5)); MissionKnowledgeProbe::queueMove(player, *human, Coord(48, 5));
    unknown->doMove2Pos(5, 45, true); w.bot->doSetAttackMode(w.defender, STOP);
    const auto humanOrder = orderBytes(*human), unknownOrder = orderBytes(*unknown);
    require(w.bot->airliftDefender(w.defender, remembered.id, true)
        && static_cast<GroundUnit*>(w.defender)->getCarrier() == produced,
        "A real defence booking failed to use the produced idle carrier or stole an active carrier");
    require(MissionKnowledgeProbe::claimed(*w.game, *produced, *w.bot).target == w.defender->getObjectID()
        && orderBytes(*human) == humanOrder && orderBytes(*unknown) == unknownOrder,
        "Successful booking lost its actual issuer or changed human/Unknown carrier orders");
    MissionKnowledgeProbe::unclaimed(*w.game, *human); MissionKnowledgeProbe::unclaimed(*w.game, *unknown);
    const Coord start = w.defender->getLocation(); w.tracked->destroy(); w.tracked = nullptr;
    until(*w.game, 120000, [&] { w.bot->trackAirliftJobs(); return w.bot->airliftStats.landed > 0; }, "Defence airlift never made a real native landing");
    require(w.defender->getLocation() != start && w.defender->target.getObjectID() == NONE_ID
        && w.bot->defenceAssignments.at(w.defender->getObjectID()) == remembered.id,
        "Hidden source death changed the landed defence handoff or installed a hidden lock");
    advance(*w.game, ForceConcentrationPolicy::kSightingMemoryMs + 1000); w.bot->upkeepKnownDefence();
    require(!w.bot->defenceAssignments.count(w.defender->getObjectID()), "Expired landed defence never released");
    SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=automatic_defence_lift normal_production=1 actual_booking_origin=1 human_unknown_preserved=1 native_landed=1 hidden_death_handoff=1 expired=1");
}

void run() {
    unknownDamage(false); unknownDamage(true); rememberedDefence(false); rememberedDefence(true); corePosts(); automaticDefenceLift();
    require(privateIntentChoice(true) == privateIntentChoice(false), "Enemy private intent alone changed actual defence/recheck orders");
    SDL_Log("DAMAGE_KNOWLEDGE_CASE: phase=private_intent actual_recheck_orders_equal=1");
    SDL_Log("DAMAGE_KNOWLEDGE_PASS: cases=7");
}
} // namespace DamageKnowledgeProbe
