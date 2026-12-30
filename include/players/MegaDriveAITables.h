// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MEGADRIVEAITABLES_H
#define MEGADRIVEAITABLES_H

#include <mod/MegaDriveHack.h>
#include <players/FullVersionAIRomData.h>
#include <players/RazorAIRomData.h>
#include <players/SegaOriginalAIRomData.h>
#include <players/TournamentAIRomData.h>

/// The computer player's tables of each Mega Drive hack. ROM house order: H, A, O, F, S.
/// The unmodified 1993 game runs Dune II's computer player, CampaignAIPlayer, which reads only its priorities. It has
/// no attack waves; RazorAIPlayer, which only a match begun before that was so still runs, borrows Tournament Edition's.
namespace MegaDriveAITables {

struct Tables {
    int carryallsBeforeM6, carryallsFromM6;     ///< how many a computer player keeps
    int combatAir;
    const std::array<std::uint8_t, 32>* unitBuildPriority;
    const std::array<std::uint16_t, 32>* unitTargetPriority;
    const std::array<std::uint16_t, 19>* structureTargetPriority;
};

inline const Tables& of(MegaDriveHack hack) {
    namespace Razor = RazorAIRomData;
    namespace Full = FullVersionAIRomData;
    namespace Tournament = TournamentAIRomData;
    namespace Original = SegaOriginalAIRomData;
    static constexpr Tables kTables[kNumMegaDriveHacks] = {
        {Razor::kMaxCarryallsFromM6, Razor::kMaxCarryallsFromM6, Razor::kMaxCombatAir,
            &Razor::kUnitBuildPriority, &Razor::kUnitTargetPriority, &Razor::kStructureTargetPriority},
        {Full::kMaxCarryallsBeforeM6, Full::kMaxCarryallsFromM6, Full::kMaxCombatAir,
            &Full::kUnitBuildPriority, &Full::kUnitTargetPriority, &Full::kStructureTargetPriority},
        {Tournament::kMaxCarryallsBeforeM6, Tournament::kMaxCarryallsFromM6, Tournament::kMaxCombatAir,
            &Tournament::kUnitBuildPriority, &Tournament::kUnitTargetPriority, &Tournament::kStructureTargetPriority},
        {Original::kMaxCarryalls, Original::kMaxCarryalls, Tournament::kMaxCombatAir,
            &Original::kUnitBuildPriority, &Original::kUnitTargetPriority, &Original::kStructureTargetPriority},
    };
    return kTables[hack == MegaDriveHack::None ? 0 : static_cast<int>(hack)];
}

/// Units that make an attack wave. \param set  the place in RazorMissionsCampaign::kSets, for Razor
inline int attackWave(MegaDriveHack hack, int set, int difficulty, int humanHouse, int house, int mission) {
    switch(hack) {
        case MegaDriveHack::FullVersion:       return FullVersionAIRomData::kAttackWaveThreshold[0][difficulty][humanHouse][house][mission];
        case MegaDriveHack::TournamentEdition:
        case MegaDriveHack::Original:          return TournamentAIRomData::kAttackWave[mission];
        default:                               return RazorAIRomData::kAttackWaveThreshold[set][difficulty][humanHouse][house][mission];
    }
}

/// Harvesters more or less than two for each refinery.
inline int harvesterBonus(MegaDriveHack hack, int set, int humanHouse, int house, int mission) {
    switch(hack) {
        case MegaDriveHack::FullVersion:       return FullVersionAIRomData::kHarvesterBonus[0][humanHouse][house][mission];
        case MegaDriveHack::TournamentEdition:
        case MegaDriveHack::Original:          return 0;
        default:                               return RazorAIRomData::kHarvesterBonus[set][humanHouse][house][mission];
    }
}

/// Credits for a hundredth of a Harvester's load, for a computer player on these tables. Not for the 1993 game, see
/// Refinery::updateStructureSpecificStuff().
inline int computerHarvestRate(MegaDriveHack hack, int set, int mission, int difficulty) {
    switch(hack) {
        case MegaDriveHack::FullVersion:       return FullVersionAIRomData::kAiHarvestRate[0][mission][difficulty];
        case MegaDriveHack::TournamentEdition: return TournamentAIRomData::kHarvestRate;
        default:                               return RazorAIRomData::kAiHarvestRate[set][mission][difficulty];
    }
}

/// The same for everybody else.
inline int humanHarvestRate(MegaDriveHack hack, int mission, int difficulty) {
    switch(hack) {
        case MegaDriveHack::FullVersion:       return FullVersionAIRomData::kPlayerHarvestRates[mission][difficulty];
        case MegaDriveHack::TournamentEdition: return TournamentAIRomData::kHarvestRate;
        default:                               return RazorAIRomData::kPlayerHarvestRate;
    }
}

} // namespace MegaDriveAITables

#endif // MEGADRIVEAITABLES_H
