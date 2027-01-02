// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MEGADRIVERULES_H
#define MEGADRIVERULES_H

#include <DynastyProjectile.h>
#include <data.h>
#include <mod/MegaDriveHack.h>

#include <algorithm>
#include <array>

/**
    The numbers and rules in which the Mega Drive hacks differ, one column for each (Game::megaDriveRules).

    They share the Mega Drive game's engine, and so DuneCity's rules for it (Game::usesRazorUnitRules); a hack changed
    tables that its code reads. Units, buildings and damage multipliers are in mods/<hack>/ObjectData.ini, speeds in
    include/units/<hack>MovementRomData.h, the computer player's tables in include/players/<hack>AIRomData.h.

    ROM addresses are Razor Missions'. Full Version's are 80 lower between 0x1000 and 0x21F00 and 4 lower from 0x25960.
*/
struct MegaDriveRules {
    /// Shots. Steps and distances are 1/256 of a tile, delays are movement steps (DynastyProjectile).
    DynastyProjectile::Parameters rocket, gasRocket, turretRocket, smallRocket, deathHand;
    int stepSlack;              ///< a step never goes further than this past the target (0x25DD0)
    int sonicStep;              ///< of the Sonic Tank's wave (bullet 24's speed)
    int sonicStepSlack;         ///< 0x25E12
    bool rocketsStray;          ///< Launcher and Deviator rockets scatter as in Dune II
    bool wideBlast;             ///< 0x25BFA: a blast is as strong up to 13/16 of a tile as at its centre; else Dune II's quarters

    int deathHandCentre, deathHandOthers;   ///< damage of its first blast and of the other sixteen (0x25DD4)
    bool deathHandScatters;     ///< it comes down up to ten tiles from where it was aimed, as in Dune II; else on the spot
    int commandoBlast;          ///< damage of the sabotage; 0: it destroys whatever it is

    /// The blast of a Devastator that dies (0x1AD52, 0x25DB4): one in the middle and several around it. None if count is 0.
    struct WreckBlast { int centreMin, centreMax, count, min, max, offsetMin, offsetMax; } wreckBlast;

    /// Rocket turrets fire a gun at anything nearer than this (0x25E60).
    int closeTurretTiles;
    int closeTurretDamage, closeTurretReload;       ///< of that gun, reload in game cycles; 0: the gun turret's

    /// Palace, seconds per house H, A, O, F, S (0x25306 and the first wait of a new one). 0: DuneCity's own.
    std::array<int, 5> palaceWait, palaceFirstWait;
    /// Worms a Fremen Palace calls by the number the house has already (0x252ED).
    std::array<int, 9> palaceWorms;
    /// Fremen squads an Atreides Palace calls by the number of Fremen Troopers there are already (0x252E5), and by how
    /// much their hit points are multiplied (0x25E10).
    std::array<int, 8> palaceSquads;
    int palaceSquadHealth;

    /// Chance of 256 that a Deviator's gas turns a unit of a human and of a computer, per house of the unit (0x252D6).
    std::array<int, 5> gasOnHuman, gasOnComputer;

    /// A squad below half its hit points becomes the single man of its kind at full health (0x25DC6).
    bool squadsBreakUp;
    /// A house may use what its ally has built as a requirement, but for the Palace (0x25342).
    bool allyMeetsRequirements;
    /// The factories each make a list of their own (0x25E90), some units in several.
    bool ownFactoryLists;
};

inline const MegaDriveRules& megaDriveRulesOf(MegaDriveHack hack) {
    static constexpr std::array<MegaDriveRules, kNumMegaDriveHacks> kRules = {{
        // Razor Missions R82 V25
        {
            {96, 0, 8}, {144, 4, 7}, {144, 32, 60}, {144, 20, 3}, {240, 8, 15},
            16, 192, 16, false, true,
            2000, 600, false, 0,
            {0, 0, 0, 0, 0, 0, 0},
            4, 0, 0,
            {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0},
            {3, 3, 2, 2, 1, 1, 1, 1, 1},
            {4, 4, 4, 4, 4, 4, 4, 4}, 10,
            {85, 85, 85, 85, 85}, {255, 255, 255, 255, 255},
            false, false, false,
        },
        // Full Version R82c. Bullets: speed & ~15, turn * 4, delay (0x82494, units 18 to 22 and 24).
        {
            {112, 8, 8}, {144, 20, 7}, {160, 32, 60}, {176, 20, 3}, {112, 8, 50},
            32, 208, 20, false, false,
            500, 450, false, 3000,
            {19000, 20000, 9, 15000, 17000, 72, 240},
            2, 50, 86,
            {600, 240, 150, 180, 600}, {180, 180, 180, 180, 190},
            {3, 3, 3, 2, 2, 2, 2, 2, 1},
            {6, 6, 5, 5, 4, 3, 2, 2}, 2,
            {200, 200, 175, 127, 200}, {240, 200, 200, 127, 240},
            true, true, true,
        },
        // Tournament Edition 2.1.2 (its own ROM layout: scripts/import-tournament-edition.py)
        {
            {192, 8, 8}, {192, 8, 7}, {160, 32, 60}, {176, 20, 3}, {240, 8, 15},
            16, 192, 16, true, false,
            600, 300, true, 1900,
            {255, 255, 8, 255, 255, 128, 192},
            3, 0, 0,
            {600, 480, 400, 600, 400}, {600, 480, 400, 600, 400},
            {3, 3, 2, 2, 1, 1, 1, 1, 1},
            {6, 6, 5, 5, 4, 3, 2, 2}, 2,
            {225, 225, 225, 225, 225}, {225, 225, 225, 225, 225},
            true, false, false,
        },
        // Sega Original 1993 ("Dune: The Battle for Arrakis", scripts/import-sega-original.py). Its own addresses:
        // Death Hand 0x464DE, saboteur 0x4675A, Devastator 0x446D0 (each blast around it adds 10 to 25 to the one
        // before; here they draw from that range), Palace 0x6C766 (ready at once when built) and 0x95CE0,
        // Deviator 0x6C75E (a computer's units take an eighth off, Fremen are immune: 0x478D8).
        {
            {192, 8, 8}, {192, 8, 7}, {160, 32, 60}, {176, 20, 3}, {240, 8, 15},
            16, 192, 16, true, false,
            200, 200, true, 500,
            {25, 50, 7, 10, 130, 48, 160},
            3, 0, 0,
            {400, 50, 125, 300, 600}, {1, 1, 1, 1, 1},
            {3, 3, 2, 2, 1, 1, 1, 1, 1},
            {5, 5, 4, 4, 3, 2, 1, 0}, 2,
            {200, 77, 128, 0, 128}, {175, 68, 112, 0, 112},
            true, false, false,
        },
    }};
    return kRules[std::max(0, static_cast<int>(hack))];
}

/// Units that fire at aircraft (bit 4 of UNIT_INFO + 0x0C). The planes are not listed.
inline bool hackUnitHitsAircraft(MegaDriveHack hack, int itemID) {
    switch(hack) {
        case MegaDriveHack::FullVersion:
            return itemID == Unit_Trooper || itemID == Unit_Saboteur || itemID == Unit_SonicTrike;
        case MegaDriveHack::TournamentEdition:
            return itemID == Unit_Trooper || itemID == Unit_Troopers || itemID == Unit_RocketTrike;
        case MegaDriveHack::Original:
            return itemID == Unit_Trooper || itemID == Unit_Troopers || itemID == Unit_Launcher;
        default:
            return itemID == Unit_Trooper || itemID == Unit_EliteSiegeTank || itemID == Unit_RocketTrike || itemID == Unit_SonicTrike;
    }
}

/// Units a Deviator's gas never turns (flag 0x1000 of UNIT_INFO + 0x38).
inline bool hackUnitResistsGas(MegaDriveHack hack, int itemID) {
    switch(hack) {
        case MegaDriveHack::FullVersion:
            return itemID == Unit_Carryall || itemID == Unit_Saboteur || itemID == Unit_GasInfantry || itemID == Unit_ChemicalSiegeTank;
        case MegaDriveHack::TournamentEdition:
        case MegaDriveHack::Original:
            return itemID == Unit_Carryall || itemID == Unit_Saboteur;
        default:
            return itemID == Unit_Carryall || itemID == Unit_Deviator || itemID == Unit_ChemicalSiegeTank;
    }
}

/// Units a sonic wave passes without harm (flag 0x0008 of UNIT_INFO + 0x38).
inline bool hackUnitResistsSonic(MegaDriveHack hack, int itemID) {
    return hack != MegaDriveHack::Razor
        && (itemID == Unit_SonicTank || (hack == MegaDriveHack::FullVersion && itemID == Unit_GasInfantry));
}

/// Who gets out of a destroyed vehicle, at full health; ObjectData's InfSpawnProp has the chance (UNIT_INFO + 0x0E).
inline int hackWreckLeaves(MegaDriveHack hack, int itemID) {
    if(hack == MegaDriveHack::Razor) return Unit_Trooper;            // the MCV's crew, a squad
    if(hack == MegaDriveHack::TournamentEdition || hack == MegaDriveHack::Original) return Unit_Soldier;
    switch(itemID) {
        case Unit_Deviator:
        case Unit_GasInfantry:  return Unit_Trooper;
        case Unit_SonicTank:
        case Unit_Harvester:
        case Unit_MCV:          return Unit_Infantry;
        case Unit_SonicTrike:   return Unit_Troopers;
        default:                return Unit_Soldier;
    }
}

#endif // MEGADRIVERULES_H
