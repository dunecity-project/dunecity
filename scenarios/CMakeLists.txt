find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_test(NAME classic_4ai_skirmish
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" classic_4ai_skirmish
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/classic_4ai_skirmish")
set_tests_properties(classic_4ai_skirmish PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME dunecity_4ai_skirmish
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" dunecity_4ai_skirmish
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/dunecity_4ai_skirmish")
set_tests_properties(dunecity_4ai_skirmish PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME determinism_same_seed
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" determinism_same_seed
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/determinism_same_seed")
set_tests_properties(determinism_same_seed PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME save_roundtrip
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" save_roundtrip
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/save_roundtrip")
set_tests_properties(save_roundtrip PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME multiplayer_two_player
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" multiplayer_two_player
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/multiplayer_two_player")
set_tests_properties(multiplayer_two_player PROPERTIES LABELS scenario TIMEOUT 300 PROCESSORS 3)

add_test(NAME campaign_start
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" campaign_start
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/campaign_start")
set_tests_properties(campaign_start PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME hospital_heals
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" hospital_heals
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/hospital_heals")
set_tests_properties(hospital_heals PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME garrison_release
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" garrison_release
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/garrison_release")
set_tests_properties(garrison_release PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME garrison_capture_win
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" garrison_capture_win
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/garrison_capture_win")
set_tests_properties(garrison_capture_win PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME ai_planes
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" ai_planes
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/ai_planes")
set_tests_properties(ai_planes PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME ai_turrets
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" ai_turrets
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/ai_turrets")
set_tests_properties(ai_turrets PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME spice_income
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" spice_income
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/spice_income")
set_tests_properties(spice_income PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME agent_seat
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" agent_seat
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/agent_seat")
set_tests_properties(agent_seat PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME dunecity_sit
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" dunecity_sit
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/dunecity_sit")
set_tests_properties(dunecity_sit PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME planned_concrete
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" planned_concrete
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/planned_concrete")
set_tests_properties(planned_concrete PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME ai_turret_upkeep
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" ai_turret_upkeep
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/ai_turret_upkeep")
set_tests_properties(ai_turret_upkeep PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME street_fight_map
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" street_fight_map
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/street_fight_map")
set_tests_properties(street_fight_map PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME bench_log_budget
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" bench_log_budget
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/bench_log_budget")
set_tests_properties(bench_log_budget PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME dunecity_campaign
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" dunecity_campaign
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/dunecity_campaign")
set_tests_properties(dunecity_campaign PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME menu_skin_modern
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" menu_skin_modern
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/menu_skin_modern")
set_tests_properties(menu_skin_modern PROPERTIES LABELS scenario TIMEOUT 300)

add_test(NAME dune2r_local_art
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/harness/scenario.py" dune2r_local_art
        --build-dir "${CMAKE_BINARY_DIR}"
        --output-dir "${CMAKE_BINARY_DIR}/scenario-results/dune2r_local_art")
set_tests_properties(dune2r_local_art PROPERTIES LABELS scenario TIMEOUT 300)
