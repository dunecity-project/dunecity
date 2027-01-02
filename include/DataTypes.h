/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef DATATYPES_H
#define DATATYPES_H

#include <Definitions.h>
#include <TechResearch.h>
#include <misc/SDL2pp.h>
#include <misc/Hotkeys.h>

// Libraries
#include <string>
#include <array>
#include <cstdint>
#include <cstdio>


typedef std::array<SDL_Texture*, NUM_ZOOMLEVEL> zoomable_texture;


class Coord {
public:
    Coord()
     : x(0), y(0) {
    }

    Coord(int x,int y)
     : x(x), y(y)
    {
    }

    inline bool operator==(const Coord& c) const {
        return (x == c.x && y == c.y);
    }

    inline bool operator!=(const Coord& c) const {
        return !operator==(c);
    }

    inline Coord& operator+=(const Coord& c) {
        x += c.x;
        y += c.y;
        return *this;
    }

    inline Coord operator+(const Coord& c) const {
        Coord ret = *this;
        ret += c;
        return ret;
    }

    inline Coord& operator-=(const Coord& c) {
        x -= c.x;
        y -= c.y;
        return *this;
    }

    inline Coord operator-(const Coord& c) const {
        Coord ret = *this;
        ret -= c;
        return ret;
    }

    inline Coord& operator*=(int c) {
        x *= c;
        y *= c;
        return *this;
    }

    inline Coord operator*(int c) const {
        Coord ret = *this;
        ret *= c;
        return ret;
    }

    inline Coord& operator/=(int c) {
        x /= c;
        y /= c;
        return *this;
    }

    inline Coord operator/(int c) const {
        Coord ret = *this;
        ret /= c;
        return ret;
    }

    inline void invalidate() {
        x = INVALID_POS;
        y = INVALID_POS;
    }

    inline bool isValid() const {
        return ((x != INVALID_POS) && (y != INVALID_POS));
    }

    inline bool isInvalid() const {
        return ((x == INVALID_POS) || (y == INVALID_POS));
    }

    static inline const Coord Invalid() {
        return Coord(INVALID_POS, INVALID_POS);
    }

    inline operator bool() const {
        return isValid();
    };

public:
    int x;
    int y;
};

typedef enum {
    ATTACKMODE_INVALID = -1,
    GUARD = 0,      ///< The unit will attack enemy units but will not move or follow enemy units.
    AREAGUARD = 1,  ///< Area Guard is the most common command for pre-placed AI units. They will scan for targets in a relatively large radius, and return to their original position after their target was either destroyed or left the immediate area.
    AMBUSH = 2,     ///< Ambush means a unit will remain in position until sighted by the enemy, and then proceed to attack any enemy units it might find on the map.
    HUNT = 3,       ///< Hunt makes a unit start from its position towards enemy units, even if the player has not sighted the AI (normally the AI will not attack until there has been a contact between the player's and the AI's units). Also works for human units, they'll go towards any enemy units on the map just as the mission starts.
    HARVEST = 4,    ///< Only used by the map editor
    SABOTAGE = 5,   ///< Tornie-family infantry hunts enemy buildings to capture; otherwise editor-only
    STOP = 6,
    CAPTURE = 7,    ///< Capture is only used for infantry units when ordered to capture a building
    CARRYALLREQUESTED = 8, ///< This allows a unit to keep requesting a carryall even if one isn't available right now
    RETREAT = 9,           ///< Ignore other units
    HOLD = 10,             ///< Player order: never move on its own; fire at enemies within weapon range (docs/rts-controls.md)
    ATTACKMODE_MAX
} ATTACKMODE;

enum class GameState {
    Start,
    Loading,
    Running,
    Deinitialize
};

enum class GameType {
    Invalid           = -1,
    LoadSavegame      = 0,
    Campaign          = 1,
    CustomGame        = 2,
    Skirmish          = 3,
    CustomMultiplayer = 4,
    LoadMultiplayer   = 5,
    CampaignCoop     = 6,
    SkirmishCoop     = 7,
    LoadCoop         = 8
};


constexpr bool isCoopGameType(GameType type) {
    return type == GameType::CampaignCoop || type == GameType::SkirmishCoop || type == GameType::LoadCoop;
}
constexpr bool isNetworkGameType(GameType type) {
    return type == GameType::CustomMultiplayer || type == GameType::LoadMultiplayer || isCoopGameType(type);
}
constexpr bool isCampaignGameType(GameType type) {
    return type == GameType::Campaign || type == GameType::CampaignCoop;
}
constexpr bool isScenarioGameType(GameType type) {
    return isCampaignGameType(type) || type == GameType::Skirmish || type == GameType::SkirmishCoop;
}

class SettingsClass
{
public:
    class GeneralClass {
    public:
        bool            playIntro;          ///< Play the intro when starting the game?
        std::string     playerName;         ///< The name of the player used for multiplayer games
        std::string     analyticsInstallID; ///< Anonymous random id of this installation; match analytics only (misc/AnalyticsInstallID.h)
        std::string     language;           ///< Language code: "en" = English, "fr" = French, "de" = German
        int             scrollSpeed;        ///< Scroll speed in pixels
        bool            showTutorialHints;  ///< If true, tutorial hints are shown during the game
        int             duneCityCampaignSkin = 0; ///< 0=SimCity, 1=Dune2; presentation only
        bool            wasdCamera = false;
        bool            leftClickOrders = false;
        bool            invertRightDragPan = false; ///< Off: grab map; on: scroll view with mouse movement
        bool            showMovementPaths = true;
        bool            showWeaponRanges = true;    ///< Rings around selected towers and armed units
        bool            showObjectives = true; ///< Local panel preference; when off, hides the objectives panel completely.
        bool            showGraphicsButton = true; ///< Local HUD preference; when off, hides the graphics style button on the map.
        bool            formationMoves = true;    ///< Move groups of 2+ ground units in formation (Ctrl+F)
        int             formationShape = 0;       ///< FormationPlanner::Shape id of player formation orders (Ctrl+Shift+F, unit panel); removed ids load as Box
#ifdef __EMSCRIPTEN__
        static constexpr bool defaultDiagnosticLogs = false;
#else
        static constexpr bool defaultDiagnosticLogs = true;
#endif
        bool            diagnosticLogs = defaultDiagnosticLogs;
        /// Per-game AI decision log (ai-decisions/<session>/events.jsonl, up to 256 MB a game).
        /// Independent of diagnosticLogs; DUNECITY_AI_TELEMETRY=1/0 overrides it for tools.
        static constexpr bool defaultAIDecisionLog = false;
        bool            aiDecisionLog = defaultAIDecisionLog;
        bool            multiplePlayersPerHouse = false; ///< Custom game lobby: allow two players per house (remembered across games)
        bool            campaignOnline = true;     ///< Campaign setup: last Offline/Online co-op choice (remembered across games)
        bool            customGameOnline = false;  ///< Custom game setup: last Offline/Online choice (remembered across games)
        std::string     customGameMod;             ///< Custom game setup: last mod the player picked (empty: follow the active mod)
    } general;

    /// Personal command shortcuts ([Hotkeys] in the player's config file; misc/Hotkeys.h).
    Hotkeys::Bindings hotkeys = Hotkeys::Bindings::defaults();

    class VideoClass {
    public:
        bool        fullscreen;
        int         physicalWidth;
        int         physicalHeight;
        int         width;
        int         height;
        int         interfaceHeight = 0; ///< 0=automatic; 480/600/768 with a persisted 4:3 or 16:9 logical width; -1=native 1:1 (INTERFACE_HEIGHT_NATIVE).
        int         menuPalette = 0; ///< 0=standard skin text; 1=high-contrast skin text.
        int         uiSkin = 0; ///< 0=Modern (default); 3=Classic; 2=Dune Legacy Classic. Presentation only.
        int         graphicsStyle = 0; ///< 0=Classic PC (default); 1=Sega Mega Drive 16-bit; 2=Dune 2R HD; 3=High Res (3D sprites, lighting, effects, blended terrain); 4=Sega High Res (High Res terrain/lighting/effects with Sega Mega Drive units & buildings). Presentation only.
        bool        dune2rBeta = false; ///< Opt-in beta flag to expose Dune 2R in the Graphics Style picker and toggle.
        int         startMenuMode = 0; ///< 0=classic; 1=enlarged TV/tablet/accessibility layout.
        bool        frameLimit;
        int         preferredZoomLevel;
        std::string scaler;
        bool        rotateUnitGraphics;
        bool        showWatermark;      ///< Show mod/version watermark during gameplay (default: true)
        bool        showHarvesterCount = true; ///< Tornie local-house overlay; never synchronized.
        int         cursorVisibility;   ///< Cursor visibility: 0=auto, 1=hidden, 2=visible
        int         cursorScale;        ///< Cursor scale factor in window units: 0=1.5x default, 1=1x, 2=2x, 3=3x, 4=4x
    } video;

    class AudioClass {
    public:
        bool        playSFX;
        int         sfxVolume;
        bool        playMusic;
        int         musicVolume;
        std::string musicType;
        std::string soundtrack;            ///< Chosen soundtrack id: empty = active mod default; classic, sega, razor, razor_cd, full_version, alternative.
        bool        cdSoundtrack = false;  ///< Legacy flag: when soundtrack is empty, a mod with two soundtracks (Razor) plays its CD one.
        std::string modVoices;             ///< Language of a mod's own voices where it has several; empty is English.
        bool        alternativeSoundtrack = false; ///< Local optional pack; current soundtrack remains the default.
        bool        adlHarmonicStereo;
        bool        playCreditsSFX;
    } audio;

    class NetworkClass {
    public:
        int         serverPort;
        std::string metaServer;
        bool        debugNetwork;
        /// Base URL of the crossplay room relay; empty means crossplay is not configured.
        std::string relayEndpoint;
        /// Loopback relay used for local testing; only reachable when the option below is on.
        std::string relayDevelopmentEndpoint;
        /// When set, the loopback relay is used and plain ws:// to loopback becomes acceptable.
        bool        relayUseDevelopmentEndpoint = false;

        /// Base URL of the direct-play signaling service; empty means direct play is off.
        std::string directEndpoint;
        /// Loopback signaling service for local testing; only reachable with the option below.
        std::string directDevelopmentEndpoint;

        /// The relay address this session should use, honouring the development option.
        std::string activeRelayEndpoint() const {
            return relayUseDevelopmentEndpoint ? relayDevelopmentEndpoint : relayEndpoint;
        }

        /**
            The signaling address a direct session should use.

            Shares the development opt-in with the relay setting, because it is the same
            decision - "use the service running on this computer" - and having two switches for
            it would let a player end up half on one and half on the other.
        */
        std::string activeDirectEndpoint() const {
            return relayUseDevelopmentEndpoint ? directDevelopmentEndpoint : directEndpoint;
        }
    } network;

    class DiscordClass {
    public:
        std::string webhookUrl;  // Discord webhook URL for game notifications
    } discord;

    class AIClass {
    public:
        std::string campaignAI;
    } ai;

    class GameOptionsClass {
    public:
        GameOptionsClass()
         : gameSpeed(GAMESPEED_DEFAULT), concreteRequired(true), fogOfWar(false),
           startWithExploredMap(false), instantBuild(false), onlyOnePalace(false), rocketTurretsNeedPower(false),
           sandwormsRespawn(false), killedSandwormsDropSpice(false), manualCarryallDrops(false), maximumNumberOfUnitsOverride(-1),
           maximumNumberOfHarvestersOverride(-1), maximumNumberOfConstructionYardsOverride(-1),
           immortalHumanPlayer(false), cityEffects(false), originalUnitDamage(false), planBuildingSites(true),
           continuousGroundSteps(false), retryPlannedPlacement(true), sharedYardQueue(true),
           sharedFactoryQueue(true), slowCityYear(true), micropolisLandValue(true),
           researchLab(false), trooperAntiAir(true), starportPopulation(true) {
        }


        bool operator==(const GameOptionsClass& goc) const {
            return (gameSpeed == goc.gameSpeed)
                    && (concreteRequired == goc.concreteRequired)
                    && (fogOfWar == goc.fogOfWar)
                    && (startWithExploredMap == goc.startWithExploredMap)
                    && (instantBuild == goc.instantBuild)
                    && (onlyOnePalace == goc.onlyOnePalace)
                    && (rocketTurretsNeedPower == goc.rocketTurretsNeedPower)
                    && (sandwormsRespawn == goc.sandwormsRespawn)
                    && (killedSandwormsDropSpice == goc.killedSandwormsDropSpice)
                    && (manualCarryallDrops == goc.manualCarryallDrops)
                    && (maximumNumberOfUnitsOverride == goc.maximumNumberOfUnitsOverride)
                    && (maximumNumberOfHarvestersOverride == goc.maximumNumberOfHarvestersOverride)
                    && (maximumNumberOfConstructionYardsOverride == goc.maximumNumberOfConstructionYardsOverride)
                    && (immortalHumanPlayer == goc.immortalHumanPlayer)
                    && (cityEffects == goc.cityEffects)
                    && (originalUnitDamage == goc.originalUnitDamage)
                    && (planBuildingSites == goc.planBuildingSites)
                    && (continuousGroundSteps == goc.continuousGroundSteps)
                    && (retryPlannedPlacement == goc.retryPlannedPlacement)
                    && (sharedYardQueue == goc.sharedYardQueue)
                    && (sharedFactoryQueue == goc.sharedFactoryQueue)
                    && (slowCityYear == goc.slowCityYear)
                    && (micropolisLandValue == goc.micropolisLandValue)
                    && (damageLowersLandValue == goc.damageLowersLandValue)
                    && (mountainScenery == goc.mountainScenery)
                    && (unpoweredZonesVacate == goc.unpoweredZonesVacate)
                    && (researchLab == goc.researchLab)
                    && (researchPace == goc.researchPace)
                    && (technologyInstallments == goc.technologyInstallments)
                    && (startTechLevel == goc.startTechLevel)
                    && (saboteurHunt == goc.saboteurHunt)
                    && (saboteurSkipsCityZones == goc.saboteurSkipsCityZones)
                    && (hospitalCare == goc.hospitalCare)
                    && (woundedInfantrySeekHospital == goc.woundedInfantrySeekHospital)
                    && (turretsFireOnBuildings == goc.turretsFireOnBuildings)
                    && (trooperAntiAir == goc.trooperAntiAir)
                    && (trooperOrnithopterReach == goc.trooperOrnithopterReach)
                    && (cityPlaneDefence == goc.cityPlaneDefence)
                    && (cityPlaneBombing == goc.cityPlaneBombing)
                    && (airportOrnithopterPatrol == goc.airportOrnithopterPatrol)
                    && (cityPlaneCarpetBombing == goc.cityPlaneCarpetBombing)
                    && (cityPlaneBombingRuns == goc.cityPlaneBombingRuns)
                    && (cityPlanePurchase == goc.cityPlanePurchase)
                    && (cityPlaneFreePerAirport == goc.cityPlaneFreePerAirport)
                    && (cityPlaneCrashBombs == goc.cityPlaneCrashBombs)
                    && (parksCountAsRoads == goc.parksCountAsRoads)
                    && (garrisoningAndCapturing == goc.garrisoningAndCapturing)
                    && (allUnitsForAllHouses == goc.allUnitsForAllHouses)
                    && (fremenPalaceWorm == goc.fremenPalaceWorm)
                    && (starportPopulation == goc.starportPopulation)
                    && (alliedControl == goc.alliedControl)
                    && (alliedBuilding == goc.alliedBuilding)
                    && (easyMode == goc.easyMode)
                    && (chaosMode == goc.chaosMode)
                    && (sellingBuildings == goc.sellingBuildings);
        }

        bool operator!=(const GameOptionsClass& goc) const {
            return !this->operator==(goc);
        }

        /**
            Returns a hash of all game options for multiplayer verification.
            \return 16-character hex string (FNV-1a hash)
        */
        std::string getHash() const {
            // Build string from all gameplay-affecting values
            std::string optStr;
            optStr += std::to_string(gameSpeed);
            optStr += std::to_string(concreteRequired);
            optStr += std::to_string(fogOfWar);
            optStr += std::to_string(startWithExploredMap);
            optStr += std::to_string(instantBuild);
            optStr += std::to_string(onlyOnePalace);
            optStr += std::to_string(rocketTurretsNeedPower);
            optStr += std::to_string(sandwormsRespawn);
            optStr += std::to_string(killedSandwormsDropSpice);
            optStr += std::to_string(manualCarryallDrops);
            optStr += std::to_string(maximumNumberOfUnitsOverride);
            optStr += std::to_string(maximumNumberOfHarvestersOverride);
            optStr += std::to_string(cityEffects);
            optStr += "/yards=" + std::to_string(maximumNumberOfConstructionYardsOverride);
            optStr += "/originalDamage=" + std::to_string(originalUnitDamage);
            optStr += "/planSites=" + std::to_string(planBuildingSites);
            optStr += "/groundSteps=" + std::to_string(continuousGroundSteps);
            optStr += "/retryPlans=" + std::to_string(retryPlannedPlacement);
            optStr += "/sharedYardQueue=" + std::to_string(sharedYardQueue);
            optStr += "/sharedFactoryQueue=" + std::to_string(sharedFactoryQueue);
            optStr += "/slowCityYear=" + std::to_string(slowCityYear);
            optStr += "/micropolisLandValue=" + std::to_string(micropolisLandValue);
            optStr += "/damageLowersLandValue=" + std::to_string(damageLowersLandValue);
            optStr += "/mountainScenery=" + std::to_string(mountainScenery);
            optStr += "/unpoweredZonesVacate=" + std::to_string(unpoweredZonesVacate);
            optStr += "/researchLab=" + std::to_string(researchLab);
            optStr += "/researchPace=" + std::to_string(static_cast<std::uint32_t>(researchPace));
            optStr += "/technologyInstallments=" + std::to_string(technologyInstallments);
            optStr += "/startTechLevel=" + std::to_string(startTechLevel);
            optStr += "/trooperAntiAir=" + std::to_string(trooperAntiAir);
            // Only the off state is spelled out, so every setup that plays the default rule keeps its hash.
            if(!trooperOrnithopterReach) optStr += "/trooperOrnithopterReach=0";
            // The city plane rules likewise: only a state other than the default is spelled out.
            if(!cityPlaneDefence) optStr += "/cityPlaneDefence=0";
            if(!cityPlaneBombing) optStr += "/cityPlaneBombing=0";
            if(airportOrnithopterPatrol) optStr += "/airportOrnithopterPatrol=1";
            if(!cityPlaneCarpetBombing) optStr += "/cityPlaneCarpetBombing=0";
            if(!cityPlaneBombingRuns) optStr += "/cityPlaneBombingRuns=0";
            if(!cityPlanePurchase) optStr += "/cityPlanePurchase=0";
            if(!cityPlaneFreePerAirport) optStr += "/cityPlaneFreePerAirport=0";
            if(!cityPlaneCrashBombs) optStr += "/cityPlaneCrashBombs=0";
            if(!parksCountAsRoads) optStr += "/parksCountAsRoads=0";
            if(!garrisoningAndCapturing) optStr += "/garrisoningAndCapturing=0";
            if(!fremenPalaceWorm) optStr += "/fremenPalaceWorm=0";
            optStr += "/starportPopulation=" + std::to_string(starportPopulation);
            optStr += "/alliedControl=" + std::to_string(alliedControl);
            optStr += "/alliedBuilding=" + std::to_string(alliedBuilding);
            optStr += "/easyMode=" + std::to_string(easyMode);
            optStr += "/chaosMode=" + std::to_string(chaosMode);
            optStr += "/sellingBuildings=" + std::to_string(sellingBuildings);
            // Only the off state is spelled out, so every setup that plays the default rule keeps its hash.
            if(!saboteurHunt) optStr += "/saboteurHunt=0";
            if(!saboteurSkipsCityZones) optStr += "/saboteurSkipsCityZones=0";
            if(!hospitalCare) optStr += "/hospitalCare=0";
            if(!woundedInfantrySeekHospital) optStr += "/woundedInfantrySeekHospital=0";
            if(turretsFireOnBuildings) optStr += "/turretsFireOnBuildings=1";
            if(allUnitsForAllHouses) optStr += "/allUnitsForAllHouses=1";
            // Note: immortalHumanPlayer is intentionally excluded as it's a per-player setting
            
            // FNV-1a hash
            uint64_t hash = 14695981039346656037ULL;
            const uint64_t prime = 1099511628211ULL;
            for (char c : optStr) {
                hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
                hash *= prime;
            }
            
            char hashStr[17];
            snprintf(hashStr, sizeof(hashStr), "%016llx", (unsigned long long)hash);
            return std::string(hashStr);
        }

        int         gameSpeed;
        bool        concreteRequired;
        // "Structures Degrade On Concrete" was removed with the Dynasty-aligned
        // degradation rules (include/dunecity/StructureDegradation.h): power
        // damage applies everywhere, and a complete foundation always suppresses
        // foundation decay. GameInitSettings still reserves its stream byte.
        bool        fogOfWar;
        bool        startWithExploredMap;
        bool        instantBuild;
        bool        onlyOnePalace;
        bool        rocketTurretsNeedPower;
        bool        sandwormsRespawn;
        bool        killedSandwormsDropSpice;
        bool        manualCarryallDrops;
        int         maximumNumberOfUnitsOverride;
        int         maximumNumberOfHarvestersOverride; // 0: unlimited; -1 (unchecked): unlimited, but each AI keeps its difficulty's limit
        int         maximumNumberOfConstructionYardsOverride; // -1 or 0: unlimited
        bool        immortalHumanPlayer;
        bool        cityEffects;        ///< DuneCity: enable pollution/land-value/crime/zone-growth pipeline
        bool        originalUnitDamage; ///< Match-wide original damage and splash rules; off uses City balance.
        /// Construction Yard pre-placement queue: ordering a building picks its plot first and the
        /// yard places it there when finished. Off = build, then place. Match-wide (every peer
        /// runs the same rule; the command executor refuses reservations when off).
        bool        planBuildingSites;
        /// Unit movement fix (docs/unit-route-comparison.md, "Chained steps"), a match rule for
        /// every ground unit, human or AI. On: a Dynasty ground step chained onto the previous one
        /// on the cycle that ended it clears justStoppedMoving (UnitBase::moveDynastyStep), and a
        /// unit that missed route ticks during a carryall wait resumes at its cadence's next tick
        /// (UnitBase::navigate). Off (default until its A/B is accepted): the 1.0.760-1.0.852
        /// simulation, drawn through UnitBase::DrawnStepScope as in 1.0.851-1.0.852.
        bool        continuousGroundSteps;
        /// Retry planned plots, clear friendly units, cancel/refund on hostile occupation.
        bool        retryPlannedPlacement;
        /// Planned orders form one house-wide queue: an idle Construction Yard takes the next
        /// waiting planned order from another yard's queue (docs/preplace-queue.md).
        bool        sharedYardQueue;
        /// Idle ordinary factories take waiting orders from another of the same type, for
        /// houses with human control only. Paid imports and Construction Yards are excluded.
        bool        sharedFactoryQueue;
        /// The city year (budget and zone growth) lasts 120 s instead of 60 s, so taxes, police
        /// costs and growth run at half the classic pace (DuneCity::cyclesPerCityYear).
        bool        slowCityYear;
        /// City tax uses the Micropolis land value: the house's average over every developed
        /// 2x2 block it owns (roads included, area-weighted), measured from the centre of its
        /// buildings; off keeps the per-building-origin average measured from the centre of
        /// every developed block (docs/city-economy-balance.md, "Land value for tax").
        bool        micropolisLandValue;
        /// Damaged buildings lower their city's land value. Always off; only older saves and replays carry it on.
        bool        damageLowersLandValue = false;
        /// Mountain/ridge terrain supplies Micropolis forest scenery to nearby developed land. No longer a choice:
        /// a new game always has it and only an older save or replay can carry it off.
        bool        mountainScenery = true;
        /// Unpowered R/C/I lots lose one population step per city day down to empty. Not a choice either.
        bool        unpoweredZonesVacate = true;
        /// Optional Research Lab and per-house technology progression (levels 1-9); Dune City only.
        bool        researchLab;
        TechResearch::Pace researchPace = TechResearch::Pace::Normal;
        /// Start research and builder upgrades without their full price and pay while they run. Retired from the
        /// Game Rules: always off, and kept for the saves and replays that were made with it on.
        bool        technologyInstallments = false;
        /// Custom Game "Tech level": 1-9 replaces the map's [BASIC] TechLevel for the match;
        /// 0 keeps the map's level. A per-match choice: never written to the saved defaults.
        int         startTechLevel = 0;
        /// The Saboteur's own hunt. A Palace releases it hunting for a human house too; it goes for
        /// the nearest enemy building or vehicle, goes off as soon as it is in reach, picks again at
        /// once when its target vanishes or something nearer turns up beside it, and an AI player's
        /// army orders do not reach it while it hunts. Off is the unit up to 1.0.876 (same nearest
        /// target, but a stop next to it before it blows up, a human's Saboteur waiting in Guard,
        /// army orders applied), kept so the two can be compared in one build
        /// (tests/units/run-saboteur-effect-probe.py). INI key "Saboteur Hunt" only.
        bool        saboteurHunt = true;
        /// Saboteurs Skip City Zones (Stefan, 2026-11-28: "make sabateurs not target r/i/c (not
        /// valuable enough) unless it is garissoned"; "saboteurs should skip r/i/c"): Saboteurs do not
        /// pick Residential, Commercial or Industrial zones as targets unless soldiers are garrisoned
        /// inside (docs/zone-garrisons.md), however built up or populated the zone is, and a Saboteur
        /// drops a zone it picked once its garrison has gone. A target its owner ordered is kept. Off
        /// is the rule up to protocol 149 (any zone the nearest target), kept so both can be
        /// compared in one build. INI key "Saboteurs Skip City Zones"; bit 4 of the MOD20 byte, set
        /// when off.
        bool        saboteurSkipsCityZones = true;
        /// City games: Hospitals heal infantry (Stefan, 2026-11-27; dunecity/HospitalCare.h). A wounded
        /// soldier sent for repair walks or is flown beside an own Hospital and heals there, five at a time;
        /// a Hospital with a patient keeps its type. Off, infantry are sent to Repair Yards as up to
        /// protocol 145. INI key only; bit 6 of the MOD20 byte, set when off.
        bool        hospitalCare = true;
        /// Wounded infantry seek hospital (Game Rules, city games, default on; Stefan, 2026-11-29: "we
        /// also need badly wounded infantry to request pickup or walk to get repaired"). Every house's
        /// soldier below half health, out of contact for about 8 s and under no explicit order goes to its
        /// own nearest Hospital with a free bed (dunecity/HospitalCare.h). INI key "Wounded Infantry Seek
        /// Hospital"; bit 3 of the MOD19 byte (protocol 198), set when on: every older stream plays it off.
        bool        woundedInfantrySeekHospital = true;
        /// Turrets Can Fire On Buildings (Game Rules): new Dune City games default on through
        /// BundledGameOptions; vanilla and streams without the bit remain off. Rocket/Gun Turrets
        /// may target enemy buildings, and city garrisons may do so after eligible enemy units.
        /// Explicit player choices and saved match values remain authoritative.
        /// INI key "Turrets Can Fire On Buildings"; the old "Turrets Target Units Only" key is
        /// read inverted when absent. Bit 5 of the MOD20 byte is set when on.
        bool        turretsFireOnBuildings = false;
        /// DuneCity-content trooper small rockets track aircraft; ignored by other content.
        bool        trooperAntiAir;
        /// Part of Trooper Anti-Air (so DuneCity content only): a rocket Trooper answers an
        /// Ornithopter anywhere in its weapon range - without sight of the ground below it, the
        /// moment it comes into range and without first turning to face it (Trooper.cpp). Off is
        /// the rule up to 1.0.876, kept so the two can be compared in one build
        /// (tests/units/run-trooper-ornithopter-effect.py, run-trooper-stance-probe.py). INI key only.
        bool        trooperOrnithopterReach = true;
        /// Rocket Turrets fight the city airplane (Unit_AmbientAirplane) as they fight an
        /// Ornithopter: seen at triple range, taken the cycle it comes into reach, and shot at with
        /// a rocket that flies to where the plane will be. Off is the rule up to 1.0.876 (the plane
        /// is an ordinary target and the rocket aims at where it was). On or off, anti-air never
        /// holds fire for where the crash lands (Stefan, 2026-11-25). INI key only.
        bool        cityPlaneDefence = true;
        /// A cruising city airplane drops bombs on enemy buildings under its course
        /// (AmbientAirplane::dropBombs, CityAircraft::kBomb*). Off is the unarmed plane up to
        /// 1.0.876. INI key only.
        bool        cityPlaneBombing = true;
        /// An Airport sends out pairs of Ornithopters on the Palace timer, as up to 1.0.876.
        /// Off (the default) it launches the city airplane and helicopter only. INI key only.
        bool        airportOrnithopterPatrol = false;
        /// With City Plane Bombing: the plane lays a stick of bombs along its course while enemy
        /// buildings are under it, one bomb every half tile, each a larger Ornithopter rocket
        /// impact (CityAircraft::kStick*). Off is the single aimed bomb per building tile of the
        /// first bombing rule (kBomb*). INI key only.
        bool        cityPlaneCarpetBombing = true;
        /// Each leg of a city airplane's flight is a run across a random enemy building and on
        /// beyond it (AmbientAirplane::pickBombingRun). Off is Micropolis's random waypoint
        /// anywhere on the map. INI key only.
        bool        cityPlaneBombingRuns = true;
        /// A powered Airport launches a city airplane at once for CityAircraft::kPlanePrice
        /// credits (Airport::buyAirplane): a button for a human, a budget rule for QuantBot
        /// (QuantBot::buyCityAirplanes). Off, planes only come from the Airport's free roll.
        /// INI key only. A bought plane launches in the cycle it is paid for (Stefan, 2026-11-29:
        /// "revert planes so that they take no build time so you can spam them when you have excess
        /// money"); the City Plane Build Time rule of protocols 137-201 is retired.
        bool        cityPlanePurchase = true;
        /// Each Airport has its own free plane (Stefan, 2026-11-26: "you get a free plane per airport"):
        /// up to one free plane in the air per Airport, each on its own five-minute clock. Off, a house
        /// has one free plane in the air whatever its Airports, as up to protocol 136. INI key only.
        bool        cityPlaneFreePerAirport = true;
        /// A plane that is shot down explodes as three of its own bombs, laid along its heading a
        /// stick's spacing apart (Stefan, 2026-11-26: "make planes blow up as 3 of their bombs when
        /// they die, current explosion too small"; AmbientAirplane::crash). Off, the crash is one stick
        /// bomb's damage on the tile it falls on, as up to protocol 138. INI key only.
        bool        cityPlaneCrashBombs = true;
        /// City games: a Park is a road for the city simulation (Stefan, 2026-11-27: "count a park
        /// as a road (without the movement bonus) as a way to also increase value"). A lot beside
        /// a Park has road access for zone growth, and city traffic may cross Parks; units get no
        /// road speed on a Park, and a Park still blocks them as any building does (Tile::
        /// isRoadConnection, DuneCity::isTrafficConnector). Off, a Park is scenery only, as up to
        /// protocol 142. INI key only.
        bool        parksCountAsRoads = true;
        /// City games: human and AI infantry may garrison own zones and capture enemy zones.
        /// The rule also enables the AI's zone defence, reinforcement, capture raids, levies
        /// and capture chains. Off forbids zone garrison/capture for every player, including
        /// the legacy damaged-building capture path. Ordinary non-city capture is unchanged.
        /// INI key "Garrisoning and Capturing"; MOD18 bit 5 is set when off.
        bool        garrisoningAndCapturing = true;
        /// City games: every house may build or import every normal unit, with its existing
        /// technology, upgrades and prerequisites. Palace specials remain house-specific.
        /// INI key "All Units for All Houses"; MOD19 bit 2 is set when on.
        bool        allUnitsForAllHouses = false;
        /// A Fremen Palace calls a sandworm its house controls instead of Fremen warriors (Stefan,
        /// 2026-11-27: "i want freeman house to get a worm as its palace special"): Hunt eats enemy
        /// units on its sand, Spice Bloom bursts it into a spice field (include/units/
        /// PalaceWormRules.h). Off, the Fremen Palace calls warriors, as up to protocol 144. INI key only.
        bool        fremenPalaceWorm = true;
        /// City games: a house needs a displayed city population of DuneCity::kStarportPopulation
        /// (5,000) to start a Starport (docs/city-economy-balance.md, "Starport population").
        bool        starportPopulation;

        /// Tornie-family rules; ignored by other content families.
        bool        alliedControl = false;
        bool        alliedBuilding = false;
        bool        easyMode = false;
        bool        chaosMode = false;
        bool        sellingBuildings = true;

        /// The lobby's per-house harvester ceiling, or 0 for none. Unchecked (-1) and 0 both mean no
        /// ceiling for the house; only unchecked leaves each AI its difficulty's own limit
        /// (QuantBot::configuredCustomHarvesterLimit).
        /// Every engine and AI reader goes through this, so no reader can take 0 as "zero harvesters".
        int harvesterCeiling() const {
            return maximumNumberOfHarvestersOverride > 0 ? maximumNumberOfHarvestersOverride : 0;
        }
    } gameOptions;
};

// Fixed underlying type: house ids are decoded from packets and files before they are
// validated, and without one any value outside -16..15 is undefined behaviour to hold.
typedef enum : int
{
    HOUSE_UNUSED    = -2,
    HOUSE_INVALID   = -1,
    HOUSE_HARKONNEN =  0,
    HOUSE_ATREIDES  =  1,
    HOUSE_ORDOS     =  2,
    HOUSE_FREMEN    =  3,
    HOUSE_SARDAUKAR =  4,
    HOUSE_MERCENARY =  5,
    HOUSE_NEUTRAL   =  6,
    HOUSE_REBELS    =  7,
    HOUSE_CUSTOM     = 8,
    HOUSE_WILDSPADE  = 9,
    HOUSE_KLESHMERSH = 10,
    HOUSE_THARPIQUE  = 11,
    /// 'Natives': the non-player house that owns every sandworm and every trooper raised by
    /// city crime. Never selectable or listed, has no players, no base and no city, and plays
    /// on its own team NATIVES_TEAM (hostile to every other house, anonymous team-0 houses
    /// included; ignored by win/lose). Created on first use by Game::getOrCreateNativesHouse().
    HOUSE_NATIVES    = 12,
    NUM_HOUSES
} HOUSETYPE;

constexpr int NUM_LEGACY_HOUSES = 8;
constexpr int NUM_CAMPAIGN_HOUSES = HOUSE_CUSTOM + 1;
/// Houses a player can hold. Saves before SAVEGAMEVERSION 9871 stored exactly this many.
constexpr int NUM_PLAYER_HOUSES = HOUSE_NATIVES;
/// Storage capacity; CustomGamePlayerPolicy keeps non-family lobbies at nine rows.
constexpr int MAX_CUSTOM_GAME_PLAYERS = NUM_PLAYER_HOUSES;
constexpr int NUM_BASE_HOUSE_COLOR_SLOTS = NUM_CAMPAIGN_HOUSES;

constexpr bool isNativesHouse(int house) noexcept { return house == HOUSE_NATIVES; }
/// A house id a player, a lobby row, a map section or a command may name.
constexpr bool isPlayerHouseID(int house) noexcept { return house >= HOUSE_HARKONNEN && house < NUM_PLAYER_HOUSES; }

constexpr int HOUSECOLOR_CUSTOM_DARK_VIOLET   = NUM_BASE_HOUSE_COLOR_SLOTS;
constexpr int HOUSECOLOR_CUSTOM_FUCHSIA       = NUM_BASE_HOUSE_COLOR_SLOTS + 1;
constexpr int HOUSECOLOR_CUSTOM_TEAL          = NUM_BASE_HOUSE_COLOR_SLOTS + 2;
constexpr int HOUSECOLOR_CUSTOM_BRIGHT_YELLOW = NUM_BASE_HOUSE_COLOR_SLOTS + 3;
constexpr int HOUSECOLOR_CUSTOM_APPLE_GREEN   = NUM_BASE_HOUSE_COLOR_SLOTS + 4;
constexpr int HOUSECOLOR_CUSTOM_LIGHT_PINK    = NUM_BASE_HOUSE_COLOR_SLOTS + 5;
constexpr int NUM_CUSTOM_HOUSE_COLORS         = 6;
constexpr int HOUSECOLOR_GUEST_1               = NUM_BASE_HOUSE_COLOR_SLOTS + NUM_CUSTOM_HOUSE_COLORS;
constexpr int HOUSECOLOR_GUEST_2               = HOUSECOLOR_GUEST_1 + 1;
constexpr int HOUSECOLOR_GUEST_3               = HOUSECOLOR_GUEST_1 + 2;
/// The Natives' own colour (a private leather-brown ramp). Never offered in a lobby.
constexpr int HOUSECOLOR_NATIVES               = HOUSECOLOR_GUEST_3 + 1;

constexpr int migrateLegacyHouseColorSlot(int colorSlot) noexcept {
    return (colorSlot >= NUM_LEGACY_HOUSES
            && colorSlot < NUM_LEGACY_HOUSES + NUM_CUSTOM_HOUSE_COLORS)
        ? colorSlot + 1
        : colorSlot;
}
constexpr int NUM_HOUSE_COLOR_SLOTS           = HOUSECOLOR_NATIVES + 1;

typedef enum {
    RIGHT,
    RIGHTUP,
    UP,
    LEFTUP,
    LEFT,
    LEFTDOWN,
    DOWN,
    RIGHTDOWN,
    NUM_ANGLES
} ANGLETYPE;

typedef enum : int {
    Drop_Invalid = -1,
    Drop_North,         ///< unit will appear at a random position at the top of the map
    Drop_East,          ///< unit will appear at a random position on the right side of the map
    Drop_South,         ///< unit will appear at a random position at the bottom of the map
    Drop_West,          ///< unit will appear at a random position on the left side of the map
    Drop_Air,           ///< unit will be dropped at a random position
    Drop_Visible,       ///< unit will be dropped at a random position in the middle of the map
    Drop_Enemybase,     ///< unit will be dropped near the enemy base
    Drop_Homebase,      ///< unit will be dropped near the base of the owner of the new unit
    Drop_FirstCell = 100    ///< Drop_FirstCell + n: a carryall drop on tile n of the map ("Cell:n", Razor Missions)
} DropLocation;

typedef enum {
    AITeamBehavior_Invalid = -1,
    AITeamBehavior_Normal,            ///< Attack units and/or structures when building up the team is complete
    AITeamBehavior_Guard,             ///< Same as AITeamBehavior_Normal
    AITeamBehavior_Kamikaze,          ///< Directly attack structures when building up the team is complete
    AITeamBehavior_Staging,           ///< A team in the process of being built up
    AITeamBehavior_Flee               ///< Do nothing (Unimplemented in Dune II?)
} AITeamBehavior;

typedef enum {
    AITeamType_Invalid = -1,
    AITeamType_Foot,
    AITeamType_Wheeled,
    AITeamType_Tracked,
    AITeamType_Winged,
    AITeamType_Slither,
    AITeamType_Harvester
} AITeamType;

#endif //DATATYPES_H
