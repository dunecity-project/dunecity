// Ornithopters defend what their house originally owns, never a garrison-captured zone.
// Stefan: "ornithopters should not rush to defend captured enemy buildings that are garrisonned.
// only buildings which are originally owned by them, not captured ones".
//
// Real city game, real QuantBot (Both), real native Capture into an enemy-built zone, real
// damage callbacks (ObjectBase::handleDamage -> House::noteDamageLocation -> QuantBot::onDamage)
// and then real controller passes with the tanks actually firing. Reuses the Garrison Hold
// probe's native fixture; nothing below calls the air planner directly except one explicit pass.
#include "garrison-hold-probe.inc"
#include <players/AirStrikePolicy.h>

namespace OrniOwnedProbe {
using GarrisonHoldProbe::Fixture;
using GarrisonHoldProbe::require;

const char* difficultyName(QuantBot::Difficulty difficulty) {
    switch(difficulty) {
        case QuantBot::Difficulty::Easy: return "easy";
        case QuantBot::Difficulty::Medium: return "medium";
        case QuantBot::Difficulty::Hard: return "hard";
        default: return "brutal";
    }
}

// Both: the garrison-captured lot and the house's own garrisoned lot are attacked.
// CapturedOnly: only the garrison-captured lot. OutsideOnly: only an empty enemy house the house
// captured from outside (density 0: no garrison, no return marker, permanent).
enum class Scenario { Both, CapturedOnly, OutsideOnly };
const char* scenarioName(Scenario scenario) {
    return scenario == Scenario::Both ? "both_attacked_"
        : scenario == Scenario::CapturedOnly ? "captured_only_" : "outside_only_";
}

void run(QuantBot::Difficulty difficulty, Scenario scenario) {
    const bool ownAttacked = scenario == Scenario::Both, outside = scenario == Scenario::OutsideOnly;
    const std::string name = std::string(scenarioName(scenario)) + difficultyName(difficulty);
    Fixture f(name, false, true, true);
    // Offensive raids off for every difficulty: what remains is the defence this change is about,
    // so an attack run on the captured zone's attacker can only be a defence order.
    auto config = std::make_shared<QuantBotConfig>(*f.bot->configOverride);
    for(auto* settings : {&config->defend, &config->easy, &config->medium, &config->hard, &config->brutal})
        settings->ornithopterAttackEnabled = false;
    f.bot->configOverride = config;
    f.bot->difficulty = difficulty;
    f.bot->manualUnitOrders.clear();
    auto* power = f.own->placeStructure(NONE_ID, Structure_WindTrap, 4, 4, true, true);
    require(power != nullptr, name + ": power fixture failed");

    auto* own = f.addZone(f.own, Structure_ZoneResidential, {12, 20});
    auto* captured = f.addZone(f.enemy, Structure_ZoneResidential, {46, 20}, outside ? 0 : 2);
    require(own->getGarrisonCapacity() >= 1 && (outside ? captured->getGarrisonCapacity() == 0
                                                        : captured->getGarrisonCapacity() >= 1),
            name + ": fixture zones have the wrong garrison places");
    require(captured->getOriginalHouseID() == f.enemy->getHouseID(), name + ": the enemy lot was not built by the enemy");
    f.occupy(own, 1);
    if(outside) {
        // Native Capture of the empty house: the Soldier changes its owner and stays outside.
        f.bot->setRole(AIRole::Builder);
        auto* visitor = f.spawn(f.own, Unit_Soldier, captured->getLocation() - Coord(1, 0));
        f.queue(Command(f.bot->getPlayerID(), CMD_INFANTRY_CAPTURE, visitor->getObjectID(), captured->getObjectID()));
        require(f.until(20, [&] { return captured->getOwner() == f.own; }), name + ": the empty enemy house was never captured");
        f.bot->setRole(AIRole::Both);
        require(!captured->isGarrisoned() && captured->getGarrisonOriginalOwner() < 0 && visitor->isActive(),
                name + ": the outside capture garrisoned the house or set a return marker");
    } else {
        f.occupy(captured, 1); // Native Capture: own Soldier takes the enemy-built lot.
        require(captured->isGarrisoned() && captured->getGarrisonOriginalOwner() == f.enemy->getHouseID(),
                name + ": captured zone is not a garrisoned lot taken from the enemy");
    }
    require(own->getOwner() == f.own && own->isGarrisoned() && own->getGarrisonOriginalOwner() < 0
                && own->getOriginalHouseID() == f.own->getHouseID(),
            name + ": own zone is not an originally owned garrisoned lot");
    require(captured->getOwner() == f.own && captured->getOriginalHouseID() == f.enemy->getHouseID(),
            name + ": the captured lot does not record the enemy as its original house");

    // The aircraft starts nearer the captured lot's attacker: distance alone would pick it.
    auto* air = f.spawn(f.own, Unit_Ornithopter, {40, 10});
    const Coord capturedSize = captured->getStructureSize();
    auto* capturedAttacker = f.spawn(f.enemy, Unit_Tank, captured->getLocation() + Coord(capturedSize.x + 1, 0));
    UnitBase* ownAttacker = ownAttacked ? f.spawn(f.enemy, Unit_Tank, own->getLocation() - Coord(2, 0)) : nullptr;
    require(blockDistance(air->getLocation(), capturedAttacker->getLocation())
                < blockDistance(air->getLocation(), own->getLocation()),
            name + ": the aircraft is not nearer the captured lot's attacker");
    f.bot->doSetAttackMode(air, STOP);
    require(!air->getTarget() && air->getItemID() == Unit_Ornithopter, name + ": aircraft fixture");

    auto attack = [&](UnitBase* tank, ZoneStructure* zone) {
        Command(f.opponent->getPlayerID(), CMD_UNIT_ATTACKOBJECT, tank->getObjectID(), zone->getObjectID()).executeCommand();
        require(tank->getTarget() == zone && tank->canAttack(zone)
                    && blockDistance(tank->getLocation(), zone->getClosestPoint(tank->getLocation()))
                        <= tank->getWeaponRange(),
                name + ": attacker is not attacking its zone from weapon range");
    };
    attack(capturedAttacker, captured);
    if(ownAttacker) attack(ownAttacker, own);
    const ObjectBase* expected = ownAttacker;
    auto targetOf = [&] { return f.game->getObjectManager().getObject(air->target.getObjectID()); };

    // Damage callbacks, captured lot first so an unchanged planner would already be holding the
    // captured lot's attacker when the own lot is hit.
    f.bot->defenceResponseCycles.clear();
    captured->handleDamage(1, capturedAttacker->getObjectID(), f.enemy);
    require(targetOf() != capturedAttacker, name + ": a hit on the captured lot sent the ornithopter");
    if(ownAttacker) {
        f.bot->defenceResponseCycles.clear();
        own->handleDamage(1, ownAttacker->getObjectID(), f.enemy);
    }
    require(targetOf() == expected, name + ": after the damage callbacks the ornithopter target differs");
    const auto& botConfig = f.bot->botConfig();
    f.bot->tryLaunchOrnithopterStrike(botConfig.getSettings(static_cast<int>(difficulty)), botConfig);
    require(targetOf() == expected, name + ": an ordinary air pass changed the ornithopter target");

    // Real controller passes with both tanks actually firing. The lots are kept healthy so the
    // captured one is never evacuated back to its owner; the tanks stay alive and attacking.
    const FixPoint ownFull = own->getMaxHealth(), capturedFull = captured->getMaxHealth();
    const int passes = f.controllerPasses;
    int capturedHits = 0, ownHits = 0, ownTargetSteps = 0, capturedTargetSteps = 0, steps = 0;
    f.until(20, [&] {
        ++steps;
        if(captured->getHealth() < capturedFull) { ++capturedHits; captured->setHealth(capturedFull); }
        if(own->getHealth() < ownFull) { ++ownHits; own->setHealth(ownFull); }
        for(UnitBase* tank : {capturedAttacker, ownAttacker})
            if(tank) tank->setHealth(tank->getMaxHealth());
        require(captured->getOwner() == f.own && captured->getOriginalHouseID() == f.enemy->getHouseID()
                    && (outside ? captured->getGarrisonOriginalOwner() < 0
                                : captured->getGarrisonOriginalOwner() == f.enemy->getHouseID()),
                name + ": the captured lot changed hands during the attack");
        const ObjectBase* target = targetOf();
        require(target != capturedAttacker, name + ": the ornithopter went to defend the captured lot");
        if(ownAttacker && target == ownAttacker) ++ownTargetSteps;
        if(target == capturedAttacker) ++capturedTargetSteps;
        if(!ownAttacker) require(target == nullptr, name + ": an ornithopter defence was ordered with only the captured lot attacked");
        if(capturedAttacker->getTarget() != captured) attack(capturedAttacker, captured);
        if(ownAttacker && ownAttacker->getTarget() != own) attack(ownAttacker, own);
        return false;
    });
    const int observedPasses = f.controllerPasses - passes;
    require(observedPasses >= 8, name + ": fewer than eight witnessed real controller passes");
    require(capturedHits > 0, name + ": the captured lot was never actually hit");
    if(ownAttacker) {
        require(ownHits > 0, name + ": the own lot was never actually hit");
        require(ownTargetSteps == steps, name + ": the ornithopter did not hold the own lot's attacker");
    }
    std::printf("ORNI_OWNED_RESULT: name=%s difficulty=%s own_attacked=%d own_zone=%u captured_zone=%u"
                " captured_original_owner=%d air=%u captured_attacker=%u own_attacker=%u"
                " captured_hits=%d own_hits=%d steps=%d own_target_steps=%d captured_target_steps=%d"
                " ai_passes=%d final_target=%u\n",
        name.c_str(), difficultyName(difficulty), int(ownAttacked), own->getObjectID(), captured->getObjectID(),
        captured->getGarrisonOriginalOwner(), air->getObjectID(), capturedAttacker->getObjectID(),
        ownAttacker ? ownAttacker->getObjectID() : 0u, capturedHits, ownHits, steps, ownTargetSteps,
        capturedTargetSteps, observedPasses, air->target.getObjectID());
}
} // namespace OrniOwnedProbe

int runOrnithopterOwnedDefenceProbe() {
    using namespace GarrisonHoldProbe;
    settings.general.playerName = "Hold observer";
    require(ModManager::instance().setActiveMod("dunecity"), "Normal bundled Dune City content missing");
    modOptions = ModManager::instance().loadEffectiveGameOptions(settings.gameOptions);
    struct Restore { QuantBotConfig value; ~Restore() { getQuantBotConfig() = value; } } restore{getQuantBotConfig()};
    probeConfig = QuantBotConfig();
    require(probeConfig.load(ModManager::instance().getActiveQuantBotConfigPath()), "Cannot load actually shipped QuantBot INI");
    getQuantBotConfig() = probeConfig;
    int cases = 0, failures = 0;
    for(const auto scenario : {OrniOwnedProbe::Scenario::Both, OrniOwnedProbe::Scenario::CapturedOnly,
                               OrniOwnedProbe::Scenario::OutsideOnly})
        for(const auto difficulty : {QuantBot::Difficulty::Easy, QuantBot::Difficulty::Medium,
                                     QuantBot::Difficulty::Hard, QuantBot::Difficulty::Brutal}) {
            ++cases;
            const std::string name = std::string(OrniOwnedProbe::scenarioName(scenario))
                + OrniOwnedProbe::difficultyName(difficulty);
            std::printf("ORNI_OWNED_BEGIN: name=%s\n", name.c_str());
            std::fflush(stdout);
            try {
                OrniOwnedProbe::run(difficulty, scenario);
                std::printf("ORNI_OWNED_CASE: name=%s pass=1\n", name.c_str());
            } catch(const std::exception& error) {
                ++failures;
                currentGame = nullptr;
                std::printf("ORNI_OWNED_FAIL: name=%s pass=0 reason=%s\n", name.c_str(), error.what());
            }
            std::fflush(stdout);
        }
    std::printf("ORNI_OWNED_PASS: cases=%d failures=%d\n", cases, failures);
    std::fflush(stdout);
    require(failures == 0, std::to_string(failures) + " ornithopter owned-defence cases failed");
    return MENU_QUIT_DEFAULT;
}
