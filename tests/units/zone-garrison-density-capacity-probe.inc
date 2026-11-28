// Included after the real Capture widget/map-click and relocation helpers.
// Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
// Every entry uses the player's Capture button; every forced density change is reconciled
// by Game::updateGameState, preserving the ordinary relocation/arrival and save/load paths.

using DensityCrew = std::array<Uint32, DuneCity::ZoneGarrison::kMaxCapacity>;

UnitBase* densityCrewUnit(Game& game, Uint32 id) {
    auto* unit = dynamic_cast<UnitBase*>(game.getObjectManager().getObject(id));
    require(unit && unit->getHealth() > 0, "density capacity: an occupant was lost or killed");
    return unit;
}

DensityCrew enterDensityCrew(Fixture& f, ZoneStructure* zone) {
    std::vector<UnitBase*> crew;
    crew.reserve(5);
    const Coord at = zone->getLocation();
    for(int i = 0; i < 5; ++i)
        crew.push_back(f.unit(f.own, i % 2 ? Unit_Trooper : Unit_Soldier, at.x - 2, at.y - 2 + i));
    require(captureByPlayer(f, crew, zone) == 5, f.label + ": five Capture orders were not queued");
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == 5; }),
            f.label + ": the real density3 building did not hold five");
    DensityCrew ids{};
    std::copy(zone->getGarrison().begin(), zone->getGarrison().end(), ids.begin());
    for(const Uint32 id : ids) require(hidden(densityCrewUnit(*f.game, id)), f.label + ": entry did not hide a unit");
    return ids;
}

void checkGarrisonDensityLimits() {
    // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
    constexpr std::array<int, 4> expected{{0, 1, 3, 5}};
    int activations = 0;
    for(const int item : {Structure_ZoneResidential, Structure_ZoneCommercial, Structure_ZoneIndustrial}) {
        for(int density = 0; density <= 3; ++density) {
            Fixture f("density_limits");
            auto* zone = f.zone(f.own, item, 24, 24, density);
            if(density == 0 && item == Structure_ZoneResidential) zone->setResidentialPopulation(8);
            require(zone->getGarrisonCapacity() == expected[density], "density limits: live capacity is wrong");
            std::vector<UnitBase*> crew;
            crew.reserve(expected[density] + 1);
            for(int i = 0; i <= expected[density]; ++i)
                crew.push_back(f.unit(f.own, i % 2 ? Unit_Trooper : Unit_Soldier,
                                      density == 0 ? 23 : 20, density == 0 ? 24 : 21 + i));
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
                require(panel->garrisonLabel.getText().find(full) != std::string::npos,
                        "density limits: the real panel does not show the live capacity");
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
    auto* friendly = f.zone(f.ally, Structure_ZoneIndustrial, 34, 20, 2);
    const auto ids = enterDensityCrew(f, source);
    source->setStartingLevel(1);
    f.game->updateGameState();
    // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
    require(source->getGarrisonSize() == 1 && source->getGarrison().front() == ids.front(),
            "density overflow: the oldest occupant was not retained at density1");
    const auto* newest = densityCrewUnit(*f.game, ids.back());
    require(newest->getGarrisonRelocationTarget() == nearest->getObjectID()
                && newest->getHealth() == newest->getMaxHealth(),
            "density overflow: the newest occupant did not leave unharmed for the nearest one-slot shelter");
    for(size_t i = 1; i + 1 < ids.size(); ++i) {
        const auto* unit = densityCrewUnit(*f.game, ids[i]);
        require(unit->getGarrisonRelocationTarget() == friendly->getObjectID()
                    && unit->getHealth() == unit->getMaxHealth(),
                "density overflow: an excess occupant did not leave unharmed for friendly room");
    }
    require(f.runUntil(45, [&] { return nearest->getGarrisonSize() == 1 && friendly->getGarrisonSize() == 3; }),
            "density overflow: four actual walkers did not reach their shelters");
    require(nearest->getGarrison().front() == ids.back() && !houses->isGarrisoned()
                && friendly->getOwner() == f.ally && source->getGarrisonSize() == 1,
            "density overflow: zero-capacity houses were used or friendly ownership changed");
    for(const Uint32 id : ids) {
        const auto* unit = densityCrewUnit(*f.game, id);
        require(hidden(unit) && unit->getHealth() == unit->getMaxHealth(),
                "density overflow: relocation lost, injured or failed to hide an occupant");
    }
    require(source->getGarrisonSize() + nearest->getGarrisonSize() + friendly->getGarrisonSize() == 5,
            "density overflow: the 5→1+1+3 transition did not conserve infantry");
    record("density_overflow_shelters", "before=5 source=1 nearest=1 friendly=3 houses=0 live=5 newest_first=1 unharmed=5");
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
    require(source->getGarrisonSize() == 5 && source->getGarrisonCapacity() == 3,
            "density fallback: a blocked perimeter silently removed surplus occupants");
    for(const Uint32 id : ids) {
        const auto* unit = densityCrewUnit(*f.game, id);
        require(hidden(unit) && unit->getHealth() == unit->getMaxHealth(),
                "density fallback: a hazardous departure injured or exposed a crew member");
    }
    record("density_overflow_blocked", "before=5 inside=5 live=5 unharmed=5 pending=2");
    currentGameMap->getTile(24, 23)->setType(Terrain_Rock);
    for(const int density : {2, 1, 0}) {
        // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
        const int keep = density == 2 ? 3 : density == 1 ? 1 : 0;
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
        require(active + source->getGarrisonSize() == 5, "density fallback: infantry count was not conserved");
        record("density_overflow_adjacent", "density=" + std::to_string(density) + " inside="
               + std::to_string(source->getGarrisonSize()) + " outside=" + std::to_string(active) + " live=5 unharmed=5");
    }
}

void checkGarrisonDensityLegacySave() {
    const std::string path = gOut + "/zone-density-existing-layout.dls";
    Uint32 sourceID = NONE_ID;
    DensityCrew ids{};
    {
        Fixture f("density_legacy_save");
        auto* source = f.zone(f.own, Structure_ZoneIndustrial, 24, 24, 3);
        ids = enterDensityCrew(f, source);
        sourceID = source->getObjectID();
        // Recreate the old five-slot saved state before the next simulation tick.
        // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
        source->setStartingLevel(1);
        require(source->getGarrisonSize() == 5 && source->getGarrisonCapacity() == 1,
                "density legacy save: the old overfull state was not actually saved");
        require(f.game->saveGame(path), "density legacy save: native save failed");
    }
    pLocalPlayer = nullptr;
    pLocalHouse = nullptr;
    auto game = std::make_unique<Game>();
    currentGame = game.get();
    game->bReplay = true;
    game->initGame(GameInitSettings(path));
    game->bReplay = false;
    game->initializeGameLoop();
    game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* source = dynamic_cast<ZoneStructure*>(game->getObjectManager().getObject(sourceID));
    require(source && source->getGarrisonCapacity() == 1 && source->getGarrisonSize() == 5,
            "density legacy save: existing-format five-occupant data was rejected or lost");
    require(game->getLoadedSavegameVersion() == SAVEGAMEVERSION,
            "density legacy save: save format unexpectedly changed");
    game->updateGameState();
    require(source->getGarrisonSize() == 1 && source->getGarrison().front() == ids.front(),
            "density legacy save: the first native tick did not release newest surplus occupants");
    int active = 0;
    for(size_t i = 0; i < ids.size(); ++i) {
        const auto* unit = densityCrewUnit(*game, ids[i]);
        require(unit->getHealth() == unit->getMaxHealth(), "density legacy save: migration injured an occupant");
        if(i == 0) require(hidden(unit), "density legacy save: the oldest occupant was not retained");
        else {
            require(onMapBeside(unit, source, 2)
                        && blockDistance(unit->getLocation(), source->getClosestPoint(unit->getLocation())) <= 1.5_fix,
                    "density legacy save: an excess occupant stayed hidden");
            ++active;
        }
    }
    require(active == 4 && active + source->getGarrisonSize() == 5,
            "density legacy save: load/migration did not conserve all five units");
    record("density_legacy_save", "format=" + std::to_string(game->getLoadedSavegameVersion())
           + " loaded=5 inside=1 adjacent=4 live=5 unharmed=5");
    game.reset();
    currentGame = nullptr;
}

void checkGarrisonDensityIndustrialFour() {
    Fixture f("density_industrial_four");
    // Stefan's screenshot: Industrial density 1/3 held 4/5. His rule is "density 3 = 5,
    // density 2 = 3, density 1 = 1, density 0 (houses) = 0".
    auto* zone = f.zone(f.own, Structure_ZoneIndustrial, 24, 24, 3);
    std::vector<UnitBase*> crew;
    crew.reserve(4);
    for(int i = 0; i < 4; ++i) crew.push_back(f.unit(f.own, Unit_Trooper, 22, 23 + i));
    require(captureByPlayer(f, crew, zone) == 4,
            "industrial four: the real Capture button did not queue four Troopers");
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == 4; }),
            "industrial four: the four Troopers never actually entered");
    std::array<Uint32, 4> ids{};
    std::copy(zone->getGarrison().begin(), zone->getGarrison().end(), ids.begin());
    zone->setStartingLevel(1);
    f.game->updateGameState();
    require(zone->getGarrisonCapacity() == 1 && zone->getGarrisonSize() == 1
                && zone->getGarrison().front() == ids.front(),
            "industrial four: density1 did not keep exactly the oldest Trooper");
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
    record("density_industrial_four", "before=4 inside=1 adjacent=3 live=4 unharmed=4 density_panel=1/3 garrison_panel=1/1 slots=1");
}
