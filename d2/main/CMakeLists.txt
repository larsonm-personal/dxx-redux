# Format detection is available even when the optional XL runtime is disabled
add_library(dxx_xl_mission_label OBJECT ../../android/XL_compat/mission_label.cpp)
target_compile_features(dxx_xl_mission_label PRIVATE cxx_std_17)
set_target_properties(dxx_xl_mission_label PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(D2X_MAIN_SOURCES
    $<TARGET_OBJECTS:dxx_xl_mission_label>
    ai.c
    ai2.c
    aipath.c
    automap.c
    bm.c
    d2_ham_validation.c
    cntrlcen.c
    collide.c
    config.c
    console.c
    controls.c
    credits.c
    d1_in_d2/d1_custom.c
    d1_in_d2/d1_in_d2.c
    d1_in_d2/d1_in_d2_ai.c
    d1_in_d2/d1_in_d2_ai_path.c
    d1_in_d2/d1_in_d2_shareware.cpp
    d1_in_d2/d1_in_d2_assets.c
    d1_in_d2/d1_in_d2_asset_identity.cpp
    d1_in_d2/d1_in_d2_bitmaps.c
    d1_in_d2/d1_in_d2_briefing.c
    d1_in_d2/d1_in_d2_cockpit.c
    d1_in_d2/d1_in_d2_guidebot.c
    d1_in_d2/d1_in_d2_input_demo.c
    d1_in_d2/d1_in_d2_levels.c
    d1_in_d2/d1_in_d2_presentation.c
    d1_in_d2/d1_in_d2_render.c
    d1_in_d2/d1_in_d2_semantics.c
    d1_in_d2/d1_in_d2_weapons.c
    d1_in_d2/d1_pig_validation.c
    d1_in_d2/d1_save_translate.c
    digiobj.c
    dumpmine.c
    dxa_metadata_patch.cpp
    effects.c
    input_demo_hooks.c
    input_demo_start.c
    endlevel.c
    escort.c
    escort_owner_policy.c
    guidebot_route.c
    guidebot_routing.c
    fireball.c
    fuelcen.c
    fvi.c
    ../../android/app/src/main/cpp/shared/route_collision.c
    game.c
    gamecntl.c
    ../../android/app/src/main/cpp/shared/weapon_cheat_shared.c
    gamefont.c
    gamemine.c
    gamepal.c
    gamerend.c
    gamesave.c
    gameseg.c
    gameseq.c
    gauges.c
    hostage.c
    hud.c
    inferno.c
    kconfig.c
    kmatrix.c
    laser.c
    lighting.c
    menu.c
    mglobal.c
    mission.c
    morph.c
    movie.c
    multi.c
    multibot.c
    newdemo.c
    newmenu.c
    object.c
    paging.c
    physics.c
    piggy.c
    player.c
    playsave.c
    polyobj.c
    powerup.c
    render.c
    robot.c
    scores.c
    segment.c
    slew.c
    songs.c
    state.c
    switch.c
    terrain.c
    texmerge.c
    text.c
    titles.c
    vclip.c
    wall.c
    weapon.c
    ../../android/app/src/main/cpp/shared/level_metadata_scan.c
    ../../android/app/src/main/cpp/shared/level_texture_diagnostics.cpp
    ../../android/app/src/main/cpp/shared/route_snapshot.cpp
    ../../android/app/src/main/cpp/shared/route_edge.cpp
    ../../android/app/src/main/cpp/shared/route_planner.cpp
    ../../android/app/src/main/cpp/shared/route_analysis_cache.c
    ../../android/app/src/main/cpp/shared/guided_missile_route.cpp
    ../../android/app/src/main/cpp/shared/route_confirmation.cpp
    ../../android/app/src/main/cpp/shared/pilot_targeting.cpp
    ../../android/app/src/main/cpp/shared/route_confirmation_player_flight.cpp
    ../../android/app/src/main/cpp/shared/route_confirmation_result.cpp
    ../../android/app/src/main/cpp/shared/guidebot_route_decision.c
    ../../android/app/src/main/cpp/shared/guidebot_route_certifier.c
    ../../android/app/src/main/cpp/shared/guidebot_goal_search.c
    ../../android/app/src/main/cpp/shared/guidebot_metadata_snapshot.c
    ../../android/app/src/main/cpp/shared/guidebot_path_recovery.c
    ../../android/app/src/main/cpp/shared/secretarea.c
    ../../android/app/src/main/cpp/shared/secret_area_item_names.c
    ../../android/app/src/main/cpp/shared/secret_area_scan.c
    ../../android/app/src/main/cpp/shared/input_demo_fp_env.c
    ../../android/app/src/main/cpp/shared/render_gameplay_view.c
    ../../android/app/src/main/cpp/shared/input_demo_hooks_shared.c
    ../../android/app/src/main/cpp/shared/input_demo_object_trace.cpp
    ../../android/app/src/main/cpp/shared/input_demo_world_trace.cpp
    ../../android/app/src/main/cpp/shared/input_demo_ai_trace.cpp
    ../../android/app/src/main/cpp/shared/input_demo_level_start.c
    ../../android/app/src/main/cpp/shared/input_demo_assets.cpp
    ../../android/app/src/main/cpp/shared/input_demo_newdemo_shared.c
    ../../android/app/src/main/cpp/shared/input_demo_start_shared.c
    ../../android/app/src/main/cpp/shared/input_demo_debug_logging.cpp
    ../../android/app/src/main/cpp/shared/android_newmenu_text_wrap.c
    ../../android/app/src/main/cpp/shared/coop/coop_multi_status.c
    ../../android/app/src/main/cpp/shared/automap_metadata_overlay.c
    ../../android/app/src/main/cpp/shared/classic_demo_json.c
    ../../android/app/src/main/cpp/shared/classic_demo_json_d2_snapshot.c
    ../../android/app/src/main/cpp/shared/bounded_rle.c
    ../../android/app/src/main/cpp/shared/boss_health_shared.c
    ../../android/app/src/main/cpp/shared/boss_hud.c
    ../../android/app/src/main/cpp/shared/hud_layout_shared.c
    ../../android/app/src/main/cpp/shared/hud_counts_shared.c
    ../../android/app/src/main/cpp/shared/difficulty_runtime_shared.c
    ../../android/app/src/main/cpp/shared/effect_runtime_shared.c
    ../../android/app/src/main/cpp/shared/matcen_mode.c
    ../../android/app/src/main/cpp/shared/multi_gameplay_options.c
    ../../android/app/src/main/cpp/shared/coop_start_positions.c
    ../../android/app/src/main/cpp/shared/startup_resume_shared.c
    )

if(ANDROID)
    add_library(dxx-redux-d2 SHARED ${D2X_MAIN_SOURCES})
else()
    add_executable(dxx-redux-d2 ${D2X_MAIN_SOURCES})
    set_target_properties(dxx-redux-d2 PROPERTIES OUTPUT_NAME d2x-redux)
endif()

include_directories(../include ../arch/include)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-game-targets.cmake)
target_compile_definitions(dxx-redux-d2 PUBLIC DXX_BUILD_DESCENT_II)
if(NOT ANDROID)
    target_sources(dxx-redux-d2 PRIVATE ${DXX_SHARED_GAME_DIR}/route_confirmation_desktop.cpp)
    target_compile_definitions(dxx-redux-d2 PRIVATE
        DXX_GUIDEBOT_ROUTE_DESKTOP
        DXX_GUIDEBOT_LIVE_ESCORT
        DXX_GUIDEBOT_ROUTE_PLANNER)
endif()
dxx_configure_game_target(dxx-redux-d2 d2x-rebirth ${DXX_TARGET_PREFIX}libmve)

if(NOT ANDROID)
    include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-headless-targets.cmake)
    set(D2X_HEADLESS_SOURCES ${D2X_MAIN_SOURCES})
    list(REMOVE_ITEM D2X_HEADLESS_SOURCES inferno.c)

    dxx_add_headless_target(
        dxx-redux-d2-headless
        ../../android/app/src/main/cpp/headless/input_demo_headless_main.cpp
        GAME_SOURCES ${D2X_HEADLESS_SOURCES}
        # Replay must use the same Guide-Bot navigation rules as the desktop game
        PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II DXX_GUIDEBOT_ROUTE_PLANNER DXX_GUIDEBOT_LIVE_ESCORT
        PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve)
    if(DXX_XL_DEVELOPER_TESTS)
        set(metadata_entry ../../android/XL_compat/runtime/lifecycle_test.cpp)
    else()
        set(metadata_entry ../../android/app/src/main/cpp/headless/headless_metadata_dump_main.cpp)
    endif()
    dxx_add_headless_target(
        dxx-redux-d2-headless-metadata
        ${metadata_entry}
        GAME_SOURCES ${D2X_HEADLESS_SOURCES}
        PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II $<$<BOOL:${DXX_XL_DEVELOPER_TESTS}>:DXX_PUMO_CONTACT_DEVELOPER_PROBE>
        PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
        AUDIO_TAG_METADATA
        INCLUDE_GAME_DIR)
    dxx_add_headless_target(
        dxx-redux-d2-metadata-worker
        ../../android/app/src/main/cpp/headless/level_metadata_worker_main.cpp
        GAME_SOURCES ${D2X_HEADLESS_SOURCES} ../../android/app/src/main/cpp/jni_level_metadata.cpp
        PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II
        PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
        AUDIO_TAG_METADATA
        INCLUDE_GAME_DIR)
    dxx_add_headless_target(
        dxx-redux-d2-headless-route
        ../../android/app/src/main/cpp/headless/route_confirmation_headless_main.cpp
        GAME_SOURCES ${D2X_HEADLESS_SOURCES}
        PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II DXX_GUIDEBOT_ROUTE_PLANNER
        PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
        INCLUDE_GAME_DIR)
    target_precompile_headers(dxx-redux-d2-headless-route PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:<nlohmann/json.hpp$<ANGLE-R>>")
    if(BUILD_TESTING)
        dxx_add_headless_target(
            test_guidebot_original_navigation
            ../../android/app/src/main/cpp/headless/route_confirmation_headless_main.cpp
            GAME_SOURCES ../../android/tests/test_guidebot_original_navigation.cpp
                ../../android/tests/guidebot_redux_reference.c ${D2X_HEADLESS_SOURCES}
            PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II DXX_GUIDEBOT_ROUTE_PLANNER DXX_GUIDEBOT_LIVE_ESCORT
            PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
            INCLUDE_GAME_DIR)
        dxx_add_headless_target(
            test_guidebot_live_navigation
            ../../android/app/src/main/cpp/headless/route_confirmation_headless_main.cpp
            GAME_SOURCES ../../android/tests/test_guidebot_live_navigation.cpp ${D2X_HEADLESS_SOURCES}
            PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II DXX_GUIDEBOT_ROUTE_PLANNER DXX_GUIDEBOT_LIVE_ESCORT DXX_XL_NAVIGATION_FIXTURE
            PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
            INCLUDE_GAME_DIR)
    endif()
    if(BUILD_TESTING)
        dxx_add_headless_target(
            test_upstream_compat
            ../../android/tests/test_upstream_compat.cpp
            GAME_SOURCES ../../android/tests/test_autoselect.cpp ${D2X_HEADLESS_SOURCES}
            PRIVATE_DEFINITIONS DXX_BUILD_DESCENT_II
            PRIVATE_LIBRARIES ${DXX_TARGET_PREFIX}libmve
            INCLUDE_GAME_DIR)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        add_test(NAME test_upstream_compat COMMAND test_upstream_compat)
        set_tests_properties(test_upstream_compat PROPERTIES
            FAIL_REGULAR_EXPRESSION "MEM_FREE_NULL"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/classic-trigger-fixtures")
        add_test(NAME test_classic_trigger_demo COMMAND test_upstream_compat --classic-trigger-demo)
        set_tests_properties(test_classic_trigger_demo PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/classic-trigger-fixtures"
            TIMEOUT 30)
        if(SDLMIXER)
            add_test(NAME test_mixed_rate_sound COMMAND test_upstream_compat --sound-mixer-test)
            set_tests_properties(test_mixed_rate_sound PROPERTIES
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        endif()
    endif()

endif()

install(TARGETS dxx-redux-d2 RUNTIME DESTINATION .)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-sdl-mixer-runtime.cmake)
dxx_copy_sdl_mixer_runtime(dxx-redux-d2)
