// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MEGADRIVEHACK_H
#define MEGADRIVEHACK_H

#include <data.h>

#include <array>
#include <string>

/// The ROM hacks of the Mega Drive's "Dune: The Battle for Arrakis" that DuneCity plays, each converted from its
/// ROM into a mod of its own. They share the Mega Drive game's engine rules (ModManager::isMegaDriveContentActive);
/// what one hack changed in them is asked by its name (isRazorContentActive and so on).
enum class MegaDriveHack { None = -1, Razor = 0, FullVersion = 1, TournamentEdition = 2, Original = 3 };

inline constexpr int kNumMegaDriveHacks = 4;

struct MegaDriveHackInfo {
    const char* mod;            ///< its folder in mods/, and the content base of mods built on it
    const char* spriteFolder;   ///< in imported_sprites/megadrive/
};

inline constexpr std::array<MegaDriveHackInfo, kNumMegaDriveHacks> kMegaDriveHacks = {{
    {"Razor", "razor"}, {"FullVersion", "fullversion"}, {"TournamentEdition", "tournament"}, {"SegaOriginal", "original"},
}};

inline MegaDriveHack megaDriveHackOf(const std::string& contentBase) {
    for(int i = 0; i < kNumMegaDriveHacks; ++i)
        if(contentBase == kMegaDriveHacks[i].mod) return static_cast<MegaDriveHack>(i);
    return MegaDriveHack::None;
}

/// The units a hack adds to Dune II's. They reuse object IDs that only the Tornie mods used before; the names,
/// statistics, weapons and pictures are the hack's.
inline bool isMegaDriveHackUnit(MegaDriveHack hack, int itemID) {
    switch(hack) {
        case MegaDriveHack::Razor: return isRazorUnit(itemID);
        case MegaDriveHack::FullVersion:
            switch(itemID) {
                case Unit_EliteLauncher:        // Heavy MLRS
                case Unit_GasInfantry:          // Sonic Fremen
                case Unit_SonicTrike:           // Sandstorm
                case Unit_ChemicalSiegeTank:    // Annihilator
                case Unit_EliteOrnithopter:     // SU-33
                case Unit_TameSandworm:
                    return true;
                default: return false;
            }
        case MegaDriveHack::TournamentEdition:
            return itemID == Unit_RocketTrike           // Sand Snake, sold by the Starport
                || itemID == Unit_EliteOrnithopter;     // Orka, one of the Fremen that Atreides' Palace calls
        default: return false;
    }
}

#endif // MEGADRIVEHACK_H
