// Included inside ZoneGarrisonProbe after the redevelopment/UI helpers.

void checkOccupantShelter() {
    Fixture f("occupant_shelter");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* zone = f.zone(f.own, Structure_ZoneCommercial, 24, 24, 2);
    const auto units = playerGarrison(f, zone, Coord(22, 24));
    for(auto* unit : units) unit->handleDamage(4, NONE_ID, nullptr);
    const FixPoint soldier = units[0]->getHealth(), trooper = units[1]->getHealth();
    const FixPoint building = zone->getHealth();
    zone->handleDamage(30, NONE_ID, f.enemy);
    require(zone->getHealth() == building - 30 && zone->getGarrisonSize() == 2
                && units[0]->getHealth() == soldier && units[1]->getHealth() == trooper,
            "occupant_shelter: an actual 30-HP building hit hurt an occupant");
    for(int i = 0; i < 10; ++i) zone->handleDamage(1, NONE_ID, f.enemy);
    require(zone->getHealth() == building - 40
                && zone->getGarrisonSize() == 2 && units[0]->getHealth() == soldier && units[1]->getHealth() == trooper,
            "occupant_shelter: real chip damage hurt the protected occupants");
    f.game->gameInitSettings.gameType = GameType::CustomGame;
    f.game->gameType = GameType::CustomGame;
    f.game->gameInitSettings.gameOptions.immortalHumanPlayer = true;
    require(f.game->localHumanImmortalityApplies(),
            "occupant_shelter: the zero-loss arm did not enable single-player immunity");
    zone->handleDamage(100000, NONE_ID, f.enemy);
    require(zone->getHealth() == building - 40 && zone->getGarrisonSize() == 2
                && units[0]->getHealth() == soldier && units[1]->getHealth() == trooper,
            "occupant_shelter: a hit causing no actual building loss hurt the garrison");
    record("occupant_shelter", "actual_building_loss=40 each_occupant_loss=0 one_hp_hits=10 zero_loss_hit=0 infantry=2->2");
}

void checkGarrisonNoHealing() {
    // Stefan: "infantry do not heal in buildings. remove that feature".
    Fixture f("garrison_no_healing");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    f.own->producedPower = 10000;
    f.own->setAutoRepairEnabled(false);
    auto* zone = f.zone(f.own, Structure_ZoneResidential, 24, 24, 2);
    const auto units = playerGarrison(f, zone, Coord(22, 24));
    zone->setHealth(zone->getMaxHealth() * 4 / 5);
    zone->repairing = false;
    zone->foundationDegrades = false;
    for(auto* unit : units) unit->setHealth(1);
    const int halfMinute = MILLI2CYCLES(30000);
    const FixPoint building = zone->getHealth();
    for(int i = 0; i < halfMinute; ++i) {
        f.game->updateGameState();
        if(zone->getGarrisonSize() != 2 || !hidden(units[0]) || !hidden(units[1])
                || units[0]->getHealth() != 1 || units[1]->getHealth() != 1)
            require(false, "garrison_no_healing: a normal game cycle healed or lost a sheltered occupant");
    }
    require(zone->getHealth() == building, "garrison_no_healing: the fixture unexpectedly repaired its building");
    zone->handleDamage(30, NONE_ID, f.enemy);
    for(int i = 0; i < halfMinute; ++i) {
        f.game->updateGameState();
        if(zone->getGarrisonSize() != 2 || units[0]->getHealth() != 1 || units[1]->getHealth() != 1)
            require(false, "garrison_no_healing: occupants gained HP over time or lost HP to a building hit");
    }
    zone->setHealth(zone->getMaxHealth());
    f.game->updateGameState();
    require(units[0]->getHealth() == 1 && units[1]->getHealth() == 1,
            "garrison_no_healing: restoring the building healed its occupants");
    playerEvacuate(f, zone, units);
    f.run(5);
    require(units[0]->getHealth() == 1 && units[1]->getHealth() == 1 && !zone->isGarrisoned(),
            "garrison_no_healing: leaving changed retained occupant HP");
    const std::string config = gOut + "/garrison-retired-heal-setting.ini";
    { std::ofstream file(config); file << "[Map Settings]\nGarrisonHealTime = 30\nGarrisonCollapseDamagePercent = 33\n"; }
    ObjectData first;
    first.loadFromINIFile(config, false, false);
    { std::ofstream file(config); file << "[Map Settings]\nGarrisonHealTime = 90\nGarrisonCollapseDamagePercent = 33\n"; }
    ObjectData second;
    second.loadFromINIFile(config, false, false);
    require(first.garrisonCollapseDamagePercent == 33 && second.garrisonCollapseDamagePercent == 33
                && first.getEffectiveHash() == second.getEffectiveHash(),
            "garrison_no_healing: an obsolete mod healing key still changes effective gameplay data");
    const auto hash = second.getEffectiveHash();
    second.garrisonCollapseDamagePercent = 34;
    require(second.getEffectiveHash() != hash,
            "garrison_no_healing: collapse damage tuning does not change the multiplayer data hash");
    record("garrison_no_healing", "seconds=60 soldier_hp=1 trooper_hp=1 infantry=2->2 healed=0 interior_loss=0"
           " building_restored_healing=0 after_exit_healing=0 retired_ini_rate_ignored=1 collapse_tunable=1");
}

void checkChipDamageSurvival() {
    Fixture f("chip_damage_survival");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* zone = f.zone(f.own, Structure_ZoneCommercial, 24, 24, 2);
    std::vector<UnitBase*> units{f.unit(f.own, Unit_Trooper, 22, 24), f.unit(f.own, Unit_Trooper, 22, 25)};
    require(captureByPlayer(f, units, zone) == 2, "chip_damage_survival: Capture did not order both Troopers");
    require(f.runUntil(40, [&] { return zone->getGarrisonSize() == 2; }), "chip_damage_survival: Troopers did not enter");
    const int max = units[0]->getMaxHealth();
    const int hits = 10 * max;
    for(int hit = 0; hit < hits; ++hit) {
        // Exercise actual building damage repeatedly without adding unrelated deployment hazards.
        zone->setHealth(zone->getMaxHealth());
        zone->handleDamage(1, NONE_ID, f.enemy);
        require(zone->getHealth() == zone->getMaxHealth() - 1 && zone->getGarrisonSize() == 2
                    && units[0]->getHealth() == max && units[1]->getHealth() == max,
                "chip_damage_survival: a repaired building accumulated damage against a sheltered occupant");
    }
    require(hidden(units[0]) && hidden(units[1]), "chip_damage_survival: a surviving occupant left shelter");
    record("chip_damage_survival", "actual_one_hp_hits=" + std::to_string(hits)
           + " occupant_loss=0 infantry=2->2 hidden_living=2");
    auto* nearRuin = f.zone(f.own, Structure_ZoneIndustrial, 36, 24, 2);
    const auto survivors = playerGarrison(f, nearRuin, Coord(34, 24));
    const FixPoint a = survivors[0]->getHealth(), b = survivors[1]->getHealth();
    nearRuin->handleDamage(nearRuin->getHealth().floor() - 1, NONE_ID, f.enemy);
    require(nearRuin->getHealth() == 1 && nearRuin->getGarrisonSize() == 2
                && survivors[0]->getHealth() == a && survivors[1]->getHealth() == b,
            "chip_damage_survival: damage to a nearly destroyed building reached its occupants");
    record("nearly_destroyed", "building_hp=1/200 infantry=2->2 occupant_loss=0");
}

void checkGarrisonPartialEvacuation() {
    Fixture f("partial_evacuation");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
    // Three real entrants include a dead first occupant, an earlier Trooper and a later Soldier.
    auto* zone = f.zone(f.enemy, Structure_ZoneCommercial, 24, 24, 3);
    std::vector<UnitBase*> units;
    for(int i = 0; i < 3; ++i) {
        auto* unit = f.unit(f.own, i == 2 ? Unit_Soldier : Unit_Trooper, 22, 24 + i);
        units.push_back(unit);
        f.capture(unit, zone);
        require(f.runUntil(20, [&] { return zone->getGarrisonSize() == i + 1; }),
                "partial_evacuation: a real capture order did not enter");
    }
    for(auto* unit : units) {
        unit->handleDamage(4, NONE_ID, nullptr);
        f.game->updateGameState();
    }
    for(int i = 0; i < 17; ++i) f.game->updateGameState();
    const auto occupants = zone->getGarrison();
    require(occupants.size() == 3, "partial_evacuation: the density-3 crew did not actually enter");
    auto* dead = dynamic_cast<UnitBase*>(f.game->getObjectManager().getObject(occupants[0]));
    dead->handleDamage(dead->getMaxHealth(), NONE_ID, nullptr);
    const int deployed = zone->evacuateGarrison(false, 1);
    require(deployed == 1 && zone->getGarrison() == std::vector<Uint32>{occupants[2]}
                && zone->getOwner() == f.own && zone->getGarrisonOriginalOwner() == f.enemy->getHouseID(),
            "partial_evacuation: KEEP did not prefer the later Soldier over the first live Trooper");
    require(dead->getHealth() <= 0 && dead->isActive() && dead->isVisible() && !dead->isPickedUp()
                && currentGameMap->tileExists(dead->getLocation()),
            "partial_evacuation: a dead first occupant consumed KEEP or remained a hidden casualty");
    require(zone->evacuateGarrison() == 1 && !zone->isGarrisoned() && zone->getOwner() == f.enemy,
            "partial_evacuation: default KEEP=0 did not empty and return the captured zone");
    f.game->updateGameState();
    require(!f.alive(occupants[0]), "partial_evacuation: the dead occupant skipped ordinary unit removal");
    auto* ruin = f.zone(f.own, Structure_ZoneIndustrial, 36, 24, 2);
    const auto ejected = playerGarrison(f, ruin, Coord(34, 24));
    const std::array<FixPoint, 2> health{ejected[0]->getHealth(), ejected[1]->getHealth()};
    // Stefan's density=capacity rule: KEEP equal to this density-2 ruin's full capacity would
    // retain both occupants if destruction obeyed it.
    require(ruin->getGarrisonCapacity() == 2, "partial_evacuation: the density-2 ruin does not hold two");
    require(ruin->evacuateGarrison(true, ruin->getGarrisonCapacity()) == 2 && !ruin->isGarrisoned(),
            "partial_evacuation: destruction obeyed KEEP instead of ejecting everyone");
    for(size_t i = 0; i < ejected.size(); ++i) {
        const int injury = static_cast<int>((int64_t{ejected[i]->getMaxHealth()}
            * f.game->objectData.garrisonCollapseDamagePercent + 99) / 100);
        require(ejected[i]->getHealth() == health[i] - injury && ejected[i]->isVisible()
                    && ejected[i]->isActive() && !ejected[i]->isPickedUp(),
                "partial_evacuation: destruction did not use ordinary damage after deployment");
    }
    ruin->destroy();
    record("partial_evacuation", "keep=1 retained_later_soldier=1 dead_consumed_keep=0 departed=1"
           " default_keep=0 returned=1 destruction_ignores_keep=1");
}

void checkGarrisonCollapse() {
    Fixture f("garrison_collapse");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    require(f.game->objectData.garrisonCollapseDamagePercent == 50,
            "garrison_collapse: default collapse damage is not 50 percent");
    f.game->objectData.data[Unit_Trooper][f.own->getHouseID()].hitpoints = 91;
    auto* zone = f.zone(f.own, Structure_ZoneCommercial, 24, 24, 2);
    std::vector<UnitBase*> units{f.unit(f.own, Unit_Trooper, 22, 24), f.unit(f.own, Unit_Trooper, 22, 25)};
    require(captureByPlayer(f, units, zone) == 2
                && f.runUntil(20, [&] { return zone->getGarrisonSize() == 2; }),
            "garrison_collapse: both real capture orders did not enter");
    const int injury = (units[0]->getMaxHealth() + 1) / 2;
    require(units[0]->getMaxHealth() == 91 && injury == 46,
            "garrison_collapse: odd maximum HP did not exercise upward rounding");
    units[0]->handleDamage(units[0]->getMaxHealth() - injury, NONE_ID, nullptr);
    auto* standingDead = f.unit(f.own, Unit_Trooper, 48, 48);
    auto* standingLive = f.unit(f.own, Unit_Trooper, 49, 48);
    standingDead->handleDamage(standingDead->getMaxHealth() - injury, NONE_ID, nullptr);
    const std::array<Uint32, 2> ids{units[0]->getObjectID(), units[1]->getObjectID()};
    const Uint32 standingDeadID = standingDead->getObjectID(), zoneID = zone->getObjectID();
    const Coord standingDeath = standingDead->getLocation();
    // Friendly automatic relocation can put our soldiers inside an ally's building.
    // Exercise the same ownership boundary without changing the casualty's owner.
    zone->transferOwnership(f.ally, false);
    const size_t explosions = f.game->getExplosionList().size();
    zone->handleDamage(100000, NONE_ID, f.enemy);
    require(zone->getHealth() == 0 && zone->getGarrisonSize() == 2
                && units[0]->getHealth() == injury && units[1]->getHealth() == 91,
            "garrison_collapse: a lethal building hit hurt soldiers before they were ejected");
    standingDead->handleDamage(injury, NONE_ID, nullptr);
    standingLive->handleDamage(injury, NONE_ID, nullptr);
    require(!zone->update() && !f.alive(zoneID) && f.game->getExplosionList().size() > explosions,
            "garrison_collapse: the actual destruction path produced no building explosions");
    const size_t spawnedExplosions = f.game->getExplosionList().size() - explosions;
    const Coord occupantDeath = units[0]->getLocation();
    require(units[0]->getHealth() == standingDead->getHealth() && units[0]->getHealth() == 0
                && units[0]->isVisible() && units[0]->isActive() && !units[0]->isPickedUp()
                && currentGameMap->tileExists(occupantDeath),
            "garrison_collapse: the wounded occupant was resurrected or its normal death stayed hidden");
    require(units[1]->getHealth() == standingLive->getHealth() && units[1]->getHealth() == 45
                && units[1]->isVisible() && units[1]->isActive() && !units[1]->isPickedUp(),
            "garrison_collapse: collapse damage differs from the identical ordinary standing-unit hit");
    const auto& messages = f.game->pInterface->newsticker.messages;
    require(messages.size() == 1 && messages.front().find("Garrison casualties") != std::string::npos,
            "garrison_collapse: our soldier dying in an ally's building produced no owner casualty message");
    f.game->updateGameState();
    require(!f.alive(ids[0]) && !f.alive(standingDeadID) && f.alive(ids[1]),
            "garrison_collapse: ordinary unit removal did not match the standing-unit control");
    auto normalDeathsAt = [](const Coord& at) {
        int count = 0;
        for(const auto& dead : currentGameMap->getTile(at)->deadUnits)
            if(dead.type == DeadUnit_Infantry) ++count;
        return count;
    };
    require(normalDeathsAt(occupantDeath) == 1 && normalDeathsAt(standingDeath) == 1,
            "garrison_collapse: occupant/control did not create the same normal on-map infantry death animation");
    record("garrison_collapse", "interior_loss=0 collapse_percent=50 max_hp=91 injury=46 explosions="
           + std::to_string(spawnedExplosions)
           + " occupant_normal_death=1 standing_normal_death=1 survivor_hp=45 friendly_building_ticker=1");
}

void checkGarrisonLegacyHealth() {
    // Stefan: "infantry do not heal in buildings. remove that feature".
    Fixture f("garrison_legacy_health");
    f.game->getCitySimulation()->setCityEffectsEnabled(false);
    auto* zone = f.zone(f.own, Structure_ZoneCommercial, 24, 24, 2);
    const auto units = playerGarrison(f, zone, Coord(22, 24));
    for(auto* unit : units) unit->handleDamage(4, NONE_ID, nullptr);
    const Uint32 version = f.game->loadedSavegameVersion;
    constexpr Uint32 sentinel = 0x47534c54;
    const std::array<Uint32, 7> legacyVersions{{9905, 9906, 9907, 9909, 9910, 9911,
        SAVEGAMEVERSION_ZONE_GARRISON_NO_AUTO_RETREAT - 1}};
    const size_t legacyCount = legacyVersions.back() > 9911 ? legacyVersions.size() : legacyVersions.size() - 1;
    for(size_t index = 0; index < legacyCount; ++index) {
        const Uint32 legacy = legacyVersions[index];
        OMemoryStream old;
        old.open();
        zone->StructureBase::save(old);
        old.writeUint8(static_cast<uint8_t>(zone->getZoneType()));
        DuneCity::ResidentialPopulation::write(old, zone->getResidentialPopulation());
        old.writeUint32Vector(zone->getGarrison());
        old.writeUint32(NONE_ID);
        old.writeSint32(7);
        old.writeSint32(-1);
        for(size_t i = 0; legacy < SAVEGAMEVERSION_ZONE_GARRISON_NO_HEAL && i < units.size(); ++i) {
            if(legacy < SAVEGAMEVERSION_ZONE_GARRISON_SHELTER)
                old.writeSint64(static_cast<int64_t>(i + 1) << 32);
            old.writeUint64(17 + i); // Nonzero historical healing state is deliberately discarded.
        }
        const bool attempted = legacy >= SAVEGAMEVERSION_ZONE_GARRISON_SHELTER;
        if(attempted) old.writeBool(true);
        old.writeUint32(sentinel);
        f.game->loadedSavegameVersion = legacy;
        IMemoryStream input(old.getData(), old.getDataLength());
        {
            CommercialZone restored(input);
            require(restored.getGarrison() == zone->getGarrison()
                        && input.readUint32() == sentinel && input.getRemainingLength() == 0,
                    "garrison_legacy_health: retired health/latch bytes displaced occupants or the following record");
            OMemoryStream modern;
            modern.open();
            restored.save(modern);
            modern.writeUint32(sentinel);
            const size_t retiredHealth = legacy < SAVEGAMEVERSION_ZONE_GARRISON_NO_HEAL
                ? (legacy < SAVEGAMEVERSION_ZONE_GARRISON_SHELTER ? 16 : 8) * units.size() : 0;
            require(modern.getDataLength() + retiredHealth + (attempted ? 1 : 0) == old.getDataLength(),
                    "garrison_legacy_health: the new save retained obsolete health or retreat-latch bytes");
            f.game->loadedSavegameVersion = SAVEGAMEVERSION;
            IMemoryStream modernInput(modern.getData(), modern.getDataLength());
            CommercialZone reloaded(modernInput);
            require(reloaded.getGarrison() == restored.getGarrison()
                        && modernInput.readUint32() == sentinel && modernInput.getRemainingLength() == 0,
                    "garrison_legacy_health: the new no-retreat save lost exact stream alignment");
        }
    }
    f.game->objectData.garrisonCollapseDamagePercent = 37;
    f.game->objectData.applyInfantryBalanceVariant(f.own->getHouseID(), 6);
    OMemoryStream data;
    data.open();
    f.game->objectData.save(data);
    const std::string encoded(data.getData(), data.getDataLength());
    require(encoded.size() > NUM_HOUSES + sizeof(Sint32),
            "garrison_legacy_health: missing collapse/selector suffix");
    const size_t prefix = encoded.size() - NUM_HOUSES - sizeof(Sint32);
    for(const Uint32 loadedVersion : {Uint32{9905}, Uint32{9906}, Uint32{9907}, Uint32{9909}, Uint32{9910}, Uint32{9911}}) {
        OMemoryStream oldTail;
        oldTail.open();
        if(loadedVersion < SAVEGAMEVERSION_ZONE_GARRISON_NO_HEAL) oldTail.writeSint32(31);
        if(loadedVersion >= SAVEGAMEVERSION_ZONE_GARRISON_SHELTER) oldTail.writeSint32(37);
        if(loadedVersion >= SAVEGAMEVERSION_INFANTRY_BALANCE)
            for(int h = 0; h < NUM_HOUSES; ++h)
                oldTail.writeUint8(f.game->objectData.getInfantryBalanceVariant(h));
        oldTail.writeUint32(sentinel);
        std::string projected = encoded.substr(0, prefix);
        projected.append(oldTail.getData(), oldTail.getDataLength());
        f.game->loadedSavegameVersion = loadedVersion;
        IMemoryStream input(projected.data(), projected.size());
        ObjectData restored;
        restored.load(input);
        require(restored.garrisonCollapseDamagePercent == (loadedVersion >= SAVEGAMEVERSION_ZONE_GARRISON_SHELTER ? 37 : 50),
                "garrison_legacy_health: discarding an old healing rate displaced collapse tuning");
        for(int h = 0; h < NUM_HOUSES; ++h)
            require(restored.getInfantryBalanceVariant(h)
                        == (loadedVersion >= SAVEGAMEVERSION_INFANTRY_BALANCE && h == f.own->getHouseID() ? 6 : 0),
                    "garrison_legacy_health: selectors shifted or old saves gained a selector");
        require(input.readUint32() == sentinel && input.getRemainingLength() == 0,
                "garrison_legacy_health: versioned ObjectData lost exact sentinel/EOF alignment");
        OMemoryStream clean;
        clean.open();
        restored.save(clean);
        require(clean.getDataLength() == encoded.size(),
                "garrison_legacy_health: new ObjectData still contains the removed healing-rate field");
    }
    {
        // Only 9923 saved each structure's last-hit cycle, at the end of the StructureBase record, for the
        // removed AI repair hold (Stefan: "i dont think we need the repair rule if we just dont build under
        // fire"). It is read and discarded; the resave has the current layout without it.
        OMemoryStream base;
        base.open();
        zone->StructureBase::save(base);
        OMemoryStream current;
        current.open();
        zone->save(current);
        require(base.getDataLength() < current.getDataLength(),
                "garrison_legacy_health: the zone record does not start with its StructureBase record");
        OMemoryStream old;
        old.open();
        for(size_t i = 0; i < current.getDataLength(); ++i) {
            if(i == base.getDataLength()) old.writeUint32(4321); // the retired last-hit cycle
            old.writeUint8(static_cast<Uint8>(current.getData()[i]));
        }
        old.writeUint32(sentinel);
        f.game->loadedSavegameVersion = SAVEGAMEVERSION_STRUCTURE_LAST_HIT;
        IMemoryStream input(old.getData(), old.getDataLength());
        CommercialZone restored(input);
        require(restored.getGarrison() == zone->getGarrison()
                    && input.readUint32() == sentinel && input.getRemainingLength() == 0,
                "garrison_legacy_health: a 9923 last-hit cycle displaced occupants or the following record");
        OMemoryStream modern;
        modern.open();
        restored.save(modern);
        require(modern.getDataLength() == current.getDataLength(),
                "garrison_legacy_health: the new save retained the 9923 last-hit cycle");
    }
    f.game->loadedSavegameVersion = version;
    record("garrison_legacy_health", "old_versions=9905,9906,9907,9909,9910,9911,last_pre_no_retreat"
           " clean_save=" + std::to_string(SAVEGAMEVERSION)
           + " health_debt=discarded_not_saved old_latch=discarded_not_saved"
           " zone_latch_bytes_removed=1 object_data_retired_bytes=4 last_hit_9923=discarded_not_saved"
           " alignment=preserved");
}


std::string saveThroughPlayerDialog(Fixture& f, const std::string& basename) {
    SDL_KeyboardEvent key{};
    key.type = SDL_KEYDOWN;
    key.keysym.sym = SDLK_ESCAPE;
    f.game->handleKeyInput(key);
    auto* menu = dynamic_cast<InGameMenu*>(f.game->pInGameMenu.get());
    require(menu != nullptr, "civic_save: Escape did not open the game menu");
    press(menu->saveGameButton);
    menu->processChildWindowOpenCloses();
    auto* dialog = dynamic_cast<LoadSaveWindow*>(menu->pChildWindow);
    require(dialog != nullptr, "civic_save: the Save Game button did not open its dialog");
    dialog->saveName.setText(basename);
    const std::string path = dialog->getDirectory() + basename + ".dls";
    press(dialog->okButton);
    menu->processChildWindowOpenCloses();
    require(existsFile(path), "civic_save: the Save dialog callback did not write a save");
    return path;
}

void checkGarrisonCivicSave() {
    for(const auto overlay : {ZoneStructure::CivicOverlay::Hospital, ZoneStructure::CivicOverlay::Church}) {
        Fixture f("civic_save");
        auto* sim = f.game->getCitySimulation();
        sim->setCityEffectsEnabled(false);
        f.game->objectData.garrisonCollapseDamagePercent = 33;
        auto* zone = f.zone(f.own, Structure_ZoneResidential, 24, 24, 2);
        auto* civic = f.zone(f.own, Structure_ZoneResidential, 36, 24, 2);
        civic->setCivicOverlay(overlay);
        require(!civic->hasCityPower(), "civic_save: the round-trip did not exercise an unpowered civic lot");
        const auto units = playerGarrison(f, zone, Coord(22, 24));
        for(auto* unit : units) unit->setHealth(unit->getMaxHealth() - 4);
        for(int i = 0; i < 17; ++i) f.game->updateGameState();
        // Stefan: "at 10% they stay till building blows up": native save/load must retain
        // the originals even with a free civic shelter nearby and the source at one HP.
        zone->foundationDegrades = false;
        zone->repairing = false;
        zone->setHealth(10);
        zone->handleDamage(9, NONE_ID, f.enemy);
        const auto occupants = zone->getGarrison();
        std::array<FixPoint, DuneCity::ZoneGarrison::kMaxCapacity> health{};
        for(size_t i = 0; i < occupants.size(); ++i)
            health[i] = f.game->getObjectManager().getObject(occupants[i])->getHealth();
        const Uint32 id = zone->getObjectID();
        const Uint32 civicID = civic->getObjectID();
        const int zonePopulation = zone->getResidentialPopulation();
        const int civicPopulation = civic->getResidentialPopulation();
        const int taxBase = DuneCity::getStructureTaxBaseEighths(zone, lotDensity(zone))
            + DuneCity::getStructureTaxBaseEighths(civic, lotDensity(civic));
        const auto& beforeCity = sim->getHouseState(f.own->getHouseID());
        const std::array<int, 6> demandState{beforeCity.resValve, beforeCity.comValve, beforeCity.indValve,
            beforeCity.prevResPop, beforeCity.prevComPop, beforeCity.prevIndPop};
        sim->hospitalCare().setOverlays({{civicID, static_cast<uint8_t>(overlay)}});
        sim->hospitalCare().setOverlayDays({{civicID, 1}});
        sim->hospitalCare().houseChanges(f.own->getHouseID()) = {1, 1};
        sim->setCityEffectsEnabled(true);
        const std::string path = saveThroughPlayerDialog(f, "garrison-civic-" + std::to_string(static_cast<int>(overlay)));
        f.game.reset();
        currentGame = nullptr;
        f.game = std::make_unique<Game>();
        currentGame = f.game.get();
        f.game->bReplay = true;
        f.game->initGame(GameInitSettings(path));
        f.game->bReplay = false;
        f.game->initializeGameLoop();
        f.own = f.game->getHouse(HOUSE_ATREIDES);
        f.enemy = f.game->getHouse(HOUSE_HARKONNEN);
        f.ally = f.game->getHouse(HOUSE_ORDOS);
        zone = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(id));
        civic = dynamic_cast<ZoneStructure*>(f.game->getObjectManager().getObject(civicID));
        require(zone && zone->getGarrison() == occupants && zone->getCivicOverlay() == ZoneStructure::CivicOverlay::None
                    && lotDensity(zone) == 2 && civic && civic->getCivicOverlay() == overlay && lotDensity(civic) == 2,
                "civic_save: reload changed the occupied eligible lot, its occupants or the separate civic lot");
        require(zone->getResidentialPopulation() == zonePopulation && civic->getResidentialPopulation() == civicPopulation,
                "civic_save: loading advanced population growth/decline on a saved lot");
        const auto& loadedCity = f.game->getCitySimulation()->getHouseState(f.own->getHouseID());
        require(loadedCity.resPop == zonePopulation + civicPopulation && loadedCity.taxBaseEighths == taxBase,
                "civic_save: load reconciliation did not rebuild the unchanged lots' population and tax census");
        require((std::array<int, 6>{loadedCity.resValve, loadedCity.comValve, loadedCity.indValve,
                    loadedCity.prevResPop, loadedCity.prevComPop, loadedCity.prevIndPop}) == demandState,
                "civic_save: loading advanced demand valves or previous-population history");
        require(f.game->getLoadedSavegameVersion() == SAVEGAMEVERSION
                    && f.game->objectData.garrisonCollapseDamagePercent == 33,
                "civic_save: no-retreat save or collapse tuning did not survive save/load");
        std::vector<UnitBase*> loaded;
        for(size_t i = 0; i < occupants.size(); ++i) {
            auto* unit = dynamic_cast<UnitBase*>(f.game->getObjectManager().getObject(occupants[i]));
            require(unit && hidden(unit), "civic_save: a saved occupant lost its hiding state, id="
                    + std::to_string(occupants[i]));
            require(unit->getHealth() == health[i],
                    "civic_save: occupant HP changed, id=" + std::to_string(occupants[i])
                    + " expected_raw=" + std::to_string(health[i].getRawValue())
                    + " actual_raw=" + std::to_string(unit->getHealth().getRawValue()));
            loaded.push_back(unit);
        }
        auto* panel = selectZone(f, zone);
        // Stefan: "change the garrison size max to be in line with density - 3 for density 3 and down to 0".
        // The reloaded density-2 lot is full with its two original occupants.
        require(panel->garrisonLabel.isVisible() && panel->garrisonLabel.getText().find("2/2") != std::string::npos,
                "civic_save: loaded occupants exist but the player's garrison indicator disappeared");
        require(zone->getHealth() == 1, "civic_save: native load did not preserve the one-HP source");
        // Keep the following hit nonlethal; collapse injury is tested separately. Decay
        // flags are fixture controls rather than persisted building state.
        zone->foundationDegrades = false;
        zone->repairing = false;
        zone->setHealth(2);
        zone->handleDamage(1, NONE_ID, f.enemy);
        require(loaded[0]->getHealth() == health[0] && loaded[1]->getHealth() == health[1],
                "civic_save: building damage after reload reached sheltered occupants");
        checkFootprint(zone, 2);
        checkFootprint(civic, 2);
        // Stefan: "infantry do not heal in buildings. remove that feature".
        for(int cycle = 0; cycle < MILLI2CYCLES(1000); ++cycle) {
            f.game->updateGameState();
            if(loaded[0]->getHealth() != health[0] || loaded[1]->getHealth() != health[1])
                require(false, "civic_save: loading an old health rule restarted healing in a normal game cycle");
        }
        playerEvacuate(f, zone, loaded);
        record("civic_save", "overlay=" + std::to_string(static_cast<int>(overlay))
               + " infantry=2->2 interior_damage=0 healing=0 save=" + std::to_string(SAVEGAMEVERSION)
               + " source_health=1 automatic_departures=0 collapse_percent=33 ui_count=2/2 evacuated=2"
                 " load_redevelopment=0 census_preserved=1");
    }
}
