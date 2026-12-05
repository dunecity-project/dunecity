#include <players/BlobWavePolicy.h>
#include <players/ForceConcentrationPolicy.h>
namespace CombatKnowledgeProbe {
using namespace MissionKnowledgeProbe;
using TeamKnowledgeProbe::move;

GameInitSettings init(bool army = false, int roster = 0, bool immortal = true) {
    auto result = specializedInit("vanilla", HOUSE_HARKONNEN, false);
    auto map = result.getFiledata(); result.setImmortalHumanPlayer(immortal && !army);
    if (army) {
        map += "\n[UNITS]\n";
        for (int i = 0; i < 64; ++i) map += "ID" + std::to_string(100 + i) + "=Harkonnen,Tank,256,"
            + std::to_string((22 + i / 8 * 2) * 64 + 12 + i % 8) + ",64,Area Guard\n";
    }
    if (roster) {
        auto seats = result.getHouseInfoList();
        seats.back().playerInfoList.front().playerClass = roster == 1 ? "qBotEasy" : "qBotBrutal";
        result.clearHouseInfo(); for (const auto& seat : seats) result.addHouseInfo(seat);
    }
    if (roster == 2) {
        map.insert(map.find("[STRUCTURES]"), "[Ordos]\nCredits=100000\nBrain=Team3\n[Fremen]\nCredits=100000\nBrain=Team4\n");
        map += "ID002=Ordos,Const Yard,256,3464\nID003=Fremen,Const Yard,256,568\n";
        map[map.find("020=") + 4 + 10] = '~'; // Earned below by the native spice surveyor, not private terrain.
        for (const auto [house, team] : {std::pair{HOUSE_ORDOS, 3}, std::pair{HOUSE_FREMEN, 4}}) {
            GameInitSettings::HouseInfo seat(house, team); seat.addPlayerInfo({"Passive core opponent", HUMANPLAYERCLASS}); result.addHouseInfo(seat);
        }
    }
    result.setScenarioData(map); return result;
}

struct OtherOrders {
    Game& game;
    std::array<UnitBase*, 2> actors;
    std::array<std::string, 2> orders;
    OtherOrders(Game& game, House& own, UnitBase* human, UnitBase* unknown, Coord to) : game(game), actors{human, unknown} {
        auto& issuer = humanFor(own); moveCommand(issuer, *human, to); queueMove(issuer, *human, to + Coord(2, 0));
        { Authority::IssuerScope origin(game, Authority::UnknownIssuer); unknown->doMove2Pos(to.x, to.y + 2, true); }
        remember(); check();
    }
    void remember() { for (int i = 0; i < 2; ++i) orders[i] = orderBytes(*actors[i]); }
    void check(bool unchanged = true) {
        for (int i = 0; i < 2; ++i) { require(!unchanged || orderBytes(*actors[i]) == orders[i], "Combat replaced Human/queued-Human or Unknown orders"); unclaimed(game, *actors[i]); }
    }
};

void localDamage() {
    for (const bool worker : {false, true}) {
        NativeWorld w(init(), HOUSE_HARKONNEN); auto& game = *w.game; auto& bot = *w.bot;
        auto options = game.getGameInitSettings().getGameOptions(); options.immortalHumanPlayer = false; game.gameInitSettings.setGameOptions(options);
        auto* base = place(*w.own, Structure_WindTrap, Coord(9, 18));
        auto* victim = worker ? static_cast<ObjectBase*>(spawn(*w.own, Unit_Harvester, Coord(10, 20))) : base;
        auto* source = spawn(*w.enemy, Unit_Tank, Coord(50, 50));
        auto* actor = spawn(*w.own, Unit_Quad, Coord(8, 11)); auto* reserve = spawn(*w.own, Unit_Quad, Coord(4, 12));
        completedBotMove(game, bot, *actor, Coord(8, 12)); completedBotMove(game, bot, *reserve, Coord(3, 12));
        OtherOrders others(game, *w.own, spawn(*w.own, Unit_Quad, Coord(8, 15)), spawn(*w.own, Unit_Quad, Coord(7, 15)), Coord(20, 15));
        const auto health = victim->getHealth(); require(!observes(*source, w.own->getTeamID()), "Unknown hit source was visible");
        bot.setRole(AIRole::Both); victim->handleDamage(50, source->getObjectID(), w.enemy); bot.setRole(AIRole::Off);
        require(victim->getHealth() < health && bot.defenceAssignments.count(actor->getObjectID())
            && bot.defenceAssignments.at(actor->getObjectID()) == victim->getObjectID() && actor->target.getObjectID() == NONE_ID
            && !bot.defenceAssignments.count(reserve->getObjectID()), "Unidentified owned-asset damage lost its single local lock-free responder");
        others.check();
        require(!bot.knownEnemyKnowledge().contacts.count(source->getObjectID()) && actor->getDestination() != source->getLocation(), "Damage disclosed its hidden source");
        if (!worker) require(base->isRepairing(), "Unknown building hit did not begin repair");
        const auto damaged = base->getHealth(); const Coord start = actor->getLocation();
        until(game, 10000, [&] { return actor->getLocation() != start; }, "Local defender made no native progress");
        if (!worker) until(game, 10000, [&] { return base->getHealth() > damaged; }, "Native building repair restored no HP");
        advance(game, QuantBot::kLocalDamageResponseMs + 1000);
        require(!bot.activeDefenceAssignment(actor), "Local damage response exceeded its time bound");
        others.remember(); bot.upkeepKnownDefence(); others.check();
        require(!bot.defenceAssignments.count(actor->getObjectID()) && !actor->wasForced(), "Expired local defence kept a forced mission");
        SDL_Log("COMBAT_KNOWLEDGE_CASE: phase=owned_hit worker=%d native_response_repair=1 bounded_release=1 human_unknown_preserved=1", int(worker));
    }
}

void knownDefence() {
    std::optional<std::pair<std::string, std::map<Uint32, Uint32>>> intent;
    constexpr const char* roots[] = {"intent_attack", "intent_hold", "contact_defence", "native_muster", "paid_defence_lift", "core_posts"};
    // Two private-intent rechecks, then contact defence, native sized muster, paid lift and FFA core posts.
    for (int arm = 0; arm < 6; ++arm) {
        const bool muster = arm == 3, lift = arm == 4, core = arm == 5;
        NativeWorld w(init(false, core ? 2 : arm < 3 ? 1 : 0), HOUSE_HARKONNEN); auto& game = *w.game; auto& bot = *w.bot;
        auto config = std::make_shared<QuantBotConfig>(bot.botConfig());
        config->force.sizedDefence = muster; config->force.airliftHarvesterDefence = lift; config->force.vanillaCoreDefence = core; bot.configOverride = config;
        if (core) { spawn(*w.own, Unit_MCV, Coord(10, 19)); bot.setRole(AIRole::Both); until(game, 2000, [&] { return bot.vanillaFfaTuningGame(); }, "Native FFA/spice scope did not activate"); bot.setRole(AIRole::Off); }
        auto* base = place(*w.own, core ? Structure_Refinery : Structure_ConstructionYard, core ? Coord(12, 10) : Coord(24, 28));
        auto* actor = spawn(*w.own, core || lift ? Unit_Quad : Unit_Launcher, core ? Coord(9, 14) : lift ? Coord(8, 11) : muster ? Coord(4, 28) : Coord(20, 29));
        completedBotMove(game, bot, *actor, actor->getLocation() + Coord(0, 1));
        if (core || muster) for (int i = 0; i < (core ? 2 : 1); ++i) {
            auto* support = spawn(*w.own, core ? Unit_Quad : Unit_Launcher, core ? Coord(10 + i, 14) : Coord(4, 26));
            completedBotMove(game, bot, *support, support->getLocation() + Coord(0, 1));
        }
        Carryall* produced = nullptr; UnitBase *human = nullptr, *unknown = nullptr;
        if (lift) {
            for (const auto [item, at] : {std::pair{Structure_WindTrap, Coord(8, 16)}, std::pair{Structure_WindTrap, Coord(12, 16)}, std::pair{Structure_Refinery, Coord(8, 20)}, std::pair{Structure_Radar, Coord(14, 8)}}) place(*w.own, item, at);
            auto* factory = static_cast<BuilderBase*>(place(*w.own, Structure_HighTechFactory, Coord(8, 26))); const auto credits = w.own->getCredits();
            bot.setRole(AIRole::Both); bot.doProduceItem(factory, Unit_Carryall); bot.setRole(AIRole::Off);
            until(game, 180000, [&] {
                for (const auto* unit : unitList) if (unit->getOwner() == w.own && unit->getItemID() == Unit_Carryall && unit != human && unit != unknown) {
                    auto* candidate = static_cast<Carryall*>(game.getObjectManager().getObject(unit->getObjectID()));
                    if (candidate->isOwnedCarrier() && !candidate->isDropOfferer()) produced = candidate;
                }
                return produced != nullptr;
            }, "Paid native production delivered no automatic-service carryall");
            completedBotMove(game, bot, *produced, Coord(20, 20));
            require(w.own->getCredits() < credits && bot.gameMode == QuantBot::GameMode::Custom && config->force.airliftHarvesterDefence, "Defence lift was not a paid active Custom feature");
        }
        auto* scout = spawn(*w.own, Unit_MCV, core ? Coord(28, 10) : Coord(30, 30));
        auto* source = spawn(*w.enemy, Unit_Tank, core ? Coord(30, 10) : Coord(30, 31)); source->doSetAttackMode(STOP);
        until(game, 2000, [&] { return observes(*source, w.own->getTeamID()); }, "Defence contact was never naturally observed");
        const Contact saved = contact(bot.knownEnemyKnowledge(), source->getObjectID());
        if (arm < 2) {
            if (!arm) source->doAttackObject(base, true); else source->doSetAttackMode(STOP);
            bot.setRole(AIRole::Fighter); bot.checkAllUnits(); bot.setRole(AIRole::Off);
            const auto choice = std::pair{orderBytes(*actor), bot.defenceAssignments};
            if (!arm) intent = choice; else require(*intent == choice, "Private enemy intent changed actual native defence recheck orders");
            continue;
        }
        QuantBot::CoreDefenceSurvey seen; decltype(bot.defenceAssignments) posts;
        if (core) {
            bot.setRole(AIRole::Fighter); seen = bot.surveyVanillaCoreDefence(); bot.holdVanillaCoreDefence(seen); bot.setRole(AIRole::Off); posts = bot.defenceAssignments;
            require(seen.active && !seen.cores.empty() && seen.cores.front().groundThreat > 0 && !posts.empty(), "Seen army did not activate/post real core guards");
            actor = static_cast<UnitBase*>(game.getObjectManager().getObject(posts.begin()->first)); const Coord start = actor->getLocation();
            until(game, 10000, [&] { return actor->getLocation() != start; }, "Core guard made no native progress");
        }
        move(game, *scout, core ? Coord(50, 4) : Coord(38, 4));
        until(game, 30000, [&] { return !observes(*source, w.own->getTeamID()); }, "Defence contact did not naturally enter fog");
        if (!core) {
            bot.setRole(AIRole::Fighter);
            if (lift) {
                bot.setRole(AIRole::Off);
                const Coord regroup = produced->getLocation() == Coord(20, 20) ? Coord(21, 20) : Coord(20, 20);
                completedBotMove(game, bot, *produced, regroup);
                bot.setRole(AIRole::Fighter);
                human = spawn(*w.own, Unit_Carryall, Coord(5, 26)); unknown = spawn(*w.own, Unit_Carryall, Coord(6, 26));
                OtherOrders others(game, *w.own, human, unknown, Coord(45, 5));
                require(bot.airliftDefender(actor, saved.id, true)
                    && static_cast<GroundUnit*>(actor)->getCarrier() == produced
                    && claimed(game, *produced, bot).target == actor->getObjectID(),
                    "Defence booking stole an active carrier or lost its produced carrier/issuer"); others.check();
            }
            else bot.scrambleKnownContact(saved.id, false, base);
            bot.setRole(AIRole::Off);
            require(actor->target.getObjectID() == NONE_ID && (muster ? bot.musterOf(actor->getObjectID()) != nullptr : lift || bot.activeDefenceAssignment(actor)), "Remembered defence lost admission or acquired a hidden lock");
        }
        const Coord start = actor->getLocation();
        if (muster) {
            until(game, 10000, [&] { return actor->getLocation() != start; }, "Muster made no native progress");
            until(game, ForceConcentrationPolicy::kMusterMaxMs + 1000, [&] { bot.updateMusters(); return !bot.musterOf(actor->getObjectID()); }, "Native muster never released");
            require(bot.defenceAssignments.at(actor->getObjectID()) == base->getObjectID() && bot.activeDefenceAssignment(actor), "Released muster lost its legitimate local base guard");
        } else {
            if (!core && !lift) {
                until(game, 10000, [&] { return actor->getLocation() != start; }, "Remembered defence made no native progress");
                bot.upkeepKnownDefence(); const auto before = orderBytes(*actor); source->setHealth(source->getMaxHealth() / 2); bot.upkeepKnownDefence();
                require(!observes(*source, w.own->getTeamID()) && bot.activeDefenceAssignment(actor) && orderBytes(*actor) == before, "Hidden HP changed defence upkeep/admission");
                move(game, *source, Coord(38, 38)); bot.upkeepKnownDefence(); frozen(bot.knownEnemyKnowledge(), saved);
                require(!observes(*source, w.own->getTeamID()) && actor->target.getObjectID() == NONE_ID && actor->getDestination() != source->getLocation() && bot.activeDefenceAssignment(actor), "Defence chased a hidden move or lost remembered admission");
            }
            const auto beforeDeath = orderBytes(*actor); source->setHealth(source->getMaxHealth() / 2); source->destroy();
            if (core) {
                bot.setRole(AIRole::Fighter); const auto hidden = bot.surveyVanillaCoreDefence(); bot.holdVanillaCoreDefence(hidden); bot.setRole(AIRole::Off);
                require(hidden.cores.size() == seen.cores.size() && hidden.cores.front().groundThreat == seen.cores.front().groundThreat && hidden.cores.front().approach == seen.cores.front().approach && bot.defenceAssignments == posts, "Hidden HP/death changed core survey/posts");
            } else if (lift) {
                until(game, 120000, [&] { bot.trackAirliftJobs(); return bot.airliftStats.landed > 0; }, "Defence carryall never landed natively");
                require(actor->getLocation() != start && actor->target.getObjectID() == NONE_ID && bot.defenceAssignments.at(actor->getObjectID()) == saved.id, "Hidden death changed landed defence handoff/lock");
            } else { bot.upkeepKnownDefence(); require(bot.activeDefenceAssignment(actor) && orderBytes(*actor) == beforeDeath, "Hidden death changed defence upkeep through live lookup"); }
            advance(game, ForceConcentrationPolicy::kSightingMemoryMs + 1000);
            if (core) { bot.setRole(AIRole::Fighter); bot.holdVanillaCoreDefence(bot.surveyVanillaCoreDefence()); bot.setRole(AIRole::Off); }
            else bot.upkeepKnownDefence();
            require(core ? bot.defenceAssignments.empty() : !bot.defenceAssignments.count(actor->getObjectID()), "Expired knowledge retained permanent defence");
        }
        SDL_Log("COMBAT_KNOWLEDGE_CASE: phase=%s native_progress=1 hidden_lock_free=1", roots[arm]);
    }
    SDL_Log("COMBAT_KNOWLEDGE_CASE: phase=private_intent actual_recheck_orders_equal=1");
}

void objectives() {
    for (const bool seen : {false, true}) {
        NativeWorld w(init(true), HOUSE_HARKONNEN); auto& game = *w.game; auto& bot = *w.bot; const int team = w.own->getTeamID();
        auto config = std::make_shared<QuantBotConfig>(bot.botConfig()); config->waveFormation = QuantBotConfig::kWaveFormationBlob; config->recovery.enabled = true; bot.configOverride = config;
        std::vector<UnitBase*> fighters; fighters.reserve(64);
        for (const auto* unit : bot.getUnitList()) if (unit->getOwner() == w.own && unit->getItemID() == Unit_Tank) {
            auto* actor = const_cast<UnitBase*>(unit); completedBotMove(game, bot, *actor, actor->getLocation() + Coord(0, 1)); fighters.push_back(actor);
        }
        const int value = int(fighters.size()) * game.objectData.data[Unit_Tank][w.own->getHouseID()].price;
        require(fighters.size() == 64 && int(fighters.size()) >= bot.minWaveUnits() && value >= bot.minWaveValue() && value <= w.own->getCredits(), "Native authored army was unaffordable/below wave floors");
        require(game.gameType == GameType::CustomGame && !bot.campaignPolicyApplies() && currentGameMap->vehicleTerrainRegion(Coord(42, 16)) == currentGameMap->vehicleTerrainRegion(fighters.front()->getLocation()), "Wave fixture was not an eligible reachable Custom scene");
        auto* target = place(*w.enemy, Structure_WindTrap, Coord(42, 16));
        if (seen) { spawn(*w.own, Unit_MCV, Coord(40, 16)); until(game, 3000, [&] { return observes(*target, team); }, "Positive objective was never seen"); }
        else require(!observes(*target, team), "Unseen fixture revealed its objective");
        bot.updateEnemySightings(); const auto* objective = bot.knownOffensiveObjective(fighters.front());
        require(seen ? objective && objective->id == target->getObjectID() : objective == nullptr, "Offensive selector rejected seen/admitted unseen objective");
        OtherOrders others(game, *w.own, spawn(*w.own, Unit_Quad, Coord(10, 36)), spawn(*w.own, Unit_Quad, Coord(12, 36)), Coord(18, 36));
        const Uint32 enabledAt = game.getGameCycleCount(); bot.setRole(AIRole::Fighter);
        require(bot.autonomousCustomArmy() && bot.blobMarch(), "Scheduled Wave/Blob scope was inactive");
        until(game, std::max(1000, bot.botConfig().attackTimerMs) * 2 + ForceConcentrationPolicy::kBundleGateMaxMs + 15000, [&] { return bot.forceStats.wavesLaunched > 0; }, "Native AI never launched its eligible army");
        const auto& decision = *game.getQuantBotKnowledge().find(team); const auto sight = decision.contacts.find(target->getObjectID());
        const bool known = sight != decision.contacts.end() && sight->second.observed <= bot.customWave.launched;
        const auto required = ForceConcentrationPolicy::scaledReadiness(bot.houseAttackThreshold(), std::max(100, bot.waveReadinessPercent()));
        require((!seen || known) && bot.initialItemCount[Unit_Tank] == 64 && bot.initialMilitaryValue >= bot.minWaveValue()
            && bot.militaryValueLimit == bot.botConfig().getSettings(static_cast<int>(bot.difficulty)).militaryValueLimitCustomMediumMap
            && bot.lastSurveyCycle >= enabledAt && bot.lastSurveyCycle <= game.getGameCycleCount() && bot.armyPosture == ArmyPosturePolicy::Posture::Offensive
            && !bot.exhaustedArmyEconomy() && bot.lastSurvey.deployableGroundValue >= std::max<int64_t>(bot.minWaveValue(), required) && !bot.customWave.members.empty(), "Native initialization/posture/readiness/seen decision was ineligible");
        others.check(false);
        require(bot.blobParties.size() == 1 && (known ? bot.blobParties.front().objective == target->getObjectID() : bot.customWave.front == NONE_ID && bot.blobParties.front().objective == NONE_ID && bot.blobParties.front().goal.isValid()), "Actual Blob consumer lost its seen objective or unseen coordinate scouting party");
        if (!known) for (const auto* unit : fighters) require(unit->target.getObjectID() == NONE_ID, "Unseen wave acquired a hidden lock");
        if (seen) {
            require(bot.blobParties.front().phase == BlobWavePolicy::Phase::Gather, "Hit control was not a genuinely held Blob");
            OtherOrders takeovers(game, *w.own, fighters.back(), fighters[fighters.size() - 2], Coord(20, 38));
            const auto health = fighters.front()->getHealth(); fighters.front()->handleDamage(1, Uint32(NONE_ID), nullptr);
            require(fighters.front()->getHealth() < health && bot.blobParties.front().phase == BlobWavePolicy::Phase::Fight, "Unknown real hit failed to release Gather into Fight"); takeovers.check();
        }
        const Coord start = fighters.front()->getLocation();
        until(game, BlobWavePolicy::kGatherMaxMs + 20000, [&] { return UnitOrderPolicy::tileDistance(start, fighters.front()->getLocation()) >= 2; }, "Dispatched native wave made no physical progress"); bot.setRole(AIRole::Off);
        SDL_Log("COMBAT_KNOWLEDGE_CASE: phase=wave seen=%d known_at_launch=%d authored_units=64 native_movement=1 human_unknown_preserved=1 hit_release=%d", int(seen), int(known), int(seen));
    }
}

void routes() {
    for (const bool mobile : {false, true}) {
        NativeWorld w(init(false, 0, false), HOUSE_HARKONNEN); auto& game = *w.game; auto& bot = *w.bot; const int team = w.own->getTeamID();
        auto* scout = spawn(*w.own, Unit_MCV, Coord(40, 16)); auto* actor = spawn(*w.own, Unit_Quad, Coord(12, 24));
        completedBotMove(game, bot, *actor, Coord(12, 25));
        auto* target = mobile ? static_cast<ObjectBase*>(spawn(*w.enemy, Unit_Quad, Coord(42, 16))) : place(*w.enemy, Structure_WindTrap, Coord(42, 16));
        until(game, 3000, [&] { return observes(*target, team); }, "Route contact was never naturally observed");
        bot.updateEnemySightings(); const Contact saved = contact(bot.knownEnemyKnowledge(), target->getObjectID());
        move(game, *scout, Coord(8, 46)); until(game, 90000, [&] { return !observes(*target, team); }, "Route contact never naturally entered fog");
        bot.updateEnemySightings(); frozen(bot.knownEnemyKnowledge(), saved); const Uint32 observed = contact(bot.knownEnemyKnowledge(), saved.id).observed;
        target->destroy();
        if (mobile) while (game.getGameCycleCount() - observed <= Uint32(MILLI2CYCLES(300000))) game.updateGameState();
        else advance(game, 2100);
        bot.updateEnemySightings(); if (!mobile) frozen(bot.knownEnemyKnowledge(), saved);
        if (mobile) require(!bot.defenceContact(saved.id) && !bot.knownOffensiveObjective(actor), "Expired mobile remained an offensive/reaction candidate");
        const Coord start = actor->getLocation(); require(bot.scoutCampaignFront(actor), "Remembered/expired objective left the real scout consumer idle");
        require(actor->target.getObjectID() == NONE_ID && (mobile || claimed(game, *actor, bot).goal == saved.location), "Memory route used a hidden pointer instead of last-seen coordinates");
        until(game, mobile ? 20000 : 15000, [&] {
            const auto* mission = game.getQuantBotMissionAuthority().find(actor->getObjectID());
            return UnitOrderPolicy::tileDistance(start, actor->getLocation()) >= 2 && (!mobile || (mission && mission->exploring));
        }, "Memory/recon route made no native physical progress");
        if (!mobile) {
            move(game, *scout, saved.location + Coord(saved.size.x / 2, saved.size.y / 2)); // Naturally reveal the whole vacant footprint.
            until(game, 3000, [&] { return TeamKnowledgeProbe::footprintSeen(saved, team); }, "Disproof never revealed the full old footprint");
            bot.updateEnemySightings(); require(!bot.defenceContact(saved.id), "Native footprint disproof retained a vanished objective");
            until(game, 90000, [&] { const auto* mission = game.getQuantBotMissionAuthority().find(actor->getObjectID()); return mission && mission->exploring && mission->goal != saved.location; }, "Disproved memory leg did not recheck into coordinate exploration");
        }
        SDL_Log("COMBAT_KNOWLEDGE_CASE: phase=route mobile_expiry=%d native_fog_clock=1 native_movement=1 hidden_death_frozen_disproof=%d", int(mobile), int(!mobile));
    }
}

void run() {
    localDamage(); knownDefence(); objectives(); routes();
    SDL_Log("COMBAT_KNOWLEDGE_PASS: owned_hits defence_muster_core_paid_lift private_intent scheduled_waves remembered_disproof_expiry");
}
} // namespace CombatKnowledgeProbe
