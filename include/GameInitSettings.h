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

#ifndef GAMEINITINFOCLASS_H
#define GAMEINITINFOCLASS_H

#include "Definitions.h"
#include "DataTypes.h"
#include "SpiceIncome.h"
#include <Campaign/CoopCampaignSession.h>
#include <misc/InitialTerrain.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>

#include <string>


namespace DuneCityCampaign { struct Campaign; }

class GameInitSettings
{
public:

    enum class GraphicsSkin : Uint32 {
        SimCity = 0,
        Dune2 = 1
    };

    static GraphicsSkin sanitizeGraphicsSkin(Uint32 value) {
        return value == static_cast<Uint32>(GraphicsSkin::Dune2)
            ? GraphicsSkin::Dune2 : GraphicsSkin::SimCity;
    }

    class PlayerInfo {
    public:
        PlayerInfo(const std::string& newPlayerName, const std::string& newPlayerClass)
         : playerName(newPlayerName), playerClass(newPlayerClass) {
        }

        explicit PlayerInfo(InputStream& stream) {
            playerName = stream.readString();
            playerClass = stream.readString();
        }

        void save(OutputStream& stream) const {
            stream.writeString(playerName);
            stream.writeString(playerClass);
        }

        std::string playerName;
        std::string playerClass;
    };

    class HouseInfo {
    public:
        HouseInfo(HOUSETYPE newHouseID, int newTeam)
         : houseID(newHouseID),
           colorOfHouse((newHouseID >= HOUSE_WILDSPADE && newHouseID <= HOUSE_THARPIQUE)
                            ? HOUSECOLOR_GUEST_1 + (newHouseID - HOUSE_WILDSPADE)
                            : newHouseID),
           team(newTeam) {
        }

        explicit HouseInfo(InputStream& stream) {
            houseID = (HOUSETYPE) stream.readSint32();
            colorOfHouse = HOUSE_INVALID;
            team = stream.readSint32();

            Uint32 numPlayerInfo = stream.readUint32();
            // A player info is two length-prefixed strings, so at least 8 bytes. On a
            // packet-backed stream this refuses a count that cannot possibly be there before
            // anything is allocated; file streams keep their existing behaviour.
            stream.requireReadableElements(numPlayerInfo, 8);
            for(Uint32 i=0;i<numPlayerInfo;i++) {
                playerInfoList.push_back(PlayerInfo(stream));
            }
        }

        /**
            The frozen legacy layout: houseID, team, then the player list. Deliberately not
            extended. Everything added since - colorOfHouse, graphicsSkin, spiceIncomeMultiplier -
            travels in a marked block of its own, because old saves and old peers parse these
            bytes positionally and have no way to skip a field they do not know about.
        */
        void save(OutputStream& stream) const {
            stream.writeSint32(houseID);
            stream.writeSint32(team);

            stream.writeUint32(playerInfoList.size());
            for(const PlayerInfo& playerInfo : playerInfoList) {
                playerInfo.save(stream);
            }
        }

        inline void addPlayerInfo(const PlayerInfo& newPlayerInfo) { playerInfoList.push_back(newPlayerInfo); };

        typedef std::vector<PlayerInfo> PlayerInfoList;

        HOUSETYPE       houseID;
        int             colorOfHouse;
        int             team;
        GraphicsSkin    graphicsSkin = GraphicsSkin::SimCity;
        /// Spice-delivery income factor for this row, 1x unless the lobby chose otherwise.
        /// Outside the legacy save block above; see SpiceIncome.h.
        Uint32          spiceIncomeMultiplier = SpiceIncome::kDefault;
        PlayerInfoList  playerInfoList;
    };

    typedef std::vector<HouseInfo> HouseInfoList;


    /**
        Default constructor.
        The constructed GameInitSettings object is empty
    */
    GameInitSettings();

    /**
        Constructor for specifying the start of a campaign
        \param  newHouseID          the house to play the campaign with
        \param  gameOptions         the options for this game
    */
    GameInitSettings(HOUSETYPE newHouseID, const SettingsClass::GameOptionsClass& gameOptions, int startLevel = 1);

    /**
        Constructor for continuing a campaign at the specified mission
        \param  prevGameInitInfoClass       the init settings of the previous mission in the campaign
        \param  nextMission                 the number of the mission to continue the campaign
        \param  alreadyPlayedRegions        a bit set describing which regions were already played (used to forbid playing these again)
        \param  alreadyShownTutorialHints   contains flags for each tutorial hint (see enum HumanPlayer::TutorialHint)
    */
    GameInitSettings(const GameInitSettings& prevGameInitInfoClass, int nextMission, Uint32 alreadyPlayedRegions, Uint32 alreadyShownTutorialHints);

    /**
        Constructor for specifying the start of a skirmish mission in the campaign
        \param  newHouseID          the house specifying from which campaign the mission is from
        \param  newMission          the number of the mission (1 - 22)
        \param  gameOptions         the options for this game
    */
    GameInitSettings(HOUSETYPE newHouseID, int newMission, const SettingsClass::GameOptionsClass& gameOptions);

    /**
        Constructor for specifying the start of a custom map
        \param  mapfile             the name of the map (without extension)
        \param  filedata            the data of the map file
        \param  multiplePlayersPerHouse     allow multiple players per house
        \param  gameOptions         the options for this game
    */
    GameInitSettings(const std::string& mapfile, const std::string& filedata, bool multiplePlayersPerHouse, const SettingsClass::GameOptionsClass& gameOptions);

    /**
        Constructor for specifying the start of a multiplayer custom map
        \param  mapfile             the name of the map (without extension)
        \param  filedata            the data of the map file
        \param  serverName          the name of the game server
        \param  multiplePlayersPerHouse     allow multiple players per house
        \param  gameOptions         the options for this game
    */
    GameInitSettings(const std::string& mapfile, const std::string& filedata, const std::string& serverName, bool multiplePlayersPerHouse, const SettingsClass::GameOptionsClass& gameOptions);

    /**
        Constructor for specifying the loading of a savegame. If the given filename contains no valid savegame
        an exception is thrown.
        \param  savegame    the name of the savegame
    */
    explicit GameInitSettings(const std::string& savegame);

    /**
        Constructor for specifying the loading of a network savegame. If the given filename contains no valid savegame
        an exception is thrown.
        \param  savegame    the name of the savegame
        \param  filedata    the data of the savegame file
        \param  serverName  the name of the game server
    */
    GameInitSettings(const std::string& savegame, const std::string& filedata, const std::string& serverName);

    /**
        Load the game init info from a stream
        \param  stream  the stream to load from
    */
    explicit GameInitSettings(InputStream& stream);

    ~GameInitSettings();

    void save(OutputStream& stream) const;
    void migrateLegacyHouseColorSlots();
    void enableCoop(bool campaign, const std::string& serverName);
    static GameInitSettings readSaveSetup(InputStream& stream, HouseInfoList& houses);
    void configureCoopSave(const GameInitSettings& saved, const HouseInfoList& houses);
    void setScenarioData(const std::string& data) {
        filedata = data;
        coopContextCached = false;
        coopHarvestCached = false;
        civilizationWarsCached = false;
        initialSpiceTilePermille = -2;
        initialTerrainCached = false;
    }
    void setMapData(const std::string& data) { setScenarioData(data); }
    /// Immutable initial spice density from saved explicit tiles or native seeded campaign maps.
    /// Cached derived state, never serialized; missing/malformed scenarios return -1.
    int getInitialSpiceTilePermille() const;
    /// Immutable initial terrain counts of the same saved scenario's explicit grid (map-scoped
    /// AI repairs). Seeded original maps, generator-seeded custom maps and missing/malformed
    /// scenarios are unknown. Cached derived state, never serialized.
    const InitialTerrain& getInitialTerrain() const;
    const std::optional<coop::Context>& getCoopCampaignContext() const;
    struct CoopHarvestObjective {
        int quota = 0;
        std::array<int, 4> houses{{-1, -1, -1, -1}};
    };
    const CoopHarvestObjective& getCoopHarvestObjective() const;
    bool isTornieFamilyMatch() const;
    /// Generated-map lane rules only; a mod name or arbitrary scenario never opts in.
    bool isCivilizationWars() const;
    bool isEasyModeEnabled() const;
    bool isEasyModeHouse(int ownerHouse) const;
    int campaignPurchasePrice(int price, int ownerHouse) const;
    int campaignStartingCredits(int credits, int ownerHouse) const;
    bool isChaosModeEnabled() const;
    bool isChaosCampaignEligible() const;
    void setAllianceOptions(bool control, bool building) {
        gameOptions.alliedControl = control;
        gameOptions.alliedBuilding = building;
    }


    inline GameType getGameType() const { return gameType; };
    inline HOUSETYPE getHouseID() const { return houseID; };
    inline int getMission() const { return mission; };
    inline Uint32 getAlreadyPlayedRegions() const { return alreadyPlayedRegions; };
    inline Uint32 getAlreadyShownTutorialHints() const { return alreadyShownTutorialHints; };
    inline const std::string& getFilename() const { return filename; };
    /// Plays the reworked RWRK_ missions (misc/ReworkedCampaign.h); kept by the next mission and saves.
    bool isReworkedCampaign() const;
    /// Switches a campaign or single mission to its reworked map. Call before the game starts.
    void useReworkedMaps();
    const DuneCityCampaign::Campaign* cityCampaign() const;
    bool isDuneCityCampaign() const;
    static GameInitSettings duneCityCampaign(const DuneCityCampaign::Campaign& campaign, int mission,
                                             bool singleMission, const SettingsClass::GameOptionsClass& gameOptions);
    bool isRazorMissionsCampaign() const;
    /// A saved game on one of the "Razor Missions" maps of DuneCity 1.0.893 and earlier.
    bool isLegacyRazorCampaign() const;
    /// `set` is the place in RazorMissionsCampaign::kSets.
    static GameInitSettings razorMissionsCampaign(HOUSETYPE house, int mission, bool singleMission,
                                                  const SettingsClass::GameOptionsClass& gameOptions, int set = 0);
    inline const std::string& getFiledata() const { return filedata; };
    inline const std::string& getServername() const { return servername; };
    GameInitSettings networkSnapshot(const std::string& data) const {
        GameInitSettings result(*this);
        result.gameType=GameType::LoadMultiplayer;
        result.filename="online-resume.dls"; result.setScenarioData(data); result.houseInfoList.clear();
        // Local observation is a property of this machine's setup screen, never of a snapshot
        // handed to a peer. A network observer is admitted through the spectator grant instead.
        result.localSpectator=false;
        return result;
    }
    inline Uint32 getRandomSeed() const { return randomSeed; };
    inline void setRandomSeed(Uint32 seed) { randomSeed = seed; }

    /**
        Offline Custom Game "Spectate": every map faction is left to an AI and this machine
        watches. Deliberately *not* part of save() or the stream constructor and deliberately
        not sent to a peer, so the savegame and network formats are untouched; Game persists
        observation through the existing non-network local-player byte instead.
    */
    inline bool isLocalSpectator() const { return localSpectator; };
    inline void setLocalSpectator(bool spectate) { localSpectator = spectate; };

    inline bool isMultiplePlayersPerHouse() const { return multiplePlayersPerHouse; };
    inline void setMultiplePlayersPerHouse(bool multiplePlayersPerHouse) { this->multiplePlayersPerHouse = multiplePlayersPerHouse; };
    inline const SettingsClass::GameOptionsClass& getGameOptions() const { return gameOptions; };
    void setGameOptions(const SettingsClass::GameOptionsClass& options) {
        gameOptions = options;
        chaosCampaignEligible = chaosCampaignEligible && options.chaosMode;
    }
    /// Read side only: the stream's city rules byte left bit 2 clear, which before protocol 202 meant
    /// the retired City Plane Build Time rule was on. Only a save from 9899 up to 9912 consults it, to
    /// launch the planes its Airports were still building (Game::loadSaveGame). Never written,
    /// compared or hashed.
    inline bool legacyCityPlaneBuildTime() const { return legacyPlaneBuildTime; }
    inline GraphicsSkin getCampaignGraphicsSkin() const { return campaignGraphicsSkin; };
    inline void setCampaignGraphicsSkin(GraphicsSkin skin) { campaignGraphicsSkin = skin; };

    /// Mod that was active when this game was created. Persisted in
    /// savegames and shipped over the network so clients can mirror the
    /// host's mod choice (e.g. enable city-sim features when the host
    /// is on the dunecity mod).
    inline const std::string& getModName() const { return modName; }
    const std::string& getModChecksum() const { return modChecksum; }
    const std::string& getModRevisionHash() const { return modRevisionHash; }
    const std::string& getMapRevisionHash() const { return mapRevisionHash; }
    const std::string& getMapRevisionManifest() const { return mapRevisionManifest; }
    Uint32 getModRevisionVersion() const { return modRevisionVersion; }
    Uint32 getMapRevisionVersion() const { return mapRevisionVersion; }
    void setModRevision(const std::string& hash, Uint32 version) { modRevisionHash = hash; modRevisionVersion = version; }
    void setMapRevision(const std::string& hash, Uint32 version, const std::string& manifest) {
        mapRevisionHash = hash; mapRevisionVersion = version; mapRevisionManifest = manifest;
    }
    void setModIdentity(const std::string& name, const std::string& checksum) {
        modName = name;
        modChecksum = checksum;
        tornieFamilyCached = false;
        coopContextCached = false;
        coopHarvestCached = false;
    }
    /// VERSION of the build that wrote the save these settings were read from; empty for a new
    /// game. A shipped mod's pinned revision carries that release's stamp in its mod.ini (see
    /// WorkshopGameContent::resolveMod). Like localSpectator: never serialized, never transmitted.
    const std::string& getSavedGameVersion() const { return savedGameVersion; }
    void setSavedGameVersion(const std::string& version) { savedGameVersion = version; }
    inline void setGameSpeed(int gameSpeed) { gameOptions.gameSpeed = gameSpeed; };
    inline void setImmortalHumanPlayer(bool immortal) { gameOptions.immortalHumanPlayer = immortal; };
    inline void disableResearch() { gameOptions.researchLab = false; };
    bool hasStrictChoam() const;

    inline void addHouseInfo(const HouseInfo& newHouseInfo) { houseInfoList.push_back(newHouseInfo); };
    inline void clearHouseInfo() { houseInfoList.clear(); };
    inline const HouseInfoList& getHouseInfoList() const { return houseInfoList; };

    inline void setHouseID(HOUSETYPE houseID) { this->houseID = houseID; };

private:
    static std::string getScenarioFilename(HOUSETYPE newHouse, int mission);

    /**
        This method checks if it is possible to load a savegame and if the magic number is correct. If there is an error an exception is thrown.
        \param savegame the name of the file to check
    */
    static void checkSaveGame(const std::string& savegame);


    /**
        This method checks if it is possible to load a savegame and if the magic number is correct. If there is an error an exception is thrown.
        \param stream the strean to read the data from
    */
    static void checkSaveGame(InputStream& stream);


    GameType        gameType = GameType::Invalid;

    HOUSETYPE       houseID = HOUSE_INVALID;
    int             mission = 0;
    Uint32          alreadyPlayedRegions = 0;
    Uint32          alreadyShownTutorialHints = 0xFFFFFFFF;

    std::string     filename;
    std::string     filedata;
    std::string     servername;

    Uint32          randomSeed = 0;

    bool            multiplePlayersPerHouse = false;
    bool            chaosCampaignEligible = false;
    mutable bool    tornieFamilyCached = false;
    mutable bool    tornieFamilyMatch = false;
    mutable bool    coopContextCached = false;
    mutable std::optional<coop::Context> coopContext;
    mutable bool    coopHarvestCached = false;
    mutable CoopHarvestObjective coopHarvestObjective;
    mutable bool    civilizationWarsCached = false;
    mutable bool    civilizationWars = false;
    mutable bool    strictChoamCached = false;
    mutable bool    strictChoam = false;
    mutable int     initialSpiceTilePermille = -2;
    mutable bool    initialTerrainCached = false;
    mutable InitialTerrain initialTerrain;

    /// Local-only; see isLocalSpectator(). Never serialized, never transmitted.
    bool            localSpectator = false;

    SettingsClass::GameOptionsClass gameOptions;
    bool            legacyPlaneBuildTime = false;   ///< See legacyCityPlaneBuildTime(); read side only
    GraphicsSkin    campaignGraphicsSkin = GraphicsSkin::SimCity;

    // Mod info for save/replay compatibility
    std::string     modName = "vanilla";      ///< Name of active mod when game was started
    std::string     modChecksum = "";         ///< Combined mod checksum for verification

    std::string modRevisionHash, mapRevisionHash, mapRevisionManifest;
    Uint32 modRevisionVersion = 0, mapRevisionVersion = 0;
    std::string     savedGameVersion;          ///< Local-only; see getSavedGameVersion().
    HouseInfoList   houseInfoList;
};

#endif // GAMEINITINFOCLASS_H
