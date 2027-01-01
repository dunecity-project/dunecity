# Set DUNELEGACY_DATADIR only for Linux FHS installs (with trailing slash so
# callers that concatenate subdirs without a separator still work, e.g.
# GFXManager's imported_sprites paths). Windows and macOS leave it unset so
# getDuneLegacyDataDir() falls through to SDL_GetBasePath() at runtime,
# making the install relocatable.
if(EMSCRIPTEN)
    set(DUNELEGACY_DATADIR "/")
elseif(NOT WIN32 AND NOT APPLE)
    set(DUNELEGACY_DATADIR "${CMAKE_INSTALL_FULL_DATADIR}/${PROJECT_NAME}/")
endif()

# Configure config.h (must come after DUNELEGACY_DATADIR is conditionally set)
configure_file(
    ${CMAKE_SOURCE_DIR}/include/config.h.in
    ${CMAKE_BINARY_DIR}/include/config.h
)

# Main executable
if(IOS)
    # Flat iOS application bundle: the executable, Info.plist, icons and the
    # game payload all sit in the bundle root, which SDL_GetBasePath() returns.
    add_executable(dunecity MACOSX_BUNDLE)
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(DUNECITY_IOS_PLATFORM "iPhoneSimulator")
    else()
        set(DUNECITY_IOS_PLATFORM "iPhoneOS")
    endif()
    # A personal or team provisioning profile may require its own identifier.
    set(DUNECITY_IOS_BUNDLE_ID "net.dunecity.DuneCity" CACHE STRING "iOS bundle identifier")
    set_target_properties(dunecity PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Dune City"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${DUNECITY_IOS_BUNDLE_ID}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/IDE/iOS/Info.plist"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${DUNECITY_IOS_BUNDLE_ID}"
    )
elseif(APPLE)
    # Create macOS application bundle
    add_executable(dunecity MACOSX_BUNDLE)
    
    # Set bundle properties
    set_target_properties(dunecity PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Dune City"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_LONG_VERSION_STRING "${DUNECITY_DISPLAY_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "dunecity.icns"
        MACOSX_BUNDLE_GUI_IDENTIFIER "net.dunecity.DuneCity"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/IDE/xCode/Info.plist"
        MACOSX_BUNDLE_COPYRIGHT "© Dune City Team"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "net.dunecity.DuneCity"
    )
    
    # Add icon to bundle
    set_source_files_properties(${CMAKE_SOURCE_DIR}/dunecity.icns PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(dunecity PRIVATE ${CMAKE_SOURCE_DIR}/dunecity.icns)
elseif(ANDROID)
    add_library(dunecity SHARED)
    set_target_properties(dunecity PROPERTIES OUTPUT_NAME main)
else()
    add_executable(dunecity)
endif()

# Enable Win32 subsystem on Windows
if(WIN32)
    if(MSVC)
        # Add Windows resource file with icon for MSVC
        target_sources(dunecity PRIVATE "${CMAKE_SOURCE_DIR}/resource.rc")
        # Set application icon properties for MSVC
        set_target_properties(dunecity PROPERTIES
            VS_DPI_AWARE "PerMonitor"
            WIN32_EXECUTABLE TRUE)
        
        target_link_options(dunecity PRIVATE
            $<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS>
            $<$<CONFIG:Debug>:/SUBSYSTEM:CONSOLE>
        )
    else()
        # For MinGW, add the resource file with the icon
        configure_file(
            "${CMAKE_CURRENT_SOURCE_DIR}/dunecity.rc"
            "${CMAKE_CURRENT_BINARY_DIR}/dunecity.rc"
            COPYONLY
        )
        target_sources(dunecity PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/dunecity.rc")
        
        # MinGW equivalent for Windows subsystem
        if(CMAKE_BUILD_TYPE STREQUAL "Release")
            target_link_options(dunecity PRIVATE -mwindows)
        else()
            target_link_options(dunecity PRIVATE -mconsole)
        endif()
    endif()
    
    # When using vcpkg, CMake will automatically handle DLL copying
    # Add a post-build message for confirmation
    add_custom_command(TARGET dunecity POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E echo "vcpkg will automatically copy required DLLs to output directory"
        COMMENT "Checking for SDL2 DLLs..."
    )
endif()

# Precompiled headers
if(DUNECITY_ENABLE_PCH AND WIN32 AND MSVC)
    target_precompile_headers(dunecity
        PRIVATE
            ${PCH_HEADER}
    )
    target_sources(dunecity
        PRIVATE
            ${PCH_SOURCE}
    )
endif()

# All source files
target_sources(dunecity
    PRIVATE
        # Root sources
        AStarSearch.cpp
        PathWorkerPool.cpp
        Bullet.cpp
        BulldozeTool.cpp
        Choam.cpp
        Command.cpp
        CommandData.cpp
        CommandManager.cpp
        CityScore.cpp
        CrashHandler.cpp
        CursorManager.cpp
        Explosion.cpp
        FormationOrders.cpp
        FormationPlanner.cpp
        Game.cpp
        WeaponRangeOverlay.cpp
        GameInitSettings.cpp
        GameInterface.cpp
        HighResBuildingDamage.cpp
        HighResEffects.cpp
        HighResLighting.cpp
        HighResTerrain.cpp
        House.cpp
        Map.cpp
        SpatialGrid.cpp
        MapSeed.cpp
        globals.cpp
        main.cpp
        mmath.cpp
        ObjectBase.cpp
        ObjectData.cpp
        ObjectManager.cpp
        ObjectPointer.cpp
        RadarView.cpp
        ScreenBorder.cpp
        sand.cpp
        SoundPlayer.cpp
        Tile.cpp

        # Separate-house Tornie-family campaign progression
        Campaign/CoopCampaignSession.cpp
        Campaign/CoopCampaignTransition.cpp
        Campaign/CoopCampaignRuntime.cpp

        # Offline local achievements (observations never participate in simulation)
        Achievements/AchievementManager.cpp
        Achievements/AchievementEvents.cpp

        # Audio
        audio/sounds.cpp

        # INIMap
        INIMap/INIMapLoader.cpp
        INIMap/INIMapEditorLoader.cpp
        INIMap/INIMapPreviewCreator.cpp
        INIMap/CampaignMapLibrary.cpp
        INIMap/MapLibrary.cpp
        INIMap/MatchMapExport.cpp
        INIMap/UserMaps.cpp

        # FileClasses
        FileClasses/Animation.cpp
        FileClasses/Cpsfile.cpp
        FileClasses/Decode.cpp
        FileClasses/FileManager.cpp
        FileClasses/FontManager.cpp
        FileClasses/RetroPixelFont.cpp
        FileClasses/GFXManager.cpp
        FileClasses/EnhancedAtlasCache.cpp
        FileClasses/Icnfile.cpp
        FileClasses/IndexedTextFile.cpp
        FileClasses/INIFile.cpp
        FileClasses/LoadSavePNG.cpp
        FileClasses/lodepng.cpp
        FileClasses/MentatTextFile.cpp
        FileClasses/Pakfile.cpp
        FileClasses/Palfile.cpp
        FileClasses/PictureFactory.cpp
        FileClasses/POFile.cpp
        FileClasses/SFXManager.cpp
        FileClasses/Shpfile.cpp
        FileClasses/TextManager.cpp
        FileClasses/TTFFont.cpp
        FileClasses/Vocfile.cpp
        FileClasses/Wsafile.cpp
        FileClasses/adl/sound_adlib.cpp
        FileClasses/adl/surroundopl.cpp
        FileClasses/adl/woodyopl.cpp
        FileClasses/music/ADLPlayer.cpp
        FileClasses/music/AlternativeMusicPlayer.cpp
        FileClasses/music/SoundtrackPack.cpp
        FileClasses/music/DirectoryPlayer.cpp
        FileClasses/music/XMIPlayer.cpp
        FileClasses/xmidi/xmidi.cpp

        # GUI
        GUI/Button.cpp
        GUI/GUIStyle.cpp
        GUI/Widget.cpp
        GUI/Window.cpp
        GUI/ScrollBar.cpp
        GUI/ListBox.cpp
        GUI/DropDownBox.cpp
        GUI/TextView.cpp
        GUI/RadioButtonManager.cpp
        GUI/dune/AchievementsWindow.cpp
        GUI/dune/ChatManager.cpp
        GUI/dune/FeedbackWindow.cpp
        GUI/dune/CityBudgetWindow.cpp
        GUI/dune/HouseStatsWindow.cpp
        GUI/dune/DuneStyle.cpp
        GUI/dune/GameOptionsWindow.cpp
        GUI/dune/LoadSaveWindow.cpp
        GUI/dune/SaveMapWindow.cpp
        GUI/dune/RestartDifficultyWindow.cpp
        GUI/dune/InGameMenu.cpp
        GUI/dune/InGameSettingsMenu.cpp
        GUI/dune/NewsTicker.cpp
        GUI/dune/MessageTicker.cpp
        GUI/dune/BuilderList.cpp
        GUI/dune/DisasterNotification.cpp
        GUI/dune/WaitingForOtherPlayers.cpp

        # Menu
        Menu/MenuBase.cpp
        Menu/PlaySetup.cpp
        Menu/MainMenu.cpp
        Menu/DisplayMenu.cpp
        Menu/SinglePlayerMenu.cpp
        Menu/SinglePlayerSkirmishMenu.cpp
        Menu/RandomSkirmishMenu.cpp
        Menu/CivWarsMenu.cpp
        Menu/CustomGameMenu.cpp
        Menu/CustomGamePlayers.cpp
        Menu/CoopCampaignMenu.cpp
        Menu/CustomGameStatsMenu.cpp
        Menu/OptionsMenu.cpp
        Menu/AboutMenu.cpp
        Menu/HouseChoiceMenu.cpp
        Menu/MentatMenu.cpp
        Menu/MultiPlayerMenu.cpp
        Menu/CrossplayMenu.cpp
        Menu/BriefingMenu.cpp
        Menu/HouseChoiceInfoMenu.cpp
        Menu/MentatHelp.cpp
        Menu/MapChoice.cpp
        Menu/CampaignStatsMenu.cpp
        Menu/ModMenu.cpp
        Menu/ModEditorMenu.cpp
        Menu/Dune2RAssetMenu.cpp
        Menu/Dune2REditorMenu.cpp
        Menu/Dune2RReadinessMenu.cpp
        Menu/Dune2RLocalEditorMenu.cpp
        Menu/HowToPlayMenu.cpp

        # Network
        Network/LANGameFinderAndAnnouncer.cpp
        Network/NetworkManager.cpp
        Network/CoopCampaignTransport.cpp
    Network/WebRtcPeerLifecycle.cpp
        Network/LateJoin.cpp
        Network/ObserverStream.cpp
        Network/SnapshotTransfer.cpp
        Network/GamePayloadRouter.cpp
        Network/RoomRelayClient.cpp
        Network/RoomAdmissionClient.cpp
        Network/FeedbackClient.cpp

        Network/DirectRoomTransport.cpp
        Network/BoundedHttpClient.cpp
        Network/ENetHttp.cpp
        Network/MetaServerClient.cpp
        Network/VersionChecker.cpp
        Network/UPnPManager.cpp
        Network/StunClient.cpp

        # Players
        players/Player.cpp
        players/HumanPlayer.cpp
        players/PlayerFactory.cpp
        players/AIPlayer.cpp
        players/CampaignAIPlayer.cpp
        players/RazorAIPlayer.cpp
        players/AIDecisionLog.cpp
        players/DeviationReward.cpp
        players/QuantBot.cpp
        players/QuantBotSaveLoad.cpp
        players/QuantBotColonisation.cpp
        players/QuantBotBuild.cpp
        players/QuantBotPalaceWorm.cpp
        players/QuantBotBuildProducers.cpp
        players/QuantBotBuildYard.cpp
        players/QuantBotPlacement.cpp
        players/QuantBotParks.cpp
        players/QuantBotGarrison.cpp
        players/QuantBotInfantry.cpp
        players/QuantBotInfantry.cpp
        players/QuantBotTurretFront.cpp
        players/QuantBotBeachhead.cpp
        players/QuantBotCityLessons.cpp
        players/QuantBotRedevelop.cpp
        players/QuantBotArmy.cpp
        players/QuantBotBlob.cpp
        players/QuantBotAirlift.cpp
        players/QuantBotForce.cpp
        players/QuantBotKnowledge.cpp
        players/QuantBotMissionAuthority.cpp
        players/QuantBotStyle.cpp
        players/QuantBotStrategy.cpp
        players/QuantBotAir.cpp
        players/QuantBotHarvesters.cpp
        players/QuantBotSpiceBloom.cpp
        players/QuantBotCampaign.cpp
        players/QuantBotConfig.cpp
        players/SmartBot.cpp

        # Mod System
        mod/Dune2RAssetManager.cpp
        mod/Dune2RLocalImport.cpp
        mod/Dune2RLocalPack.cpp
        mod/WorkshopStore.cpp
        mod/Workshop.cpp
        mod/WorkshopDuplicates.cpp
        mod/WorkshopClient.cpp
        Menu/WorkshopTransferMenu.cpp
        mod/ModManager.cpp
        mod/ChaosMode.cpp
        mod/RadarResearch.cpp

        # Structures
        structures/StructureBase.cpp
        structures/BuilderBase.cpp
        structures/TurretBase.cpp
        structures/Barracks.cpp
        structures/ConstructionYard.cpp
        structures/GunTurret.cpp
        structures/HeavyFactory.cpp
        structures/HighTechFactory.cpp
        structures/IX.cpp
        structures/LightFactory.cpp
        structures/Palace.cpp
        structures/Radar.cpp
        structures/Refinery.cpp
        structures/RepairYard.cpp
        structures/RocketTurret.cpp
        structures/Silo.cpp
        structures/StarPort.cpp
        structures/Wall.cpp
        structures/WindTrap.cpp
        structures/AdvancedWindTrap.cpp
        structures/Worfinery.cpp
        structures/TechCenter.cpp
        structures/ResearchLab.cpp
        structures/Scoutpost.cpp
        structures/LoveFactory.cpp
        structures/ChaosFactory.cpp
        structures/WOR.cpp
        structures/NuclearPlant.cpp
        structures/PoliceStation.cpp
        structures/Stadium.cpp
        structures/Park.cpp
        structures/Airport.cpp
        structures/ZoneStructure.cpp
        structures/ZoneStructureGarrison.cpp

        # Units
        units/UnitBase.cpp
        units/AirUnit.cpp
        units/GroundUnit.cpp
        units/InfantryBase.cpp
        units/TrackedUnit.cpp
        units/TankBase.cpp
        units/Carryall.cpp
    units/ChemicalCarryall.cpp
        units/Devastator.cpp
        units/Deviator.cpp
        units/Frigate.cpp
        units/Harvester.cpp
        units/RebelHarvester.cpp
        units/Launcher.cpp
        units/MCV.cpp
        units/Ornithopter.cpp
        units/Quad.cpp
        units/RaiderTrike.cpp
        units/Saboteur.cpp
        units/SandWorm.cpp
        units/SiegeTank.cpp
        units/Soldier.cpp
        units/SonicTank.cpp
        units/Tank.cpp
        units/Trike.cpp
        units/Trooper.cpp
        units/AmbientAirplane.cpp
        units/AmbientHelicopter.cpp
        units/RazorVehicle.cpp
        units/RocketTrike.cpp
        units/FlameQuad.cpp
        units/GasInfantry.cpp
        units/SonicTrike.cpp
        units/FlameTank.cpp
        units/EliteLauncher.cpp
        units/EliteSiegeTank.cpp
        units/ChemicalSiegeTank.cpp

        # CutScenes
        CutScenes/CutScene.cpp
        CutScenes/Scene.cpp
        CutScenes/Intro.cpp
        CutScenes/Meanwhile.cpp
        CutScenes/Finale.cpp
        CutScenes/CampaignStory.cpp
        CutScenes/VideoEvent.cpp
        CutScenes/WSAVideoEvent.cpp
        CutScenes/FadeOutVideoEvent.cpp
        CutScenes/FadeInVideoEvent.cpp
        CutScenes/HoldPictureVideoEvent.cpp
        CutScenes/CrossBlendVideoEvent.cpp
        CutScenes/TextEvent.cpp
        CutScenes/CutSceneTrigger.cpp

        # MapEditor
        MapEditor/ChoamWindow.cpp
        MapEditor/MapEditor.cpp
        MapEditor/MapEditorInterface.cpp
        MapEditor/MapEditorOperation.cpp
        MapEditor/MapGenerator.cpp
        MapEditor/MapEditorRadarView.cpp
        MapEditor/MapSettingsWindow.cpp
        MapEditor/MapMirror.cpp
        MapEditor/NewMapWindow.cpp
        MapEditor/SkirmishGenerator.cpp
        MapEditor/CivWarsGenerator.cpp
        MapEditor/SkirmishCatalogue.cpp
        MapEditor/LoadMapWindow.cpp
        MapEditor/PlayerSettingsWindow.cpp
        MapEditor/ReinforcementsWindow.cpp
        MapEditor/TeamsWindow.cpp

        # Trigger
        Trigger/TriggerManager.cpp
        Trigger/ReinforcementTrigger.cpp
        Trigger/TimeoutTrigger.cpp
        Trigger/BreachTrigger.cpp
        MissionBriefing.cpp
        MissionObjectives.cpp

        # DuneCity - city-building simulation layer
        dunecity/CitySimulation.cpp
        dunecity/CityEffectsRuntime.cpp
        dunecity/PowerGrid.cpp
        dunecity/ZoneSimulation.cpp
        dunecity/TrafficSimulation.cpp
        dunecity/CityTrafficView.cpp
        dunecity/CityScanner.cpp
        dunecity/CityBudget.cpp
        dunecity/CityEvaluation.cpp
        dunecity/HospitalCare.cpp

        # misc
        misc/AnalyticsInstallID.cpp
        misc/DisplayVersion.cpp
        misc/draw_util.cpp
        misc/FileSystem.cpp
        misc/fnkdat.cpp
        misc/PortableMode.cpp
        misc/format.cpp
        misc/FrameYield.cpp
        misc/IFileStream.cpp
        misc/ReworkedCampaign.cpp
        misc/RazorMissionRules.cpp
        misc/RazorMissionsCampaign.cpp
        misc/md5.cpp
        misc/OFileStream.cpp

        misc/sound_util.cpp
        misc/string_util.cpp
        misc/Scaler.cpp
        misc/SegaHighResUpscaler.cpp
        misc/TouchGestures.cpp
        misc/TouchInput.cpp
        misc/StartLink.cpp
        misc/WebRuntime.cpp
)

# C source files
target_sources(dunecity
    PRIVATE
        # enet
        enet/callbacks.c
        enet/compress.c
        enet/host.c
        enet/list.c
        enet/packet.c
        enet/peer.c
        enet/protocol.c
        enet/unix.c
        enet/win32.c

        # fixmath
        fixmath/fix16.c
        fixmath/fix16_exp.c
        fixmath/fix16_sqrt.c
        fixmath/fix16_str.c
        fixmath/fix16_trig.c
        fixmath/fix32.c
        fixmath/fix32_exp.c
        fixmath/fix32_sqrt.c
        fixmath/fix32_str.c
        fixmath/fix32_trig.c
)

# Platform-specific source files
if(APPLE)
    target_sources(dunecity
        PRIVATE
            ${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m
            ${CMAKE_SOURCE_DIR}/src/misc/GameActivityMac.mm
            ${CMAKE_SOURCE_DIR}/src/misc/MacTrackpad.mm
    )
    # Enable Objective-C ARC (Automatic Reference Counting)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m
            ${CMAKE_SOURCE_DIR}/src/misc/GameActivityMac.mm
            ${CMAKE_SOURCE_DIR}/src/misc/MacTrackpad.mm
        PROPERTIES
            COMPILE_FLAGS "-fobjc-arc"
    )
endif()
if(IOS)
    target_sources(dunecity PRIVATE ${CMAKE_SOURCE_DIR}/src/misc/IOSScene.m)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/src/misc/IOSScene.m
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
endif()

# The agent seat (include/players/AgentSeat.h) lets a model play a house's building in a local
# game through a Python bridge the game spawns: desktop Windows (x64), macOS and Linux. The
# bridge ships beside the game data as <data dir>/agent; an edit to it must re-run that packaging.
set(DUNECITY_WITH_AGENT_SEAT OFF)
if((APPLE AND NOT IOS) OR (UNIX AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
   OR (WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$"))
    set(DUNECITY_WITH_AGENT_SEAT ON)
    target_sources(dunecity PRIVATE
        ${CMAKE_SOURCE_DIR}/src/players/AgentSeat.cpp
        ${CMAKE_SOURCE_DIR}/src/players/AgentSeatMatch.cpp
        ${CMAKE_SOURCE_DIR}/src/players/AgentSeatSystem.cpp
        ${CMAKE_SOURCE_DIR}/src/Menu/AIModelsMenu.cpp)
    if(APPLE)
        target_sources(dunecity PRIVATE ${CMAKE_SOURCE_DIR}/src/players/AgentSeatMac.mm)
        set_source_files_properties(${CMAKE_SOURCE_DIR}/src/players/AgentSeatMac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    endif()
    target_compile_definitions(dunecity PRIVATE DUNECITY_AGENT_SEAT)
    set(AGENT_BRIDGE_DIR "${CMAKE_SOURCE_DIR}/scenarios/harness")
    file(GLOB AGENT_BRIDGE_FILES CONFIGURE_DEPENDS
        "${AGENT_BRIDGE_DIR}/agent-seat-*" "${AGENT_BRIDGE_DIR}/agent_seat*.py"
        "${AGENT_BRIDGE_DIR}/dunecity-agent*")
    # Harness drivers (Dune Bench versus/controls, dataset export) are not the bridge.
    list(FILTER AGENT_BRIDGE_FILES EXCLUDE REGEX "/agent-seat-(controls|dataset|versus)\\.py$")
    # The terminal command: a shell script, on Windows a batch file.
    if(WIN32)
        list(FILTER AGENT_BRIDGE_FILES EXCLUDE REGEX "/dunecity-agent$")
    else()
        list(FILTER AGENT_BRIDGE_FILES EXCLUDE REGEX "/dunecity-agent\\.cmd$")
    endif()
    if(WIN32)
        # Windows has no system Python: the game ships CPython's embeddable build in agent/python,
        # with agent/ (the bridge) on its import path.
        set(AGENT_PYTHON_VERSION 3.13.17)
        set(AGENT_PYTHON_ZIP "${CMAKE_BINARY_DIR}/_deps/python-${AGENT_PYTHON_VERSION}-embed-amd64.zip")
        set(AGENT_PYTHON_DIR "${CMAKE_BINARY_DIR}/agent-python-${AGENT_PYTHON_VERSION}")
        if(NOT EXISTS "${AGENT_PYTHON_DIR}/python.exe")
            file(DOWNLOAD
                "https://www.python.org/ftp/python/${AGENT_PYTHON_VERSION}/python-${AGENT_PYTHON_VERSION}-embed-amd64.zip"
                "${AGENT_PYTHON_ZIP}"
                EXPECTED_HASH SHA256=9e35319bffedab8b36ad44d8f377cb4f1733bcec257a0b6d04d94f01486ddb38
                TLS_VERIFY ON)
            file(MAKE_DIRECTORY "${AGENT_PYTHON_DIR}")
            execute_process(COMMAND ${CMAKE_COMMAND} -E tar xf "${AGENT_PYTHON_ZIP}"
                WORKING_DIRECTORY "${AGENT_PYTHON_DIR}" RESULT_VARIABLE AGENT_PYTHON_UNPACKED)
            if(NOT AGENT_PYTHON_UNPACKED EQUAL 0)
                message(FATAL_ERROR "Cannot unpack ${AGENT_PYTHON_ZIP}")
            endif()
        endif()
        # Paths relative to python.exe: the standard library, then the bridge one folder up.
        file(WRITE "${AGENT_PYTHON_DIR}/python313._pth" "python313.zip\n.\n..\n")
    endif()
    # Dune Bench plays on this game (AgentSeat::playMatch): its runner, the newest suite and what was built.
    set(DUNE_BENCH_DIR "${CMAKE_BINARY_DIR}/dune-bench")
    file(GLOB DUNE_BENCH_SUITES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/benchmarks/dune-bench/*-controls.json")
    list(SORT DUNE_BENCH_SUITES COMPARE NATURAL)
    list(GET DUNE_BENCH_SUITES -1 DUNE_BENCH_CONTROLS)
    string(REPLACE "-controls.json" ".json" DUNE_BENCH_SUITE "${DUNE_BENCH_CONTROLS}")
    file(GLOB_RECURSE DUNE_BENCH_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/tools/dune-bench/*" "${CMAKE_SOURCE_DIR}/benchmarks/dune-bench/options/*")
    file(REMOVE_RECURSE "${DUNE_BENCH_DIR}")
    file(COPY ${DUNE_BENCH_SUITE} ${DUNE_BENCH_CONTROLS} "${CMAKE_SOURCE_DIR}/benchmarks/dune-bench/options"
        DESTINATION "${DUNE_BENCH_DIR}/benchmarks")
    file(COPY "${CMAKE_SOURCE_DIR}/tools/dune-bench/" DESTINATION "${DUNE_BENCH_DIR}/tools"
        FILES_MATCHING REGEX "/(run|common|harness|installed)\\.py$|/(result|suite|control-index)\\.schema\\.json$|/reference/"
        PATTERN "__pycache__" EXCLUDE)
    file(WRITE "${DUNE_BENCH_DIR}/build.txt" "${DUNECITY_DISPLAY_VERSION}\n$ENV{GITHUB_SHA}\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${DUNE_BENCH_SOURCES})
    # The setup guide ships beside the bridge as agent/README.md.
    set(AGENT_GUIDE "${CMAKE_SOURCE_DIR}/docs/ai-models.md")
    set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS
        ${AGENT_BRIDGE_FILES} ${DUNE_BENCH_SOURCES} "${AGENT_GUIDE}")
endif()

# Source groups for better organization in IDEs
source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} PREFIX "Source Files" FILES ${sources})

# Include directories
target_include_directories(dunecity PRIVATE
    ${CMAKE_BINARY_DIR}/include   # generated config.h (has correct PROJECT_VERSION)
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)

# p2pkit SDK headers (path + install guard defined in the top-level
# CMakeLists.txt): the packet streams and the WebRTC transport alias in
# include/Network/ are thin adapters over them.
target_include_directories(dunecity PRIVATE
    "${DUNECITY_P2PKIT_DIR}/emscripten/include"
)

# Platform-specific include directories
if(APPLE)
    target_include_directories(dunecity PRIVATE
        ${CMAKE_SOURCE_DIR}/IDE/xCode
    )
endif()

# Find native-only integrations. Browser builds use Fetch and cannot configure
# a viewer's router through UPnP.
if(NOT EMSCRIPTEN)
    find_package(miniupnpc CONFIG QUIET)
    if(NOT miniupnpc_FOUND)
        find_library(MINIUPNPC_LIBRARY miniupnpc PATHS ${CMAKE_PREFIX_PATH}/lib)
        find_path(MINIUPNPC_INCLUDE_DIR miniupnpc/miniupnpc.h PATHS ${CMAKE_PREFIX_PATH}/include)
        if(MINIUPNPC_LIBRARY AND MINIUPNPC_INCLUDE_DIR)
            add_library(miniupnpc::miniupnpc UNKNOWN IMPORTED)
            set_target_properties(miniupnpc::miniupnpc PROPERTIES
                IMPORTED_LOCATION "${MINIUPNPC_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${MINIUPNPC_INCLUDE_DIR}")
        endif()
    endif()

    find_library(DISCORD_RPC_LIBRARY discord-rpc PATHS ${CMAKE_PREFIX_PATH}/lib)
    if(DISCORD_RPC_LIBRARY)
        target_sources(dunecity PRIVATE misc/DiscordManager.cpp)
        target_compile_definitions(dunecity PRIVATE HAS_DISCORD_RPC)
    endif()
endif()

# The crossplay relay transport has one implementation per platform. Only the matching one is
# compiled: each file is also guarded internally, but listing them conditionally keeps the other
# platform's headers (libcurl, emscripten/websocket.h) out of the build entirely.
#
# The HTTPS polling transport is split the same way, plus a platform-independent state machine
# that both backends share. That file is where the sequencing, retry and pacing rules live, and
# it is the one tests/RelayHttpTransportTestCase drives against a scripted backend.
target_sources(dunecity PRIVATE Network/RelayHttpTransport.cpp)

# The direct peer-to-peer transport has one backend per runtime and they have to interoperate:
# natively a real libdatachannel data channel, in the browser P2PKit's RTCTransport reached
# through platform/web/src/dune-direct-bridge.ts. The wire format they share is
# include/Network/P2PWireFraming.h, which is header-only precisely so the tests can drive the
# real encoder and decoder without either backend.
if(EMSCRIPTEN)
    target_sources(dunecity PRIVATE
        Network/RelayWebSocketEmscripten.cpp
        Network/RelayHttpTransportEmscripten.cpp
        Network/DirectPeerConnectionEmscripten.cpp)

    # WebRTC multiplayer transport (browser only): NetworkManager reaches the
    # browser bridge through include/Network/WebRtcTransport.h, an alias of the
    # header-only p2pkit_wasm::WebRtcTransport from the installed p2pkit SDK
    # (no WebRtcTransport.cpp of our own). The bridge itself is the SDK's
    # --js-library glue plus DuneCity's adapter, linked in the target_link_options
    # block below.
else()
    target_sources(dunecity PRIVATE
        Network/RelayWebSocketCurl.cpp
        Network/RelayHttpTransportCurl.cpp
        Network/DirectPeerConnectionLibdatachannel.cpp)

    if(DUNECITY_DIRECT_P2P)
        target_link_libraries(dunecity PRIVATE ${DUNECITY_LIBDATACHANNEL_TARGET})
        target_compile_definitions(dunecity PRIVATE DUNECITY_HAVE_LIBDATACHANNEL)
    else()
        message(STATUS "libdatachannel is disabled; this build cannot play directly online")
    endif()

    # libcurl gained its WebSocket API in 7.86. Older libcurl still builds - the transport
    # compiles out and the game says online play is unavailable - but it is worth being loud
    # about, because the macOS system libcurl is also built without the ws/wss handlers even
    # when its headers are new enough. Configure with -DCURL_ROOT=/opt/homebrew/opt/curl on
    # macOS to pick up a libcurl that has them.
    if(CURL_VERSION_STRING AND CURL_VERSION_STRING VERSION_LESS "7.86.0")
        message(STATUS "libcurl ${CURL_VERSION_STRING} has no WebSocket API; "
                       "crossplay will be unavailable in this build")
    else()
        message(STATUS "libcurl ${CURL_VERSION_STRING} provides the WebSocket API used by crossplay")
    endif()
endif()

# Link libraries
if(EMSCRIPTEN)
    set_target_properties(dunecity PROPERTIES SUFFIX ".html")
    # The production shell loads these external files before the generated
    # runtime. Include them in raw CMake builds as well as packaged releases.
    foreach(WEB_SHELL_ASSET shell.js shell.css)
        configure_file("${CMAKE_SOURCE_DIR}/web/${WEB_SHELL_ASSET}"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${WEB_SHELL_ASSET}" COPYONLY)
    endforeach()

    # The direct-play bridge bundle. It is generated from platform/web/src/dune-direct-bridge.ts
    # and the pinned P2PKit dependency by tools/p2pkit-build, and committed.
    # Install the SDK before configuring; this bundle is copied, never built here.
    # If missing, the game reports that this page cannot open direct connections.
    if(EXISTS "${CMAKE_SOURCE_DIR}/platform/web/p2p-direct.js")
        configure_file("${CMAKE_SOURCE_DIR}/platform/web/p2p-direct.js"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/p2p-direct.js" COPYONLY)
    else()
        message(STATUS "platform/web/p2p-direct.js is absent; "
                       "the browser build will have no direct-play bridge")
    endif()
    set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/web/shell.html"
        "${CMAKE_SOURCE_DIR}/platform/web/dist/p2pkit.iife.js"
        "${CMAKE_SOURCE_DIR}/platform/web/dunecity_webrtc_config.js"
        "${DUNECITY_P2PKIT_DIR}/emscripten/js/p2pkit_webrtc_glue.cjs")
    # Matchmaking also needs the SDK runtime before the Emscripten module.
    # Package it after every link, including raw CMake/incremental builds;
    # relying on the optional wrapper left the website workflow without it.
    find_program(DUNECITY_NODE_EXECUTABLE NAMES node REQUIRED)
    set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/tools/web/prepend-p2pkit.mjs")
    add_custom_command(TARGET dunecity POST_BUILD
        COMMAND "${DUNECITY_NODE_EXECUTABLE}"
            "${CMAKE_SOURCE_DIR}/tools/web/prepend-p2pkit.mjs"
            "${CMAKE_SOURCE_DIR}/platform/web/dist/p2pkit.iife.js"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dunecity.js"
        COMMENT "Package the pinned matchmaking runtime"
        VERBATIM)
    target_compile_options(dunecity PRIVATE
        "SHELL:-sUSE_ZLIB=1"
        "SHELL:-sUSE_SDL=2"
        "SHELL:-sUSE_SDL_MIXER=2"
        "SHELL:-sUSE_SDL_TTF=2"
        "SHELL:-fexceptions"
        "SHELL:-sDISABLE_EXCEPTION_CATCHING=0"
    )
    target_link_options(dunecity PRIVATE
        # Keep Release C++ compilation at -O3, but use the -O2 wasm
        # optimizer pipeline. Binaryen's -O3 local2Stack pass grows prohibitively
        # on this Asyncify build (over 20 minutes / 12 GB in the release probe).
        "$<$<CONFIG:Release>:-O2>"
        "SHELL:-sUSE_ZLIB=1"
        "SHELL:-sUSE_SDL=2"
        "SHELL:-sUSE_SDL_MIXER=2"
        "SHELL:-sUSE_SDL_TTF=2"
        "SHELL:-fexceptions"
        "SHELL:-sDISABLE_EXCEPTION_CATCHING=0"
        "SHELL:-sASYNCIFY=1"
        "SHELL:-sALLOW_MEMORY_GROWTH=1"
        "SHELL:-sINITIAL_MEMORY=268435456"
        "SHELL:-sMAXIMUM_MEMORY=2147483648"
        "SHELL:-sSTACK_SIZE=5242880"
        "SHELL:-sFORCE_FILESYSTEM=1"
        "SHELL:-sEXIT_RUNTIME=0"
        "SHELL:-sEXPORTED_RUNTIME_METHODS=['FS']"
        "SHELL:-lidbfs.js"
        # Crossplay in the browser: the WebSocket API for the gameplay connection and the Fetch
        # API for room admission. Both are asynchronous; no synchronous request is used.
        "SHELL:-lwebsocket.js"
        "SHELL:-sFETCH=1"
        "SHELL:--shell-file ${CMAKE_SOURCE_DIR}/web/shell.html"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/data@/"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/config@/config"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/imported_sprites@/imported_sprites"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/mods@/mods"
        # Keep the Dune2R mod/catalog available; its optional art downloads
        # separately, just as in the native packages.
        "SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/mods/Dune2R/graphics_hd/units"
        "SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/mods/Dune2R/graphics_compact/objpics"
        # 67 MB that every visitor would have to load first; Razor plays its Mega Drive songs.
        "SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/mods/Razor/data/music_cd"
        # Offline sprite-import source tiles are never loaded by the game runtime.
        "SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/imported_sprites/micropolis/raw_tiles"
        "SHELL:--exclude-file ${CMAKE_SOURCE_DIR}/imported_sprites/micropolis/categories"
        # WebRTC multiplayer bridge (browser only), reached from C++ through
        # include/Network/WebRtcTransport.h. The generic transport glue is the
        # p2pkit SDK's own --js-library (installed dependency, not a copy);
        # dunecity_webrtc_config.js is DuneCity's adapter on top of it (lobby
        # wiring, Emscripten event pump, stats).
        "SHELL:--js-library ${DUNECITY_P2PKIT_DIR}/emscripten/js/p2pkit_webrtc_glue.cjs"
        "SHELL:--js-library ${CMAKE_SOURCE_DIR}/platform/web/dunecity_webrtc_config.js"
    )
    file(GLOB_RECURSE WEB_MOD_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/mods/*")
    list(FILTER WEB_MOD_FILES EXCLUDE REGEX "/graphics_hd/units/|/graphics_compact/objpics/|/Razor/data/music_cd/")
    set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/config/ObjectData.ini.default"
        "${CMAKE_SOURCE_DIR}/config/ObjectData.dunecity.default"
        ${WEB_MOD_FILES})
else()
    # vcpkg provides modern CMake targets for SDL2.
    target_link_libraries(dunecity
        PRIVATE
            $<TARGET_NAME_IF_EXISTS:SDL2::SDL2main>
            $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
            $<IF:$<TARGET_EXISTS:SDL2_ttf::SDL2_ttf>,SDL2_ttf::SDL2_ttf,SDL2_ttf::SDL2_ttf-static>
            $<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>
            CURL::libcurl
            ZLIB::ZLIB
            $<IF:$<TARGET_EXISTS:miniupnpc::miniupnpc>,miniupnpc::miniupnpc,${MINIUPNPC_LIBRARY}>
            $<$<BOOL:${DISCORD_RPC_LIBRARY}>:${DISCORD_RPC_LIBRARY}>
            $<$<PLATFORM_ID:Android>:c++_shared>
    )
endif()

if(WIN32)
    target_link_libraries(dunecity
        PRIVATE
            ws2_32
            winmm
            imm32
            version
            dbghelp
    )
endif()

# Apple frameworks used by the Objective-C glue. SDL's own UIKit, Metal and
# audio frameworks come with its static iOS target.
if(IOS)
    target_link_libraries(dunecity
        PRIVATE
            "-framework Foundation"
            "-framework UIKit"
    )
elseif(APPLE)
    target_link_libraries(dunecity
        PRIVATE
            "-framework Cocoa"
            "-framework Foundation"
            "-framework CoreFoundation"
    )
endif()

include(${CMAKE_SOURCE_DIR}/cmake/DesktopUpdater.cmake)

# Compiler options
target_compile_options(dunecity
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic>
)

# Data directory handling
set(DATA_DIR "${CMAKE_SOURCE_DIR}/data")
set(MODS_DIR "${CMAKE_SOURCE_DIR}/mods")

if(NOT EMSCRIPTEN)
    # These balance files are copied by POST_BUILD below. A data-only edit must
    # trigger that packaging step too, or the local app keeps stale weapon data.
    file(GLOB BUNDLED_OBJECT_DATA CONFIGURE_DEPENDS
        "${MODS_DIR}/*/ObjectData.ini" "${MODS_DIR}/*/checksums.sha256")
    file(GLOB_RECURSE BUNDLED_TERRAIN CONFIGURE_DEPENDS "${MODS_DIR}/Dune2R/graphics_hd/terrain/*")
    file(GLOB_RECURSE COMMUNITY_MOD_FILES CONFIGURE_DEPENDS
        "${MODS_DIR}/community-*/*" "${MODS_DIR}/new/*")
    file(GLOB CIVWARS_MOD_FILES CONFIGURE_DEPENDS "${MODS_DIR}/CivWars/*"
        "${MODS_DIR}/FullVersion/*" "${MODS_DIR}/FullVersion/data/*" "${MODS_DIR}/FullVersion/data/music/*"
        "${MODS_DIR}/TournamentEdition/*" "${MODS_DIR}/TournamentEdition/data/*" "${MODS_DIR}/TournamentEdition/data/music/*"
        "${MODS_DIR}/SegaOriginal/*"
        "${MODS_DIR}/Razor/*" "${MODS_DIR}/Razor/data/*"
        "${MODS_DIR}/Razor/data/music/*" "${MODS_DIR}/Razor/data/music_cd/*")
    set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_SOURCE_DIR}/config/Achievements.ini"
        "${CMAKE_SOURCE_DIR}/config/ObjectData.ini.default"
        "${CMAKE_SOURCE_DIR}/config/ObjectData.dunecity.default"
        ${BUNDLED_OBJECT_DATA} ${COMMUNITY_MOD_FILES} ${CIVWARS_MOD_FILES} ${BUNDLED_TERRAIN})
endif()

function(add_copy_mods DEST_DIR)
    if(EXISTS "${MODS_DIR}")
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${DEST_DIR}/mods"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${MODS_DIR}"
                "${DEST_DIR}/mods"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${DEST_DIR}/mods/Dune2R/graphics_hd/units"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${DEST_DIR}/mods/Dune2R/graphics_hd/units"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${DEST_DIR}/mods/Dune2R/graphics_compact/objpics"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${DEST_DIR}/mods/Dune2R/graphics_compact/objpics"
            COMMENT "Copying selectable mods"
        )
    endif()
endfunction()

# Map-only additions and revisions must trigger the POST_BUILD data copy too.
# CONFIGURE_DEPENDS discovers new scenarios and their catalogue sidecars.
file(GLOB_RECURSE DUNECITY_BUNDLED_MAP_FILES CONFIGURE_DEPENDS "${DATA_DIR}/maps/*.ini" "${DATA_DIR}/maps/*.txt")
set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS ${DUNECITY_BUNDLED_MAP_FILES})

# Family-only score/region art is shared once, never duplicated in six mod payloads.
file(GLOB DUNECITY_FACTION_FRAME_FILES CONFIGURE_DEPENDS "${DATA_DIR}/frames/*.png")
set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS ${DUNECITY_FACTION_FRAME_FILES})

# Sprite-only commits too: without this the app kept the previous city art.
file(GLOB_RECURSE DUNECITY_IMPORTED_SPRITE_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/imported_sprites/*.png")
set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS ${DUNECITY_IMPORTED_SPRITE_FILES})

if(APPLE)
    # For macOS bundle, copy data files directly to Resources/ (not Resources/data/)
    # This matches the Xcode project structure where .PAK files are in Resources root.
    # iOS bundles are flat, so the same payload goes to the bundle root.
    if(IOS)
        set(BUNDLE_RESOURCES_DIR "$<TARGET_BUNDLE_DIR:dunecity>")
        # actool writes Assets.car plus the AppIcon60x60/76x76 PNGs older iOS
        # versions read; IDE/iOS/Info.plist carries the matching icon keys.
        file(GLOB_RECURSE DUNECITY_IOS_ASSETS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/IDE/iOS/Assets.xcassets/*")
        set_property(TARGET dunecity APPEND PROPERTY LINK_DEPENDS ${DUNECITY_IOS_ASSETS}
            "${CMAKE_SOURCE_DIR}/IDE/iOS/PrivacyInfo.xcprivacy")
        string(TOLOWER "${DUNECITY_IOS_PLATFORM}" DUNECITY_IOS_ACTOOL_PLATFORM)
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND xcrun actool --compile "${BUNDLE_RESOURCES_DIR}"
                --platform ${DUNECITY_IOS_ACTOOL_PLATFORM}
                --minimum-deployment-target ${CMAKE_OSX_DEPLOYMENT_TARGET}
                --app-icon AppIcon --target-device iphone --target-device ipad
                --output-partial-info-plist "${CMAKE_CURRENT_BINARY_DIR}/ios-assets-partial.plist"
                --output-format human-readable-text --errors --warnings
                "${CMAKE_SOURCE_DIR}/IDE/iOS/Assets.xcassets"
            COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/IDE/iOS/PrivacyInfo.xcprivacy" "${BUNDLE_RESOURCES_DIR}/"
            COMMENT "Compiling iOS app icons and copying the privacy manifest"
        )
    else()
        set(BUNDLE_RESOURCES_DIR "$<TARGET_BUNDLE_CONTENT_DIR:dunecity>/Resources")
    endif()
    add_custom_command(
        TARGET dunecity
        POST_BUILD
        # Clear stale map files before copying data to Resources root
        COMMAND ${CMAKE_COMMAND} -E remove_directory
            "${BUNDLE_RESOURCES_DIR}/maps"
        # Copy all .PAK files and other data to Resources root
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${DATA_DIR}"
            "${BUNDLE_RESOURCES_DIR}"
        # Create config subdirectory
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "${BUNDLE_RESOURCES_DIR}/config"
        # Copy config template files (.ini.default and .ini) to Resources/config/
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_SOURCE_DIR}/config/ObjectData.ini.default"
            "${CMAKE_SOURCE_DIR}/config/ObjectData.dunecity.default"
            "${CMAKE_SOURCE_DIR}/config/Achievements.ini"
            "${CMAKE_SOURCE_DIR}/config/QuantBot Config.ini.default"
            "${CMAKE_SOURCE_DIR}/config/Dune City.ini"
            "${CMAKE_SOURCE_DIR}/config/README.md"
            "${BUNDLE_RESOURCES_DIR}/config/"
        COMMENT "Copying data and config files into app bundle Resources"
    )

    add_copy_mods("${BUNDLE_RESOURCES_DIR}")

    # Copy imported Micropolis-derived zone sprites into the bundle so they
    # are found by getDuneLegacyDataDir() + "imported_sprites/..." at runtime.
    set(IMPORTED_SPRITES_SRC "${CMAKE_SOURCE_DIR}/imported_sprites")
    if(EXISTS "${IMPORTED_SPRITES_SRC}")
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUNDLE_RESOURCES_DIR}/imported_sprites"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${IMPORTED_SPRITES_SRC}"
                "${BUNDLE_RESOURCES_DIR}/imported_sprites"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUNDLE_RESOURCES_DIR}/imported_sprites/micropolis/raw_tiles"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUNDLE_RESOURCES_DIR}/imported_sprites/micropolis/categories"
            COMMENT "Copying imported sprites into app bundle Resources"
        )
    endif()

    if(DUNECITY_WITH_AGENT_SEAT)
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${BUNDLE_RESOURCES_DIR}/agent"
            COMMAND ${CMAKE_COMMAND} -E copy ${AGENT_BRIDGE_FILES} "${BUNDLE_RESOURCES_DIR}/agent/"
            COMMAND chmod 755 "${BUNDLE_RESOURCES_DIR}/agent/dunecity-agent"
            COMMAND ${CMAKE_COMMAND} -E copy "${AGENT_GUIDE}" "${BUNDLE_RESOURCES_DIR}/agent/README.md"
            COMMAND ${CMAKE_COMMAND} -E remove_directory "${BUNDLE_RESOURCES_DIR}/agent/bench"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${DUNE_BENCH_DIR}" "${BUNDLE_RESOURCES_DIR}/agent/bench"
            COMMENT "Copying the agent bridge and Dune Bench runner into app bundle Resources"
        )
    endif()

    # Strip local/non-global symbols in Release macOS builds before code signing
    # (preserves external symbols for crash backtraces while trimming >2 MB).
    if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT IOS)
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND strip -x "$<TARGET_FILE:dunecity>"
            COMMENT "Stripping local symbols from Release binary"
        )
    endif()

    # Code sign the app bundle with ad-hoc signature
    # This is required for macOS Gatekeeper to allow the app to run when downloaded
    # Without proper signing, users get "app is damaged and can't be opened" error
    add_custom_command(
        TARGET dunecity
        POST_BUILD
        COMMAND codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:dunecity>"
        COMMENT "Code signing app bundle with ad-hoc signature"
    )
elseif(NOT EMSCRIPTEN)
    if(WIN32)
        set(BUILD_RUNTIME_DIR "$<TARGET_FILE_DIR:dunecity>")
    else()
        set(BUILD_RUNTIME_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
    endif()
    set(BUILD_DATA_DIR "${BUILD_RUNTIME_DIR}/data")
    add_custom_command(
        TARGET dunecity
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${DATA_DIR}"
            "${BUILD_DATA_DIR}"
        COMMENT "Copying data directory to build directory"
    )

    # Copy config template files next to the binary so the mod system can seed
    # ObjectData.ini etc. For local builds, DUNELEGACY_DATADIR points at a
    # non-existent install path; the fallback in FileSystem.cpp uses
    # SDL_GetBasePath() which resolves to this directory.
    add_custom_command(
        TARGET dunecity
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${BUILD_RUNTIME_DIR}/config"
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_SOURCE_DIR}/config/ObjectData.ini.default"
            "${CMAKE_SOURCE_DIR}/config/ObjectData.dunecity.default"
            "${CMAKE_SOURCE_DIR}/config/Achievements.ini"
            "${CMAKE_SOURCE_DIR}/config/QuantBot Config.ini.default"
            "${CMAKE_SOURCE_DIR}/config/Dune City.ini"
            "${BUILD_RUNTIME_DIR}/config/"
        COMMENT "Copying config template files to build output"
    )

    add_copy_mods("${BUILD_RUNTIME_DIR}")

    # Copy imported zone sprites next to the binary for non-bundle builds
    set(IMPORTED_SPRITES_SRC "${CMAKE_SOURCE_DIR}/imported_sprites")
    if(EXISTS "${IMPORTED_SPRITES_SRC}")
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUILD_RUNTIME_DIR}/imported_sprites"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${IMPORTED_SPRITES_SRC}"
                "${BUILD_RUNTIME_DIR}/imported_sprites"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUILD_RUNTIME_DIR}/imported_sprites/micropolis/raw_tiles"
            COMMAND ${CMAKE_COMMAND} -E remove_directory
                "${BUILD_RUNTIME_DIR}/imported_sprites/micropolis/categories"
            COMMENT "Copying imported sprites to build output"
        )
    endif()

    if(DUNECITY_WITH_AGENT_SEAT)
        if(WIN32)
            set(AGENT_PLATFORM_COMMAND COMMAND ${CMAKE_COMMAND} -E copy_directory "${AGENT_PYTHON_DIR}" "${BUILD_RUNTIME_DIR}/agent/python")
        else()
            set(AGENT_PLATFORM_COMMAND COMMAND chmod 755 "${BUILD_RUNTIME_DIR}/agent/dunecity-agent")
        endif()
        add_custom_command(
            TARGET dunecity
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${BUILD_RUNTIME_DIR}/agent"
            COMMAND ${CMAKE_COMMAND} -E copy ${AGENT_BRIDGE_FILES} "${BUILD_RUNTIME_DIR}/agent/"
            ${AGENT_PLATFORM_COMMAND}
            COMMAND ${CMAKE_COMMAND} -E remove_directory "${BUILD_RUNTIME_DIR}/agent/bench"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${DUNE_BENCH_DIR}" "${BUILD_RUNTIME_DIR}/agent/bench"
            COMMAND ${CMAKE_COMMAND} -E copy "${AGENT_GUIDE}" "${BUILD_RUNTIME_DIR}/agent/README.md"
            COMMENT "Copying the agent bridge to build output"
        )
    endif()
endif()

# Install data directory
# For macOS bundles, data files are already inside the .app via POST_BUILD commands.
# iOS bundles are packaged by scripts/build-ios.sh, not by install rules.
if(NOT EMSCRIPTEN AND NOT IOS)
if(WIN32)
    # Windows: install PAK files and data to share/DuneLegacy where game expects them
    # Use data directory which has all PAK files
    
    # Install all PAK files from data directory to root installation directory
    install(
        DIRECTORY ${DATA_DIR}/
        DESTINATION .
        FILES_MATCHING PATTERN "*.PAK"
    )
    
    # Install locale files
    install(
        DIRECTORY ${DATA_DIR}/locale
        DESTINATION .
    )
    
    # Install maps
    install(
        DIRECTORY ${DATA_DIR}/maps
        DESTINATION .
    )
    
    # Install Dune2-Versions.txt
    install(
        FILES "${DATA_DIR}/Dune2-Versions.txt"
        DESTINATION .
    )

    # Neutral's herald is a loose runtime graphic rather than a PAK entry.
    install(
        FILES "${DATA_DIR}/HeraldNeu.png"
        DESTINATION data
    )
    install(DIRECTORY "${DATA_DIR}/frames" DESTINATION data)
    
    # Vanilla-specific loose overrides are loaded from the runtime data
    # directory. Development builds already copy them there, but CPack used
    # to omit them and silently fall back to the original PAK resources.
    install(
        FILES
            "${DATA_DIR}/ANEU.VOC"
            "${DATA_DIR}/RREBELS.voc"
            "${DATA_DIR}/HeraldNeuMask.png"
            "${DATA_DIR}/HeraldRebels.png"
            "${DATA_DIR}/HeraldRebelsMask.png"
            "${DATA_DIR}/ChaniMentat.png"
            "${DATA_DIR}/ChaniMentatEyes.png"
            "${DATA_DIR}/ChaniMentatMouth.png"
            "${DATA_DIR}/PalaceRebelsIcon.png"
            "${DATA_DIR}/Custom_IBM.pal"
        DESTINATION data
    )
        # Install config files from config directory to root installation directory
    install(
        DIRECTORY ${CMAKE_SOURCE_DIR}/config
        DESTINATION .
    )

    # libcurl builds that use OpenSSL do not automatically consult the
    # Windows certificate store. Ship the Mozilla CA bundle at the runtime
    # path used by ENetHttp so MetaServer HTTPS works on Windows 10 as well.
    install(
        FILES "${DATA_DIR}/cacert.pem"
        DESTINATION data
    )

    # Cinematic menu artwork, display type and the Korean fallback face are loose files, not PAK entries.
    install(
        FILES "${DATA_DIR}/Arrakis.png" "${DATA_DIR}/michroma.ttf" "${DATA_DIR}/michroma-OFL.txt"
              "${DATA_DIR}/Pretendard-Regular.ttf" "${DATA_DIR}/pretendard-OFL.txt"
        DESTINATION data
    )
    # The data dir is the installation folder: the bridge and its Python go to agent/.
    if(DUNECITY_WITH_AGENT_SEAT)
        install(FILES ${AGENT_BRIDGE_FILES} DESTINATION agent)
        install(FILES "${AGENT_GUIDE}" DESTINATION agent RENAME README.md)
        install(DIRECTORY "${AGENT_PYTHON_DIR}/" DESTINATION agent/python)
        install(DIRECTORY "${DUNE_BENCH_DIR}/" DESTINATION agent/bench)
    endif()
elseif(NOT APPLE)
    # Linux: use FHS structure
    install(
        DIRECTORY ${DATA_DIR}/
        DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}
        FILES_MATCHING PATTERN "*.*"
    )
    if(DUNECITY_WITH_AGENT_SEAT)
        set(AGENT_BRIDGE_DATA ${AGENT_BRIDGE_FILES})
        list(REMOVE_ITEM AGENT_BRIDGE_DATA "${AGENT_BRIDGE_DIR}/dunecity-agent")
        install(FILES ${AGENT_BRIDGE_DATA} DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/agent)
        install(PROGRAMS "${AGENT_BRIDGE_DIR}/dunecity-agent"
            DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/agent)
        install(FILES "${AGENT_GUIDE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/agent RENAME README.md)
        install(DIRECTORY "${DUNE_BENCH_DIR}/" DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/agent/bench)
    endif()
endif()

# Install imported sprite assets (Micropolis-derived civic/zone PNGs).
# macOS bundles already include these via the POST_BUILD copy above.
# Windows and Linux packaged builds need an explicit install rule so CPack
# bundles the PNGs into the installer — without this, getDuneLegacyDataDir()
# + "imported_sprites/..." finds nothing and civic sprites fall back to
# placeholders (or crash on older builds).
set(IMPORTED_SPRITES_SRC "${CMAKE_SOURCE_DIR}/imported_sprites")
if(EXISTS "${IMPORTED_SPRITES_SRC}")
    if(WIN32)
        install(
            DIRECTORY "${IMPORTED_SPRITES_SRC}/"
            DESTINATION imported_sprites
            PATTERN "micropolis/raw_tiles" EXCLUDE
            PATTERN "micropolis/categories" EXCLUDE
        )
    elseif(NOT APPLE)
        install(
            DIRECTORY "${IMPORTED_SPRITES_SRC}/"
            DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/imported_sprites
            PATTERN "micropolis/raw_tiles" EXCLUDE
            PATTERN "micropolis/categories" EXCLUDE
        )
    endif()
endif()

if(EXISTS "${MODS_DIR}" AND NOT APPLE)
    if(WIN32)
        set(MODS_INSTALL_BASE ".")
    else()
        set(MODS_INSTALL_BASE "${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}")
    endif()

    install(
        DIRECTORY "${MODS_DIR}/"
        DESTINATION "${MODS_INSTALL_BASE}/mods"
        PATTERN "Dune2R/graphics_hd/units/*" EXCLUDE
        PATTERN "Dune2R/graphics_compact/objpics/*" EXCLUDE
    )
endif()

# Install executable
if(WIN32)
    # Windows: install to root directory
    # Use CMake build output (not VS IDE output)
    install(TARGETS dunecity
        RUNTIME DESTINATION .
    )
    # vcpkg app-local deployment copies its DLLs but not the MSVC runtime.
    # Bundle the redistributable runtime beside the game so a clean Windows
    # machine does not need Visual Studio or a separate VC++ installer.
    if(MSVC)
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
        include(InstallRequiredSystemLibraries)
    endif()
    # Install vcpkg DLLs for Windows
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT CMAKE_BUILD_TYPE)
        install(DIRECTORY "$<TARGET_FILE_DIR:dunecity>/"
            DESTINATION .
            FILES_MATCHING PATTERN "*.dll"
        )
    endif()
elseif(APPLE)
    # macOS: install as bundle
    install(TARGETS dunecity
        BUNDLE DESTINATION .
    )

    # Make release bundles independent of Homebrew and vcpkg paths. CPack
    # invokes the install rules in a staging tree, so BundleUtilities copies
    # every non-system dylib into Contents/Frameworks and rewrites its load
    # commands before the final signature is applied.
    set(DUNECITY_MACOS_DEPENDENCY_DIRS "${dunecity_sparkle_SOURCE_DIR}")
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        list(APPEND DUNECITY_MACOS_DEPENDENCY_DIRS
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib")
    endif()

    # Homebrew SDL2 may be sdl2-compat, which dlopens SDL3 instead of linking
    # it. BundleUtilities cannot discover that runtime-only dependency.
    find_library(DUNECITY_MACOS_SDL3_LIBRARY NAMES SDL3)
    if(DUNECITY_MACOS_SDL3_LIBRARY)
        get_filename_component(_sdl3_real "${DUNECITY_MACOS_SDL3_LIBRARY}" REALPATH)
        get_filename_component(_sdl3_libdir "${_sdl3_real}" DIRECTORY)
        find_file(DUNECITY_MACOS_SDL3_LICENSE NAMES LICENSE.txt
            HINTS "${_sdl3_libdir}/.." "${_sdl3_libdir}/../share/licenses/SDL3"
            NO_DEFAULT_PATH)
    endif()

    # Re-sign last because dependency fixup changes the executable and copied
    # libraries. The signature is ad-hoc until Developer ID credentials are
    # added to the runner, but it is internally valid and supports Open Anyway.
    install(CODE "
        include(BundleUtilities)
        set(BU_CHMOD_BUNDLE_ITEMS ON)
        set(BU_COPY_FULL_FRAMEWORK_CONTENTS ON)
        set(_runtime_libraries \"\")
        execute_process(COMMAND /usr/bin/strings \"$<TARGET_FILE:SDL2::SDL2>\"
            OUTPUT_VARIABLE _sdl2_strings RESULT_VARIABLE _sdl2_result)
        if(NOT _sdl2_result EQUAL 0)
            message(FATAL_ERROR \"Could not inspect SDL2 runtime requirements\")
        endif()
        if(_sdl2_strings MATCHES \"SDL2COMPAT_DEBUG_LOGGING\")
            if(NOT EXISTS \"${DUNECITY_MACOS_SDL3_LIBRARY}\" OR NOT EXISTS \"${DUNECITY_MACOS_SDL3_LICENSE}\")
                message(FATAL_ERROR \"sdl2-compat requires SDL3 and its license for packaging\")
            endif()
            set(_sdl3_bundle \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Frameworks/libSDL3.dylib\")
            file(MAKE_DIRECTORY \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Frameworks\")
            configure_file(\"${DUNECITY_MACOS_SDL3_LIBRARY}\" \"\${_sdl3_bundle}\" COPYONLY)
            list(APPEND _runtime_libraries \"\${_sdl3_bundle}\")
            file(MAKE_DIRECTORY \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Resources/licenses\")
            configure_file(\"${DUNECITY_MACOS_SDL3_LICENSE}\"
                \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Resources/licenses/SDL3-LICENSE.txt\" COPYONLY)
        endif()
        message(STATUS \"Bundling macOS runtime dependencies...\")
        # The SDL2 library's directory is searched too: a Homebrew library may name
        # a sibling through @rpath (brotli 1.2.1's libbrotlidec asks for
        # @rpath/libbrotlicommon.1.dylib, and freetype 2.15 needs libbrotlidec), and
        # BundleUtilities resolves such a name only in the directories it is given.
        fixup_bundle(
            \"\${CMAKE_INSTALL_PREFIX}/dunecity.app\"
            \"\${_runtime_libraries}\"
            \"${DUNECITY_MACOS_DEPENDENCY_DIRS};$<TARGET_FILE_DIR:SDL2::SDL2>\"
        )
        # BundleUtilities flattens framework-root executable symlinks. Restore
        # Sparkle's complete, already portable framework before signing, keeping
        # the game's rewritten dependency paths and the bundled game dylibs.
        if(EXISTS \"${dunecity_sparkle_SOURCE_DIR}/Sparkle.framework\")
            file(REMOVE_RECURSE \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Frameworks/Sparkle.framework\")
            execute_process(COMMAND /usr/bin/ditto
                \"${dunecity_sparkle_SOURCE_DIR}/Sparkle.framework\"
                \"\${CMAKE_INSTALL_PREFIX}/dunecity.app/Contents/Frameworks/Sparkle.framework\"
                RESULT_VARIABLE _sparkle_copy_result)
            if(NOT _sparkle_copy_result EQUAL 0)
                message(FATAL_ERROR \"Could not preserve the Sparkle framework\")
            endif()
        endif()
        message(STATUS \"Re-codesigning installed dunecity.app...\")
        execute_process(
            COMMAND codesign --force --deep --sign - \"\${CMAKE_INSTALL_PREFIX}/dunecity.app\"
            RESULT_VARIABLE _codesign_result
        )
        if(NOT _codesign_result EQUAL 0)
            message(FATAL_ERROR \"Install-time codesign failed with exit code \${_codesign_result}\")
        endif()
        execute_process(
            COMMAND codesign --verify --deep --strict \"\${CMAKE_INSTALL_PREFIX}/dunecity.app\"
            RESULT_VARIABLE _verify_result
        )
        if(NOT _verify_result EQUAL 0)
            message(FATAL_ERROR \"Install-time codesign verification failed with exit code \${_verify_result}\")
        endif()
        message(STATUS \"Installed dunecity.app signature verified.\")
    ")
else()
    # Linux: set rpath so the installed binary finds bundled .so files relative
    # to itself rather than requiring system-installed or build-tree libraries.
    # $ORIGIN expands to the directory containing the binary at runtime, so
    # $ORIGIN/../lib/dunecity resolves to <prefix>/lib/dunecity.
    set_target_properties(dunecity PROPERTIES
        INSTALL_RPATH "$ORIGIN/../lib/dunecity"
        BUILD_WITH_INSTALL_RPATH FALSE
    )

    install(TARGETS dunecity
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )

    # Bundle all vcpkg-built shared libraries so the installed binary is
    # self-contained and does not depend on system SDL2/mixer/ttf/curl/etc.
    # VCPKG_INSTALLED_DIR and VCPKG_TARGET_TRIPLET are set by the vcpkg
    # toolchain file; skip silently if building without vcpkg.
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        install(DIRECTORY "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib/"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/dunecity"
            FILES_MATCHING
                PATTERN "*.so"
                PATTERN "*.so.*"
            PATTERN "pkgconfig" EXCLUDE
        )
    endif()
endif()

# DUNELEGACY_DATADIR is set at the top of this file (before configure_file)
# only for Linux. Windows and macOS use SDL_GetBasePath() at runtime.
endif()
