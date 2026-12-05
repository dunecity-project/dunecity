cmake_minimum_required(VERSION 3.10)

# A test that plays one game at a time uses PROCESSORS 2, not RUN_SERIAL. Each owns its
# output directory and DUNECITY_USERDIR profile, links its probe binary inside its output
# directory (probe_profile.native_probe_binary), and reads shared fixtures and the probe
# cache under a lock. No such probe opens a fixed network port. The qualifier gives the
# Mini four slots (two games), hosted Macs two (one game).
# RUN_SERIAL is only for a test that needs the whole machine, and each has a reason
# (scripts/tests/test_headless_parallel.py lists them): a real window or GPU, calibrated
# timing, several games or path workers at once, or a local multiplayer service and peers.

# Capability is an admission requirement, independent of tier membership. Nightly
# contains every qualification tier; research is explicitly opt-in, never a release gate.
function(dunecity_add_test capability tiers)
    if(NOT capability STREQUAL "headless" AND NOT capability STREQUAL "gui")
        message(FATAL_ERROR "CTest capability must be exactly headless or gui")
    endif()
    foreach(tier IN LISTS tiers)
        if(NOT tier STREQUAL "integration" AND NOT tier STREQUAL "nightly"
                AND NOT tier STREQUAL "release-smoke" AND NOT tier STREQUAL "research")
            message(FATAL_ERROR "Unknown CTest tier: ${tier}")
        endif()
    endforeach()
    cmake_parse_arguments(CASE "" "NAME" "COMMAND;LABELS" ${ARGN})
    if(NOT CASE_NAME OR NOT CASE_COMMAND OR CASE_UNPARSED_ARGUMENTS OR NOT tiers)
        message(FATAL_ERROR "Incomplete CTest metadata/command: ${ARGN}")
    endif()
    set(labels ${capability} ${tiers} ${CASE_LABELS})
    if("research" IN_LIST labels)
        if("integration" IN_LIST labels OR "nightly" IN_LIST labels OR "release-smoke" IN_LIST labels)
            message(FATAL_ERROR "Research tests cannot join qualification tiers: ${CASE_NAME}")
        endif()
    else()
        list(APPEND labels nightly)
    endif()
    list(REMOVE_DUPLICATES labels)
    if("release-smoke" IN_LIST labels AND NOT "packaged" IN_LIST labels)
        message(FATAL_ERROR "Release smoke must name a packaged runtime: ${CASE_NAME}")
    endif()
    add_test(NAME ${CASE_NAME} COMMAND ${CASE_COMMAND})
    set_tests_properties(${CASE_NAME} PROPERTIES LABELS "${labels}")
endfunction()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    if(NOT WIN32)
        dunecity_add_test(headless integration LABELS infrastructure NAME headless_parallel_admission COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/scripts/tests/test_headless_parallel.py)
        set_tests_properties(headless_parallel_admission PROPERTIES TIMEOUT 30 PROCESSORS 2)
    endif()
    if(APPLE)
        dunecity_add_test(headless integration LABELS infrastructure NAME qualification_registry_contract
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/qualification-aws.py
                check-ci-plan --build ${CMAKE_BINARY_DIR})
        set_tests_properties(qualification_registry_contract PROPERTIES TIMEOUT 30)
    endif()
    dunecity_add_test(headless integration NAME probe_wrapper_lifecycle COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/menu/test_probe_process.py)
    set_tests_properties(probe_wrapper_lifecycle PROPERTIES TIMEOUT 60)
    dunecity_add_test(headless integration NAME research_report_contract COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/ai/test_research_report.py)
    set_tests_properties(research_report_contract PROPERTIES TIMEOUT 60)
    # Every QuantBot boolean must be registered; hosted CI passed without this check.
    dunecity_add_test(headless integration NAME genome_registry_contract COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/ai/test_genome_model.py)
    set_tests_properties(genome_registry_contract PROPERTIES TIMEOUT 60)
    dunecity_add_test(headless integration NAME genome_behaviors_contract COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/ai/test_genome_behaviors.py)
    set_tests_properties(genome_behaviors_contract PROPERTIES TIMEOUT 60)
    # The unit suites of the Python tools: AI research and baselines, the decision log, probe
    # profiles and Dune2R assets. Nothing ran them until 2026-11-19, and four had broken unseen.
    foreach(suite IN ITEMS ai/test_ai_baseline_league ai/test_ai_baseline_scorecard
            ai/test_ai_screen_design ai/test_campaign_research ai/test_civ_wars_matrix
            ai/test_civ_wars_report ai/test_genome_match ai/test_genome_search ai/test_sweep_controls
            ai/test_sweep_match test_ai_decisions test_dune2r_asset_catalog
            test_dune2r_terrain_seam_map test_probe_profile_lifecycle)
        get_filename_component(suite_name ${suite} NAME)
        string(REGEX REPLACE "^test_" "python_" suite_name ${suite_name})
        dunecity_add_test(headless integration NAME ${suite_name} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/${suite}.py)
        set_tests_properties(${suite_name} PROPERTIES TIMEOUT 60)
    endforeach()
    # The web packager records the checkout's commit, so this suite needs the Git checkout.
    dunecity_add_test(headless integration NAME python_package_web COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_SOURCE_DIR}/scripts/tests/test_package_web.py)
    set_tests_properties(python_package_web PROPERTIES TIMEOUT 60)
    # The asset packagers need Pillow; hosted Linux CI installs python3-pil. Where the
    # interpreter has no Pillow, configure says so and these suites are not registered.
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import PIL"
        RESULT_VARIABLE dunecity_pillow_status OUTPUT_QUIET ERROR_QUIET)
    if(dunecity_pillow_status EQUAL 0)
        foreach(suite IN ITEMS ${CMAKE_SOURCE_DIR}/scripts/tests/test_package_dune2r_infantry
                ${CMAKE_CURRENT_SOURCE_DIR}/test_dune2r_atlas_publish
                ${CMAKE_CURRENT_SOURCE_DIR}/test_dune2r_packaging
                ${CMAKE_CURRENT_SOURCE_DIR}/test_dunecity_skin_packaging)
            get_filename_component(suite_name ${suite} NAME)
            string(REGEX REPLACE "^test_" "python_" suite_name ${suite_name})
            dunecity_add_test(headless integration NAME ${suite_name} COMMAND ${Python3_EXECUTABLE}
                ${suite}.py)
            set_tests_properties(${suite_name} PROPERTIES TIMEOUT 60)
        endforeach()
    else()
        message(STATUS "Pillow is not installed for ${Python3_EXECUTABLE}: the Dune2R and skin "
                       "packaging unit suites are not registered")
    endif()
endif()

# Find Catch2 package
find_package(Catch2 3 REQUIRED)

if(NOT EMSCRIPTEN AND NOT ANDROID AND Python3_Interpreter_FOUND AND CMAKE_GENERATOR STREQUAL "Ninja")
    dunecity_add_test(headless nightly NAME original_campaign_ai
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py
        --original-campaign-probe --repeatable --headless-assets --enemy-ai campaign
        --house harkonnen --level 9 --mod vanilla --minutes 1
        --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/original-campaign-ai-probe)
    set_tests_properties(original_campaign_ai PROPERTIES TIMEOUT 300 PROCESSORS 2)
    dunecity_add_test(headless nightly NAME original_campaign_matches
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-original-campaign-matches.py
        --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/original-campaign-matches)
    set_tests_properties(original_campaign_matches PROPERTIES TIMEOUT 1200 PROCESSORS 3)
endif()

# A Linux desktop tree (the cluster's AWS workers, hosted CI). Headless native probes register
# here as well as on macOS; GUI probes stay macOS-only (docs/ai-scenario-matrix.md).
set(DUNECITY_LINUX_NATIVE FALSE)
if(UNIX AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
    set(DUNECITY_LINUX_NATIVE TRUE)
endif()

# Isolate video initialization and hint state from the larger simulation suite.
if(DUNECITY_LINUX_NATIVE)
    add_executable(renderer_initialization_tests RendererInitializationTestCase.cpp)
    target_include_directories(renderer_initialization_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_link_libraries(renderer_initialization_tests PRIVATE Catch2::Catch2WithMain SDL2::SDL2)
    dunecity_add_test(headless integration LABELS "linux" NAME renderer_initialization COMMAND renderer_initialization_tests)
endif()

# Test executable
add_executable(dunelegacy_tests)

# Source files - new Catch2-based tests
# Note: Catch2WithMain provides main(), no testmain.cpp needed
target_sources(dunelegacy_tests
    PRIVATE
        WorkshopStoreTestCase.cpp
        OriginalCampaignPolicyTestCase.cpp
        OriginalTeamScriptTestCase.cpp
        VersionTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/DisplayVersion.cpp
        RendererFallbackOrderTestCase.cpp
        SoundtrackPackTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/FileClasses/music/SoundtrackPack.cpp
        AchievementsTestCase/AchievementsTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/Achievements/AchievementManager.cpp
        # Random Skirmish generator: the pure generator over the real map generator/mirror.
        SkirmishGeneratorTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/MapEditor/SkirmishGenerator.cpp
        CivWarsGeneratorTestCase.cpp
        CivWarsWormPolicyTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/MapEditor/CivWarsGenerator.cpp
        ${CMAKE_SOURCE_DIR}/src/MapEditor/MapGenerator.cpp
        ${CMAKE_SOURCE_DIR}/src/MapEditor/MapMirror.cpp
        ${CMAKE_SOURCE_DIR}/src/mod/WorkshopStore.cpp
        ${CMAKE_SOURCE_DIR}/src/mod/WorkshopDuplicates.cpp
        SnapshotTransferTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/SnapshotTransfer.cpp
        CoopGameSettingsTestCase.cpp
        HospitalCareStateTestCase.cpp
        CustomGamePlayerPolicyTestCase.cpp
        EnemyDifficultyPolicyTestCase.cpp
        CampaignPlanTestCase.cpp
        ReworkedCampaignTestCase.cpp
        MissionObjectivesTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/MissionBriefing.cpp
        CoopCampaignRuntimeTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/Campaign/CoopCampaignSession.cpp
        ${CMAKE_SOURCE_DIR}/src/Campaign/CoopCampaignTransition.cpp
        ${CMAKE_SOURCE_DIR}/src/GameInitSettings.cpp
        # Initial-spice settings fixtures reconstruct the real immutable seeded map.
        ${CMAKE_SOURCE_DIR}/src/MapSeed.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/IFileStream.cpp
        MapCatalogueTestCase.cpp
        CityTrafficPolicyTestCase.cpp
        CitySpritePolicyTestCase.cpp
        ParkTestCase.cpp
        CityAircraftPolicyTestCase.cpp
        TurretFrontPolicyTestCase.cpp
        CityLessonsPolicyTestCase.cpp
        CityExpansionPolicyTestCase.cpp
        RendererSizeTestCase.cpp
        HotkeysTestCase.cpp
        CursorAppearanceTestCase.cpp
        GasDeviationPolicyTestCase.cpp
        OrdinaryDamagePolicyTestCase.cpp
        QuantBotBuildPolicyTestCase.cpp
        QuantBotArmyCounterTestCase.cpp
        CivWarsHarvesterPolicyTestCase.cpp
        CivWarsColonisationPolicyTestCase.cpp
        ArmyPosturePolicyTestCase.cpp
        BlobWavePolicyTestCase.cpp
        ForceConcentrationPolicyTestCase.cpp
        FormationPlannerTestCase.cpp
        FramePacingTestCase.cpp
        TouchGesturesTestCase.cpp
        ZoomStepsTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/TouchGestures.cpp
        ${CMAKE_SOURCE_DIR}/src/FormationPlanner.cpp
        # The army-recovery test asserts that every new behavioural config field
        # reaches the multiplayer hash, so it drives the real QuantBotConfig.
        ${CMAKE_SOURCE_DIR}/src/players/QuantBotConfig.cpp
        ${CMAKE_SOURCE_DIR}/src/players/QuantBotStrategy.cpp
        QuantBotStrategyTestCase.cpp
        QuantBotCityPolicyTestCase.cpp
        QuantBotSchedulePolicyTestCase.cpp
        MatchControlTestCase.cpp
        QuantBotCityCampaignPolicyTestCase.cpp
        QuantBotCityCampaignSkillsTestCase.cpp
        AIDecisionLogTestCase.cpp
        CityPlacementPolicyTestCase.cpp
        PathWorkerPoolTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/PathWorkerPool.cpp
        GroundAccessPolicyTestCase.cpp
        NuclearBlastPolicyTestCase.cpp
        RepairYardJobTestCase.cpp
        BuildingSaleTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/CommandData.cpp
        ChaosModeTestCase.cpp
        RadarResearchTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/mod/ChaosMode.cpp
        ${CMAKE_SOURCE_DIR}/src/players/AIDecisionLog.cpp
        PathBudgetTestCase/PathBudgetTestCase.cpp
        NetworkManagerTestCase/NetworkManagerTestCase.cpp
        NetworkHardeningTestCase/NetworkHardeningTestCase.cpp
        RelayProtocolTestCase/RelayProtocolTestCase.cpp
        # Direct peer-to-peer play. The framing and protocol headers are header-only so these
        # drive the real encoder and decoder; the transport test drives the real state machine
        # with a scripted signaling service and fake data channels.
        P2PWireFramingTestCase/P2PWireFramingTestCase.cpp
        P2PSignalingProtocolTestCase/P2PSignalingProtocolTestCase.cpp
        DirectRoomTransportTestCase/DirectRoomTransportTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/DirectRoomTransport.cpp
        RelayProtocolTestCase/ContentCompatibilityTestCase.cpp
        CommandEmissionTestCase/CommandEmissionTestCase.cpp
        CommandBufferPolicyTestCase/CommandBufferPolicyTestCase.cpp
        # WebRTC multiplayer transport framing (browser multiplayer foundation).
        PacketStreamTestCase/PacketStreamTestCase.cpp
        GenericNinthHouseRegressionTestCase/GenericNinthHouseRegressionTestCase.cpp
        ZoneStructureTestCase/ZoneStructureTestCase.cpp
        RoadPlacementTestCase/RoadPlacementTestCase.cpp
        CityBudgetIntegrationTestCase/CityBudgetIntegrationTestCase.cpp
        BudgetAllocationTestCase/BudgetAllocationTestCase.cpp
        CityBuildLogicTestCase/CityBuildLogicTestCase.cpp
        OverlayLegendTestCase/OverlayLegendTestCase.cpp
        CityRoadTestCase/CityRoadTestCase.cpp
        RoadNetworkGrowthTestCase/RoadNetworkGrowthTestCase.cpp
        MilestoneTestCase/MilestoneTestCase.cpp
        CityStructuresTestCase/CityStructuresTestCase.cpp
        ConstructionYardResolverTestCase/ConstructionYardResolverTestCase.cpp
        UnitMovementPolicyTestCase/UnitMovementPolicyTestCase.cpp
        RtsControlsTestCase.cpp
        BuilderListLayoutTestCase.cpp
        PalaceUnitLimitRegressionTestCase/PalaceUnitLimitRegressionTestCase.cpp
        PlacementReservationTestCase/PlacementReservationTestCase.cpp
        FactoryQueueTestCase/FactoryQueueTestCase.cpp
        ZonePowerTestCase/ZonePowerTestCase.cpp
        CityEffectsTestCase/CityEffectsTestCase.cpp
        ../src/fixmath/fix32.c
        ../src/fixmath/fix32_trig.c
        ../src/fixmath/fix32_sqrt.c
        ValueModelTestCase/ValueModelTestCase.cpp
        PoliceStationTestCase/PoliceStationTestCase.cpp
        SaveCompatTestCase/SaveCompatTestCase.cpp
        StructureDegradationTestCase/StructureDegradationTestCase.cpp
        NeutralHouseTestCase/NeutralHouseTestCase.cpp
        Dune2RAssetManagerTestCase/Dune2RAssetManagerTestCase.cpp
        PakfileConcurrentReadTestCase/PakfileConcurrentReadTestCase.cpp
        # Issue #129: exists() and openFile() share the tiny-VOC placeholder rule.
        VocPlaceholderTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/FileClasses/Pakfile.cpp
        EnhancedAtlasCacheTestCase/EnhancedAtlasCacheTestCase.cpp
        EnhancedBuildingGeometryTestCase/EnhancedBuildingGeometryTestCase.cpp
        Dune2RPresentationTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/ScreenBorder.cpp
        MenuLayoutTestCase/MenuLayoutTestCase.cpp
        MenuPaletteTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/mmath.cpp
        ${CMAKE_SOURCE_DIR}/src/FileClasses/EnhancedAtlasCache.cpp
        ${CMAKE_SOURCE_DIR}/src/FileClasses/lodepng.cpp
        # DuneCity core sources (needed for CitySimulation tests)
        ${CMAKE_SOURCE_DIR}/src/dunecity/CitySimulation.cpp
        CityEffectsRuntime_test_stub.cpp
        ${CMAKE_SOURCE_DIR}/src/dunecity/PowerGrid.cpp
        ${CMAKE_SOURCE_DIR}/src/dunecity/ZoneSimulation.cpp
        # TrafficSimulation.cpp excluded: it pulls in Tile/Map/StructureBase
        # and is only used by CityEffectsRuntime (which is stubbed in tests).
        ${CMAKE_SOURCE_DIR}/src/dunecity/CityBudget.cpp
        ${CMAKE_SOURCE_DIR}/src/dunecity/CityScanner.cpp
        ${CMAKE_SOURCE_DIR}/src/dunecity/CityEvaluation.cpp
        ${CMAKE_SOURCE_DIR}/src/audio/sounds.cpp
        ${CMAKE_SOURCE_DIR}/src/mod/Dune2RAssetManager.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/ENetHttp.cpp
        # INIFile reading and write-back, and the path helpers.
        INIFileTestCase/INIFileTestCase.cpp
        FileSystemTestCase/FileSystemTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/FileClasses/INIFile.cpp
        # The anonymous analytics installation id kept in the settings file.
        AnalyticsInstallIDTestCase.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/AnalyticsInstallID.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/FileSystem.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/fnkdat.cpp
        globals_test_stub.cpp
        # ENet library sources (needed for NetworkManager tests)
        ${CMAKE_SOURCE_DIR}/src/enet/callbacks.c
        ${CMAKE_SOURCE_DIR}/src/enet/compress.c
        ${CMAKE_SOURCE_DIR}/src/enet/host.c
        ${CMAKE_SOURCE_DIR}/src/enet/list.c
        ${CMAKE_SOURCE_DIR}/src/enet/packet.c
        ${CMAKE_SOURCE_DIR}/src/enet/peer.c
        ${CMAKE_SOURCE_DIR}/src/enet/protocol.c
        $<$<NOT:$<PLATFORM_ID:Windows>>:${CMAKE_SOURCE_DIR}/src/enet/unix.c>
        $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/src/enet/win32.c>
        # fmt library (needed for THROW macro in ENet headers)
        ${CMAKE_SOURCE_DIR}/src/misc/format.cpp
)

# Include directories
target_include_directories(dunelegacy_tests
    PRIVATE
        ${CMAKE_BINARY_DIR}/include
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/src/enet  # For enet headers
        ${CMAKE_SOURCE_DIR}/src      # For audio/sounds.h and other src-level headers
        # p2pkit SDK headers (path + install guard defined in the top-level
        # CMakeLists.txt): PacketStreamTestCase drives NetworkPacketBuffer/
        # NetworkPacketView, which are thin adapters over them.
        ${DUNECITY_P2PKIT_DIR}/emscripten/include
)

# Link libraries
target_link_libraries(dunelegacy_tests
    PRIVATE
        Catch2::Catch2WithMain
        SDL2::SDL2
        $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
        CURL::libcurl
        ZLIB::ZLIB
)

if(APPLE)
    # fnkdat.cpp calls getMacApplicationSupportFolder(), which is implemented in
    # the Objective-C helper the game target also compiles (src/CMakeLists.txt).
    target_sources(dunelegacy_tests PRIVATE ${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(dunelegacy_tests
        PRIVATE
            "-framework Cocoa"
            "-framework Foundation"
            "-framework CoreFoundation"
    )
endif()

if(WIN32)
    target_link_libraries(dunelegacy_tests
        PRIVATE
            ws2_32
            winmm
            imm32
            version
    )
endif()

# Compiler options
target_compile_options(dunelegacy_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic>
)

# Compile the same loader/tests as an official release, independent of the
# configured game's identity. This is a tiny test target, not a second game build.
add_executable(display_version_release_tests VersionTestCase.cpp
    ${CMAKE_SOURCE_DIR}/src/misc/DisplayVersion.cpp)
target_include_directories(display_version_release_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_compile_definitions(display_version_release_tests PRIVATE DUNECITY_RELEASE_BUILD=1)
target_link_libraries(display_version_release_tests PRIVATE Catch2::Catch2WithMain)
# Explicit CI builds of the unit suite need both registered version variants.
add_dependencies(dunelegacy_tests display_version_release_tests)
dunecity_add_test(headless integration NAME display_version_tests COMMAND dunelegacy_tests "[version]")
dunecity_add_test(headless integration NAME display_version_release_tests COMMAND display_version_release_tests)

# Add test
# The dedicated generator groups below run their matrices once.
# Exclude both from the umbrella executable invocation.
# Every other case is logic over real sources or an off-screen software renderer: headless.
# [gpu] cases need a native window and renderer; they run in dunelegacy_gpu_tests below.
dunecity_add_test(headless nightly NAME dunelegacy_tests COMMAND dunelegacy_tests "~[skirmish]~[civwars]~[gpu]")
if(APPLE)
    # The renderer cases again on the native HiDPI backend (DUNECITY_RENDERER_TEST_GPU), plus the
    # [gpu] Refinery playback, which still skips unless DUNE2R_ATLAS_TEST_ROOT names an atlas.
    dunecity_add_test(gui nightly LABELS "macos" NAME dunelegacy_gpu_tests
        COMMAND dunelegacy_tests "[rendering],[gpu]")
    set_tests_properties(dunelegacy_gpu_tests PROPERTIES RUN_SERIAL TRUE
        ENVIRONMENT "DUNECITY_RENDERER_TEST_GPU=1;DUNE2R_GPU_TEST=1;DUNE_CITY_SOURCE_DIR=${CMAKE_SOURCE_DIR}")
endif()
dunecity_add_test(headless integration NAME pak_concurrent_read_tests COMMAND dunelegacy_tests "[pak][threading]")
dunecity_add_test(headless integration NAME voc_placeholder_tests COMMAND dunelegacy_tests "[filemanager][voc]")
dunecity_add_test(headless integration NAME lobby_authorization_tests COMMAND dunelegacy_tests "[lobby][security][authorization]")
dunecity_add_test(headless integration NAME direct_transport_tests COMMAND dunelegacy_tests "[direct]")
# Local revision store: snapshots, pinning, verified imports and retired sharing-queue cleanup.
dunecity_add_test(headless integration NAME workshop_store_tests COMMAND dunelegacy_tests "[workshop]")
dunecity_add_test(headless integration NAME soundtrack_pack_tests COMMAND dunelegacy_tests "[music][soundtrack]")
# Launch log archives: two capped, exact-tail archives; failures never truncate evidence.
dunecity_add_test(headless integration NAME log_rotation_tests COMMAND dunelegacy_tests "[log-rotation]")
dunecity_add_test(headless integration NAME preplace_queue_tests COMMAND dunelegacy_tests "[preplace]")
dunecity_add_test(headless integration NAME save_compat_tests COMMAND dunelegacy_tests "[save-compat]")
dunecity_add_test(headless integration NAME tornie_building_sale_tests COMMAND dunelegacy_tests "[tornie][sale]")
dunecity_add_test(headless integration NAME tornie_chaos_persistence_tests COMMAND dunelegacy_tests "[tornie][chaos]")
dunecity_add_test(headless integration NAME tornie_radar_command_tests COMMAND dunelegacy_tests "[tornie][radar]")
# Map chooser/editor catalogue rules: duplicate collapse, revision sidecars are not
# map rows, and a locally edited workshop map keeps its authored mod in the filter.
dunecity_add_test(headless integration NAME map_chooser_tests COMMAND dunelegacy_tests "[maps][chooser]")
dunecity_add_test(headless integration NAME dune2r_presentation_tests COMMAND dunelegacy_tests "[dune2r][presentation],[dune2r][infantry],[Dune2RAssets]")
dunecity_add_test(headless integration NAME classic_desert_ui_tests COMMAND dunelegacy_tests "[menu][ui-skin]")
# Modern RTS controls: order queue, attack-move, HOLD and repeat production rules (docs/rts-controls.md).
dunecity_add_test(headless integration NAME rts_controls_tests COMMAND dunelegacy_tests "[rts-controls]")
dunecity_add_test(headless integration NAME garrison_capture_settings COMMAND dunelegacy_tests "[garrison-capture]")
dunecity_add_test(headless integration NAME all_units_settings LABELS "all-units"
    COMMAND dunelegacy_tests "[all-units]")
set_tests_properties(all_units_settings PROPERTIES TIMEOUT 30 PROCESSORS 1)
# Configurable command hotkeys: dispatch, WASD rule, conflicts, capture and [Hotkeys] config (misc/Hotkeys.h).
dunecity_add_test(headless integration NAME hotkeys_tests COMMAND dunelegacy_tests "[hotkeys]")
# Public hosted Linux has four cores. Partition the unchanged compact Catch
# selector as well: its one ASAN process otherwise leaves three cores idle.
# Keep the registry stable across hosts; the scheduler controls concurrency.
set(SKIRMISH_INTEGRATION_SHARDS 4)
set(SKIRMISH_INTEGRATION_TESTS)
math(EXPR SKIRMISH_LAST_INTEGRATION_SHARD "${SKIRMISH_INTEGRATION_SHARDS} - 1")
foreach(shard RANGE ${SKIRMISH_LAST_INTEGRATION_SHARD})
    dunecity_add_test(headless integration NAME skirmish_generator_tests_${shard}
        COMMAND dunelegacy_tests "[skirmish]~[rockfairness-sweep]~[generator-matrix]"
            --order decl --shard-count ${SKIRMISH_INTEGRATION_SHARDS} --shard-index ${shard})
    list(APPEND SKIRMISH_INTEGRATION_TESTS skirmish_generator_tests_${shard})
endforeach()
if(Python3_Interpreter_FOUND)
    dunecity_add_test(headless integration LABELS infrastructure NAME skirmish_generator_shard_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/check-skirmish-shards.py
            --build ${CMAKE_BINARY_DIR} --binary $<TARGET_FILE:dunelegacy_tests>
            --shards ${SKIRMISH_INTEGRATION_SHARDS})
    set_tests_properties(skirmish_generator_shard_contract PROPERTIES TIMEOUT 30)
endif()

# The fair-start-rock seed sweep is one Catch test case per mode and map size; as one test the
# sanitized Debug build exceeded the CTest timeout. Catch's sharding divides whatever sweep
# cases exist in declaration order: a changed size list moves work between shards but never
# drops a case, and a shard left without one fails (no tests ran).
set(SKIRMISH_SWEEP_SHARDS 12)
set(SKIRMISH_SWEEP_TESTS)
math(EXPR SKIRMISH_LAST_SWEEP_SHARD "${SKIRMISH_SWEEP_SHARDS} - 1")
foreach(shard RANGE ${SKIRMISH_LAST_SWEEP_SHARD})
    dunecity_add_test(headless nightly NAME skirmish_generator_tests_rockfairness_${shard} COMMAND dunelegacy_tests "[rockfairness-sweep]"
        --order decl --shard-count ${SKIRMISH_SWEEP_SHARDS} --shard-index ${shard})
    list(APPEND SKIRMISH_SWEEP_TESTS skirmish_generator_tests_rockfairness_${shard})
endforeach()
# Keep the other generation-heavy matrices out of the base test's shared timeout too.
# This is a scheduling count, not a copied list of cases; Catch partitions the tagged cases.
set(SKIRMISH_MATRIX_SHARDS 5)
set(SKIRMISH_MATRIX_TESTS)
math(EXPR SKIRMISH_LAST_MATRIX_SHARD "${SKIRMISH_MATRIX_SHARDS} - 1")
foreach(shard RANGE ${SKIRMISH_LAST_MATRIX_SHARD})
    dunecity_add_test(headless nightly NAME skirmish_generator_tests_matrix_${shard} COMMAND dunelegacy_tests "[generator-matrix]"
        --order decl --shard-count ${SKIRMISH_MATRIX_SHARDS} --shard-index ${shard})
    list(APPEND SKIRMISH_MATRIX_TESTS skirmish_generator_tests_matrix_${shard})
endforeach()
dunecity_add_test(headless nightly NAME civilization_wars_tests COMMAND dunelegacy_tests "[civwars]")
# Formation planner (docs/formations.md): determinism, layout, fallback, edges, catch-up.
dunecity_add_test(headless integration NAME formation_planner_tests COMMAND dunelegacy_tests "[formation]")
dunecity_add_test(headless integration NAME city_lessons_policy COMMAND dunelegacy_tests "[city-lessons]")
dunecity_add_test(headless integration NAME city_expansion_policy COMMAND dunelegacy_tests "[city-expansion]")
dunecity_add_test(headless integration NAME original_campaign_policy COMMAND dunelegacy_tests "[campaign-ai]")

# Sidebar build grid geometry (docs/sidebar-grid.md): slots, hit-testing, row scrolling.
dunecity_add_test(headless integration NAME sidebar_grid_tests COMMAND dunelegacy_tests "[sidebar-grid]")

# Standalone network wire harness.
#
# Same sources as tests/wasm/run-network-wire-harness.sh, built for the host so the wire
# boundary can be checked without the rest of the test target (and, with the script, under
# Emscripten where size_t is 32 bits). It needs no game data and no Catch2.
add_executable(network_wire_harness
    wasm/NetworkWireHarness.cpp
    ${CMAKE_SOURCE_DIR}/src/Network/SnapshotTransfer.cpp
    ${CMAKE_SOURCE_DIR}/src/misc/format.cpp
    ${CMAKE_SOURCE_DIR}/src/enet/callbacks.c
    ${CMAKE_SOURCE_DIR}/src/enet/compress.c
    ${CMAKE_SOURCE_DIR}/src/enet/host.c
    ${CMAKE_SOURCE_DIR}/src/enet/list.c
    ${CMAKE_SOURCE_DIR}/src/enet/packet.c
    ${CMAKE_SOURCE_DIR}/src/enet/peer.c
    ${CMAKE_SOURCE_DIR}/src/enet/protocol.c
    $<$<NOT:$<PLATFORM_ID:Windows>>:${CMAKE_SOURCE_DIR}/src/enet/unix.c>
    $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/src/enet/win32.c>
)

target_include_directories(network_wire_harness
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/include
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/src/enet
)

target_link_libraries(network_wire_harness
    PRIVATE
        ZLIB::ZLIB
        SDL2::SDL2
        $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
)

if(WIN32)
    target_link_libraries(network_wire_harness PRIVATE ws2_32 winmm)
endif()

dunecity_add_test(headless integration NAME network_wire_harness COMMAND network_wire_harness)

# Standalone relay wire harness.
#
# The crossplay equivalent of the above, and the reason it is separate: the relay protocol, the
# endpoint validation, the admission parser, the HTTPS polling batch format and the state digest
# have no SDL, ENet or game dependencies at all. tests/wasm/run-relay-wire-harness.sh builds the
# same sources under Emscripten, which is the run that matters because the browser client is
# wasm32 and an additive length check wraps there.
#
# RelayHttpTransport.cpp is compiled in for the same reason: it is the polling state machine, it
# is deliberately free of SDL, libcurl and Emscripten, and its own length checks have to hold on
# a 32-bit size_t as well.
add_executable(relay_wire_harness
    wasm/RelayWireHarness.cpp
    ${CMAKE_SOURCE_DIR}/src/Network/RelayHttpTransport.cpp
)

target_include_directories(relay_wire_harness
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/include
)

dunecity_add_test(headless integration NAME relay_wire_harness COMMAND relay_wire_harness)

# Relay session tests.
#
# A separate executable rather than another file in dunelegacy_tests, because it compiles the
# production RoomRelayClient.cpp and needs the transport to be a scripted one. RoomRelayClient
# reaches its socket through two free functions; this target supplies its own definitions of them
# instead of linking RelayWebSocketCurl.cpp, so the code under test is exactly what ships and the
# production build carries no test hook for it.
add_executable(relay_session_tests
    RelaySessionTestCase/RelaySessionTestCase.cpp
    RelaySessionTestCase/MockRelayWebSocket.cpp
    ${CMAKE_SOURCE_DIR}/src/Network/RoomRelayClient.cpp
    # misc/SDL2pp.h reaches misc/exceptions.h, whose THROW macro is built on fmt.
    ${CMAKE_SOURCE_DIR}/src/misc/format.cpp
)

target_include_directories(relay_session_tests
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/RelaySessionTestCase
)

target_link_libraries(relay_session_tests
    PRIVATE
        Catch2::Catch2WithMain
        SDL2::SDL2
        $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
)

target_compile_options(relay_session_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic>
)

if(WIN32)
    target_link_libraries(relay_session_tests PRIVATE ws2_32 winmm version)
endif()

dunecity_add_test(headless integration NAME relay_session_tests COMMAND relay_session_tests)

# Relay HTTPS polling transport tests.
#
# Separate from dunelegacy_tests for the same reason relay_session_tests is: it compiles a
# production source file - the polling state machine - and supplies its collaborator itself. The
# transport reaches HTTP and the clock through RelayHttpBackend, so the test target provides a
# scripted backend with a virtual clock and asserts on the exact bytes the transport sent. No
# hook exists in the production build for any of it.
add_executable(relay_http_transport_tests
    RelayHttpTransportTestCase/RelayHttpTransportTestCase.cpp
    ${CMAKE_SOURCE_DIR}/src/Network/RelayHttpTransport.cpp
)

target_include_directories(relay_http_transport_tests
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_BINARY_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/RelayHttpTransportTestCase
)

target_link_libraries(relay_http_transport_tests
    PRIVATE
        Catch2::Catch2WithMain
)

target_compile_options(relay_http_transport_tests
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/W4>
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra -pedantic>
)

dunecity_add_test(headless integration NAME relay_http_transport_tests COMMAND relay_http_transport_tests)

# Relay transport harness.
#
# Not a ctest: it needs a running relay, so it is driven by hand or by
# tests/relay/run-relay-transport-harness.sh. It opens a real connection through the real
# transport, which is the only way to show that the native side actually works.
if(NOT EMSCRIPTEN)
    add_executable(relay_transport_harness
        relay/RelayTransportHarness.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/RoomRelayClient.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/RoomAdmissionClient.cpp
        # Admission and direct-play signalling share one bounded HTTP client.
        ${CMAKE_SOURCE_DIR}/src/Network/BoundedHttpClient.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/RelayWebSocketCurl.cpp
        # Both transports, because createRelayWebSocket() now dispatches on the endpoint scheme
        # and the harness has to be able to follow the relay to whichever it hands out.
        ${CMAKE_SOURCE_DIR}/src/Network/RelayHttpTransport.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/RelayHttpTransportCurl.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/FileSystem.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/fnkdat.cpp
        ${CMAKE_SOURCE_DIR}/src/misc/format.cpp
    )

    target_include_directories(relay_transport_harness
        PRIVATE
            ${CMAKE_SOURCE_DIR}/include
            ${CMAKE_BINARY_DIR}/include
            ${CMAKE_SOURCE_DIR}/src
    )

    target_link_libraries(relay_transport_harness
        PRIVATE
            SDL2::SDL2
            $<IF:$<TARGET_EXISTS:SDL2_mixer::SDL2_mixer>,SDL2_mixer::SDL2_mixer,SDL2_mixer::SDL2_mixer-static>
            CURL::libcurl
    )

    if(APPLE)
        target_sources(relay_transport_harness
            PRIVATE ${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m)
        set_source_files_properties(${CMAKE_SOURCE_DIR}/IDE/xCode/MacFunctions.m
            PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        target_link_libraries(relay_transport_harness
            PRIVATE
                "-framework Cocoa"
                "-framework Foundation"
                "-framework CoreFoundation"
        )
    endif()

    if(WIN32)
        target_link_libraries(relay_transport_harness PRIVATE ws2_32 winmm version)
    endif()
endif()

# Set test properties
# map_chooser_tests reads the bundled map files too: without DUNE_CITY_SOURCE_DIR
# it falls back to the working directory and so to the test target's POST_BUILD
# copy of data/, which carries no dependency on the maps themselves.
set_tests_properties(dunelegacy_tests save_compat_tests lobby_authorization_tests workshop_store_tests map_chooser_tests dune2r_presentation_tests rts_controls_tests ${SKIRMISH_INTEGRATION_TESTS} ${SKIRMISH_SWEEP_TESTS} ${SKIRMISH_MATRIX_TESTS} civilization_wars_tests sidebar_grid_tests classic_desert_ui_tests PROPERTIES
    ENVIRONMENT "DUNECITY_DATADIR=${CMAKE_SOURCE_DIR}/data;DUNE_CITY_SOURCE_DIR=${CMAKE_SOURCE_DIR}"
)

# Copy test data to build directory
add_custom_command(
    TARGET dunelegacy_tests
    POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data"
        "${CMAKE_BINARY_DIR}/tests/data"
    COMMENT "Copying test data to build directory"
)

# The interoperability harness is a separate executable on purpose: it needs the real WebRTC
# backend, which the unit tests deliberately do not link. See tools/p2p-interop/README.md.
if(DUNECITY_DIRECT_P2P AND NOT EMSCRIPTEN)
    add_executable(dunecity_p2p_interop
        ${CMAKE_SOURCE_DIR}/tools/p2p-interop/native-peer.cpp
        ${CMAKE_SOURCE_DIR}/src/Network/DirectPeerConnectionLibdatachannel.cpp)
    target_include_directories(dunecity_p2p_interop PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_compile_definitions(dunecity_p2p_interop PRIVATE DUNECITY_HAVE_LIBDATACHANNEL)
    target_link_libraries(dunecity_p2p_interop PRIVATE ${DUNECITY_LIBDATACHANNEL_TARGET})
    target_compile_features(dunecity_p2p_interop PRIVATE cxx_std_17)
endif()

# The same measured 25-minute city simulations pin native Linux, macOS and Windows.
# Keep these outside the macOS-only UI/probe group so MSVC and the Linux workers exercise the
# same inputs.
if((APPLE OR WIN32 OR DUNECITY_LINUX_NATIVE) AND CMAKE_GENERATOR STREQUAL "Ninja")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        dunecity_add_test(headless integration NAME source_identity_regression COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_genome_qualification.py
            SourceIdentityTests.test_source_identity_matches_committed_blobs_not_modified_worktree)
        set_tests_properties(source_identity_regression PROPERTIES TIMEOUT 60)
        # Repinned 2026-11-29 at 0b3d5aaab (protocol 239): all three native OS agree at cycle 93750, twice each
        # (Mac/Linux/Windows jobs 20261129T171356/171357-golden-repin239-*). It first moved at protocol 200,
        # Stefan: "actually make units not vacate. at 10% they stay till building blows up" and "make hospitals
        # not be garrisoned" (docs/zone-garrisons.md). It moved again with the unconditional rules landed by
        # 239: 216 drill one base, 226 required Silo recovery ("the AI must build silos at capacity"), 228
        # harvester routes, 232 one tile entry per occupant, 235 captured buildings and 237 spared capture
        # targets. Earlier: shared CHOAM stock RNG at 352b068b4; OFF proof d68a5895
        # (docs/handover/2026-11-28-nightly-probe-parallelism.md).
        # Repinned 2026-11-30 at 9390307093: macOS/Linux/Windows agreed twice apiece at cycle 93750.
        # Stefan: "building placement algorithm look at current logs and save 'place by sand' - refineries don't need road between them and the sand - save space place BY THE FUCKING SAND".
        # Refinery footprints now touch sand and keep that side road-free, rather than using inland road rings.
        dunecity_add_test(headless nightly NAME cross_platform_city_medium COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --repeatable
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/cross-platform-city-medium
            --scenario --mod dunecity --house harkonnen --local-spectator --seed 9101 --minutes 25
            --capture-mib 256 --path-workers 1 --expect-digest 54a4055c72869516
            --scenario-sides harkonnen:1:qBotMedium,atreides:2:qBotMedium
            --scenario-style city-construction-capital-off
            --skirmish size=160,base=cy,army=0,city=0,spice=0,sand=65,rock=30,mountain=5,tech=9,credits=3000,seed=9101)
        # Preserve the pre-All-Units trajectory when that game rule is explicitly OFF.
        dunecity_add_test(headless nightly NAME cross_platform_city_medium_units_off COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --repeatable
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/cross-platform-city-medium-units-off
            --scenario --mod dunecity --house harkonnen --local-spectator --seed 9101 --minutes 25
            --game-options ${CMAKE_SOURCE_DIR}/tests/ai/game-options/all-units-off.ini
            --capture-mib 256 --path-workers 1 --expect-digest f9b29adb206649cf
            --scenario-sides harkonnen:1:qBotMedium,atreides:2:qBotMedium
            --scenario-style city-construction-capital-off
            --skirmish size=160,base=cy,army=0,city=0,spice=0,sand=65,rock=30,mountain=5,tech=9,credits=3000,seed=9101)
        set_tests_properties(cross_platform_city_medium_units_off PROPERTIES TIMEOUT 300 PROCESSORS 2
            ENVIRONMENT "BALANCE_DUNECITY_AUDIT=1;BALANCE_REQUIRE_ALL_UNITS_OFF=1")
        # The exact audited four-Brutal/96/CY/no-army/no-spice/9101/25-minute case is
        # the canonical cluster's third same-source mini-reference parity case for
        # native CTest and game preparation, not a frozen implementation digest.
        dunecity_add_test(headless nightly NAME tile_non_infantry_lookup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --repeatable --city-placement-probe
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/tile-non-infantry-lookup
            --scenario --mod dunecity --house harkonnen --local-spectator --seed 9101 --minutes 1
            --capture-mib 256 --path-workers 1
            --scenario-sides harkonnen:1:qBotEasy,atreides:2:qBotEasy
            --skirmish size=96,base=small,army=0,city=0,spice=0,sand=65,rock=30,mountain=5,tech=9,credits=3000,seed=9101)
        set_tests_properties(tile_non_infantry_lookup PROPERTIES TIMEOUT 300 PROCESSORS 2)
        set_tests_properties(cross_platform_city_medium PROPERTIES
            TIMEOUT 300 PROCESSORS 2 ENVIRONMENT "BALANCE_DUNECITY_AUDIT=1")
    endif()
endif()

# Headless native probes and AI regression gates, registered wherever a desktop Ninja tree
# builds them: macOS and Linux (the cluster's AWS workers run them through
# `dunecity-queue ctest`). Capability labels, not the OS, decide admission; every harness here
# finds its balance-probe binary on both systems (tests/performance/probe_profile.py).
if((APPLE OR DUNECITY_LINUX_NATIVE) AND CMAKE_GENERATOR STREQUAL "Ninja")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        dunecity_add_test(headless integration NAME quantbot_match_score COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/test_match_score.py)
        set_tests_properties(quantbot_match_score PROPERTIES TIMEOUT 30)
        # AI reports refuse untested verdicts: an arm whose behaviour never reached its effect reads
        # NOT TESTED (tests/ai/activation.py; CLAUDE.md "Asked-for behaviour", rule 4).
        dunecity_add_test(headless integration NAME quantbot_activation_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_activation.py)
        set_tests_properties(quantbot_activation_report PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME save_scenario_input_preservation COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/scenarios/test-export-paths.py)
        set_tests_properties(save_scenario_input_preservation PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless integration NAME web_mod_payload_tests COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/scripts/tests/test_check_web_mods.py)
        set_tests_properties(web_mod_payload_tests PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless nightly NAME bundled_city_eight_slot_startup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/bundled-eight-slot-startup
            --repeatable --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 384x384 - new beginning.ini"
            --mod dunecity --local-spectator --minutes 1 --enemy-difficulty hard --partner-difficulty hard)
        set_tests_properties(bundled_city_eight_slot_startup PROPERTIES TIMEOUT 240 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME bundled_three_way_startup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/bundled-three-way-startup
            --repeatable --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/3P - 192x192 - 3waysplit.ini"
            --mod dunecity --local-spectator --minutes 1 --enemy-difficulty hard --partner-difficulty hard)
        set_tests_properties(bundled_three_way_startup PROPERTIES TIMEOUT 240 PROCESSORS 2)
        # Every catalogue map in data/maps/community-maps.json is the recorded revision, has the
        # slots and size its name advertises, a start for every slot, and loads and plays for a
        # game minute in its mod with every lobby house still holding its start.
        dunecity_add_test(headless nightly NAME community_maps_startup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/maps/check-community-maps.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/community-maps-startup)
        set_tests_properties(community_maps_startup PROPERTIES TIMEOUT 900 PROCESSORS 2)
        dunecity_add_test(headless integration NAME community_map_review COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/maps/test_map_review.py)
        set_tests_properties(community_map_review PROPERTIES TIMEOUT 30)
        # Exact reviewed payloads, real five-minute AI production from two bare yards,
        # and matching final digests across two runs of every community mod.
        dunecity_add_test(headless nightly NAME community_mods_startup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/mods/check-community-mods.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/community-mods-startup)
        set_tests_properties(community_mods_startup PROPERTIES TIMEOUT 1800 PROCESSORS 2)
        # A build of the same version that ships other rules: the installed Dune City follows a
        # QuantBot-only change, a profile left on the automatic snapshot of an older shipped
        # Dune City plays the current Soldier price and QuantBot settings in new games, and the
        # old build's save still loads its pinned revision.
        dunecity_add_test(headless nightly NAME shipped_mod_update COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/mods/run-shipped-mod-update-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/shipped-mod-update-probe)
        set_tests_properties(shipped_mod_update PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Civilization Wars is Dune City's submod: an update drops its copied rule files, it plays
        # Dune City's files and Game Rules choices with its own Research Lab, the shipped QuantBot
        # switches reach it, and an old Civ Wars save keeps its pinned revision.
        dunecity_add_test(headless nightly NAME civwars_submod COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/mods/run-civwars-submod-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/civwars-submod-probe)
        set_tests_properties(civwars_submod PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # Sihaya-Phonics stacks two scenario sandworms on tile 790. The second
        # cannot be placed and is destroyed while an observed game's map loads,
        # before any local player exists; that crashed 1.0.830 at startup.
        dunecity_add_test(headless nightly NAME observed_startup_unplaceable_unit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/observed-startup-unplaceable-unit
            --repeatable --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 51x31 - 2v2 - Sihaya-Phonics.ini"
            --mod dunecity --local-spectator --minutes 1 --enemy-difficulty hard --partner-difficulty hard)
        set_tests_properties(observed_startup_unplaceable_unit PROPERTIES TIMEOUT 240 PROCESSORS 2)
        # Demand-backed capacity, pending work, access failures and save/observer clocks.
        foreach(repair_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME repair_capacity_${repair_mod}
                COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --repair-capacity-probe --repeatable --headless-assets
                --mod ${repair_mod} --level 9 --partner-difficulty hard --minutes 1
                --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/repair-capacity-${repair_mod}-probe)
            set_tests_properties(repair_capacity_${repair_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Causal infantry-capacity fixture: full AI build/placement, ON/OFF, actual delivered output.
        dunecity_add_test(headless nightly NAME infantry_lanes_backlog_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --infantry-lanes-probe --repeatable --headless-assets
            --mod dunecity --level 9 --partner-difficulty brutal --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/infantry-lanes-backlog-probe)
        set_tests_properties(infantry_lanes_backlog_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Stefan: always buy available squads, with counted real air emergencies only.
        dunecity_add_test(headless nightly NAME strict_squad_orders_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --strict-squads-probe --repeatable --headless-assets
            --mod dunecity --level 9 --partner-difficulty brutal --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/strict-squad-orders-probe)
        set_tests_properties(strict_squad_orders_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Stefan: "most of the ai military value limit is soaked up by garrisoned troopers" - garrison
        # occupants do not count toward the AI military value limit; the same men outside still do.
        dunecity_add_test(headless nightly NAME garrison_military_cap_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --garrison-military-cap-probe --repeatable --headless-assets
            --mod dunecity --level 9 --partner-difficulty hard --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/garrison-military-cap-probe)
        set_tests_properties(garrison_military_cap_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Stefan, 2026-11-29: "the ai cant break the gridlock ... mass airplanes will too". PlaneSpam (default
        # off): excess money and a capped army buy city airplanes up to ten in the air in one build pass.
        dunecity_add_test(headless nightly NAME plane_spam_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --plane-spam-probe --repeatable --headless-assets
            --mod dunecity --level 9 --partner-difficulty hard --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/plane-spam-probe)
        set_tests_properties(plane_spam_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        set(AGENT_SEAT_FIXTURE_DIR ${CMAKE_BINARY_DIR}/agent-seat-probe-fixture)
        dunecity_add_test(headless nightly NAME agent_seat_probe_prepare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-test.py --prepare-only
            --fixture-dir ${AGENT_SEAT_FIXTURE_DIR}
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/agent-seat-probe-prepare)
        set_tests_properties(agent_seat_probe_prepare PROPERTIES TIMEOUT 600 PROCESSORS 2
            FIXTURES_SETUP agent_seat_probe)
        dunecity_add_test(headless nightly NAME agent_builder_seat COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-test.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/agent-builder-seat
            --fixture-dir ${AGENT_SEAT_FIXTURE_DIR})
        set_tests_properties(agent_builder_seat PROPERTIES TIMEOUT 300 PROCESSORS 2
            FIXTURES_REQUIRED agent_seat_probe)
        foreach(agent_seat_unit IN ITEMS trace playbook admission report minimax watch replay)
            dunecity_add_test(headless integration NAME agent_seat_${agent_seat_unit}_unit COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-${agent_seat_unit}-test.py)
            set_tests_properties(agent_seat_${agent_seat_unit}_unit PROPERTIES TIMEOUT 30)
        endforeach()
        dunecity_add_test(headless integration NAME agent_seat_loop_unit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-loop-unit-test.py)
        set_tests_properties(agent_seat_loop_unit PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless integration NAME agent_seat_dataset_unit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_agent_seat_dataset.py)
        set_tests_properties(agent_seat_dataset_unit PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless integration NAME agent_seat_versus_unit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-versus-unit-test.py)
        set_tests_properties(agent_seat_versus_unit PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless integration NAME dune_bench_versus_contract COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/dune-bench-versus/test_run.py)
        set_tests_properties(dune_bench_versus_contract PROPERTIES TIMEOUT 30)
        dunecity_add_test(headless integration NAME dune_bench_versus_export COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/dune-bench-versus/test_export.py)
        set_tests_properties(dune_bench_versus_export PROPERTIES TIMEOUT 30 PROCESSORS 1)
        dunecity_add_test(headless nightly NAME agent_seat_versus COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-versus-test.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/agent-seat-versus)
        set_tests_properties(agent_seat_versus PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME agent_seat_observer_parity COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-observer-test.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/agent-seat-observer-parity)
        set_tests_properties(agent_seat_observer_parity PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME agent_seat_observer_builder COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/agent-seat-observer-test.py --compare-builder
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/agent-seat-observer-builder)
        set_tests_properties(agent_seat_observer_builder PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless integration NAME dune_bench_contract COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/dune-bench/test_bench.py)
        set_tests_properties(dune_bench_contract PROPERTIES TIMEOUT 30 PROCESSORS 1)
        dunecity_add_test(headless nightly NAME quantbot_anti_rush COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --anti-rush-probe --repeatable --headless-assets
            --mod vanilla --level 9 --partner-difficulty hard --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/anti-rush-probe)
        set_tests_properties(quantbot_anti_rush PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless integration NAME quantbot_anti_rush_config COMMAND dunelegacy_tests "[anti-rush]")
        set_tests_properties(quantbot_anti_rush_config PROPERTIES TIMEOUT 30)
        if(UNIX) # The existing native-control/admission collector uses POSIX locks.
            set(_mcv_rush_case ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/ai/mcv-rush-cases.py
                --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/mcv-rush)
            dunecity_add_test(headless nightly NAME quantbot_mcv_start_fixture COMMAND ${_mcv_rush_case} --mode prepare)
            set_tests_properties(quantbot_mcv_start_fixture PROPERTIES TIMEOUT 600 PROCESSORS 2
                LABELS "headless;nightly;ai;mcv-start" FIXTURES_SETUP mcv_runtime)
            dunecity_add_test(headless nightly NAME quantbot_mcv_opening_collect COMMAND ${_mcv_rush_case} --mode opening)
            set_tests_properties(quantbot_mcv_opening_collect PROPERTIES TIMEOUT 600 PROCESSORS 2
                LABELS "headless;nightly;ai;mcv-start" FIXTURES_REQUIRED mcv_runtime FIXTURES_SETUP mcv_opening)
            foreach(_mcv_kind IN ITEMS army garrison wave)
                if(_mcv_kind STREQUAL "army")
                    set(_mcv_name quantbot_mcv_army_spending)
                elseif(_mcv_kind STREQUAL "garrison")
                    set(_mcv_name quantbot_mcv_garrison)
                else()
                    set(_mcv_name quantbot_mcv_first_wave)
                endif()
                dunecity_add_test(headless nightly NAME ${_mcv_name} COMMAND ${_mcv_rush_case} --mode ${_mcv_kind})
                set_tests_properties(${_mcv_name} PROPERTIES TIMEOUT 30
                    LABELS "headless;nightly;ai;mcv-start" FIXTURES_REQUIRED mcv_opening FIXTURES_SETUP mcv_qualified)
            endforeach()
            dunecity_add_test(headless nightly NAME quantbot_mcv_start_scope COMMAND ${_mcv_rush_case} --mode scope)
            set_tests_properties(quantbot_mcv_start_scope PROPERTIES TIMEOUT 600 PROCESSORS 2
                LABELS "headless;nightly;ai;mcv-start" FIXTURES_REQUIRED mcv_runtime FIXTURES_SETUP mcv_scope)
            dunecity_add_test(headless research NAME quantbot_mcv_rush_screen COMMAND ${_mcv_rush_case} --mode screen)
            set_tests_properties(quantbot_mcv_rush_screen PROPERTIES TIMEOUT 3600 PROCESSORS 2
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED mcv_qualified FIXTURES_SETUP mcv_screen)
            foreach(_mcv_cell RANGE 0 11)
                dunecity_add_test(headless research NAME quantbot_mcv_start_cell_${_mcv_cell} COMMAND ${_mcv_rush_case} --mode cell-check --cell ${_mcv_cell})
                set_tests_properties(quantbot_mcv_start_cell_${_mcv_cell} PROPERTIES TIMEOUT 30
                    LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED mcv_screen)
            endforeach()
            dunecity_add_test(headless research NAME quantbot_mcv_rush_report COMMAND ${_mcv_rush_case} --mode report)
            set_tests_properties(quantbot_mcv_rush_report PROPERTIES TIMEOUT 30
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED mcv_screen)
            dunecity_add_test(headless research NAME quantbot_mcv_pressure_identity COMMAND ${_mcv_rush_case} --mode pressure-identity)
            set_tests_properties(quantbot_mcv_pressure_identity PROPERTIES TIMEOUT 600 PROCESSORS 2
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED mcv_runtime FIXTURES_SETUP mcv_pressure_identity)
            dunecity_add_test(headless research NAME quantbot_mcv_pressure_outcome COMMAND ${_mcv_rush_case} --mode pressure-outcome)
            set_tests_properties(quantbot_mcv_pressure_outcome PROPERTIES TIMEOUT 600 PROCESSORS 1
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED "mcv_runtime;mcv_pressure_identity")
            dunecity_add_test(headless research NAME quantbot_mcv_defence_screen COMMAND ${_mcv_rush_case} --mode defence-screen)
            set_tests_properties(quantbot_mcv_defence_screen PROPERTIES TIMEOUT 2400 PROCESSORS 2
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED "mcv_qualified;mcv_pressure_identity" FIXTURES_SETUP mcv_defence)
            dunecity_add_test(headless research NAME quantbot_mcv_defence_report COMMAND ${_mcv_rush_case} --mode defence-report)
            set_tests_properties(quantbot_mcv_defence_report PROPERTIES TIMEOUT 30
                LABELS "headless;research;ai;mcv-start" FIXTURES_REQUIRED mcv_defence)
        endif()
        foreach(wave_difficulty IN ITEMS medium hard brutal)
            dunecity_add_test(headless research NAME quantbot_rush_wave_baseline_${wave_difficulty} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --rush-wave-defence-probe baseline:${wave_difficulty}
                --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/rush-wave-baseline-${wave_difficulty})
            set_tests_properties(quantbot_rush_wave_baseline_${wave_difficulty} PROPERTIES TIMEOUT 300 PROCESSORS 2)
            foreach(wave_weight IN ITEMS weight2 weight4)
                dunecity_add_test(headless research NAME quantbot_rush_wave_${wave_weight}_${wave_difficulty} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --rush-wave-defence-probe ${wave_weight}:${wave_difficulty}
                    --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                    --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/rush-wave-${wave_weight}-${wave_difficulty})
                set_tests_properties(quantbot_rush_wave_${wave_weight}_${wave_difficulty} PROPERTIES TIMEOUT 300 PROCESSORS 2)
            endforeach()
        endforeach()
        foreach(wave_cases IN ITEMS assert scope)
            dunecity_add_test(headless nightly NAME quantbot_rush_wave_${wave_cases} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --rush-wave-defence-probe ${wave_cases}
                --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/rush-wave-${wave_cases})
            set_tests_properties(quantbot_rush_wave_${wave_cases} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        foreach(fog_cases IN ITEMS diagnose assert scope)
            dunecity_add_test(headless research NAME quantbot_fog_honest_${fog_cases} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --fog-honest-probe ${fog_cases}
                --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/fog-honest-${fog_cases})
            set_tests_properties(quantbot_fog_honest_${fog_cases} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME quantbot_team_knowledge_assert COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --team-knowledge-probe
            --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/team-knowledge-assert)
        set_tests_properties(quantbot_team_knowledge_assert PROPERTIES TIMEOUT 300 PROCESSORS 2)
        foreach(mission_knowledge_cases IN ITEMS assert scope starting)
            dunecity_add_test(headless nightly NAME quantbot_mission_knowledge_${mission_knowledge_cases} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --quantbot-mission-knowledge-probe=${mission_knowledge_cases}
                --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/mission-knowledge-${mission_knowledge_cases})
            set_tests_properties(quantbot_mission_knowledge_${mission_knowledge_cases} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        foreach(knowledge_root IN ITEMS harvester air palace-placement damage build city support objective)
            dunecity_add_test(headless nightly NAME quantbot_${knowledge_root}_knowledge_assert COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --${knowledge_root}-knowledge-probe
                --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/${knowledge_root}-knowledge-assert)
            set_tests_properties(quantbot_${knowledge_root}_knowledge_assert PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        foreach(fog_difficulty IN ITEMS medium hard brutal)
            foreach(fog_arm IN ITEMS baseline treated)
                dunecity_add_test(headless research NAME quantbot_fog_honest_${fog_arm}_${fog_difficulty} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --fog-honest-probe ${fog_arm}:${fog_difficulty}
                    --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
                    --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/fog-honest-${fog_arm}-${fog_difficulty})
                set_tests_properties(quantbot_fog_honest_${fog_arm}_${fog_difficulty} PROPERTIES TIMEOUT 300 PROCESSORS 2)
            endforeach()
        endforeach()
        # FogHonestSightings promotion evidence: ordinary mirrors on the four fair authored maps,
        # one test per map, mode, difficulty and candidate house (both starts, fog ON and OFF).
        # Explicit research runs, not another broad nightly/release gate.
        dunecity_add_test(headless research NAME quantbot_fog_promotion_smoke COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/fog-promotion.py --smoke
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/fog-promotion-smoke)
        set_tests_properties(quantbot_fog_promotion_smoke PROPERTIES TIMEOUT 1200 PROCESSORS 2)
        foreach(fog_map IN ITEMS bottle-neck habbanya-sanjeev ergun-sahij habbanya-penny-revised)
            string(REPLACE "-" "_" fog_map_name ${fog_map})
            foreach(fog_mode IN ITEMS vanilla dunecity)
                foreach(fog_difficulty IN ITEMS medium hard brutal)
                    foreach(fog_house IN ITEMS harkonnen atreides)
                        set(fog_case ${fog_map_name}_${fog_mode}_${fog_difficulty}_${fog_house})
                        dunecity_add_test(headless research NAME quantbot_fog_promotion_${fog_case} COMMAND ${Python3_EXECUTABLE}
                            ${CMAKE_SOURCE_DIR}/tests/ai/fog-promotion.py --map ${fog_map} --mode ${fog_mode}
                            --difficulty ${fog_difficulty} --candidate ${fog_house}
                            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/fog-promotion-${fog_case})
                        set_tests_properties(quantbot_fog_promotion_${fog_case} PROPERTIES TIMEOUT 7200 PROCESSORS 2)
                    endforeach()
                endforeach()
            endforeach()
        endforeach()
        foreach(refinery_cases IN ITEMS rescue controls)
            dunecity_add_test(headless nightly NAME quantbot_first_refinery_${refinery_cases} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/first-refinery.py --cases ${refinery_cases}
                --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/first-refinery-${refinery_cases})
            set_tests_properties(quantbot_first_refinery_${refinery_cases} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # A read-only authored-map audit, not another broad nightly/release gate.
        dunecity_add_test(headless research NAME quantbot_opening_census COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/opening-census.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/opening-census)
        set_tests_properties(quantbot_opening_census PROPERTIES TIMEOUT 900 PROCESSORS 2)
        dunecity_add_test(headless research NAME quantbot_ferryman_opening COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/opening-census.py --maps Sihaya-Ferryman --seeds 42 43
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/ferryman-opening)
        set_tests_properties(quantbot_ferryman_opening PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless research NAME quantbot_first_refinery_signatures COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/first-refinery.py --cases signatures
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/first-refinery-signatures)
        set_tests_properties(quantbot_first_refinery_signatures PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_first_mcv_site_rescue COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/first-mcv-site-recovery.py --cases rescue
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/first-mcv-site-rescue)
        set_tests_properties(quantbot_first_mcv_site_rescue PROPERTIES TIMEOUT 300 PROCESSORS 2)
        foreach(mcv_shard RANGE 0 3)
            dunecity_add_test(headless research NAME quantbot_first_mcv_site_controls_${mcv_shard} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/first-mcv-site-recovery.py --cases controls
                --shard ${mcv_shard} --shards 4 --build-dir ${CMAKE_BINARY_DIR}
                --results ${CMAKE_BINARY_DIR}/first-mcv-site-controls-${mcv_shard})
            set_tests_properties(quantbot_first_mcv_site_controls_${mcv_shard} PROPERTIES TIMEOUT 600 PROCESSORS 2)
        endforeach()
        # Explicit promotion evidence, not another broad nightly/release gate.
        foreach(replay_shard RANGE 0 3)
            dunecity_add_test(headless research NAME quantbot_first_opening_replay_${replay_shard} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/first-opening-promotion.py --cases replay
                --shard ${replay_shard} --shards 4 --build-dir ${CMAKE_BINARY_DIR}
                --results ${CMAKE_BINARY_DIR}/first-opening-replay-${replay_shard})
            set_tests_properties(quantbot_first_opening_replay_${replay_shard} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        foreach(census_shard RANGE 0 3)
            dunecity_add_test(headless research NAME quantbot_first_opening_default_census_${census_shard} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/opening-census.py --accept-defaults --shard ${census_shard} --shards 4
                --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/first-opening-default-census-${census_shard})
            set_tests_properties(quantbot_first_opening_default_census_${census_shard} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless research NAME quantbot_first_opening_default_controls COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/first-opening-promotion.py --cases default-controls
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/first-opening-default-controls)
        set_tests_properties(quantbot_first_opening_default_controls PROPERTIES TIMEOUT 300 PROCESSORS 2)
        foreach(opening_shard RANGE 0 15)
            dunecity_add_test(headless research NAME quantbot_first_opening_combined_${opening_shard} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/first-opening-promotion.py --cases combined
                --shard ${opening_shard} --shards 16 --build-dir ${CMAKE_BINARY_DIR}
                --results ${CMAKE_BINARY_DIR}/first-opening-combined-${opening_shard})
            set_tests_properties(quantbot_first_opening_combined_${opening_shard} PROPERTIES TIMEOUT 600 PROCESSORS 2)
        endforeach()
        foreach(expanded_group IN ITEMS multiplayer lower scenarios mcv-stall mcv-stall-controls)
            if(expanded_group STREQUAL "multiplayer")
                set(expanded_shards 108)
            elseif(expanded_group STREQUAL "lower")
                set(expanded_shards 16)
            elseif(expanded_group STREQUAL "mcv-stall")
                set(expanded_shards 4)
            elseif(expanded_group STREQUAL "mcv-stall-controls")
                set(expanded_shards 2)
            else()
                set(expanded_shards 128)
            endif()
            math(EXPR expanded_last_shard "${expanded_shards} - 1")
            foreach(expanded_shard RANGE 0 ${expanded_last_shard})
                dunecity_add_test(headless research NAME quantbot_first_opening_expanded_${expanded_group}_${expanded_shard} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/ai/first-opening-expanded.py --group ${expanded_group}
                    --shard ${expanded_shard} --shards ${expanded_shards} --build-dir ${CMAKE_BINARY_DIR}
                    --results ${CMAKE_BINARY_DIR}/first-opening-expanded-${expanded_group}-${expanded_shard})
                set_tests_properties(quantbot_first_opening_expanded_${expanded_group}_${expanded_shard} PROPERTIES TIMEOUT 600 PROCESSORS 2)
            endforeach()
        endforeach()
        # Headless AI probes in every skirmish engine; the stats-panel probe is GUI and stays macOS-only.
        foreach(ai_mod IN ITEMS vanilla dunecity Dune2R)
            foreach(ai_probe IN ITEMS air-defense shared-spending harvester-safety)
                dunecity_add_test(headless nightly NAME quantbot_${ai_probe}_${ai_mod} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --${ai_probe}-probe --repeatable
                    --level 9 --mod ${ai_mod} --build-dir ${CMAKE_BINARY_DIR}
                    --output-dir ${CMAKE_BINARY_DIR}/${ai_probe}-${ai_mod}-probe)
                set_tests_properties(quantbot_${ai_probe}_${ai_mod} PROPERTIES TIMEOUT 180 PROCESSORS 2)
            endforeach()
        endforeach()
        dunecity_add_test(headless nightly NAME harvester_human_stop COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --human-harvester-stop-probe
            --repeatable --headless-assets --mod vanilla --level 9 --minutes 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/human-harvester-stop)
        set_tests_properties(harvester_human_stop PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # Genuine tech-1 city/classic economies, the registered difficulty and
        # Builder variants, plus Defend and negative legality/funding controls.
        foreach(lab_mod IN ITEMS vanilla dunecity)
            foreach(lab_difficulty IN ITEMS easy medium hard brutal)
                dunecity_add_test(headless nightly NAME quantbot_research_lab_${lab_mod}_${lab_difficulty}
                    COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --research-lab-ai-probe --repeatable
                    --mod ${lab_mod} --partner-difficulty ${lab_difficulty}
                    --seed 1841712204 --no-ai-telemetry --path-workers 1
                    --wall-timeout 550 --build-dir ${CMAKE_BINARY_DIR}
                    --output-dir ${CMAKE_BINARY_DIR}/research-lab-ai-${lab_mod}-${lab_difficulty}-probe)
                set_tests_properties(quantbot_research_lab_${lab_mod}_${lab_difficulty}
                    PROPERTIES TIMEOUT 600 PROCESSORS 2)
            endforeach()
        endforeach()
        # Synthetic physical city isolates the old crime-only lab funding veto;
        # reported user saves remain private frozen queue inputs.
        dunecity_add_test(headless nightly NAME quantbot_research_lab_crime_policy COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --research-lab-ai-probe --repeatable
            --mod dunecity --partner-difficulty hard --seed 1841712204
            --no-ai-telemetry --path-workers 1 --wall-timeout 240
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/research-lab-crime-policy)
        set_tests_properties(quantbot_research_lab_crime_policy PROPERTIES TIMEOUT 600 PROCESSORS 2
            ENVIRONMENT "BALANCE_RESEARCH_LAB_CRIME_ONLY=1")
        # A deferred CityResearchOrder study must not veto the Research Lab building.
        dunecity_add_test(headless nightly NAME quantbot_research_order_lab_capital COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --research-lab-ai-probe --repeatable
            --mod dunecity --partner-difficulty hard --seed 1841712204
            --no-ai-telemetry --path-workers 1 --wall-timeout 240
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/research-order-lab-capital)
        set_tests_properties(quantbot_research_order_lab_capital PROPERTIES TIMEOUT 600 PROCESSORS 2
            ENVIRONMENT "BALANCE_RESEARCH_ORDER_LAB_ONLY=1")
        # AiSteadyResearch OFF/ON at tech 6 with Technology Installments (Stefan, 2026-11-30: "i started at
        # level 6 and no house is researching"): a tax-only city under fire, where the human also researches
        # on its own Lab, and a cash-rich start without spice or tax income (vanilla and Dune City).
        foreach(tech6_test IN ITEMS tech6:fire:dunecity tech6_no_income_vanilla:no_income:vanilla
                                    tech6_no_income_dunecity:no_income:dunecity)
            string(REPLACE ":" ";" tech6_parts ${tech6_test})
            list(GET tech6_parts 0 tech6_name)
            list(GET tech6_parts 1 tech6_case)
            list(GET tech6_parts 2 tech6_mod)
            dunecity_add_test(headless nightly NAME quantbot_research_lab_${tech6_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --research-lab-ai-probe --repeatable
                --mod ${tech6_mod} --partner-difficulty hard --seed 1841712204
                --no-ai-telemetry --path-workers 1 --wall-timeout 550
                --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/research-lab-${tech6_name})
            set_tests_properties(quantbot_research_lab_${tech6_name} PROPERTIES TIMEOUT 600 PROCESSORS 2
                ENVIRONMENT "BALANCE_RESEARCH_LAB_TECH6=${tech6_case}")
        endforeach()
        dunecity_add_test(headless integration NAME quantbot_dunecity_audit_parser COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_dunecity_audit.py)
        set_tests_properties(quantbot_dunecity_audit_parser PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_campaign_matrix_coverage COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_campaign_matrix.py)
        set_tests_properties(quantbot_campaign_matrix_coverage PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_control_maps_schedule COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_control_maps.py)
        set_tests_properties(quantbot_control_maps_schedule PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_screen_manifest_schedule COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_ai_screen_manifest.py)
        set_tests_properties(quantbot_screen_manifest_schedule PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_initial_map_features COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_ai_map_features.py)
        set_tests_properties(quantbot_initial_map_features PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_power_continuation_parser COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_power_continuation.py)
        set_tests_properties(quantbot_power_continuation_parser PROPERTIES TIMEOUT 60)
        dunecity_add_test(headless integration NAME quantbot_baseline_807_check COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_ai_baseline_gate.py)
        set_tests_properties(quantbot_baseline_807_check PROPERTIES TIMEOUT 60)
        # Exercise campaign wave readiness, first-dispatch funding, surviving attackers
        # and saved partner state through the live Harkonnen level-9 fixture.
        foreach(repair_role_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_campaign_repair_roles_${repair_role_mod}
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py
                --repair-probe --repeatable --headless-assets --house harkonnen --level 9 --mod ${repair_role_mod}
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/campaign-repair-roles-${repair_role_mod})
            set_tests_properties(quantbot_campaign_repair_roles_${repair_role_mod} PROPERTIES TIMEOUT 600 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME quantbot_campaign_pacing COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --pacing-probe --repeatable
            --house harkonnen --level 4 --mod vanilla --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/campaign-pacing-probe)
        set_tests_properties(quantbot_campaign_pacing PROPERTIES TIMEOUT 600 PROCESSORS 2)
        foreach(ai_mod IN ITEMS vanilla dunecity Dune2R)
            dunecity_add_test(headless nightly NAME quantbot_opening-economy_${ai_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --opening-economy-probe --repeatable
                --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
                --mod ${ai_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/opening-economy-${ai_mod}-probe)
            set_tests_properties(quantbot_opening-economy_${ai_mod} PROPERTIES TIMEOUT 180 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME quantbot_police_placement COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --police-placement-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/police-placement-probe)
        set_tests_properties(quantbot_police_placement PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_police_budget COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --police-budget-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/police-budget-probe)
        # The fixture states its tax and service bills in classic years (annual == per minute).
        set_tests_properties(quantbot_police_budget PROPERTIES TIMEOUT 180 PROCESSORS 2
            ENVIRONMENT "BALANCE_GAME_OPTIONS=${CMAKE_SOURCE_DIR}/tests/ai/game-options/classic-city-year.ini")
        # Police reinforcement admission: the unit limit the lobby selected is the only
        # authority for the sidebar status and for deployment, and the station's own
        # garrison restrictions stay independent of it.
        dunecity_add_test(headless nightly NAME police_reinforcement_limit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --police-reinforcement-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/police-reinforcement-probe)
        set_tests_properties(police_reinforcement_limit PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # MCVs must turn into yards on the rock the base already stands on,
        # even while the advanced core and its turret cover are unfinished.
        # The reported match ran this map and mod; the fixture asserts that
        # the colonisation gate really is shut before it measures anything.
        dunecity_add_test(headless nightly NAME quantbot_mcv_deployment COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --mcv-deployment-probe --repeatable
            --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/mcv-deployment-probe)
        set_tests_properties(quantbot_mcv_deployment PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_city_growth COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --city-growth-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/city-growth-probe)
        set_tests_properties(quantbot_city_growth PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # A city map with no usable spice must seed demanded R/C/I out of its
        # starting grant, including the storage needed to bank its tax. Optional
        # port technology and transport must leave this budget intact.
        dunecity_add_test(headless nightly NAME quantbot_no_spice_city COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --no-spice-city-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/no-spice-city-probe)
        set_tests_properties(quantbot_no_spice_city PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # A growth-cap project (demanded Stadium/Airport, planned reactor) must enter
        # production without its price banked and be charged in installments out of
        # arriving tax: the reported 1.0.817 city never ordered a 3000-credit stadium
        # in 247109 cycles. Concrete is required so the foundation budget is exercised.
        dunecity_add_test(headless nightly NAME quantbot_growth_installments COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --growth-installment-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/growth-installment-probe)
        set_tests_properties(quantbot_growth_installments PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_civic_priority COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --civic-priority-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/civic-priority-probe)
        set_tests_properties(quantbot_civic_priority PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_held_site_threat COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --held-site-threat-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/held-site-threat-probe)
        set_tests_properties(quantbot_held_site_threat PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # AiCancelStuckBuild (docs/handover/2026-11-29-ai-cancel-stuck-build.md): off holds a finished
        # building with no legal site as before; on cancels and refunds it after the timeout.
        dunecity_add_test(headless nightly NAME quantbot_cancel_stuck_build COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --stuck-build-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/stuck-build-probe)
        set_tests_properties(quantbot_cancel_stuck_build PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Stuck builds for people (docs/handover/2026-11-29-human-stuck-build-cancel.md): a human-only
        # house's finished building is cancelled and refunded after three times the AI timeout, never
        # sooner, and never once placed in time; AI yards are left to their AI. Enemy attacks are off so
        # the fixture yard sees out its waits.
        dunecity_add_test(headless nightly NAME human_cancel_stuck_build COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --human-stuck-build-probe
            --repeatable --mod dunecity --attack-percent 0
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/human-stuck-build-probe)
        set_tests_properties(human_cancel_stuck_build PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # AiParallelYards and AiRockExpansion (docs/handover/2026-11-29-ai-city-expansion.md): yards follow
        # income and build backlog and stay home; a city with nowhere left to zone settles free rock and zones it.
        dunecity_add_test(headless nightly NAME quantbot_parallel_yards COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --parallel-yards-probe --repeatable
            --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/parallel-yards-probe)
        set_tests_properties(quantbot_parallel_yards PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_rock_expansion COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --rock-expansion-probe --repeatable
            --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/rock-expansion-probe)
        set_tests_properties(quantbot_rock_expansion PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # AiPlanBuilding (Stefan, 2026-11-29: "the AI should use planning mode for constructing buildings"):
        # off, an ordinary order placed by the AI; on, the same building planned on the same site, zones and
        # roads kept off the plot, the plan adopted after a disk load and built there by the yard.
        dunecity_add_test(headless nightly NAME quantbot_plan_building COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --plan-building-probe
            --repeatable --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/plan-building-probe)
        set_tests_properties(quantbot_plan_building PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # AiPlanBuilding plans count as standing services (Stefan, 2026-11-29: "it seems to plan but not think
        # about what is already being planned to be built so it builds 5 police in same spot"): one planned
        # station per district across three yards, and a plan gives the same coverage answers as an order.
        dunecity_add_test(headless nightly NAME quantbot_plan_services COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --plan-services-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/plan-services-probe)
        set_tests_properties(quantbot_plan_services PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_enemy_border_site COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --enemy-border-site-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/enemy-border-site-probe)
        set_tests_properties(quantbot_enemy_border_site PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Stefan, 2026-11-29: "penalise a little like pollution for building near enemy buildings. but you can
        # build next to enemy buildings" (EnemyProximitySoftPenalty, default off).
        dunecity_add_test(headless nightly NAME quantbot_enemy_proximity COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --enemy-proximity-probe
            --repeatable --level 9 --mod dunecity --concrete-required
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/4P - 192x192 - DuneCity.ini"
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/enemy-proximity-probe)
        set_tests_properties(quantbot_enemy_proximity PROPERTIES TIMEOUT 300 PROCESSORS 2)
        foreach(no_spice_map IN ITEMS dunecity low-cash)
            dunecity_add_test(headless nightly NAME quantbot_no_spice_income_${no_spice_map} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-no-spice-city-progress.py
                --map ${no_spice_map} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/no-spice-income-probe)
            set_tests_properties(quantbot_no_spice_income_${no_spice_map}
                PROPERTIES TIMEOUT 400 PROCESSORS 2)
        endforeach()
        # Stefan: "place BY THE FUCKING SAND". Preserve the paid four-lot tax
        # opening and all real-blueprint/physical/safety gates under that rule.
        dunecity_add_test(headless nightly NAME quantbot_city_bootstrap_placement COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/city-bootstrap-placement.py
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/city-bootstrap-placement)
        set_tests_properties(quantbot_city_bootstrap_placement PROPERTIES TIMEOUT 600 PROCESSORS 3)
        dunecity_add_test(headless nightly NAME quantbot_mcv_opening_shore COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/mcv-opening-shore.py
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/mcv-opening-shore)
        set_tests_properties(quantbot_mcv_opening_shore PROPERTIES TIMEOUT 600 PROCESSORS 2)
        foreach(starport_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_starport_${starport_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --starport-probe --level 9 --repeatable
                --mod ${starport_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/starport-${starport_mod}-probe)
            set_tests_properties(quantbot_starport_${starport_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Dynasty-aligned degradation: power damage on the raw produced/required
        # figures, foundation decay from real placement, walls excluded, the
        # campaign exemption and the 9847 save state. Every mod is measured,
        # including Tornie, which needs no concrete but still loses power damage.
        foreach(degradation_mod IN ITEMS vanilla dunecity Dune2R Tornie)
            dunecity_add_test(headless nightly NAME structure_degradation_${degradation_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --degradation-probe --repeatable
                --level 9 --mod ${degradation_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/degradation-${degradation_mod}-probe)
            set_tests_properties(structure_degradation_${degradation_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME quantbot_custom_attack COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --custom-attack-probe --repeatable
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/custom-attack-probe)
        set_tests_properties(quantbot_custom_attack PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # One default-OFF experiment, actual hidden-force boundaries and paid repair
        # in both supported skirmish modes. The ordinary recovery fixture is unchanged.
        foreach(preserve_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_retreat_preserve_${preserve_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --recovery-probe --repeatable
                --level 9 --mod ${preserve_mod} --local-spectator --partner-difficulty brutal
                --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/retreat-preserve-${preserve_mod}-probe)
            set_tests_properties(quantbot_retreat_preserve_${preserve_mod} PROPERTIES
                TIMEOUT 300 PROCESSORS 2 ENVIRONMENT "BALANCE_RETREAT_PRESERVE_ONLY=1")
        endforeach()
        # Custom Hard/Brutal whole-army dispatch: one attack sends every
        # available combat troop to engine Hunt - idle, targeting, moving,
        # tracked from an older wave, posted as a colony guard or produced at a
        # remote colony - while human orders, repair runs, transports, workers,
        # MCVs and the air planner's aircraft keep theirs. An attack on a
        # building we own then pulls an adequate local response in one event,
        # including hunting troops, and Easy/Medium keep their shared waves.
        dunecity_add_test(headless nightly NAME quantbot_whole_army_dispatch COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --whole-army-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/whole-army-dispatch-probe)
        set_tests_properties(quantbot_whole_army_dispatch PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # QuantBot attack waves in formation (docs/formations.md, QuantBot waves): a mixed
        # Hard wave launches as one hunting formation in the configured shape (Combined arms,
        # Box, Line) towards its own objective, harvester and MCV left out, no slot in a sonic
        # lane; it marches in Hunt and every member breaks into the fight on contact and stays
        # in Hunt. WaveFormation None and a wave below three units keep today's orders.
        dunecity_add_test(headless nightly NAME quantbot_wave_formation COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --wave-formation-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/wave-formation-probe)
        set_tests_properties(quantbot_wave_formation PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # QuantBot hunt parties (docs/formations.md, Blob waves): a mixed Hard wave with
        # WaveFormation Blob gathers every available fighter at a rally point, marches leg by
        # leg with its fast members kept near the slow ones, releases into engine Hunt on
        # contact, reforms when quiet, falls back a short way when overwhelmed and returns; the
        # gather times out on stragglers; party orders do not depend on unit order; the party
        # survives a save and load mid-gather, mid-march and mid-reform; None keeps today's orders.
        dunecity_add_test(headless nightly NAME quantbot_blob_waves COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --blob-wave-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/blob-wave-probe)
        set_tests_properties(quantbot_blob_waves PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # QuantBot force concentration defaults (docs/formations.md, "Concentrating force"):
        # Custom Hard/Brutal hunters focus the damaged enemy fighter in reach, a wave member not
        # fighting walks to its army's fight nearby, and a wave launches at 60% readiness; the
        # idle reserve gathers at the bundle (capped orders, farthest first), a ready wave waits
        # for it (at most 60 s) and launches from it, an attacked building pulls defenders out
        # of it, and save/load mid-gather restores the bundle; the orders do not depend on unit
        # order, Medium is untouched, and the duel override 0 is the previous behaviour.
        dunecity_add_test(headless nightly NAME quantbot_force_concentration COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --force-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/force-concentration-probe)
        set_tests_properties(quantbot_force_concentration PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # StrikeStaging is never on in a campaign game (Stefan, 2026-11-29: "the larger and larger attack
        # waves should not be turned on in campaign games"; docs/formations.md, "Strike staging"): forced on
        # for every QuantBot, vanilla Atreides mission 5 and Dune City campaign mission 5 play the same
        # simulation and ground waves as with it off, and no strike is staged.
        dunecity_add_test(headless nightly NAME quantbot_strike_staging_campaign COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/strike-staging-campaign.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/strike-staging-campaign)
        set_tests_properties(quantbot_strike_staging_campaign PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # SpiceBloomHarvest (docs/ai-scenario-matrix.md, "Spice bloom harvest"; default OFF), in both
        # skirmish mods: the Atreides QuantBot's cheapest idle ranged unit bursts an open-sand bloom
        # into 81 spice tiles without standing on it, at levels 1 and 2; a bloom inside a field is
        # skipped as wasteful; 500 credits of nearby spice stop level 1 but not level 2; OFF,
        # campaign and Easy are inert, the hook keeps its cadence, and only an explored nearer
        # enemy building puts a bloom on the enemy side.
        foreach(bloom_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_spice_bloom_${bloom_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --spice-bloom-probe --repeatable
                --level 9 --mod ${bloom_mod}
                --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/spice-bloom-${bloom_mod}-probe)
            set_tests_properties(quantbot_spice_bloom_${bloom_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Custom Hard/Brutal launcher spacing while hunting, with the production force rules
        # on: an enemy that is already too close makes a hunting launcher move away over real
        # game cycles, keeping engine Hunt, its tracked army membership and its firing range,
        # and focus fire gives it no order meanwhile; standing off, it takes and hits the focus
        # target. A distant enemy - even one that just hit it - produces no escape, and
        # human/repair/transit/defence authority, other hunters, Deviators, Easy/Medium and
        # campaign games keep theirs.
        dunecity_add_test(headless nightly NAME quantbot_launcher_kiting COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --launcher-kiting-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/launcher-kiting-probe)
        set_tests_properties(quantbot_launcher_kiting PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # EliteLauncher is Tornie-only: exercise its real stats and projectile there.
        dunecity_add_test(headless nightly NAME quantbot_launcher_kiting_tornie COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --launcher-kiting-probe --repeatable
            --level 9 --mod Tornie
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/launcher-kiting-tornie-probe)
        set_tests_properties(quantbot_launcher_kiting_tornie PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_battery_clearance COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --battery-clearance-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/battery-clearance-probe)
        set_tests_properties(quantbot_battery_clearance PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # NuclearConsolidation keeps its Wind Traps while the base has room to build (Stefan,
        # 2026-11-27): the production planCityEconomyProjects() retires one per pass only when
        # the rock survey says the base is low on building room, the one with most lots first.
        dunecity_add_test(headless nightly NAME quantbot_wind_trap_retirement COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --wind-trap-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/wind-trap-retirement-probe)
        set_tests_properties(quantbot_wind_trap_retirement PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # Lessons from Stefan's Metropolis save seewhatidid (include/players/CityLessonsPolicy.h):
        # CityLauncherArmy and LowValuePalaces act when on, never when off, and reach their effect
        # (Launchers half the vehicle value built, no Ornithopter; the Palace on its planned site and
        # its low lots' land value up 10 or more). tests/ai/city-lessons-probe.inc.
        dunecity_add_test(headless nightly NAME quantbot_city_lessons COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --city-lessons-probe --repeatable --headless-assets
            --level 9 --mod dunecity --local-spectator --partner-difficulty brutal --enemy-difficulty brutal --path-workers 4
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 192x192 - Metropolis.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-lessons-probe)
        set_tests_properties(quantbot_city_lessons PROPERTIES TIMEOUT 1500 PROCESSORS 5)
        # Stefan's redevelopment request on his own save (tests/saves/data/low-dunecity.dls.gz, "see mba
        # save low"): five arms continue it 20 minutes and one assert per line of the request is checked
        # (Industrial zones moved and demolished, Parks built and lifting land value, Parks as roads with
        # no unit speed, fewer second-lane roads, paths out of the base kept, search cost). Prints the
        # acceptance table; docs/formations.md "Redevelopment for land value".
        dunecity_add_test(headless nightly NAME quantbot_redevelop_low_save COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/land-value-continuation.py --ctest
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/redevelop-low-save)
        set_tests_properties(quantbot_redevelop_low_save PROPERTIES TIMEOUT 2400 PROCESSORS 5)
        # MANDATORY for every AI/unit-behaviour change (AGENTS.md, CLAUDE.md): Stefan's
        # "All against Atreides" setup played to the end - vanilla, Atreides QuantBot Brutal
        # (local spectator) against four AI Player (hard) houses, his Game Options (unit and
        # harvester overrides 0). Atreides must eliminate every house within 50 game minutes
        # (Stefan, 2026-11-07; it was 40) on all six seeds; 1.0.796 does so (32-37 min),
        # 1.0.812-1.0.842 lose or take 42-71.
        # docs/quantbot-all-against-atreides.md.
        dunecity_add_test(headless nightly NAME quantbot_all_against_atreides COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-all-against-atreides.py --jobs 3 --win-minutes 50
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/all-against-atreides)
        set_tests_properties(quantbot_all_against_atreides PROPERTIES TIMEOUT 1500 RUN_SERIAL TRUE)
        # Saved Dune2R rules are a separate mandatory gate: powered, non-city, no human.
        # The funded policy wins all seven in 29.79-35.29 min; 40 keeps a 4.71-min margin.
        # Test defaults, not a forced ON style. Keep this addition below ten real minutes.
        dunecity_add_test(headless nightly NAME quantbot_all_against_atreides_dune2r COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/scenario-matrix.py --tier full
            --cells "^aaa/qb-v-4ah-saved/Dune2R$" --check --fresh --jobs 3
            --economy-samples --attack-events --build-dir ${CMAKE_BINARY_DIR}
            --results ${CMAKE_BINARY_DIR}/all-against-atreides-dune2r)
        set_tests_properties(quantbot_all_against_atreides_dune2r PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
        # MANDATORY for every AI/unit-behaviour change (AGENTS.md, CLAUDE.md): four QuantBot Brutal
        # houses in generated 4P 160x160 DuneCity free-for-alls (Fortress starts, 20,000-credit
        # armies, 40,000 cities, Stefan's game options), seeds 9101, 9103, 9105 three at a time.
        # Fails when, on 9101, no wave of 30+ units has left by minute 8 or a house keeps its idle
        # reserve 80%+ inside its own base for more than 6 minutes in a row, or when no seed has a
        # house eliminated by minute 35 (30 until the 2026-11-05 trooper defence change) - 1.0.847
        # summed every enemy into "outnumbered" and never attacked. One seed's elimination time is
        # chance (12-seed sweep, run-ffa-army-deploys.py).
        # docs/formations.md, "Free-for-all: the army deploys". A batch harness: --fresh replays all
        # three seeds here; dunecity-queue submit can also play them as cluster units.
        dunecity_add_test(headless nightly NAME quantbot_ffa_army_deploys COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-ffa-army-deploys.py --fresh
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/ffa-army-deploys)
        set_tests_properties(quantbot_ffa_army_deploys PROPERTIES TIMEOUT 1500 RUN_SERIAL TRUE)
        # MANDATORY with quantbot_all_against_atreides (AGENTS.md, CLAUDE.md): the smoke tier of
        # the AI scenario matrix (docs/ai-scenario-matrix.md) - one fast game per category: a
        # 4-house Random Skirmish free-for-all, a Construction Yard only duel (replayed: its final
        # state digest must reproduce), the reverse All against Atreides (Medium against four
        # Hard must lose), Hard v Easy on both sides, a 2v2 on Sihaya-Toto and three campaign
        # missions (levels 1, 4, 9; vanilla and DuneCity) the Hard partner must win. Fails on a
        # crash, a missed expected winner, a time-out, nobody eliminated or idle armies.
        dunecity_add_test(headless nightly NAME quantbot_scenario_matrix COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/scenario-matrix.py --tier smoke --fresh --jobs 3
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/scenario-matrix-smoke)
        set_tests_properties(quantbot_scenario_matrix PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE)
        # No population victory: Atreides level 4 (SCENA008-010, WinFlags=19) must not
        # end when the city passes 500 population; vanilla must behave the same.
        foreach(popwin_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME campaign_no_population_victory_${popwin_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --no-population-victory-probe --repeatable
                --level 4 --house atreides
                --mod ${popwin_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/no-population-victory-${popwin_mod}-probe)
            set_tests_properties(campaign_no_population_victory_${popwin_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Credit storage: refined spice and city taxes share the refinery/silo
        # capacity, starting cash is exempt, and the overflow is destroyed at once.
        # City tax only exists with the dunecity mod, so both mods are measured.
        foreach(credit_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME house_credit_storage_${credit_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --credit-storage-probe --repeatable
                --mod ${credit_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/credit-storage-${credit_mod}-probe)
            set_tests_properties(house_credit_storage_${credit_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # The same probe in a custom game (a bundled multiplayer map), so the spice quota met by
        # refined spice and city tax credits alike is checked outside campaigns too, for every house.
        foreach(credit_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME house_credit_storage_custom_${credit_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --credit-storage-probe --repeatable
                --mod ${credit_mod}
                --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/2P - 128x128 - 1v1 - Habbanya-Penny.ini"
                --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/credit-storage-custom-${credit_mod}-probe)
            set_tests_properties(house_credit_storage_custom_${credit_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Required AI Silo recovery (protocol 212): a QuantBot sharing the human's house, as in
        # Stefan's game, orders a Silo at 80% earned storage ahead of optional holds until the
        # store is below 60%, places it within four game minutes and banks a full harvester load;
        # the latch survives saves. A campaign partner and a Brutal custom-game partner.
        foreach(silo_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_silo_recovery_${silo_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --silo-recovery-probe --repeatable
                --mod ${silo_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/silo-recovery-${silo_mod}-probe)
            set_tests_properties(quantbot_silo_recovery_${silo_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
            dunecity_add_test(headless nightly NAME quantbot_silo_recovery_custom_${silo_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --silo-recovery-probe --repeatable
                --mod ${silo_mod} --partner-difficulty brutal
                --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/2P - 128x128 - 1v1 - Habbanya-Penny.ini"
                --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/silo-recovery-custom-${silo_mod}-probe)
            set_tests_properties(quantbot_silo_recovery_custom_${silo_mod} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # One sealed native main, all runtime arms. Each seed retains both starting sides.
        # Singles use the exact common 1800-credit budget; squads buy real three-man orders.
        set(INFANTRY_BALANCE_RUNNER ${CMAKE_SOURCE_DIR}/tests/units/run-infantry-balance-probe.py)
        set(INFANTRY_BALANCE_FIXTURE ${CMAKE_BINARY_DIR}/infantry-balance-fixture)
        dunecity_add_test(headless nightly NAME infantry_balance_fixture COMMAND ${Python3_EXECUTABLE}
            ${INFANTRY_BALANCE_RUNNER} --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/infantry-balance-prepare
            --fixture-dir ${INFANTRY_BALANCE_FIXTURE} --prepare-only)
        set_tests_properties(infantry_balance_fixture PROPERTIES TIMEOUT 600 PROCESSORS 2
            FIXTURES_SETUP infantry_balance_binary)
        dunecity_add_test(headless nightly NAME infantry_balance_activation COMMAND ${Python3_EXECUTABLE}
            ${INFANTRY_BALANCE_RUNNER} --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/infantry-balance-activation
            --fixture-dir ${INFANTRY_BALANCE_FIXTURE} --assertions-only)
        set_tests_properties(infantry_balance_activation PROPERTIES TIMEOUT 240 PROCESSORS 2
            FIXTURES_REQUIRED infantry_balance_binary FIXTURES_SETUP infantry_balance_effects)
        # Balance research, not release qualification. Keep every arm/seed/budget available
        # with -L research at queue priority 10; the compact activation/save contract stays above.
        set(INFANTRY_BALANCE_PAIRS soldier-trike soldier-quad soldier-tank soldier-launcher
            soldier-soldier soldier-trooper trooper-trike trooper-quad trooper-tank
            trooper-launcher trooper-trooper)
        foreach(infantry_arm IN ITEMS 0 7 1 2 3 6)
            foreach(infantry_terrain IN ITEMS open city)
                foreach(infantry_pair IN LISTS INFANTRY_BALANCE_PAIRS)
                    foreach(infantry_shard RANGE 0 3)
                        math(EXPR infantry_seed_offset "${infantry_shard} * 2")
                        set(infantry_test infantry_balance_matrix_single_${infantry_arm}_${infantry_terrain}_${infantry_pair}_${infantry_shard})
                        dunecity_add_test(headless research NAME ${infantry_test} COMMAND ${Python3_EXECUTABLE}
                            ${INFANTRY_BALANCE_RUNNER} --build-dir ${CMAKE_BINARY_DIR}
                            --output-dir ${CMAKE_BINARY_DIR}/infantry-balance-matrix/${infantry_test}
                            --fixture-dir ${INFANTRY_BALANCE_FIXTURE} --variant ${infantry_arm}
                            --terrain ${infantry_terrain} --pair ${infantry_pair}
                            --seed-offset ${infantry_seed_offset} --seed-count 2)
                        set_tests_properties(${infantry_test} PROPERTIES TIMEOUT 240 PROCESSORS 2
                            FIXTURES_REQUIRED infantry_balance_binary)
                        if(infantry_pair MATCHES "^(soldier|trooper)-(trike|tank)$")
                            set(infantry_test infantry_balance_matrix_squad_${infantry_arm}_${infantry_terrain}_${infantry_pair}_${infantry_shard})
                            dunecity_add_test(headless research NAME ${infantry_test} COMMAND ${Python3_EXECUTABLE}
                                ${INFANTRY_BALANCE_RUNNER} --build-dir ${CMAKE_BINARY_DIR}
                                --output-dir ${CMAKE_BINARY_DIR}/infantry-balance-matrix/${infantry_test}
                                --fixture-dir ${INFANTRY_BALANCE_FIXTURE} --variant ${infantry_arm}
                                --terrain ${infantry_terrain} --pair ${infantry_pair}
                                --seed-offset ${infantry_seed_offset} --seed-count 2 --purchase-mode squad --budgets 1800)
                            set_tests_properties(${infantry_test} PROPERTIES TIMEOUT 240 PROCESSORS 2
                                FIXTURES_REQUIRED infantry_balance_binary)
                        endif()
                    endforeach()
                endforeach()
            endforeach()
        endforeach()
        # Two paid-squad compatibility sentinels retain the small 14-case contract,
        # not the full study. Separate output paths keep research and qualification isolated.
        foreach(infantry_compat IN ITEMS open_soldier-trike city_trooper-tank)
            string(REPLACE "_" ";" infantry_compat_parts "${infantry_compat}")
            list(GET infantry_compat_parts 0 infantry_compat_terrain)
            list(GET infantry_compat_parts 1 infantry_compat_pair)
            set(infantry_compat_test infantry_balance_compat_squad_7_${infantry_compat}_0)
            dunecity_add_test(headless nightly NAME ${infantry_compat_test} COMMAND ${Python3_EXECUTABLE}
                ${INFANTRY_BALANCE_RUNNER} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/infantry-balance-compat/${infantry_compat_test}
                --fixture-dir ${INFANTRY_BALANCE_FIXTURE} --variant 7
                --terrain ${infantry_compat_terrain} --pair ${infantry_compat_pair}
                --seed-offset 0 --seed-count 2 --purchase-mode squad --budgets 1800)
            set_tests_properties(${infantry_compat_test} PROPERTIES TIMEOUT 240 PROCESSORS 2
                FIXTURES_REQUIRED infantry_balance_binary)
        endforeach()
        dunecity_add_test(headless nightly NAME trooper_anti_air_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-trooper-aa-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/trooper-aa-probe)
        set_tests_properties(trooper_anti_air_probe PROPERTIES TIMEOUT 1800 PROCESSORS 2)
        # Troopers on unexplored ground must answer an Ornithopter with the rocket anywhere in
        # weapon range (Trooper Anti-Air rule off and on), not only when it is overhead or adjacent.
        dunecity_add_test(headless nightly NAME trooper_air_weapon_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-trooper-air-weapon-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/trooper-air-weapon-probe)
        set_tests_properties(trooper_air_weapon_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Off/on comparison of the Trooper Ornithopter reach in one build: raided Trooper groups must
        # shoot down more Ornithopters with it (95% interval above 0) and lose no more Troopers.
        dunecity_add_test(headless nightly NAME trooper_ornithopter_effect COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-trooper-ornithopter-effect.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/trooper-ornithopter-effect --jobs 4)
        set_tests_properties(trooper_ornithopter_effect PROPERTIES TIMEOUT 1800 PROCESSORS 8)
        dunecity_add_test(headless nightly NAME trooper_ornithopter_parallel_equivalence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-trooper-ornithopter-effect.py
            --seeds 1 --fog-seeds 1 --explored-seeds 1 --jobs 4 --verify-parallel --wall-timeout 240
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/trooper-ornithopter-equivalence)
        set_tests_properties(trooper_ornithopter_parallel_equivalence PROPERTIES TIMEOUT 600 PROCESSORS 8)
        # The Dune City mod's own options (explored map, no fog): Troopers in every stance against an
        # Ornithopter that attacks them, attacks nearby or flies past, reach off and on, with a
        # Launcher and a Rocket Turret as yardsticks. No gun shots at aircraft; Guard must gain.
        dunecity_add_test(headless nightly NAME trooper_stance_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-trooper-stance-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/trooper-stance-probe)
        set_tests_properties(trooper_stance_probe PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # The three city plane rules off against on in one build, in the Dune City mod's options:
        # Rocket Turrets must engage and shoot down more crossing city airplanes without losing
        # more to their crash, a bombing run destroys some buildings but never a Construction
        # Yard or Palace, and an Airport launches no Ornithopter.
        dunecity_add_test(headless nightly NAME city_plane_effect COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-city-plane-effect.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-plane-effect --jobs 4)
        set_tests_properties(city_plane_effect PROPERTIES TIMEOUT 3000 PROCESSORS 8)
        dunecity_add_test(headless nightly NAME city_plane_effect_parallel_equivalence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-city-plane-effect.py --seeds 1 --run-seeds 1
            --jobs 4 --verify-parallel --wall-timeout 240
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-plane-effect-equivalence)
        set_tests_properties(city_plane_effect_parallel_equivalence PROPERTIES TIMEOUT 600 PROCESSORS 8)
        # Whole games on Stefan's two city maps (4P Metropolis, 2P City), QuantBot Brutal on every
        # house, in four states of the bomb stick, bombing run and plane purchase rules: the
        # stick must destroy more buildings per flight than the aimed bombs in every game, runs
        # must not lower the share of flights that bomb, and planes are only bought with the
        # purchase rule on, never leaving a house under 3000 credits or with four in the air.
        dunecity_add_test(headless nightly NAME city_plane_flights COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-city-plane-flights.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-plane-flights --jobs 4)
        # Four native games; retain conservative two-slot admission per process (path workers=1 is inline).
        set_tests_properties(city_plane_flights PROPERTIES TIMEOUT 3000 PROCESSORS 8)
        dunecity_add_test(headless nightly NAME city_plane_flights_parallel_equivalence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-city-plane-flights.py
            --maps city --seeds 4711 --minutes 1 --jobs 4 --verify-parallel --wall-timeout 120
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-plane-flights-equivalence)
        set_tests_properties(city_plane_flights_parallel_equivalence PROPERTIES TIMEOUT 600 PROCESSORS 8)
        dunecity_add_test(headless nightly NAME carryall_flight_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-carryall-flight-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/carryall-flight-probe)
        set_tests_properties(carryall_flight_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Real human/QuantBot repair decisions must book a free carryall, pick up, deliver to the
        # bay and release fully repaired. No carryall (or a busy one) keeps the driving fallback.
        # The QuantBot prefix deliberately includes this test in the AI/unit round gates.
        dunecity_add_test(headless nightly NAME quantbot_carryall_repair COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-carryall-repair-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/carryall-repair-probe)
        set_tests_properties(quantbot_carryall_repair PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # The Repair Yard "Return units" switch (CMD_HOUSE_REPAIR_RETURN), in a Custom Game started
        # from Stefan's saved options: on, a repaired unit is flown back to where it was picked up;
        # off (clicked in the yard's side panel), it stays beside the yard; a unit that drove in;
        # save and load, an older save; a QuantBot house; and the Dune City default for Manual
        # Carryall Drops, including a profile that stored "off" before the default was adopted.
        dunecity_add_test(headless nightly NAME repair_return_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-repair-return-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/repair-return-probe)
        set_tests_properties(repair_return_probe PROPERTIES TIMEOUT 1800 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME quantbot_repair_return_check COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-repair-return-probe.py
            --cases ai_unsafe_on ai_unsafe_off ai_safe_on ai_drove_unsafe ai_walk_unsafe human_unsafe
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/quantbot-repair-return-check)
        set_tests_properties(quantbot_repair_return_check PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Hospitals heal infantry: five beds, the type lock and its release, Carryall delivery,
        # the automatic rule and the match rule off, save/load (dunecity/HospitalCare.h).
        dunecity_add_test(headless nightly NAME hospital_care_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-hospital-care-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/hospital-care-probe)
        set_tests_properties(hospital_care_probe PROPERTIES TIMEOUT 5400 PROCESSORS 2)
        # Turrets Can Fire On Buildings (protocol 147, default off): turrets fire on units only.
        dunecity_add_test(headless nightly NAME turret_target_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-turret-target-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/turret-target-probe)
        set_tests_properties(turret_target_probe PROPERTIES TIMEOUT 1800 PROCESSORS 2)
        # Rocket Turrets at the front (QuantBotTurretFront.cpp): each switch, including the turret
        # drill, acts in its situation with its effect (turrets stand and fire, the belt moves forward,
        # the mass reaches the enemy base, only rear turrets retire), and does not act when off or out
        # of its situation.
        dunecity_add_test(headless nightly NAME turret_front_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-turret-front-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/turret-front-probe)
        set_tests_properties(turret_front_probe PROPERTIES TIMEOUT 2400 PROCESSORS 2)
        # Stefan's turret drill demonstration as the acceptance test (CLAUDE.md "Asked-for behaviour",
        # rule 3): his save tests/saves/data/seewhatidid-dunecity.dls.gz played on 23 minutes with
        # TurretDrill on and off, four RNG replicates each (eight games at once), pooled; the drill must reach
        # half his footprint by minute 95 (new turrets, mass, stand-off, damage, Ordos structures lost) and
        # beat the control. tests/ai/turret-drill-save.py.
        dunecity_add_test(headless nightly NAME turret_drill_save COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/turret-drill-save.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/turret-drill-save)
        set_tests_properties(turret_drill_save PROPERTIES TIMEOUT 2700 PROCESSORS 8)
        # EconomyFirst (Stefan's last Air game, 2026-11-28: "the ai needs to escape the poverty trap on low / no
        # spice maps"): on his map with the switch on, house Neutral orders MCVs, holds unit cash, zones and adds
        # zones ahead of the same game with it off; off it never acts; on a spice-rich map it does not act.
        # tests/ai/economy-first-test.py.
        dunecity_add_test(headless nightly NAME economy_first COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/economy-first-test.py
            --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/economy-first)
        set_tests_properties(economy_first PROPERTIES TIMEOUT 2400 PROCESSORS 2)
        foreach(variant A B C D E)
            dunecity_add_test(headless nightly NAME economy_first_variant_${variant} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/economy-first-variants.py
                --build-dir ${CMAKE_BINARY_DIR} --results ${CMAKE_BINARY_DIR}/economy-first-variant-${variant}
                --variant ${variant})
            set_tests_properties(economy_first_variant_${variant} PROPERTIES TIMEOUT 4800 PROCESSORS 6)
        endforeach()
        dunecity_add_test(headless nightly NAME stalled_carryall_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-stalled-carryall-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/stalled-carryall-probe)
        set_tests_properties(stalled_carryall_probe PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # A harvester carrying spice returns and unloads within a bounded time: a route not yet
        # requested, searched or stepped is not a blocked one (Stefan's 3v3 Civ Wars seed, where a
        # 584-spice harvester shuttled between spice tiles and never delivered).
        dunecity_add_test(headless nightly NAME harvester_delivery_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-harvester-delivery-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/harvester-delivery-probe)
        set_tests_properties(harvester_delivery_probe PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # Brutal only plans past its configured military value cap when the lobby
        # selected an explicit unit-count override; the engine count limit stays
        # the authority, and other difficulties keep the configured cap.
        dunecity_add_test(headless nightly NAME brutal_unit_override_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-brutal-unit-override-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/brutal-unit-override-probe)
        set_tests_properties(brutal_unit_override_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME active_tile_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/performance/run-active-tile-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/active-tile-probe)
        set_tests_properties(active_tile_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Exact stepped eight-house workload for cross-platform relative profiling.
        # The Mac perf_regression registration remains the authoritative budget gate.
        dunecity_add_test(headless nightly NAME eight_house_perf COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/performance/game-perf.py --scenario eight-house --minutes 2
            --path-workers 1 --repeat 3 --print-results --label eight_house_perf
            --build-dir ${CMAKE_BINARY_DIR})
        set_tests_properties(eight_house_perf PROPERTIES TIMEOUT 600 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME tile_track_bounds_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-tile-track-bounds-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --phases current
            --output-dir ${CMAKE_BINARY_DIR}/tile-track-bounds-probe)
        set_tests_properties(tile_track_bounds_probe PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME body_angle_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-body-angle-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/body-angle-probe)
        set_tests_properties(body_angle_probe PROPERTIES TIMEOUT 120 PROCESSORS 2)
        # A Palace-released Saboteur, human or QuantBot owned, destroys the nearest enemy building or
        # vehicle, takes a vehicle that turns up beside it on the way, and keeps an explicit order.
        dunecity_add_test(headless nightly NAME saboteur_target_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-saboteur-target-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/saboteur-target-probe)
        set_tests_properties(saboteur_target_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Saboteurs Skip City Zones: in a city game a released Saboteur passes over zones nobody
        # garrisons, blows up a garrisoned one, gives up one whose garrison leaves; an order is kept.
        dunecity_add_test(headless nightly NAME saboteur_zone_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-saboteur-zone-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/saboteur-zone-probe)
        set_tests_properties(saboteur_zone_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # Zone Garrisons: Soldiers and Troopers occupy own zones and take enemy ones with the capture
        # order, fire out, are shot out or evacuate, come out of a destroyed zone, and survive a save.
        dunecity_add_test(headless nightly NAME zone_garrison_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/zone-garrison-probe)
        set_tests_properties(zone_garrison_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # Sidebar Bulldoze tool: the real icon and SDL drags at 640x480, 854x480 and 1280x720 remove
        # only own buildings, zones and roads; a garrison walks out unharmed; cancel and road authority.
        dunecity_add_test(headless nightly NAME bulldoze_tool_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-bulldoze-tool-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/bulldoze-tool-probe)
        set_tests_properties(bulldoze_tool_probe PROPERTIES TIMEOUT 780 PROCESSORS 2)
        # Sidebar repair row: the real buttons through Game::doInput at 640x480, 854x480 and 1280x720.
        # Repair all repairs only; Repair & upgrade all also starts the cheapest upgrades the credits cover.
        dunecity_add_test(headless nightly NAME repair_upgrade_all_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-repair-upgrade-all-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/repair-upgrade-all-probe)
        set_tests_properties(repair_upgrade_all_probe PROPERTIES TIMEOUT 780 PROCESSORS 2)
        # Capture/release/retake R/C/I through real human/AI paths: the live holder receives
        # exactly one full tax payout and no former-owner or duplicate credit.
        dunecity_add_test(headless nightly NAME captured_zone_tax_probe COMMAND ${CMAKE_COMMAND} -E env
            ZONE_GARRISON_TAX_ONLY=1 ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/captured-zone-tax-probe)
        set_tests_properties(captured_zone_tax_probe PROPERTIES TIMEOUT 240 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME occupied_zone_capture_probe COMMAND ${CMAKE_COMMAND} -E env
            ZONE_GARRISON_CAPTURE_LOCK_ONLY=1 ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/occupied-zone-capture-probe)
        set_tests_properties(occupied_zone_capture_probe PROPERTIES TIMEOUT 240 PROCESSORS 2)
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME zone_trooper_rush_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-infantry-zone-capture-probe.py
            --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/zone_trooper_rush_probe
            --case-group rush)
        set_tests_properties(zone_trooper_rush_probe PROPERTIES TIMEOUT 360 PROCESSORS 2)
        # Troopers remain the original units through every garrison exit, not generic Soldiers.
        dunecity_add_test(headless nightly NAME zone_garrison_identity_probe COMMAND ${CMAKE_COMMAND} -E env
            ZONE_GARRISON_IDENTITY_ONLY=1 ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/zone-garrison-identity-probe)
        set_tests_properties(zone_garrison_identity_probe PROPERTIES TIMEOUT 240 PROCESSORS 2)
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME garrison_hold_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-garrison-hold-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/garrison-hold-probe)
        set_tests_properties(garrison_hold_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME front_line_garrison_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-front-line-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/front-line-garrison-probe)
        set_tests_properties(front_line_garrison_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # Real occupant projectiles and deaths, read back through the sidebar Stats window.
        dunecity_add_test(headless nightly NAME zone_garrison_stats_probe COMMAND ${CMAKE_COMMAND} -E env
            ZONE_GARRISON_STATS_ONLY=1 ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/zone-garrison-stats-probe)
        set_tests_properties(zone_garrison_stats_probe PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # Stefan: "ornithopters should not rush to defend captured enemy buildings that are garrisonned.
        # only buildings which are originally owned by them, not captured ones".
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME ornithopter_owned_defence_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-ornithopter-owned-defence-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/ornithopter-owned-defence-probe)
        set_tests_properties(ornithopter_owned_defence_probe PROPERTIES TIMEOUT 360 PROCESSORS 2)
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME infantry_zone_capture_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-infantry-zone-capture-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/infantry_zone_capture_probe
            --case-group capture)
        set_tests_properties(infantry_zone_capture_probe PROPERTIES TIMEOUT 360 PROCESSORS 2)
        # InfantryBeachhead (Stefan, 2026-11-29: "use them as a beachhead to grow a base of rocket turrets"):
        # the real QuantBot captures an enemy lot on a separate rock islet and builds a Rocket Turret there.
        dunecity_add_test(headless nightly LABELS "ai;garrison" NAME infantry_beachhead_probe
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-infantry-beachhead-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/infantry_beachhead_probe)
        set_tests_properties(infantry_beachhead_probe PROPERTIES TIMEOUT 1080 PROCESSORS 2)
        # The selected building's five individual portraits/HP bars: real player
        # Capture/Evacuate paths and offscreen pixels at compact/desktop sizes.
        dunecity_add_test(headless nightly NAME zone_garrison_panel_probe COMMAND ${CMAKE_COMMAND} -E env
            ZONE_GARRISON_PANEL_ONLY=1 ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-zone-garrison-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/zone-garrison-panel-probe)
        set_tests_properties(zone_garrison_panel_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # Zone Garrisons acceptance in real games (Stefan's 4P DuneCity map, every QuantBot Zone
        # Garrisons switch on): one ACCEPT line per request, any failure fails the test.
        dunecity_add_test(headless nightly NAME zone_garrison_real_game COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-zone-garrison-real-game.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/zone-garrison-real-game)
        set_tests_properties(zone_garrison_real_game PROPERTIES TIMEOUT 2400 PROCESSORS 3)
        # Infantry squads (docs/infantry-squads.md) through the player's own path: the Barracks/WOR build
        # lists, one click buying three men at the squad price, a Barracks/WOR from the yard list adding a
        # top-density Residential zone's tax base.
        dunecity_add_test(headless nightly NAME infantry_squad_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-infantry-squad-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/infantry-squad-probe)
        set_tests_properties(infantry_squad_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # Infantry squads acceptance in real games (Stefan's 4P DuneCity map, SquadOrders, InfantryLanes
        # and InfantryInMix on): one ACCEPT line per request, any failure fails the test.
        dunecity_add_test(headless nightly NAME infantry_squads_real_game COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-infantry-squads-real-game.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/infantry-squads-real-game)
        set_tests_properties(infantry_squads_real_game PROPERTIES TIMEOUT 2400 PROCESSORS 3)
        # The real Options/Game Rules widgets persist the city-only default and drive a bundled-map
        # ON with all six raw switches OFF, OFF with all six ON, plus real human Capture permission.
        dunecity_add_test(headless nightly NAME garrison_capture_option_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-garrison-capture-option-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/garrison-capture-option-probe)
        set_tests_properties(garrison_capture_option_probe PROPERTIES TIMEOUT 420 PROCESSORS 2)
        # All playable city houses: real rule widgets/INI, exact factory and starport lists,
        # ordinary technology gates, paid sidebar deliveries, and completed QuantBot ON/OFF output.
        dunecity_add_test(headless nightly NAME all_units_all_houses_probe LABELS "all-units"
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/ai/run-all-units-all-houses-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/all-units-all-houses-probe)
        set_tests_properties(all_units_all_houses_probe PROPERTIES TIMEOUT 480 PROCESSORS 2)
        # The Saboteur hunt off against on in one binary: 96 seeded Palace releases per arm and
        # mod against turreted bases; more Saboteurs must destroy something with the rule on.
        dunecity_add_test(headless nightly NAME saboteur_effect_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-saboteur-effect-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/saboteur-effect-probe)
        set_tests_properties(saboteur_effect_probe PROPERTIES TIMEOUT 900 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME palace_worm_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-palace-worm-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/palace-worm-probe)
        set_tests_properties(palace_worm_probe PROPERTIES TIMEOUT 900 PROCESSORS 2)
        # The Palace panel's READY clicked where it is drawn, through Game::doInput: the worm, the
        # warriors, the saboteur and the Death Hand fire, a refused or spectated button says why.
        dunecity_add_test(headless nightly NAME palace_ready_click_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-palace-ready-click-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/palace-ready-click-probe)
        set_tests_properties(palace_ready_click_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Seven independent full QuantBot games: worm ON seeds 9101-9106 and OFF seed 9101, pooled,
        # on generated 160x160 DuneCity. Each uses the existing inline path-workers=1 setting.
        dunecity_add_test(headless nightly NAME palace_worm_real_game COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-palace-worm-real-game.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/palace-worm-real-game --jobs 4)
        set_tests_properties(palace_worm_real_game PROPERTIES TIMEOUT 2400 PROCESSORS 4)
        dunecity_add_test(headless nightly NAME palace_worm_real_game_parallel_equivalence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-palace-worm-real-game.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/palace-worm-real-game-equivalence
            --seeds 9101 9102 --minutes 6 --jobs 3 --verify-parallel)
        set_tests_properties(palace_worm_real_game_parallel_equivalence PROPERTIES TIMEOUT 600 PROCESSORS 3)
        # A unit the map starts with on a spice or special bloom loads alive and visible with the
        # bloom intact (no untargetable ghost); a unit arriving on a bloom still sets it off.
        dunecity_add_test(headless nightly NAME bloom_placement_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-bloom-placement-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/bloom-placement-probe)
        set_tests_properties(bloom_placement_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME unit_speed_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-speed-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/unit-speed-probe)
        set_tests_properties(unit_speed_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME weapon_reload_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-route-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --weapon-reloads
            --output-dir ${CMAKE_BINARY_DIR}/weapon-reload-probe)
        set_tests_properties(weapon_reload_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Launcher and Deviator rockets launch at a building's centre (protocol 255), a Combat Tank's shell
        # at its nearest tile; then Launcher hit rate, damage and time to kill against Dynasty/Legacy arms.
        dunecity_add_test(headless nightly NAME launcher_accuracy_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-launcher-accuracy-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/launcher-accuracy-probe)
        set_tests_properties(launcher_accuracy_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Projectile mechanics and combat traces (headless); the save continuation is GUI, below.
        foreach(projectile_probe IN ITEMS mechanics combat)
            if(projectile_probe STREQUAL "mechanics")
                set(projectile_flag --projectiles)
            else()
                set(projectile_flag --projectile-${projectile_probe})
            endif()
            dunecity_add_test(headless nightly NAME projectile_${projectile_probe}_probe COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/units/run-unit-route-probe.py
                --build-dir ${CMAKE_BINARY_DIR} ${projectile_flag}
                --output-dir ${CMAKE_BINARY_DIR}/projectile-${projectile_probe}-probe)
            set_tests_properties(projectile_${projectile_probe}_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        foreach(achievement_mod IN ITEMS Tornie vanilla dunecity Dune2R)
            dunecity_add_test(headless nightly NAME achievements_events_${achievement_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --achievements-probe --repeatable
                --mod ${achievement_mod} --no-ai-telemetry --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/achievements-${achievement_mod}-probe)
            set_tests_properties(achievements_events_${achievement_mod} PROPERTIES TIMEOUT 240 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME unit_route_continuation_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-route-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --continuation
            --output-dir ${CMAKE_BINARY_DIR}/unit-route-continuation-probe)
        set_tests_properties(unit_route_continuation_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Force the real main() through an SDL initialization exception with no
        # modal dialog, and cover the probe child's deadline/diagnostic/cleanup.
        dunecity_add_test(headless integration LABELS infrastructure NAME native_probe_process_lifecycle COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/test_strategy_processes.py
            --game-binary $<TARGET_FILE:dunecity>)
        set_tests_properties(native_probe_process_lifecycle PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
        dunecity_add_test(headless nightly NAME deviation_reward_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-route-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --deviation-reward
            --output-dir ${CMAKE_BINARY_DIR}/deviation-reward-probe)
        set_tests_properties(deviation_reward_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME projectile_continuation_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-route-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --projectile-continuation
            --output-dir ${CMAKE_BINARY_DIR}/projectile-continuation-probe)
        set_tests_properties(projectile_continuation_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        foreach(ai_mod IN ITEMS vanilla dunecity Dune2R)
            dunecity_add_test(headless nightly NAME quantbot_stats_${ai_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --stats-probe --repeatable
                --level 9 --mod ${ai_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/stats-${ai_mod}-probe)
            set_tests_properties(quantbot_stats_${ai_mod} PROPERTIES TIMEOUT 180 PROCESSORS 2)
        endforeach()
        foreach(pressure_mod IN ITEMS vanilla dunecity)
            dunecity_add_test(headless nightly NAME quantbot_campaign_pressure_${pressure_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --pressure-probe --repeatable
                --house harkonnen --level 9 --mod ${pressure_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/campaign-pressure-${pressure_mod}-probe)
            set_tests_properties(quantbot_campaign_pressure_${pressure_mod}
                PROPERTIES TIMEOUT 600 PROCESSORS 2)
        endforeach()
        # Read-only Stats window, observer house browsing and the sidebar squeeze,
        # on a real renderer at the smallest supported interface height and at
        # native 1080. Both sizes capture screenshots into their output directory.
        foreach(ui_viewport IN ITEMS 640x480 1920x1080)
            dunecity_add_test(headless nightly NAME stats_ui_${ui_viewport} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --stats-ui-probe --repeatable
                --viewport ${ui_viewport} --level 9 --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/stats-ui-${ui_viewport}-probe)
            set_tests_properties(stats_ui_${ui_viewport} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # The same window without a city economy: tax and population must read
        # N/A rather than a fabricated zero, and Stats must still be reachable.
        dunecity_add_test(headless nightly NAME stats_ui_vanilla COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --stats-ui-probe --repeatable
            --viewport 1024x768 --level 9 --mod vanilla --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/stats-ui-vanilla-probe)
        set_tests_properties(stats_ui_vanilla PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME city_zone_power COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --zone-power-probe --repeatable
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/6P - 256x256 - Alkozeltser 4.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/zone-power-probe)
        set_tests_properties(city_zone_power PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # Custom Hard/Brutal army recovery: reinforcements assemble at home, a
        # badly traded main-force collapse withdraws while an ordinary raid does
        # not, the withdrawal really moves units home and still defends on
        # arrival, the outnumbered dispatch gate holds its 80%-of-configured
        # boundary, the enemy-facing battery is legal and corridor-preserving,
        # the special allocator learns, and a large wave is recalled fairly.
        dunecity_add_test(headless nightly NAME quantbot_army_recovery COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --recovery-probe --repeatable
            --level 9 --mod dunecity
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/singleplayer/5P - 128x128 - All against Atreides.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/army-recovery-probe)
        set_tests_properties(quantbot_army_recovery PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # QuantBot strategies (docs/ai-play-styles.md, "Strategies"), tests/ai/strategy-probe.inc:
        # two peers of the same four-house vanilla game pick the same seeded strategies and stay
        # in lockstep; the pick survives save/load (byte-identical blocks, a 9864 block re-picks
        # it, the checkpoint load continues to the host's digest); every mix strategy's production
        # passes play its prior before combat evidence and still learn, and its lead slots get a
        # larger share of the built value than the Learned game's on the strict positive
        # three-seed mean. TrikeSwarm uses the twelve predeclared calibration seeds
        # (docs/unit-route-comparison.md), with only its unchanged game on extra seeds.
        # Learned/Base plays exactly the configured default's game.
        dunecity_add_test(headless nightly NAME quantbot_strategy COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --strategy-probe --repeatable
            --mod vanilla --seed 486409243 --no-ai-telemetry --path-workers 1
            --strategy-margin-seeds 11,22 --strategy-trike-margin-seeds 33,44,55,66,77,88,99,111,122
            --strategy-workers 3
            --custom-map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 64x64 - Four Chambers.ini"
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/strategy-probe)
        set_tests_properties(quantbot_strategy PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
        # Restores the overdue Palace timer in the stalled minute-35 city fixture, checks
        # that no Palace site exists, then requires other completed construction and no
        # prolonged all-yard idle/storage-cap plateau. Disk saves reset this planning timer.
        dunecity_add_test(headless nightly NAME quantbot_strategic_site_stall COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-strategic-site-stall.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/strategic-site-stall)
        set_tests_properties(quantbot_strategic_site_stall PROPERTIES TIMEOUT 1200 PROCESSORS 2)
        # Spice income: the lobby's per-house delivery factor reaches the live house, a real
        # refinery unloading a real harvester pays exactly the delivered cargo times that
        # factor at every accepted step, and the factor survives a save and load. All three
        # mods are measured: DuneCity adds city taxes, which must not earn at the factor, and
        # Tornie adds the Worfinery/Harvestank pair, which must.
        foreach(spice_mod IN ITEMS vanilla dunecity Tornie)
            dunecity_add_test(headless nightly NAME house_spice_income_${spice_mod} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --spice-income-probe --repeatable
                --mod ${spice_mod} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/spice-income-${spice_mod}-probe)
            set_tests_properties(house_spice_income_${spice_mod} PROPERTIES TIMEOUT 600 PROCESSORS 2)
        endforeach()
        # Construction Yard pre-placement queue: sidebar planning, reservation commands
        # (chained and refused), save/load, placement on plan after moving a unit, the blocked
        # fallback with its ticker message, mixed queue order, cancel refunds, yard
        # destruction and a 9854 save. Writes preplace-ghosts.png / preplace-fallback.png.
        dunecity_add_test(headless nightly NAME preplace_queue_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --preplace-probe --repeatable
            --mod dunecity --viewport 1024x768 --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/preplace-probe)
        set_tests_properties(preplace_queue_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        # Sidebar build grid (docs/sidebar-grid.md): a DuneCity Construction Yard, a factory
        # with a repeating unit in production and a Starport with a sold-out item, rendered
        # through Game::drawScreen at both sizes. Writes sidebar-*-<viewport>.png.
        foreach(grid_viewport IN ITEMS 1024x768 1920x1080)
            dunecity_add_test(headless nightly NAME sidebar_grid_probe_${grid_viewport} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --sidebar-grid-probe --repeatable
                --mod dunecity --level 9 --viewport ${grid_viewport} --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/sidebar-grid-${grid_viewport}-probe)
            set_tests_properties(sidebar_grid_probe_${grid_viewport} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        dunecity_add_test(headless nightly NAME save_scenario_export COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/scenarios/export-save-scenario.py
            --build-dir ${CMAKE_BINARY_DIR} --work-dir ${CMAKE_BINARY_DIR}/scenario-export-regression
            --selftest --force --match-seconds 10 --min-structures 4 --min-units 19)
        set_tests_properties(save_scenario_export PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # A save pinned to an authored mod's exact Workshop revision loads once the mod
        # exists only in workshop/revisions, and a retired upload queue in that profile is
        # deleted without any publication.
        dunecity_add_test(headless nightly NAME save_pinned_workshop_revision COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/scenarios/export-save-scenario.py
            --build-dir ${CMAKE_BINARY_DIR} --work-dir ${CMAKE_BINARY_DIR}/pinned-revision-save
            --selftest --fixture-draft "Pinned Draft" --force --match-seconds 5)
        set_tests_properties(save_pinned_workshop_revision PROPERTIES TIMEOUT 180 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME research_lab_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-research-lab-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/research-lab-probe)
        set_tests_properties(research_lab_probe PROPERTIES TIMEOUT 1200 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME game_command_regressions COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/network/run-command-execution-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/command-probe)
        set_tests_properties(game_command_regressions PROPERTIES TIMEOUT 120 PROCESSORS 2)
        # Offline Custom Game "Spectate": two real AI factions with no observer controller or
        # start slot, full map and radar without touching exploration, owner-specific panels for
        # every owner, every mutation route refused while the owners' own commands still work,
        # and observation preserved across save and reload. Separate from the menu probe so
        # neither has to carry the other's runtime.
        dunecity_add_test(headless nightly NAME local_spectator_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/spectator/run-spectator-probe.py
            --map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 192x192 - Metropolis.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/spectator-probe)
        set_tests_properties(local_spectator_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        foreach(shared IN ITEMS off on)
            set(shared_args)
            if(shared STREQUAL "on")
                list(APPEND shared_args --shared-house)
            endif()
            dunecity_add_test(headless nightly NAME local_spectator_worm_startup_${shared} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/spectator/run-spectator-probe.py --eight-houses ${shared_args}
                --map "${CMAKE_SOURCE_DIR}/tests/spectator/8P-preplaced-worms.ini"
                --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
                --output-dir ${CMAKE_BINARY_DIR}/spectator-worm-${shared}-probe)
            set_tests_properties(local_spectator_worm_startup_${shared} PROPERTIES TIMEOUT 300 PROCESSORS 2)
        endforeach()
        # Control case: the shared non-network local-player byte must keep its old meaning for
        # an ordinary human single-player save, and must never read back as an observer.
        dunecity_add_test(headless nightly NAME local_spectator_ordinary_round_trip COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/spectator/run-spectator-probe.py --ordinary-round-trip
            --map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 192x192 - Metropolis.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/spectator-ordinary-probe)
        set_tests_properties(local_spectator_ordinary_round_trip PROPERTIES TIMEOUT 400 PROCESSORS 2)
        # The Offline Custom Game setup row itself, against the real CustomGamePlayers widgets.
        dunecity_add_test(headless nightly NAME local_spectator_setup_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/spectator/run-spectator-probe.py --setup
            --map "${CMAKE_SOURCE_DIR}/data/maps/multiplayer/4P - 192x192 - Metropolis.ini"
            --mod dunecity --build-dir ${CMAKE_BINARY_DIR}
            --output-dir ${CMAKE_BINARY_DIR}/spectator-setup-probe)
        set_tests_properties(local_spectator_setup_probe PROPERTIES TIMEOUT 400 PROCESSORS 2)
        # Stefan: "when there is a winner and player is spectating the game should end." Real
        # matches end for a view without a side: spectated Random Skirmish FFA and 2v2 in both
        # mods, a player out on a WinFlags=1 map, quota and time-limit rules, and a spectator
        # beside two networked players (same end cycle and state digest as the winning player);
        # the winner is named in its colour in the game and the statistics; played games unchanged.
        dunecity_add_test(headless nightly NAME spectator_game_end_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/spectator/run-game-end-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/spectator-game-end-probe)
        set_tests_properties(spectator_game_end_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Stefan: "make any spawned troopers due to crime and make all worms belong to 'natives' house".
        # Worms on bundled maps, a Random Skirmish, a campaign mission and a 9868 save are the
        # Natives'; crime troopers are, and QuantBot's threat estimate ignores them; Natives is in
        # no house list or statistics; win/lose ignores it; the inspect panel and radar show it.
        # 1.0.852 interactions: Natives kills and a shot-down plane's crash deciding spectated,
        # played and campaign games (a crash taking two last teams at once names nobody), the
        # analytics roster, and host/guest/spectator lockstep digests with all of it in play.
        dunecity_add_test(headless nightly NAME natives_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/natives/run-natives-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/natives-probe)
        set_tests_properties(natives_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Saves 1.0.842, 1.0.847, 1.0.850 and the public 1.0.851 wrote (vanilla FFA, DuneCity 1v1,
        # mid-game with worms) load in a fresh profile, run 600 cycles, re-save as the current
        # savegame version and load again, every worm the Natives'.
        dunecity_add_test(headless nightly NAME save_roundtrip_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/saves/run-save-roundtrip-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/save-roundtrip-probe)
        set_tests_properties(save_roundtrip_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # A saved campaign hosted as co-op through the real lobby loads with Player 2 left on
        # "Open: human co-op" (one human controller; 1.0.880 refused it with "Co-op requires a
        # saved human house and two controllers"), with a QuantBot partner, with a second human,
        # and alone from a save that held a partner; each solo game then runs 300 cycles.
        dunecity_add_test(headless nightly NAME coop_save_load_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/saves/run-save-roundtrip-probe.py --coop-load
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/coop-save-load-probe)
        set_tests_properties(coop_save_load_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # A ground unit walled in on a real map really does stop moving, so the thirty-second
        # long-stall rescue can be measured against the engine instead of being simulated:
        # the clock survives a queued path request and a route cleared every cycle, and the
        # rescue books exactly one free owned carrier and delivers to the unit's own goal.
        # The Micropolis city aircraft against the real engine: the Airport's
        # doAirport launch odds and per-house singleton, the helicopter's
        # traffic patrol and bounded friendly-only reporting, the airplane's
        # original take-off and off-map ending, hostile anti-air destroying
        # both with no tile/unit/count leak, and an exact save continuation.
        dunecity_add_test(headless nightly NAME city_aircraft_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-city-aircraft-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/city-aircraft-probe)
        set_tests_properties(city_aircraft_probe PROPERTIES TIMEOUT 1800 PROCESSORS 2)
        # Real production objects and full saves: two independent refinery bays,
        # captured production blueprints, slow status and movement continuation.
        dunecity_add_test(headless nightly NAME tornie_object_state_roundtrip COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-transport-containment-probe.py
            --tornie-state --mods Tornie,vanilla,dunecity,Dune2R --worker-counts 1
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/tornie-object-state-probe)
        set_tests_properties(tornie_object_state_roundtrip PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
        # Real manufacturing/combat commands, explicit aircraft targets and complete
        # Tornie rule-state continuation, alongside nonfamily control cases.
        dunecity_add_test(headless nightly NAME tornie_gameplay_state COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-tornie-state.py --repeatable
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/tornie-gameplay-state)
        set_tests_properties(tornie_gameplay_state PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # A unit that is not on the map belongs to one carrier or one busy structure bay: the
        # pickup of a badly damaged booked passenger enrols that unit even though its own repair
        # order can promise it to another aircraft, and units already hidden inside nothing are
        # recovered - including from a walled-off corner, with no anchor at all, and in bounded
        # batches - without disturbing valid cargo or bay occupants. Runs all three engines and
        # repeats the scheduled boundary under one and four path workers.
        dunecity_add_test(headless nightly NAME transport_containment_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-transport-containment-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/transport-containment-probe)
        set_tests_properties(transport_containment_probe PROPERTIES TIMEOUT 1800 RUN_SERIAL TRUE)
        # Formation movement (docs/formations.md): twelve mixed units through the real
        # right-click path with formations on and off, a hunting mid-march save/reload, 9854
        # and 9857 unit records, Combined arms with sonic tanks and scouts (sonic lanes never
        # entered), Line and Column, and a hunt in formation that breaks on contact; leaves
        # formation-march.png and formation-combined.png (with the panel's formation buttons).
        dunecity_add_test(headless nightly NAME formation_movement_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-formation-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/formation-probe)
        set_tests_properties(formation_movement_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Modern RTS controls on real units over real cycles: attack-move column, HOLD launcher
        # under fire, three-waypoint Shift queue, repeat production through the unit limit,
        # save round trip, the committed 9854 save, and a rendered waypoint/tooltip smoke frame.
        dunecity_add_test(headless nightly NAME rts_controls_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-rts-controls-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/rts-controls-probe)
        set_tests_properties(rts_controls_probe PROPERTIES TIMEOUT 600 PROCESSORS 2)
        # Smooth unit motion at 2 ms game speed through the real main loop and frame pacing:
        # simulated (and drawn) units never stand still mid-step, keep justStoppedMoving on a
        # chained step or jump a tile, per cycle and per rendered frame, and a unit whose carryall
        # wait was cancelled drives on at its speed.
        dunecity_add_test(headless nightly NAME unit_motion_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/units/run-unit-motion-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/unit-motion-probe)
        set_tests_properties(unit_motion_probe PROPERTIES TIMEOUT 300 PROCESSORS 2)
        dunecity_add_test(headless nightly NAME graphics_skin_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/skins/run-skin-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/skin-probe)
        set_tests_properties(graphics_skin_probe PROPERTIES TIMEOUT 180 PROCESSORS 2)
        # Navigation and terrain controls use the same injected objects; compile once.
        set(MENU_PROBE_FIXTURE_DIR ${CMAKE_BINARY_DIR}/menu-probe-fixture)
        dunecity_add_test(headless nightly NAME menu_probe_fixture COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py --prepare-only
            --fixture-dir ${MENU_PROBE_FIXTURE_DIR}
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${MENU_PROBE_FIXTURE_DIR})
        set_tests_properties(menu_probe_fixture PROPERTIES TIMEOUT 600 PROCESSORS 2
            FIXTURES_SETUP menu_native_fixture)
        # Partition the original three-view matrix without splitting stateful
        # navigation sequences: core and six-edition family cases at every size.
        # All six processes reuse the sealed fixture, with private outputs/profiles.
        set(MENU_NAVIGATION_PROBES)
        foreach(case IN ITEMS core tornie-family)
            if(case STREQUAL "core")
                set(menu_case_arg --navigation-only)
            else()
                set(menu_case_arg --tornie-family)
            endif()
            foreach(size IN ITEMS 640x480 854x480 1280x720)
                set(name menu_navigation_probe_${case}_${size})
                dunecity_add_test(headless nightly NAME ${name} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py ${menu_case_arg} --size ${size}
                    --fixture-dir ${MENU_PROBE_FIXTURE_DIR}
                    --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/${name})
                set_tests_properties(${name} PROPERTIES TIMEOUT 1380 PROCESSORS 2)
                list(APPEND MENU_NAVIGATION_PROBES ${name})
            endforeach()
        endforeach()
        dunecity_add_test(headless nightly NAME terrain_mix_menu_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py --terrain-mix --size 640x480
            --fixture-dir ${MENU_PROBE_FIXTURE_DIR}
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/terrain-mix-menu-probe)
        set_tests_properties(terrain_mix_menu_probe PROPERTIES TIMEOUT 240 PROCESSORS 2)
        set_tests_properties(${MENU_NAVIGATION_PROBES} terrain_mix_menu_probe PROPERTIES
            FIXTURES_REQUIRED menu_native_fixture)
        # UI skins on the real menus and a real DuneCity game (Modern and the default Classic
        # Desert at 640x480 and Stefan's 1440x900 Medium): every screen rendered and linted, the
        # spectated end plate fits the map in every house colour, chat clears the city readouts,
        # a skin round trip leaves the in-game sidebar pixel-identical, new and 1.0.850 profiles
        # get Classic. The full 3 skins x 7 sizes gallery: run-ui-gallery-probe.py without --skins/--cases.
        dunecity_add_test(headless nightly NAME ui_gallery_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/menu/run-ui-gallery-probe.py
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/ui-gallery-probe
            --skins 0 2 --cases 640x480 1440x900-hd)
        set_tests_properties(ui_gallery_probe PROPERTIES TIMEOUT 900 RUN_SERIAL TRUE)
        # Random Skirmish on the real engine: the screen (house cap, persistence, Save map,
        # screenshots), the hosted Random map (Custom Game's button, open Player starts saved and
        # chosen, lobby with host, guest, AI and teams, the guest's wire-format copy, both peers'
        # match on equal starts with matching state digests), a pre-zone-level city map loading
        # unchanged, and three generated matches (vanilla 1v1, 2v3 vs allied Large bases with 10k
        # armies, DuneCity 192 with 15k cities at tech 8) checked against the generator's plan,
        # measured city population, a one-minute played smoke with a clean log and a save/load round trip.
        # Compilation is a separate, fingerprinted fixture, shared by all 25
        # existing case/size/payment processes. No case pays for a private rebuild
        # or shares its profile, and each retains the existing 600 s runtime bound.
        set(SKIRMISH_PROBE_FIXTURE_DIR ${CMAKE_BINARY_DIR}/skirmish-probe-fixture)
        dunecity_add_test(headless nightly NAME skirmish_probe_fixture COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/skirmish/run-skirmish-probe.py --prepare-only
            --fixture-dir ${SKIRMISH_PROBE_FIXTURE_DIR}
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${SKIRMISH_PROBE_FIXTURE_DIR})
        set_tests_properties(skirmish_probe_fixture PROPERTIES TIMEOUT 600 PROCESSORS 2
            FIXTURES_SETUP skirmish_native_fixture)
        foreach(case IN ITEMS menu mp-lobby legacy-map vanilla-1v1 allied-2v3 city-192 stefan-128
                partner-support partner-quantbot partner-fighter spectate spectate-planes render city-park city-redevelop
                civ-menu civ-1v1 civ-2v2 civ-3v3 civ-research)
            set(sizes 1024x768)
            if(case STREQUAL "spectate-planes")
                # Stefan's window on the MacBook Air when he could not see the planes (2026-11-24).
                set(sizes 960x600)
            endif()
            set(prefix skirmish_generator_probe)
            if(case STREQUAL "menu" OR case MATCHES "^civ-")
                set(sizes 640x480 1280x720)
            endif()
            if(case MATCHES "^civ-")
                set(prefix civilization_wars_probe)
            endif()
            foreach(size IN LISTS sizes)
                if(case STREQUAL "civ-research")
                    foreach(payment IN ITEMS off on)
                        set(name civilization_wars_research_probe_${size}_${payment})
                        dunecity_add_test(headless nightly NAME ${name} COMMAND ${Python3_EXECUTABLE}
                            ${CMAKE_SOURCE_DIR}/tests/skirmish/run-skirmish-probe.py
                            --fixture-dir ${SKIRMISH_PROBE_FIXTURE_DIR} --cases ${case} --size ${size}
                            --research-payment ${payment}
                            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/${name})
                        set_tests_properties(${name} PROPERTIES TIMEOUT 600 PROCESSORS 2
                            FIXTURES_REQUIRED skirmish_native_fixture
                            TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 20)
                    endforeach()
                else()
                    set(name ${prefix}_${case}_${size})
                    dunecity_add_test(headless nightly NAME ${name} COMMAND ${Python3_EXECUTABLE}
                        ${CMAKE_SOURCE_DIR}/tests/skirmish/run-skirmish-probe.py
                        --fixture-dir ${SKIRMISH_PROBE_FIXTURE_DIR} --cases ${case} --size ${size}
                        --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/${name})
                    set_tests_properties(${name} PROPERTIES TIMEOUT 600 PROCESSORS 2
                        FIXTURES_REQUIRED skirmish_native_fixture
                        TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 20)
                endif()
            endforeach()
        endforeach()
        dunecity_add_test(headless nightly NAME retina_resolution_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py --retina-resolution
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/retina-resolution-probe)
        set_tests_properties(retina_resolution_probe PROPERTIES TIMEOUT 180 PROCESSORS 2)
        set_tests_properties(graphics_skin_probe menu_probe_fixture ${MENU_NAVIGATION_PROBES}
            terrain_mix_menu_probe ui_gallery_probe skirmish_probe_fixture retina_resolution_probe PROPERTIES
            TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 20)
        if(DUNECITY_DIRECT_P2P)
            # The same end online: host, partner and a mid-game spectator as three processes over the
            # local signaling service (PHP) and WebRTC, each in the real main loop. The spectator ends
            # on the host's last cycle and digest with the winner on its plate and statistics when the
            # host leaves after its end message, quits at the decision, while the spectator hangs 20-25 s
            # or runs at half speed, and in a Dune City game with Natives worms. Skipped without PHP
            # (the Linux workers have php8.3-cli, CLUSTER.md "Tests").
            dunecity_add_test(headless nightly LABELS "network" NAME spectator_online_end_probe COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/network/run-spectator-end-probe.py
                --cases end,decision,lag-end,lag-decision,slow,natives
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/spectator-online-end-probe)
            # Cleanup can wait 5s for each of three peers, then 10s+5s for PHP.
            # Allow that bounded teardown plus profile finalization, without extending
            # the 1200-second gameplay deadline.
            set_tests_properties(spectator_online_end_probe PROPERTIES TIMEOUT 1200
                TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 40
                RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
            # Headless native joins, not the single-process mp-lobby wiring probe: Vanilla
            # CampaignCoop, a genuinely generated random skirmish, and a custom map, each
            # with real local PHP/libdatachannel admission, named guest, committed start
            # barrier, both humans' executed moves and 13 matching game-state checkpoints.
            # Missing PHP is an explicit skip, never evidence that these modes were played.
            dunecity_add_test(headless nightly LABELS "network" NAME native_multiplayer_join_modes COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/network/run-late-join-probe.py
                --peer-cases campaign skirmish custom --mod vanilla
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/native-multiplayer-join-modes)
            set_tests_properties(native_multiplayer_join_modes PROPERTIES TIMEOUT 900
                TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 40
                RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
        endif()
    endif()
endif()

# macOS only, each for a concrete reason (docs/ai-scenario-matrix.md, "Where the gates run"):
# native_pointer_mapping_probe and mouse_controls_probe drive a real window with Cocoa input;
# perf_regression's budgets are calibrated on a quiet Mac. Every other probe runs on the dummy
# video driver and is registered above. The
# diagnostic mains link production menu objects; no test access ships in the app.
if(APPLE AND CMAKE_GENERATOR STREQUAL "Ninja")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        if(APPLE)
            # Real Cocoa motion/buttons through linked SDL and the production menu
            # hit-test path. Explicit Mini GUI opt-in; never admitted on the Air.
            # CI may already bundle the target app. Local Homebrew builds must
            # explicitly select the dependency-fixed installed candidate instead.
            set(DUNECITY_POINTER_RUNTIME_APP "$<TARGET_BUNDLE_DIR:dunecity>" CACHE PATH
                "App bundle whose packaged SDL runtime the native pointer gate must verify")
            dunecity_add_test(gui release-smoke LABELS "macos;pointer;packaged" NAME native_pointer_mapping_probe COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py --pointer-mapping --size 1440x900
                --runtime-app "${DUNECITY_POINTER_RUNTIME_APP}"
                --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/native-pointer-mapping-probe)
            set_tests_properties(native_pointer_mapping_probe PROPERTIES TIMEOUT 300
                TIMEOUT_SIGNAL_NAME SIGTERM TIMEOUT_SIGNAL_GRACE_PERIOD 20
                RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
        endif()
        # Real editor widgets and terrain edits through Cocoa/SDL, in an isolated profile.
        dunecity_add_test(gui nightly LABELS "macos" NAME editor_map_library_native COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/menu/run-menu-probe.py --editor-library
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/editor-map-library-native)
        set_tests_properties(editor_map_library_native PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE
            ENVIRONMENT "DUNECITY_NATIVE_POINTER_TEST=1")
        dunecity_add_test(gui nightly LABELS "macos" NAME mouse_controls_probe COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/ai/run-campaign-balance.py --controls-probe --real-video --viewport 640x480 --no-ai-telemetry --repeatable
            --build-dir ${CMAKE_BINARY_DIR} --output-dir ${CMAKE_BINARY_DIR}/mouse-controls-probe)
        set_tests_properties(mouse_controls_probe PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE)
        # Mandatory for every AI/unit/game-loop change (Stefan, 2026-10-18): Stefan's 4P DuneCity
        # Brutal Random Skirmish map, 6 game minutes headless, one path thread; fails when the mean
        # simulation CPU per cycle or the worst house update exceeds its budget, each a multiple of
        # a calibration loop timed in the same process. Then 30 s of a game started the way a
        # player starts it (main menu -> Random Skirmish -> Start, the app's whole per-frame work);
        # fails when per-frame time outside simulation and rendering exceeds its budget. Then 2
        # game minutes of Stefan's 8-house 384x384 save (1.0.849 fpsstillfucked.dls, rebuilt from
        # tests/performance/data/eight-house-384), five times; fails when the p99 simulation CPU per
        # cycle or the p99 modelled 10-cycle frame of the per-cycle median of those identical runs
        # exceeds its budget (one run's p99 varied by +-7% on an unchanged SHA). docs/game-performance.md.
        dunecity_add_test(gui nightly LABELS "macos" NAME perf_regression COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tests/performance/game-perf.py --scenario stefan-map --minutes 6
            --path-workers 1 --menu-launch 30 --eight-house 2 --eight-house-repeats 5 --check --label perf_regression
            --build-dir ${CMAKE_BINARY_DIR})
        set_tests_properties(perf_regression PROPERTIES TIMEOUT 1200 RUN_SERIAL TRUE)
    endif()
endif()

# Homebrew's Catch2 is not built with AddressSanitizer, and libc++ annotates its containers, so
# a sanitized macOS build reports false container overflows inside Catch2's argument parsing.
# libstdc++ on Linux does not annotate by default and needs nothing here.
if(APPLE AND DUNECITY_SANITIZE MATCHES "address")
    get_property(DUNECITY_ALL_TESTS DIRECTORY PROPERTY TESTS)
    set_property(TEST ${DUNECITY_ALL_TESTS} APPEND PROPERTY
        ENVIRONMENT "ASAN_OPTIONS=detect_container_overflow=0")
endif()

if(NOT EMSCRIPTEN AND NOT ANDROID)
    add_subdirectory(desktop-updater)
endif()

# Queue admission consumes these labels from ctest --show-only=json-v1 too.
# Check registrations here so a future raw add_test cannot silently become Air-safe.
get_property(DUNECITY_ALL_TESTS DIRECTORY PROPERTY TESTS)
foreach(test IN LISTS DUNECITY_ALL_TESTS)
    get_test_property(${test} LABELS labels)
    set(capabilities)
    foreach(capability IN ITEMS headless gui)
        if(capability IN_LIST labels)
            list(APPEND capabilities ${capability})
        endif()
    endforeach()
    list(LENGTH capabilities capability_count)
    if(NOT capability_count EQUAL 1 OR (NOT "nightly" IN_LIST labels AND NOT "research" IN_LIST labels))
        message(FATAL_ERROR "CTest ${test} lacks a unique capability or qualification/research coverage: ${labels}")
    endif()
    if("research" IN_LIST labels AND ("nightly" IN_LIST labels
            OR "integration" IN_LIST labels OR "release-smoke" IN_LIST labels))
        message(FATAL_ERROR "Research tests cannot join qualification tiers: ${test}")
    endif()
endforeach()
