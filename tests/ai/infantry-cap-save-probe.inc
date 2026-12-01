// Exact-save diagnostics only; never linked into the shipped executable.
// Stefan's save "2" (2026-11-29): "troopers most of the men, no other units being built". Continue it
// for a few minutes and report, per QuantBot house, the InfantryCap measure (all infantry, garrisoned
// and queued included, against the whole army military value) and what each house actually built:
// infantry against every other military unit. tests/ai/infantry-cap-save.py asserts the arms.

namespace InfantryCapSave {
struct Built { int infantry = 0, other = 0; };

Built built(const House* house) {
    Built result;
    for (Uint32 item = Unit_FirstID; item <= ItemID_LastID; ++item) {
        if (!isUnit(item) || !QuantBotBuildPolicy::militaryItem(item)) continue;
        (QuantBot::infantryCapItem(item) ? result.infantry : result.other) += house->getNumBuiltItems(item);
    }
    return result;
}

const QuantBot* bot(const House* house) {
    for (const auto& player : house->getPlayerList())
        if (const auto* candidate = dynamic_cast<const QuantBot*>(player.get())) return candidate;
    return nullptr;
}

/// Infantry entries in the house's production queues (every controller's orders end there).
int queuedInfantry(const House* house) {
    int count = 0;
    for (const auto* structure : structureList)
        if (structure->getOwner() == house && structure->isABuilder())
            for (const auto& entry : static_cast<const BuilderBase*>(structure)->getProductionQueue())
                count += int(QuantBot::infantryCapItem(entry.itemID));
    return count;
}

struct Orders { int infantry = 0, violations = 0; };

void sample(Game& game, const char* phase, Uint32 first, const std::array<Built, NUM_HOUSES>& start,
            const std::array<Orders, NUM_HOUSES>& orders) {
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        const QuantBot* quantBot = house ? bot(house) : nullptr;
        if (!quantBot || !house->isAlive()) continue;
        int64_t infantry = 0, army = 0;
        quantBot->infantryCapState(infantry, army);
        const Built now = built(house);
        int occupants = 0;
        for (const auto* structure : structureList)
            if (const auto* zone = dynamic_cast<const ZoneStructure*>(structure))
                for (const Uint32 id : zone->getGarrison())
                    if (const auto* unit = dynamic_cast<const UnitBase*>(game.getObjectManager().getObject(id));
                        unit && unit->getOwner() == house) ++occupants;
        SDL_Log("INFANTRY_CAP_SAVE: %s", AITelemetry::Record().set("phase", phase).set("house", h)
            .set("cycle", game.getGameCycleCount()).set("elapsed", game.getGameCycleCount() - first)
            .set("cap", int(quantBot->botConfig().force.infantryCap))
            .set("infantry_value", infantry).set("army_value", army)
            .set("infantry_bps", army > 0 ? int(infantry * 10000 / army) : 0)
            .set("troopers", house->getNumItems(Unit_Trooper)).set("soldiers", house->getNumItems(Unit_Soldier))
            .set("occupants", occupants).set("credits", house->getCredits())
            .set("built_infantry", now.infantry - start[h].infantry).set("built_other", now.other - start[h].other)
            .set("ordered_infantry", orders[h].infantry).set("cap_violations", orders[h].violations)
            .set("blocked", static_cast<int64_t>(quantBot->infantryCapBlocks_)).json().c_str());
    }
}
} // namespace InfantryCapSave

void runInfantryCapSave(Game& game, int minutes) {
    const Uint32 first = game.getGameCycleCount();
    std::array<InfantryCapSave::Built, NUM_HOUSES> start{};
    std::array<InfantryCapSave::Orders, NUM_HOUSES> orders{};
    std::array<int, NUM_HOUSES> queued{};
    for (int h = 0; h < NUM_HOUSES; ++h) if (const House* house = game.getHouse(h)) {
        start[h] = InfantryCapSave::built(house);
        queued[h] = InfantryCapSave::queuedInfantry(house);
    }
    InfantryCapSave::sample(game, "loaded", first, start, orders);
    const Uint32 end = first + MILLI2CYCLES(minutes * 60000);
    Uint32 next = first + MILLI2CYCLES(30000);
    while (!game.finished && game.getGameCycleCount() < end) {
        game.updateGameState();
        // A new infantry order (the queue grew this cycle) must leave the house at or below the cap.
        for (int h = 0; h < NUM_HOUSES; ++h) {
            const House* house = game.getHouse(h);
            if (!house) continue;
            const int now = InfantryCapSave::queuedInfantry(house);
            if (now > queued[h]) {
                orders[h].infantry += now - queued[h];
                const QuantBot* quantBot = InfantryCapSave::bot(house);
                if (quantBot && quantBot->botConfig().force.infantryCap) {
                    int64_t infantry = 0, army = 0;
                    quantBot->infantryCapState(infantry, army);
                    if (infantry * 100 > army * QuantBot::kInfantryCapPercent) {
                        ++orders[h].violations;
                        SDL_Log("INFANTRY_CAP_SAVE_VIOLATION: house=%d infantry_value=%lld army_value=%lld cycle=%u",
                            h, static_cast<long long>(infantry), static_cast<long long>(army), game.getGameCycleCount());
                    }
                }
            }
            queued[h] = now;
        }
        if (game.getGameCycleCount() >= next) {
            InfantryCapSave::sample(game, "sample", first, start, orders);
            next += MILLI2CYCLES(30000);
        }
    }
    InfantryCapSave::sample(game, "finished", first, start, orders);
    SDL_Log("CAMPAIGN_BALANCE_RESULT: level=1 seed=%u attack_percent=100 partner=hard enemy=hard cycle=%u outcome=infantry_cap_save",
        game.getGameInitSettings().getRandomSeed(), game.getGameCycleCount());
}
