// Native command acceptance/provenance assertions; included after mission-knowledge-probe.inc.
#include <CommandManager.h>
#include <CommandValidation.h>
#include <FormationOrders.h>
#include <Network/CommandList.h>
#include <units/Carryall.h>

namespace MissionCommandProbe {
using MissionKnowledgeProbe::require;
using Authority = QuantBotMissionAuthority;

std::string objectBytes(const ObjectBase& object) {
    OMemoryStream out; out.open(); object.save(out);
    return {out.getData(), out.getDataLength()};
}

std::string managerBytes(const CommandManager& manager) {
    OMemoryStream out; out.open(); manager.save(out);
    return {out.getData(), out.getDataLength()};
}

void execute(Game& game, const Command& command) {
    CommandManager pending;
    const Uint32 cycle = game.getGameCycleCount();
    pending.addCommand(command, cycle);
    pending.executeCommands(cycle);
}

void rejectedHiddenCommands() {
    MissionKnowledgeProbe::World world(true, true);
    auto& game = *world.game;
    auto& human = MissionKnowledgeProbe::humanFor(*world.own);
    auto* actor = MissionKnowledgeProbe::spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* hidden = MissionKnowledgeProbe::place(*world.enemy, Structure_WindTrap, Coord(18, 16));
    const Uint32 botID = world.bot->getPlayerID(), actorID = actor->getObjectID(), hiddenID = hidden->getObjectID();
    require(!MissionKnowledgeProbe::observes(*hidden, world.own->getTeamID())
        && MissionKnowledgeProbe::observes(*world.tracked, world.own->getTeamID()),
        "Command rejection controls need a naturally hidden and a naturally observed target");

    const auto reject = [&](const Command& proposal, const UnitBase& unit, const ObjectBase* carrier = nullptr) {
        const auto orders = MissionKnowledgeProbe::orderBytes(unit), native = objectBytes(unit);
        const auto authority = MissionKnowledgeProbe::authorityBytes(game);
        const auto leases = world.bot->manualUnitOrders;
        const auto carrierState = carrier ? objectBytes(*carrier) : std::string{};
        execute(game, proposal);
        require(MissionKnowledgeProbe::orderBytes(unit) == orders && objectBytes(unit) == native
            && MissionKnowledgeProbe::authorityBytes(game) == authority && world.bot->manualUnitOrders == leases
            && (!carrier || objectBytes(*carrier) == carrierState),
            "Rejected hidden-object Command changed the human order, queue, Hold, formation, lift or provenance");
    };
    const auto rejectObjectOrders = [&] {
        reject(Command(Uint8(botID), CMD_UNIT_ATTACKOBJECT, actorID, hiddenID), *actor);
        reject(Command(Uint8(botID), CMD_UNIT_MOVE2OBJECT, actorID, hiddenID), *actor);
        for (const auto type : {UnitOrderType::AttackObject, UnitOrderType::MoveToObject})
            reject(Command(Uint8(botID), CMD_UNIT_QUEUEORDER, actorID, Uint32(type), hiddenID, 0), *actor);
        MissionKnowledgeProbe::unclaimed(game, *actor);
    };

    execute(game, Command(human.getPlayerID(), CMD_UNIT_ATTACKOBJECT, actorID, hiddenID));
    MissionKnowledgeProbe::queueMove(human, *actor, Coord(14, 18));
    require(actor->target.getObjectID() == hiddenID && actor->getOrderQueue().size() == 2,
            "Actual human command did not establish the hidden-object lock and following order");
    rejectObjectOrders();

    execute(game, Command(human.getPlayerID(), CMD_UNIT_FORMATION_MOVE, actorID, 14, 18,
        FormationOrders::packParameter(FormationOrders::OrderKind::Move, 3, 19)));
    MissionKnowledgeProbe::queueMove(human, *actor, Coord(16, 18));
    require(actor->isInFormation() && actor->getOrderQueue().size() == 2,
            "Actual human command did not establish the formation and following order");
    rejectObjectOrders();

    execute(game, Command(human.getPlayerID(), CMD_UNIT_SETMODE, actorID, HOLD));
    require(actor->getAttackMode() == HOLD && actor->getOrderQueue().empty(), "Human Hold did not execute");
    rejectObjectOrders();

    auto* infantry = MissionKnowledgeProbe::spawn(*world.own, Unit_Soldier, Coord(10, 22));
    MissionKnowledgeProbe::moveCommand(human, *infantry, Coord(14, 22));
    MissionKnowledgeProbe::queueMove(human, *infantry, Coord(16, 22));
    reject(Command(Uint8(botID), CMD_INFANTRY_CAPTURE, infantry->getObjectID(), hiddenID), *infantry);
    reject(Command(Uint8(botID), CMD_UNIT_QUEUEORDER, infantry->getObjectID(),
        Uint32(UnitOrderType::Capture), hiddenID, 0), *infantry);

    auto* carrier = dynamic_cast<Carryall*>(MissionKnowledgeProbe::spawn(*world.own, Unit_Carryall, Coord(5, 20)));
    auto* passenger = dynamic_cast<GroundUnit*>(MissionKnowledgeProbe::spawn(*world.own, Unit_Quad, Coord(10, 24)));
    require(carrier && passenger, "Command transport fixture needs a real aircraft and ground passenger");
    carrier->setOwned(true); carrier->setDropOfferer(false);
    execute(game, Command(human.getPlayerID(), CMD_UNIT_REQUESTCARRYALLDROP, passenger->getObjectID(), 14, 24));
    require(passenger->isAwaitingPickup() && passenger->getCarrier() == carrier && carrier->getTarget() == passenger,
            "Human carryall-drop command did not establish both sides of the real booking");
    reject(Command(Uint8(botID), CMD_UNIT_MOVE2OBJECT, passenger->getObjectID(), hiddenID), *passenger, carrier);
    reject(Command(Uint8(botID), CMD_UNIT_ATTACKOBJECT, passenger->getObjectID(), hiddenID), *passenger, carrier);
    // Establish real bot-owned transport before exercising an unscoped native continuation.
    // Player::doMove2Object deliberately chooses recon for hidden proposals, so calling that
    // helper here would test its chooser rather than the GroundUnit override's rejection.
    world.bot->doMove2Pos(passenger, 14, 24, true);
    require(world.bot->doRequestCarryallDrop(passenger) && passenger->getCarrier() == carrier,
        "Accepted bot movement/request did not establish the native transport continuation");
    MissionKnowledgeProbe::claimed(game, *passenger, *world.bot);
    const auto passengerBefore = objectBytes(*passenger), carrierBefore = objectBytes(*carrier);
    const auto authorityBefore = MissionKnowledgeProbe::authorityBytes(game);
    passenger->doMove2Object(hidden); // Continuation of the genuinely accepted bot mission.
    require(objectBytes(*passenger) == passengerBefore && objectBytes(*carrier) == carrierBefore
        && MissionKnowledgeProbe::authorityBytes(game) == authorityBefore,
        "Native GroundUnit override cancelled a real lift before rejecting its hidden target");

    execute(game, Command(Uint8(botID), CMD_UNIT_ATTACKOBJECT, actorID, world.tracked->getObjectID()));
    require(actor->target.getObjectID() == world.tracked->getObjectID() && actor->getAttackMode() != HOLD
        && !actor->getOrderQueue().empty() && actor->getOrderQueue().front().type == UnitOrderType::AttackObject,
        "Visible bot attack failed to replace Hold and establish its actual target/order");
    MissionKnowledgeProbe::claimed(game, *actor, *world.bot);
    execute(game, Command(Uint8(botID), CMD_UNIT_MOVE2OBJECT, actorID, world.tracked->getObjectID()));
    require(actor->target.getObjectID() == world.tracked->getObjectID()
        && !actor->getOrderQueue().empty() && actor->getOrderQueue().front().type == UnitOrderType::MoveToObject,
        "Visible bot follow command failed to establish its native target/order");
    MissionKnowledgeProbe::claimed(game, *actor, *world.bot);
    world.bot->doMove2Object(passenger, world.tracked);
    require(!passenger->isAwaitingPickup() && !passenger->hasBookedCarrier() && carrier->getTarget() != passenger
        && passenger->target.getObjectID() == world.tracked->getObjectID(),
        "Visible native bot move failed to replace the actual transport booking");
    MissionKnowledgeProbe::claimed(game, *passenger, *world.bot);
    SDL_Log("MISSION_COMMAND_CASE: phase=hidden_rejection_precedes_side_effects human_lock=1 human_queue=1 hold=1 formation=1 transport_both_sides=1 visible_commands=1");
}

void savedPendingInput(bool botInput) {
    std::string bytes;
    Uint32 actorID = NONE_ID, targetID = NONE_ID, hiddenID = NONE_ID, cycle = 0;
    Uint8 issuerID = 0;
    {
        MissionKnowledgeProbe::NativeWorld world(
            MissionKnowledgeProbe::specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
        auto& game = *world.game;
        if (!botInput) {
            // Use the supported roster transition, not a forged PID or synthetic authority.
            auto participants = game.getGameInitSettings().getHouseInfoList();
            auto own = std::find_if(participants.begin(), participants.end(), [](const auto& h) { return h.houseID == HOUSE_HARKONNEN; });
            require(own != participants.end() && own->playerInfoList.size() == 2, "Pending human fixture lost its partner seat");
            own->playerInfoList.back() = {"Pending human partner", HUMANPLAYERCLASS};
            world.own->configureCoopPlayers({{own->playerInfoList.front().playerName, HUMANPLAYERCLASS},
                {"Pending human partner", HUMANPLAYERCLASS}});
            game.updateCoopParticipants(TechProductionProbe::mapText(HOUSE_HARKONNEN), participants);
            world.bot = nullptr; // The supported transition destroyed the old bot instance.
        }
        const auto& partner = *world.own->getPlayerList().back();
        require(botInput ? dynamic_cast<const QuantBot*>(&partner) != nullptr : dynamic_cast<const HumanPlayer*>(&partner) != nullptr,
                "Pending input was not actually issued by the required native controller type");
        issuerID = partner.getPlayerID();
        auto* actor = MissionKnowledgeProbe::spawn(*world.own, Unit_Quad, Coord(10, 18));
        auto* hidden = MissionKnowledgeProbe::place(*world.enemy, Structure_WindTrap, Coord(18, 16));
        auto* visible = MissionKnowledgeProbe::spawn(*world.enemy, Unit_Tank, Coord(12, 18));
        require(!MissionKnowledgeProbe::observes(*hidden, world.own->getTeamID())
            && MissionKnowledgeProbe::observes(*visible, world.own->getTeamID()), "Saved pending input lost its lawful visibility controls");
        actorID = actor->getObjectID(); hiddenID = hidden->getObjectID();
        targetID = botInput ? visible->getObjectID() : hiddenID;
        cycle = game.getGameCycleCount() + 4;
        game.getCommandManager().addCommand(Command(issuerID, CMD_UNIT_ATTACKOBJECT, actorID, targetID), cycle);
        game.getCommandManager().addCommand(Command(issuerID, CMD_UNIT_QUEUEORDER, actorID,
            Uint32(UnitOrderType::Move), 14, 20), cycle + 1);
        require(actor->getAttackMode() == HOLD && actor->target.getObjectID() == NONE_ID,
                "Pending commands executed before the genuine native checkpoint");
        OMemoryStream out; out.open(); game.saveGame(out);
        bytes.assign(out.getData(), out.getDataLength());
    }
    IMemoryStream setup(bytes.data(), bytes.size());
    GameInitSettings::HouseInfoList houses;
    const auto saved = GameInitSettings::readSaveSetup(setup, houses);
    auto own = std::find_if(houses.begin(), houses.end(), [](const auto& h) { return h.houseID == HOUSE_HARKONNEN; });
    require(own != houses.end() && own->playerInfoList.size() == 2
        && own->playerInfoList.back().playerClass == (botInput ? "qBotHard" : HUMANPLAYERCLASS),
        "Genuine saved pending command did not retain its actual controller roster");
    own->playerInfoList.back() = {"Replacement QuantBot partner", "qBotHard"};
    GameInitSettings init("pending-command.dls", bytes, "Pending command co-op resume");
    init.configureCoopSave(saved, houses); init.enableCoop(false, "Pending command co-op resume");
    require(init.getGameType() == GameType::LoadCoop, "Pending command regression did not use the supported LoadCoop path");
    MissionKnowledgeProbe::NativeWorld resumed(init, HOUSE_HARKONNEN);
    auto& game = *resumed.game;
    auto* actor = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(actorID));
    require(actor && resumed.bot->getPlayerID() == issuerID
        && game.getLoadedSavegameVersion() == SAVEGAMEVERSION
        && game.getCommandManager().commandsAt(cycle).size() == 1
        && game.getCommandManager().commandsAt(cycle + 1).size() == 1,
        "Native LoadCoop did not preserve the real pending timeslots and same-seat replacement");
    MissionKnowledgeProbe::until(game, 1000, [&] { return game.getGameCycleCount() > cycle + 1; },
        "Restored pending commands never reached their real simulation cycles");
    require(actor->target.getObjectID() == targetID && actor->getOrderQueue().size() == 2
        && actor->getOrderQueue().front().targetID == targetID,
        "Restored pending input did not execute its native object order and queued continuation");
    if (botInput) {
        MissionKnowledgeProbe::claimed(game, *actor, *resumed.bot);
        MissionKnowledgeProbe::queueOrigin(game, *actor, issuerID, {issuerID});
    } else {
        MissionKnowledgeProbe::unclaimed(game, *actor);
        const auto before = objectBytes(*actor), authority = MissionKnowledgeProbe::authorityBytes(game);
        execute(game, Command(issuerID, CMD_UNIT_ATTACKOBJECT, actorID, hiddenID));
        require(objectBytes(*actor) == before && MissionKnowledgeProbe::authorityBytes(game) == authority,
            "A fresh bot command inherited permission from the saved human command at the same authorization PID");
    }
    const Coord start = actor->getLocation();
    MissionKnowledgeProbe::moveCommand(*resumed.bot, *actor, Coord(14, 20));
    MissionKnowledgeProbe::claimed(game, *actor, *resumed.bot);
    MissionKnowledgeProbe::until(game, 5000, [&] { return actor->getLocation() != start; },
        "A genuinely new issuer failed to take over the restored native mission and make physical progress");
    SDL_Log("MISSION_COMMAND_CASE: phase=saved_pending_actual_origin bot_input=%d same_pid_replacement=1 genuine_save=1 native_dispatch=2 new_issuer_progress=1", int(botInput));
}

void networkAndReplayOrigins() {
    MissionKnowledgeProbe::NativeWorld world(
        MissionKnowledgeProbe::specializedInit("vanilla", HOUSE_HARKONNEN, true), HOUSE_HARKONNEN);
    auto& game = *world.game;
    auto* actor = MissionKnowledgeProbe::spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* hidden = MissionKnowledgeProbe::place(*world.enemy, Structure_WindTrap, Coord(18, 16));
    const Uint8 issuerID = world.bot->getPlayerID();
    const Uint32 cycle = game.getGameCycleCount();
    const Command original(issuerID, CMD_UNIT_ATTACKOBJECT, actor->getObjectID(), hidden->getObjectID());
    CommandManager localBot;
    localBot.addCommand(original, cycle); // Obtain genuine trusted bot metadata, not a test-created origin.
    CommandList offered;
    offered.commandList.emplace_back(cycle, localBot.commandsAt(cycle));
    OMemoryStream wire; wire.open(); offered.save(wire);
    IMemoryStream wireInput(wire.getData(), wire.getDataLength());
    CommandList received(wireInput);
    OMemoryStream originalWire, receivedWire; originalWire.open(); receivedWire.open();
    original.save(originalWire); received.commandList.front().commands.front().save(receivedWire);
    require(std::string(originalWire.getData(), originalWire.getDataLength())
        == std::string(receivedWire.getData(), receivedWire.getDataLength()) && wireInput.getRemainingLength() == 0,
        "Accepted input provenance changed the existing Command/CommandList network wire format");

    auto& host = MissionKnowledgeProbe::humanFor(*world.own);
    world.own->configureCoopPlayers({{host.getPlayername(), HUMANPLAYERCLASS}, {"Actual network human", HUMANPLAYERCLASS}});
    world.bot = nullptr;
    auto* human = dynamic_cast<HumanPlayer*>(world.own->getPlayerList().back().get());
    require(human && human->getPlayerID() == issuerID, "Network fixture did not actually replace its issuing seat with a human");
    human->nextExpectedCommandsCycle = cycle;
    CommandManager network;
    const auto unchanged = objectBytes(*actor), authority = MissionKnowledgeProbe::authorityBytes(game);
    network.addCommandList(human->getPlayername(), offered); // An in-memory peer cannot smuggle trusted bot metadata either.
    network.executeCommands(cycle);
    require(human->nextExpectedCommandsCycle == cycle && objectBytes(*actor) == unchanged
        && MissionKnowledgeProbe::authorityBytes(game) == authority,
        "Network acceptance trusted a peer-supplied bot input origin");
    auto recording = std::make_unique<OMemoryStream>(); recording->open();
    const auto* recorded = recording.get(); network.setStream(std::move(recording));
    network.addCommandList(human->getPlayername(), received);
    network.executeCommands(cycle);
    require(human->nextExpectedCommandsCycle == cycle + 1 && actor->target.getObjectID() == hidden->getObjectID(),
        "Actual human network command was rejected or inherited the wire source's bot origin");
    MissionKnowledgeProbe::unclaimed(game, *actor);
    const std::string replayBytes(recorded->getData(), recorded->getDataLength());
    const auto savedBytes = managerBytes(network);
    require(!replayBytes.empty(), "Accepted network input was not recorded to the actual replay stream");

    world.own->configureCoopPlayers({{host.getPlayername(), HUMANPLAYERCLASS}, {"Replay replacement bot", "qBotHard"}});
    auto* replacement = MissionKnowledgeProbe::botFor(*world.own);
    TeamKnowledgeProbe::configure(*replacement, true);
    require(replacement->getPlayerID() == issuerID, "Replay fixture lost its same-seat replacement");
    for (const auto* body : {&savedBytes, &replayBytes}) {
        CommandManager restored;
        IMemoryStream input(body->data(), body->size()); restored.load(input);
        require(input.getRemainingLength() == 0 && managerBytes(restored) == savedBytes,
            "Save and incremental replay recording disagree about accepted input provenance");
        execute(game, Command(host.getPlayerID(), CMD_UNIT_SETMODE, actor->getObjectID(), HOLD));
        restored.executeCommands(cycle);
        require(actor->target.getObjectID() == hidden->getObjectID(),
            "Restored human network/replay input became a fog-rejected bot input after seat replacement");
        MissionKnowledgeProbe::unclaimed(game, *actor);
    }
    SDL_Log("MISSION_COMMAND_CASE: phase=network_replay_origin_trust unchanged_command_wire=1 forged_origin_rejected=1 human_replay_after_bot_replacement=1");
}

void legacyAndMalformedRecords() {
    MissionKnowledgeProbe::World world(true, true);
    auto& game = *world.game;
    auto* actor = MissionKnowledgeProbe::spawn(*world.own, Unit_Quad, Coord(10, 18));
    auto* hidden = MissionKnowledgeProbe::place(*world.enemy, Structure_WindTrap, Coord(18, 16));
    const Uint32 cycle = game.getGameCycleCount();
    const Command ambiguous(world.bot->getPlayerID(), CMD_UNIT_ATTACKOBJECT, actor->getObjectID(), hidden->getObjectID());
    // This is the actual historical manager record serializer, not a relabelled modern Game save.
    OMemoryStream legacy; legacy.open(); legacy.writeUint32(cycle); ambiguous.save(legacy);
    CommandManager restored;
    IMemoryStream input(legacy.getData(), legacy.getDataLength()); restored.load(input);
    restored.executeCommands(cycle);
    require(actor->target.getObjectID() == hidden->getObjectID(), "Legacy Unknown command was reclassified from its current bot authorization seat");
    MissionKnowledgeProbe::unclaimed(game, *actor);
    const auto upgraded = managerBytes(restored);
    CommandManager again;
    IMemoryStream upgradedInput(upgraded.data(), upgraded.size()); again.load(upgradedInput);
    again.executeCommands(cycle);
    MissionKnowledgeProbe::unclaimed(game, *actor);

    const auto unchanged = objectBytes(*actor), authority = MissionKnowledgeProbe::authorityBytes(game);
    for (int fault = 0; fault < 5; ++fault) {
        OMemoryStream malformed; malformed.open();
        malformed.writeUint32(std::numeric_limits<Uint32>::max()); // 9925 provenance record tag.
        malformed.writeUint8(fault == 0 ? 255 : 2); // Unknown origin tag vs. otherwise valid Bot origin.
        if (fault != 1) {
            malformed.writeUint32(fault == 2 ? CommandValidation::kMaxReplayCycle + 1 : cycle);
            if (fault == 3) {
                malformed.writeUint8(world.bot->getPlayerID());
                malformed.writeUint32(CMD_MAX); malformed.writeUint32(0);
            } else if (fault == 4) {
                Command(world.bot->getPlayerID(), CMD_UNIT_MOVE2POS, actor->getObjectID()).save(malformed);
            } else ambiguous.save(malformed);
        }
        CommandManager rejected;
        IMemoryStream bad(malformed.getData(), malformed.getDataLength()); rejected.load(bad);
        rejected.executeCommands(cycle);
        require(rejected.commandsAt(cycle).empty() && objectBytes(*actor) == unchanged
            && MissionKnowledgeProbe::authorityBytes(game) == authority,
            "Malformed provenance, truncated envelope, excessive cycle, unknown command or wrong arity reached the native executor");
    }
    SDL_Log("MISSION_COMMAND_CASE: phase=legacy_unknown_and_malformed_records legacy_consumer_unknown=1 unknown_roundtrip=1 malformed_rejected=5");
}

void run() {
    rejectedHiddenCommands();
    savedPendingInput(false);
    savedPendingInput(true);
    networkAndReplayOrigins();
    legacyAndMalformedRecords();
    SDL_Log("MISSION_COMMAND_PASS");
}
} // namespace MissionCommandProbe
