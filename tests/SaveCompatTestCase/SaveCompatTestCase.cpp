/*
 *  SaveCompatTestCase.cpp
 *
 *  Regression tests for savegame backward compatibility across the
 *  Num_ItemID expansion history:
 *    Dune Legacy 0.99.x  → 41 items
 *    DuneCity 1.0.0–1.0.7 → 48 items
 *    DuneCity 1.0.8–1.0.10 → 52 items
 *    DuneCity 1.0.11+ (9811) → self-describing (count in stream)
 */

#include <catch2/catch_all.hpp>
#include <data.h>
#include <DataTypes.h>
#include <Definitions.h>
#include <misc/SaveCompat.h>
#include <mod/ModInfo.h>
#include <SpiceIncome.h>
#include <GameInitSettings.h>
#include <misc/IMemoryStream.h>
#include <misc/OMemoryStream.h>

// ---------- constant checks ----------

TEST_CASE("Save compat: LEGACY_NUM_ITEM_ID_DUNELEGACY matches original Dune Legacy",
          "[save-compat][regression]") {
    REQUIRE(LEGACY_NUM_ITEM_ID_DUNELEGACY == 41);
}

TEST_CASE("Save compat: LEGACY_NUM_ITEM_ID_9810 matches v1.0.7 value",
          "[save-compat][regression]") {
    REQUIRE(LEGACY_NUM_ITEM_ID_9810 == 48);
}

TEST_CASE("Save compat: current Num_ItemID >= legacy",
          "[save-compat][regression]") {
    REQUIRE(Num_ItemID >= LEGACY_NUM_ITEM_ID_9810);
    REQUIRE(Num_ItemID >= LEGACY_NUM_ITEM_ID_DUNELEGACY);
}

TEST_CASE("Save compat: Tornie 546 IDs append without replacing city or legacy objects",
          "[save-compat][tornie]") {
    const int appended[] = {Unit_Troopers5, Unit_Infantry5, Structure_Doublefinery,
        Unit_FlameQuad, Unit_GasInfantry, Unit_FlameTrooper, Unit_EliteOrnithopter,
        Unit_RaiderQuad, Unit_RangedTank, Unit_SlowTank, Structure_Slowpost,
        Unit_CapacityHarvester, Unit_FastHarvester, Unit_TameSandworm};
    for(int index = 0; index < 14; ++index) REQUIRE(appended[index] == 74 + index);
    REQUIRE(Structure_Chemipost == 73);
    REQUIRE(Structure_ResearchLab == 88);
    REQUIRE(Structure_Park == 89);   // save 9888: appended after every earlier ID
    REQUIRE(Num_ItemID == 90);
    REQUIRE(isStructure(Structure_Doublefinery));
    REQUIRE(isStructure(Structure_Slowpost));
    REQUIRE_FALSE(isUnit(Structure_Slowpost));
    REQUIRE(isInfantryUnit(Unit_Infantry5));
    REQUIRE(isInfantryUnit(Unit_Troopers5));
    REQUIRE(isOrnithopterUnit(Unit_EliteOrnithopter));
    REQUIRE(isFlyingUnit(Unit_EliteOrnithopter));
    REQUIRE(isSandwormUnit(Unit_TameSandworm));
}

TEST_CASE("Save compat: SAVEGAMEVERSION is 9811 or higher",
          "[save-compat][regression]") {
    // 9852 adds the QuantBot army posture block (posture, entry cycle, attrition
    // ledger, tracked Custom wave, protected rally, recall cursor).
    // 9853 adds the Micropolis city-aircraft state: the helicopter's home pad,
    // patrol count, report cooldown, scan cooldown, report tally and
    // return-home flag, and the airplane's take-off frame and flight budget.
    // 9854 adds the unit hunt-toward flag (UnitBase::doHuntToward).
    // 9855 adds the unit order queue and builder repeat production (RTS controls).
    // 9856 adds Construction Yard placement reservations to the production queue.
    // 9857 adds unit formation membership (group, slot, speed cap; docs/formations.md).
    // 9858 adds the plan-building-sites match rule (GameInitSettings MOD8).
    // 9859 adds the hunting-formation flag (formation shapes, hunt in formation).
    // 9860 adds the form-up tile, resume kind and pace unit type (one-speed formation march).
    // 9861 gates saves and replays that may hold form-up-in-place commands (no layout change).
    // 9862 adds the QuantBot hunt parties (Blob waves).
    // 9863 adds the QuantBot reserve bundle and the launch gate's wait (force concentration).
    // 9864 adds the QuantBot remembered enemy army and defence musters (defence while outnumbered).
    // 9865 adds the QuantBot strategy (unit-mix strategy and tempo).
    // 9866 adds the starting ratios a Tuned/Bounded strategy resolved to.
    // 9868 gives every special its own unit-mix slot (ten slots instead of eight).
    // 9871 adds the Natives house slot (HOUSE_NATIVES; 9869/9870 are left to parallel branches).
    // 9873 adds NATIVES_TEAM's visibility slot and the sandworm's summoner (9872 is reserved).
    // 9874 adds the continuous-ground-steps match rule (GameInitSettings MOD9).
    // 9875 saves the QuantBot role byte in place of the support flag (docs/ai-roles.md).
    // 9876 adds the MOD10 planned-construction rules; 9877 adds the MOD11 slow city year.
    // 9878 adds the integrated Tornie 1.0.546 object and family gameplay state.
    // 9879 adds the MOD13 shared factory queue rule without new per-builder state.
    // 9880 lets the QuantBot role byte hold Off (an AI partner switched off in game) and saves a
    // tax rate per city house.
    // 9881 appends Research Lab house state and MOD15 research/trooper-AA rules.
    // 9882/MOD17's pace/area/damage layout is frozen; 9883/MOD18 drops area and adds scenery.
    // 9884/MOD19 adds technology installments and captured per-house research payment state.
    // 9885 first persists the repair-demand anchor and pressure clock; this boundary stays frozen.
    // 9888 appends the Park structure (item 89); an older save's Park row comes from ObjectData.ini.
    // 9909 appends NUM_HOUSES infantry selectors after the complete 9907 ObjectData tail.
    REQUIRE(SAVEGAMEVERSION_INFANTRY_BALANCE == 9909);
    REQUIRE(SAVEGAMEVERSION >= SAVEGAMEVERSION_INFANTRY_BALANCE);
    REQUIRE(SAVEGAMEVERSION_ZONE_GARRISON_SHELTER == 9907);
    REQUIRE(SAVEGAMEVERSION_ZONE_GARRISON_HEALTH == 9905);
    REQUIRE(SAVEGAMEVERSION_START_TECH_LEVEL == 9889);
    REQUIRE(SAVEGAMEVERSION >= SAVEGAMEVERSION_START_TECH_LEVEL);
    REQUIRE(SAVEGAMEVERSION_PARK == 9888);
    REQUIRE(SAVEGAMEVERSION >= SAVEGAMEVERSION_PARK);
    REQUIRE(SAVEGAMEVERSION_REPAIR_CAPACITY == 9885);
    REQUIRE(SAVEGAMEVERSION >= SAVEGAMEVERSION_REPAIR_CAPACITY);
    REQUIRE(SAVEGAMEVERSION_RESEARCH_INSTALLMENTS == 9884);
    REQUIRE(SAVEGAMEVERSION_MOUNTAIN_SCENERY == 9883);
    REQUIRE(SAVEGAMEVERSION_RESEARCH_PACE == 9882);
    REQUIRE(SAVEGAMEVERSION_RESEARCH_LAB == 9881);
    REQUIRE(SAVEGAMEVERSION_TORNIE546 == 9878);
    REQUIRE(SAVEGAMEVERSION_AI_ROLE == 9875);
    REQUIRE(SAVEGAMEVERSION_AI_ROLE_OFF == 9880);
    REQUIRE(SAVEGAMEVERSION_HOUSE_TAX_RATE == 9880);
    REQUIRE(SAVEGAMEVERSION_NATIVES == 9871);
    REQUIRE(SAVEGAMEVERSION_NATIVES_TEAM == 9873);
    REQUIRE(SAVEGAMEVERSION >= 9818);
}

TEST_CASE("Save compat: the spice income format version is the current one",
          "[save-compat][regression][spiceincome]") {
    // The SMUL setup block and the House field appear together, at this version. If a later
    // change bumps SAVEGAMEVERSION, this stays put: 9851 is when the field started existing,
    // and the gates that read it compare against that, not against "current".
    REQUIRE(SpiceIncome::kFirstSavegameVersion == 9851);
    REQUIRE(SAVEGAMEVERSION >= static_cast<int>(SpiceIncome::kFirstSavegameVersion));
}

TEST_CASE("Save compat: extended houses preserve legacy IDs",
          "[save-compat][regression]") {
    REQUIRE(NUM_LEGACY_HOUSES == 8);
    REQUIRE(HOUSE_REBELS == 7);
    REQUIRE(HOUSE_CUSTOM == 8);
    REQUIRE(NUM_PLAYER_HOUSES == 12);
    REQUIRE(NUM_HOUSES == 13);   // + the Natives house (9871)
    REQUIRE(NUM_TEAM_SLOTS == 11);   // lobby teams 1-9, anonymous houses 0, NATIVES_TEAM 10 (9873)
    REQUIRE(NATIVES_TEAM == 10);
}

TEST_CASE("Save compat: old visual color slots retain their meaning",
          "[save-compat][regression]") {
    REQUIRE(migrateLegacyHouseColorSlot(7) == 7);
    REQUIRE(migrateLegacyHouseColorSlot(8) == 9);
    REQUIRE(migrateLegacyHouseColorSlot(13) == 14);
}

TEST_CASE("Save compat: generic custom house is disabled by default",
          "[save-compat][regression]") {
    const CustomHouseInfo info;
    REQUIRE_FALSE(info.enabled);
    REQUIRE(info.scenarioLetter == '?');
}

TEST_CASE("Save compat: new items are at indices >= LEGACY_NUM_ITEM_ID_9810",
          "[save-compat][regression]") {
    REQUIRE(Structure_Stadium == 48);
    REQUIRE(Structure_Airport == 49);
    REQUIRE(Unit_AmbientAirplane == 50);
    REQUIRE(Unit_AmbientHelicopter == 51);
}

TEST_CASE("Save compat: Unit_Troopers is last legacy item at index 47",
          "[save-compat][regression]") {
    REQUIRE(Unit_Troopers == 47);
    REQUIRE(Unit_Troopers == LEGACY_NUM_ITEM_ID_9810 - 1);
}

TEST_CASE("Save compat: extended items classified correctly",
          "[save-compat][regression]") {
    REQUIRE(isStructure(Structure_Stadium));
    REQUIRE(isStructure(Structure_Airport));
    REQUIRE_FALSE(isUnit(Structure_Stadium));

    REQUIRE(isUnit(Unit_AmbientAirplane));
    REQUIRE(isUnit(Unit_AmbientHelicopter));
    REQUIRE_FALSE(isStructure(Unit_AmbientAirplane));
}

// ---------- determineLegacySavedItemCount ----------

TEST_CASE("Save compat: determineLegacySavedItemCount maps correctly",
          "[save-compat][regression]") {

    SECTION("Dune Legacy 0.99.5 (v9806) → 41 items") {
        REQUIRE(determineLegacySavedItemCount(9806, "dunelegacy0.99.5") == 41);
    }

    SECTION("Dune Legacy 0.99.4 (v9805) → 41 items") {
        REQUIRE(determineLegacySavedItemCount(9805, "dunelegacy0.99.4") == 41);
    }

    SECTION("DuneCity 1.0.0 (v9810) → 48 items") {
        REQUIRE(determineLegacySavedItemCount(9810, "dunecity1.0.0") == 48);
    }

    SECTION("DuneCity 1.0.7 (v9810) → 48 items") {
        REQUIRE(determineLegacySavedItemCount(9810, "dunecity1.0.7") == 48);
    }

    SECTION("DuneCity 1.0.8 (v9810) → 52 items") {
        REQUIRE(determineLegacySavedItemCount(9810, "dunecity1.0.8") == 52);
    }

    SECTION("DuneCity 1.0.10 (v9810) → 52 items") {
        REQUIRE(determineLegacySavedItemCount(9810, "dunecity1.0.10") == 52);
    }

    SECTION("9811+ → 0 (self-describing)") {
        REQUIRE(determineLegacySavedItemCount(9811, "dunecity1.0.11") == 0);
        REQUIRE(determineLegacySavedItemCount(9812, "dunecity1.1.0") == 0);
    }
}

TEST_CASE("Save compat: planned-placement retry is hashed and round trips", "[save-compat][preplace]") {
    SettingsClass::GameOptionsClass on, off;
    off.retryPlannedPlacement = false;
    REQUIRE(on.retryPlannedPlacement);
    REQUIRE(on != off);
    REQUIRE(on.getHash() != off.getHash());
    for(bool enabled : {false, true}) {
        auto options = on;
        options.retryPlannedPlacement = enabled;
        GameInitSettings original("placement fixture", "", false, options);
        OMemoryStream out;
        out.open();
        original.save(out);
        IMemoryStream in(out.getData(), out.getDataLength());
        GameInitSettings restored(in);
        REQUIRE(restored.getGameOptions().retryPlannedPlacement == enabled);
        REQUIRE(restored.getGameOptions().getHash() == original.getGameOptions().getHash());
        REQUIRE(in.getRemainingLength() == 0);
    }
}
