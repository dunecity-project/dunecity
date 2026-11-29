// Included after the real Capture widget/map-click and relocation helpers.
// Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
// Every live entry uses the player's Capture button; every forced density change is reconciled
// by Game::updateGameState, preserving the ordinary relocation/arrival and save/load paths.
// No live lot admits more than its density. Four or five occupants in one lot exist only in
// saves from the earlier five-place rule; the legacy cases assemble that layout from real
// occupants of two legal shelters immediately before a native save, then load it natively.

// Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
constexpr int kDensityThreeCrew = 3;

UnitBase* densityCrewUnit(Game& game, Uint32 id) {
    auto* unit = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(id));
    require(unit && unit->getHealth() > 0, "density capacity: an occupant was lost or killed");
    return unit;
}

/// Fills ZONE through the real Capture button with COUNT infantry (ITEM, or alternating Soldier
/// and Trooper), never beyond its live capacity. Returns their IDs in entry order.
std::vector<Uint32> enterLegalCrew(Fixture& f, ZoneStructure* zone, int count, int item = ItemID_Invalid) {
    require(count > 0 && count <= zone->getGarrisonCapacity(),
            f.label + ": the crew is larger than the lot's live capacity");
    std::vector<UnitBase*> crew;
    crew.reserve(count);
    const Coord at = zone->getLocation();
    for(int i = 0; i < count; ++i)
        crew.push_back(f.unit(f.own, item != ItemID_Invalid ? item : (i % 2 ? Unit_Trooper : Unit_Soldier),
                              at.x - 2, at.y - 2 + i));
    require(captureByPlayer(f, crew, zone) == count, f.label + ": the Capture orders were not queued");
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == count; }),
            f.label + ": the legal crew did not enter its real shelter");
    const std::vector<Uint32> ids(zone->getGarrison().begin(), zone->getGarrison().end());
    for(const Uint32 id : ids) require(hidden(densityCrewUnit(*f.game, id)), f.label + ": entry did not hide a unit");
    return ids;
}

std::vector<Uint32> enterDensityCrew(Fixture& f, ZoneStructure* zone) {
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    require(lotDensity(zone) == 3 && zone->getGarrisonCapacity() == kDensityThreeCrew,
            f.label + ": the real density-3 building does not hold three");
    return enterLegalCrew(f, zone, kDensityThreeCrew);
}

/// Earlier saves kept up to ZoneGarrison::kMaxCapacity (five physical/save slots) in one lot.
/// Rebuild that serialized layout from real Capture occupants of two legal shelters: DONOR's IDs
/// follow TARGET's own (newest last). Call only immediately before a native save, with no tick in
/// between. Fixture-only (the probe compiles with -fno-access-control); no production API or
/// admission rule is involved.
void assembleLegacyLayout(ZoneStructure* target, ZoneStructure* donor) {
    auto& occupants = target->garrison_;
    occupants.insert(occupants.end(), donor->garrison_.begin(), donor->garrison_.end());
    donor->garrison_.clear();
    require(occupants.size() <= static_cast<size_t>(DuneCity::ZoneGarrison::kMaxCapacity),
            "legacy layout: more occupants than the five physical/save slots");
}

/// Saves F natively to PATH, discards the live game and loads PATH through the ordinary native
/// load path into the same fixture, before any simulation tick.
void reloadNative(Fixture& f, const std::string& path) {
    require(f.game->saveGame(path), f.label + ": native save failed");
    f.game.reset();
    currentGame = nullptr;
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
    f.game = std::make_unique<Game>();
    currentGame = f.game.get();
    f.game->bReplay = true;
    f.game->initGame(GameInitSettings(path));
    f.game->bReplay = false;
    f.game->initializeGameLoop();
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    f.own = f.game->getHouse(HOUSE_ATREIDES);
    f.enemy = f.game->getHouse(HOUSE_HARKONNEN);
    f.ally = f.game->getHouse(HOUSE_ORDOS);
    require(f.own && f.enemy && f.ally, f.label + ": the native load lost a fixture house");
    require(f.game->getLoadedSavegameVersion() == SAVEGAMEVERSION, f.label + ": save format unexpectedly changed");
}

void checkGarrisonDensityLimits() {
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    constexpr std::array<int, 4> expected{{0, 1, 2, 3}};
    int activations = 0;
    for(const int item : {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial}) {
        for(int density = 0; density <= 3; ++density) {
            Fixture f("density_limits");
            auto* zone = f.zone(f.own, item, 24, 24, density);
            if(density == 0 && item == Structure_ZoneResidential) zone->setResidentialPopulation(8);
            require(lotDensity(zone) == density && zone->getGarrisonCapacity() == expected[density],
                    "density limits: live capacity is wrong");
            std::vector<UnitBase*> crew;
            std::vector<FixPoint> entryHealth;
            crew.reserve(expected[density] + 1);
            for(int i = 0; i <= expected[density]; ++i) {
                crew.push_back(f.unit(f.own, i % 2 ? Unit_Trooper : Unit_Soldier,
                                      density == 0 ? 23 : 20, density == 0 ? 24 : 21 + i));
                // A distinct wound per entrant makes every roster slot's HP its own occupant's.
                crew.back()->handleDamage(1 + i, NONE_ID, nullptr);
                require(crew.back()->getHealth() > 0 && crew.back()->getHealth() < crew.back()->getMaxHealth(),
                        "density limits: the entrant was not wounded before Capture");
                entryHealth.push_back(crew.back()->getHealth());
            }
            require(captureByPlayer(f, crew, zone) == static_cast<int>(crew.size()),
                    "density limits: the player's Capture orders were not queued");
            require(f.runUntil(40, [&] { return zone->getGarrisonSize() == expected[density]; }),
                    "density limits: the requested legal occupants did not enter");
            f.run(1); // Execute even the capacity-zero order before checking refusal.
            require(f.runUntil(40, [&] {
                for(const auto* unit : crew)
                    if(!hidden(unit) && unit->getAttackMode() == CAPTURE) return false;
                return true;
            }), "density limits: a legal entry or full-lot refusal never completed");
            require(zone->getGarrisonSize() == expected[density], "density limits: an excess occupant entered");
            int live = 0, outside = 0;
            for(const auto* unit : crew) {
                live += unit->getHealth() > 0 && f.alive(unit->getObjectID());
                outside += unit->isActive() && !hidden(unit);
            }
            require(live == expected[density] + 1 && outside == 1,
                    "density limits: the refused unit disappeared or an admitted unit is still outside");
            if(density > 0) {
                auto* panel = selectZone(f, zone);
                const std::string full = std::to_string(expected[density]) + "/" + std::to_string(expected[density]);
                require(panel->garrisonLabel.getText().find(full) != std::string::npos
                            && panel->densityLabel.getText().find(std::to_string(density) + "/3") != std::string::npos,
                        "density limits: the real panel does not show the live density and capacity");
                const auto& roster = panel->garrisonRoster;
                require(roster.isVisible() && roster.count == static_cast<size_t>(expected[density]),
                        "density limits: the real panel does not show one slot per admitted occupant");
                for(size_t i = 0; i < roster.count; ++i) {
                    const auto& entry = roster.entries[i];
                    const auto* unit = densityCrewUnit(*f.game, zone->getGarrison()[i]);
                    const auto entrant = std::find(crew.begin(), crew.end(), unit);
                    // Stefan: "infantry do not heal in buildings. remove that feature".
                    require(entrant != crew.end() && entry.objectID == unit->getObjectID()
                                && entry.itemID == unit->getItemID() && entry.health == unit->getHealth()
                                && entry.health == entryHealth[entrant - crew.begin()]
                                && entry.maxHealth == unit->getMaxHealth() && entry.healthColor == unit->getHealthColor()
                                && entry.icon != nullptr
                                && entry.icon == resolveItemPicture(unit->getItemID(),
                                       static_cast<HOUSETYPE>(unit->getProductionHouseID())),
                            "density limits: a roster slot does not show its occupant's own icon and unhealed HP");
                }
            } else {
                // Main's rule: zero limits garrisoning, not ownership capture. Supply real
                // power/foundation so a no-shooting assertion is not measuring degradation.
                require(f.own->placeStructure(NONE_ID, Structure_WindTrap, 8, 8, true, true)
                            && f.enemy->placeStructure(NONE_ID, Structure_WindTrap, 52, 52, true, true),
                        "density limits: cannot power the zero-house capture trial");
                f.enemy->placeStructure(NONE_ID, Structure_Slab4, 36, 24, true, true);
                auto* enemyHouse = f.zone(f.enemy, item, 36, 24, 0);
                const FixPoint health = enemyHouse->getHealth();
                auto* visitor = f.unit(f.own, Unit_Soldier, 31, 24, STOP);
                require(captureByPlayer(f, {visitor}, enemyHouse) == 1,
                        "density limits: the empty enemy-house Capture attempt was not queued");
                require(f.runUntil(40, [&] { return enemyHouse->getOwner() == f.own; }),
                        "density limits: the soldier never walked over and captured the empty house");
                require(!enemyHouse->isGarrisoned() && enemyHouse->getGarrisonCapacity() == 0
                            && enemyHouse->getGarrisonOriginalOwner() < 0 && enemyHouse->getHealth() == health
                            && visitor->isActive() && !visitor->isPickedUp() && visitor->isVisible()
                            && visitor->getHealth() == visitor->getMaxHealth() && visitor->getAttackMode() == GUARD
                            && visitor->getTarget() == nullptr
                            && blockDistance(visitor->getLocation(), enemyHouse->getClosestPoint(visitor->getLocation())) > 0
                            && blockDistance(visitor->getLocation(), enemyHouse->getClosestPoint(visitor->getLocation())) <= 1.5_fix,
                        "density limits: zero-house capture hid, injured or failed to stop the capturer outside");
                record("density_zero_capture", "item=" + std::to_string(item)
                       + " walked=1 ownership_taken=1 garrison=0 active_outside=1 unit_hurt=0 building_hurt=0");
            }
            ++activations;
            record("density_limits", "item=" + std::to_string(item) + " density=" + std::to_string(density)
                   + " entered=" + std::to_string(zone->getGarrisonSize()) + " refused=1 live=" + std::to_string(live));
        }
    }
    require(activations == 12, "density limits: an R/C/I density boundary was not exercised");
}

void checkGarrisonDensityOverflow() {
    Fixture f("density_overflow_shelters");
    auto* source = f.zone(f.own, Structure_ZoneIndustrial, 20, 20, 3);
    auto* houses = f.zone(f.own, Structure_ZoneResidential, 23, 20, 0);
    auto* nearest = f.zone(f.own, Structure_ZoneCommercial, 26, 20, 1);
    auto* friendly = f.zone(f.ally, Structure_ZoneIndustrial, 34, 20, 1);
    const auto ids = enterDensityCrew(f, source);
    source->setStartingLevel(1);
    f.game->updateGameState();
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // density 1 keeps the oldest; the two newer occupants leave for one-place shelters, never houses.
    require(source->getGarrisonSize() == 2
                && std::equal(source->getGarrison().begin(), source->getGarrison().end(), ids.begin()),
            "density overflow: the first cycle did not release exactly the newest occupant");
    const auto* newest = densityCrewUnit(*f.game, ids.back());
    require(newest->getGarrisonRelocationTarget() == nearest->getObjectID()
                && newest->getHealth() == newest->getMaxHealth(),
            "density overflow: the newest occupant did not leave unharmed for the nearest one-slot shelter");
    f.game->updateGameState();
    require(source->getGarrisonSize() == 1 && source->getGarrison().front() == ids.front(),
            "density overflow: the second cycle did not retain the oldest occupant at density1");
    for(size_t i = 1; i + 1 < ids.size(); ++i) {
        const auto* unit = densityCrewUnit(*f.game, ids[i]);
        require(unit->getGarrisonRelocationTarget() == friendly->getObjectID()
                    && unit->getHealth() == unit->getMaxHealth(),
                "density overflow: an excess occupant did not leave unharmed for friendly room");
    }
    require(f.runUntil(45, [&] { return nearest->getGarrisonSize() == 1 && friendly->getGarrisonSize() == 1; }),
            "density overflow: two actual walkers did not reach their shelters");
    require(nearest->getGarrison().front() == ids.back() && friendly->getGarrison().front() == ids[1]
                && !houses->isGarrisoned() && friendly->getOwner() == f.ally && source->getGarrisonSize() == 1,
            "density overflow: zero-capacity houses were used or friendly ownership changed");
    for(const Uint32 id : ids) {
        const auto* unit = densityCrewUnit(*f.game, id);
        require(hidden(unit) && unit->getHealth() == unit->getMaxHealth(),
                "density overflow: relocation lost, injured or failed to hide an occupant");
    }
    require(source->getGarrisonSize() + nearest->getGarrisonSize() + friendly->getGarrisonSize() == 3,
            "density overflow: the 3→1+1+1 transition did not conserve infantry");
    record("density_overflow_shelters", "before=3 source=1 nearest=1 friendly=1 houses=0 live=3 newest_first=1 unharmed=3");
}

void checkGarrisonDensityFallback() {
    Fixture f("density_overflow_adjacent");
    auto* source = f.zone(f.own, Structure_ZoneResidential, 24, 24, 3);
    const auto ids = enterDensityCrew(f, source);
    // A reduced lot must never kill surplus crew merely because every exit is hazardous.
    for(int y = 23; y <= 26; ++y) for(int x = 23; x <= 26; ++x) {
        if(x >= 24 && x <= 25 && y >= 24 && y <= 25) continue;
        currentGameMap->getTile(x, y)->setType(Terrain_SpiceBloom);
    }
    source->setStartingLevel(2);
    f.game->updateGameState();
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // density 2 holds two, so one surplus occupant waits inside for a safe exit.
    require(source->getGarrisonSize() == 3 && source->getGarrisonCapacity() == 2,
            "density fallback: a blocked perimeter silently removed surplus occupants");
    for(const Uint32 id : ids) {
        const auto* unit = densityCrewUnit(*f.game, id);
        require(hidden(unit) && unit->getHealth() == unit->getMaxHealth(),
                "density fallback: a hazardous departure injured or exposed a crew member");
    }
    record("density_overflow_blocked", "before=3 inside=3 live=3 unharmed=3 pending=1");
    currentGameMap->getTile(24, 23)->setType(Terrain_Rock);
    for(const int density : {2, 1, 0}) {
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        const int keep = density;
        source->setStartingLevel(density);
        f.game->updateGameState();
        require(source->getGarrisonSize() == keep
                    && std::equal(source->getGarrison().begin(), source->getGarrison().end(), ids.begin()),
                "density fallback: excess occupants did not leave newest-first");
        int active = 0;
        for(size_t i = 0; i < ids.size(); ++i) {
            const auto* unit = densityCrewUnit(*f.game, ids[i]);
            require(unit->getHealth() == unit->getMaxHealth(), "density fallback: departure injured an occupant");
            if(i < static_cast<size_t>(keep)) require(hidden(unit), "density fallback: an oldest occupant left");
            else {
                require(onMapBeside(unit, source, 2)
                            && blockDistance(unit->getLocation(), source->getClosestPoint(unit->getLocation())) <= 1.5_fix
                            && unit->getGarrisonRelocationTarget() == NONE_ID,
                        "density fallback: an excess occupant is not beside the lot");
                ++active;
            }
        }
        require(active + source->getGarrisonSize() == 3, "density fallback: infantry count was not conserved");
        record("density_overflow_adjacent", "density=" + std::to_string(density) + " inside="
               + std::to_string(source->getGarrisonSize()) + " outside=" + std::to_string(active) + " live=3 unharmed=3");
    }
}

void checkGarrisonDensityLegacySave() {
    Fixture f("density_legacy_save");
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // No live lot admits five: assemble the earlier rule's saved five-occupant layout from three
    // real occupants of a density-3 lot and two of a density-2 lot.
    auto* source = f.zone(f.own, Structure_ZoneIndustrial, 24, 24, 3);
    auto* donor = f.zone(f.own, Structure_ZoneCommercial, 32, 24, 2);
    std::vector<Uint32> ids = enterDensityCrew(f, source);
    const auto donated = enterLegalCrew(f, donor, 2);
    ids.insert(ids.end(), donated.begin(), donated.end());
    const Uint32 sourceID = source->getObjectID();
    const Uint32 donorID = donor->getObjectID();
    // Recreate the old five-slot saved state before the next simulation tick: five occupants in a
    // lot whose density fell to 1, while the emptied donor became capacity-zero houses.
    assembleLegacyLayout(source, donor);
    source->setStartingLevel(1);
    donor->setStartingLevel(0);
    require(source->getGarrison() == ids && source->getGarrisonCapacity() == 1
                && !donor->isGarrisoned() && donor->getGarrisonCapacity() == 0,
            "density legacy save: the old overfull state was not actually saved");
    reloadNative(f, gOut + "/zone-density-existing-layout.dls");
    source = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(sourceID));
    donor = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(donorID));
    require(source && donor && source->getGarrisonCapacity() == 1 && source->getGarrison() == ids
                && !donor->isGarrisoned() && donor->getGarrisonCapacity() == 0,
            "density legacy save: existing-format five-occupant data was rejected or lost");
    for(const Uint32 id : ids)
        require(hidden(densityCrewUnit(*f.game, id)), "density legacy save: a loaded occupant is not sheltered");
    for(size_t exited = 1; exited < ids.size(); ++exited) {
        f.game->updateGameState();
        require(source->getGarrisonSize() == static_cast<int>(ids.size() - exited)
                    && std::equal(source->getGarrison().begin(), source->getGarrison().end(), ids.begin()),
                "density legacy save: a cycle did not release exactly one newest surplus occupant");
    }
    int active = 0;
    for(size_t i = 0; i < ids.size(); ++i) {
        const auto* unit = densityCrewUnit(*f.game, ids[i]);
        require(unit->getHealth() == unit->getMaxHealth(), "density legacy save: migration injured an occupant");
        if(i == 0) require(hidden(unit), "density legacy save: the oldest occupant was not retained");
        else {
            require(onMapBeside(unit, source, 2)
                        && blockDistance(unit->getLocation(), source->getClosestPoint(unit->getLocation())) <= 1.5_fix,
                    "density legacy save: an excess occupant stayed hidden");
            ++active;
        }
    }
    require(active == 4 && active + source->getGarrisonSize() == 5 && !donor->isGarrisoned(),
            "density legacy save: load/migration did not conserve all five units");
    record("density_legacy_save", "format=" + std::to_string(f.game->getLoadedSavegameVersion())
           + " assembled=3+2 loaded=5 inside=1 adjacent=4 live=5 unharmed=5");
}

void checkGarrisonDensityIndustrialFour() {
    Fixture f("density_industrial_four");
    // Stefan's screenshot: Industrial density 1/3 held 4/5 under the earlier five-place rule.
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0":
    // no lot admits four now, so assemble that saved layout from three real Troopers of a
    // density-3 Industrial lot and one of a density-1 lot, then load it natively.
    auto* zone = f.zone(f.own, Structure_ZoneIndustrial, 24, 24, 3);
    auto* donor = f.zone(f.own, Structure_ZoneCommercial, 32, 24, 1);
    std::vector<Uint32> ids = enterLegalCrew(f, zone, 3, Unit_Trooper);
    const auto donated = enterLegalCrew(f, donor, 1, Unit_Trooper);
    ids.insert(ids.end(), donated.begin(), donated.end());
    const Uint32 zoneID = zone->getObjectID();
    const Uint32 donorID = donor->getObjectID();
    assembleLegacyLayout(zone, donor);
    zone->setStartingLevel(1);
    donor->setStartingLevel(0);
    require(zone->getGarrison() == ids && zone->getGarrisonCapacity() == 1
                && !donor->isGarrisoned() && donor->getGarrisonCapacity() == 0,
            "industrial four: the four-Trooper density-1 layout was not the saved state");
    reloadNative(f, gOut + "/zone-density-industrial-four-layout.dls");
    zone = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(zoneID));
    donor = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(donorID));
    require(zone && donor && zone->getGarrison() == ids && zone->getGarrisonCapacity() == 1
                && !donor->isGarrisoned() && donor->getGarrisonCapacity() == 0,
            "industrial four: the saved four-Trooper layout was rejected or lost");
    for(size_t exited = 1; exited < ids.size(); ++exited) {
        f.game->updateGameState();
        require(zone->getGarrisonCapacity() == 1
                    && zone->getGarrisonSize() == static_cast<int>(ids.size() - exited)
                    && std::equal(zone->getGarrison().begin(), zone->getGarrison().end(), ids.begin()),
                "industrial four: a cycle did not release exactly one newest surplus Trooper");
    }
    int outside = 0;
    for(size_t i = 0; i < ids.size(); ++i) {
        const auto* unit = densityCrewUnit(*f.game, ids[i]);
        require(unit->getHealth() == unit->getMaxHealth(), "industrial four: an eviction injured a Trooper");
        if(i == 0) require(hidden(unit), "industrial four: the retained Trooper is not sheltered");
        else {
            require(onMapBeside(unit, zone, 2)
                        && blockDistance(unit->getLocation(), zone->getClosestPoint(unit->getLocation())) <= 1.5_fix,
                    "industrial four: a surplus Trooper did not exit beside the lot");
            ++outside;
        }
    }
    auto* panel = selectZone(f, zone);
    require(outside == 3 && panel->garrisonLabel.getText().find("1/1") != std::string::npos
                && panel->densityLabel.getText().find("1/3") != std::string::npos
                && panel->garrisonRoster.count == 1 && panel->garrisonRoster.entries[0].objectID == ids.front(),
            "industrial four: three safe exits or the real density1/capacity1 panel is wrong");
    record("density_industrial_four", "format=" + std::to_string(f.game->getLoadedSavegameVersion())
           + " assembled=3+1 loaded=4 inside=1 adjacent=3 live=4 unharmed=4 density_panel=1/3 garrison_panel=1/1 slots=1");
}

void checkGarrisonDensityBounded() {
    Fixture f("density_overflow_bounded");
    const std::array<Coord, 7> at{{Coord(8, 20), Coord(24, 20), Coord(40, 20),
                                 Coord(8, 40), Coord(16, 40), Coord(24, 40), Coord(32, 40)}};
    std::array<ZoneStructure*, 7> zones{};
    std::array<Uint32, 7> zoneIDs{};
    std::array<std::vector<Uint32>, 7> crews;
    for(size_t i = 0; i < zones.size(); ++i) {
        zones[i] = f.zone(f.own, Structure_ZoneIndustrial, at[i].x, at[i].y, i == 1 || i == 2 ? 2 : 1);
        zoneIDs[i] = zones[i]->getObjectID();
    }
    for(size_t i = 0; i < zones.size(); ++i)
        crews[i] = enterLegalCrew(f, zones[i], i == 1 || i == 2 ? 2 : 1);
    for(size_t i = 0; i < 3; ++i) zones[i]->setStartingLevel(0);
    for(int y = 19; y <= 22; ++y) for(int x = 7; x <= 10; ++x) {
        if(x >= 8 && x <= 9 && y >= 20 && y <= 21) continue;
        currentGameMap->getTile(x, y)->setType(Terrain_SpiceBloom);
    }
    const auto zone = [&](size_t i) {
        auto* result = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(zoneIDs[i]));
        require(result != nullptr, "density budget: a source disappeared across native reload");
        return result;
    };
    const auto expectCrew = [&](size_t i, size_t remaining) {
        const auto* source = zone(i);
        require(source->getGarrisonSize() == static_cast<int>(remaining)
                    && std::equal(source->getGarrison().begin(), source->getGarrison().end(), crews[i].begin()),
                "density budget: one global newest-first exit was not respected");
        for(size_t j = 0; j < crews[i].size(); ++j) {
            const auto* unit = densityCrewUnit(*f.game, crews[i][j]);
            require(unit->getHealth() == unit->getMaxHealth() && hidden(unit) == (j < remaining),
                    "density budget: an occupant was injured, reordered or lost");
            if(j >= remaining)
                require(unit->isActive() && !unit->isPickedUp() && unit->getLocation().isValid(),
                        "density budget: an exited occupant is not alive on the map");
        }
    };
    const std::string checkpoint = gOut + "/zone-density-budget.dls";
    reloadNative(f, checkpoint);
    Uint32 previousChurnID = zoneIDs.back();
    // Add a newer pending source and create/destroy a structure every cycle. Neither may
    // preempt the two older eligible sources, even with the oldest source wholly blocked.
    for(size_t tick = 1; tick <= 4; ++tick) {
        zone(tick + 2)->setStartingLevel(0);
        auto* churn = f.zone(f.own, Structure_ZoneResidential, 48, 40, 0);
        require(churn->getObjectID() > previousChurnID,
                "density budget: saved object-ID allocation did not remain monotonic");
        previousChurnID = churn->getObjectID();
        churn->destroy();
        const Uint32 before = f.game->getGameCycleCount();
        f.game->updateGameState();
        expectCrew(0, 1);
        expectCrew(1, tick < 2 ? 2 - tick : 0);
        expectCrew(2, tick <= 2 ? 2 : 4 - tick);
        for(size_t i = 3; i < crews.size(); ++i) expectCrew(i, 1);
        reloadNative(f, checkpoint);
        require(f.game->getGameCycleCount() == before + 1,
                "density budget: native reload did not retain the scheduling cycle");
    }
    currentGameMap->getTile(8, 19)->setType(Terrain_Rock);
    f.game->updateGameState();
    expectCrew(0, 0);
    for(size_t i = 3; i < crews.size(); ++i) expectCrew(i, 1);
    // The blocked source makes progress immediately when safe; every newer finite backlog
    // then drains in stable ID order, one real on-map exit per cycle.
    for(size_t next = 3; next < crews.size(); ++next) {
        f.game->updateGameState();
        for(size_t i = 0; i < crews.size(); ++i) expectCrew(i, i <= next ? 0 : 1);
    }
    record("density_overflow_bounded",
           "live=9 unharmed=9 outside=9 ticks=9 max_overflow_exits_per_tick=1 blocked_skipped=1"
           " newly_pending_sources=4 structure_churn=4 native_loads=5 stable_saved_cycle=1 newest_first=1");
}

void checkHospitalGarrisons() {
    // Stefan: "make hospitals not be garrisoned", whatever their underlying type/density.
    int refused = 0;
    for(const int item : {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial}) {
        for(int density = 0; density <= 3; ++density) {
            Fixture f("hospital_no_garrison");
            auto* hospital = f.zone(f.own, item, 24, 24, density);
            hospital->setCivicOverlay(ZoneStructure::CivicOverlay::Hospital);
            auto* visitor = f.unit(f.own, Unit_Soldier, 23, 24);
            require(hospital->getGarrisonCapacity() == 0 && !hospital->mayEnterGarrison(visitor),
                    "hospital: a type/density combination offered a garrison place");
            require(captureByPlayer(f, {visitor}, hospital) == 1, "hospital: Capture button did not queue the actual trial");
            f.run(1);
            require(!hospital->isGarrisoned() && visitor->isActive() && !visitor->isPickedUp()
                        && visitor->getHealth() == visitor->getMaxHealth(),
                    "hospital: a healthy visitor entered, disappeared or was injured");
            auto* panel = selectZone(f, hospital);
            require(panel->garrisonRoster.count == 0 && !panel->evacuateButton.isVisible(),
                    "hospital: the empty Hospital panel displayed a garrison");
            ++refused;
        }
    }
    require(refused == 12, "hospital: an R/C/I density boundary was not exercised");
    Fixture f("hospital_legacy_garrison");
    auto* hospital = f.zone(f.own, Structure_ZoneResidential, 24, 24, 3);
    hospital->setCivicOverlay(ZoneStructure::CivicOverlay::Hospital);
    auto* donor = f.zone(f.own, Structure_ZoneCommercial, 34, 24, 2);
    const auto ids = enterLegalCrew(f, donor, 2);
    const Uint32 hospitalID = hospital->getObjectID();
    // Only the serialized legacy layout is assembled: both IDs first entered a legal shelter
    // by Capture. Normal admission can never put either one in the Hospital.
    assembleLegacyLayout(hospital, donor);
    auto& care = f.game->getCitySimulation()->hospitalCare();
    care.setOverlays({{hospitalID, static_cast<uint8_t>(ZoneStructure::CivicOverlay::Hospital)}});
    care.setOverlayDays({{hospitalID, 1}});
    care.houseChanges(f.own->getHouseID()) = {1, 1};
    f.game->getCitySimulation()->setCityEffectsEnabled(true);
    reloadNative(f, gOut + "/hospital-legacy-garrison.dls");
    hospital = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(hospitalID));
    require(hospital && hospital->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital
                && hospital->getGarrisonCapacity() == 0 && hospital->getGarrison() == ids,
            "hospital: native load lost the Hospital overlay or its legacy occupant IDs");
    for(int remaining : {1, 0}) {
        f.game->updateGameState();
        require(hospital->getGarrisonSize() == remaining,
                "hospital: loaded crew did not use the safe one-exit-per-cycle capacity recovery");
        for(const Uint32 id : ids) {
            const auto* unit = densityCrewUnit(*f.game, id);
            require(unit->getHealth() == unit->getMaxHealth(), "hospital: legacy recovery injured an occupant");
        }
    }
    for(const Uint32 id : ids) {
        const auto* unit = densityCrewUnit(*f.game, id);
        require(unit->isActive() && !unit->isPickedUp(), "hospital: a legacy occupant remained hidden");
    }
    record("hospital_no_garrison", "type_density_refusals=12 capacity=0 loaded_legacy=2"
           " after_tick1=1 after_tick2=0 live=2 unharmed=2 safe_capacity_recovery=1");
}
