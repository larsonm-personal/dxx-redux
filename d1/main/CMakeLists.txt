set(D1X_MAIN_SOURCES
    ai.c
    aipath.c
    automap.c
    bm.c
    bmread.c
    ../../android/app/src/main/cpp/shared/d1_shareware_native.cpp
    cntrlcen.c
    collide.c
    config.c
    console.c
    controls.c
    credits.c
    custom.c
    ../../android/app/src/main/cpp/shared/bounded_rle.c
    ../../android/app/src/main/cpp/shared/d1_custom_validation.c
    digiobj.c
    dumpmine.c
    effects.c
    input_demo_hooks.c
    input_demo_start.c
    endlevel.c
    fireball.c
    fuelcen.c
    fvi.c
    ../../android/app/src/main/cpp/shared/route_collision.c
    game.c
    gamecntl.c
    ../../android/app/src/main/cpp/shared/weapon_cheat_shared.c
    gamefont.c
    gamemine.c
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
    slew.c
    snddecom.c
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
    ../../android/app/src/main/cpp/shared/guidebot_route_decision.c
    ../../android/app/src/main/cpp/shared/guidebot_route_certifier.c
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
    add_library(dxx-redux-d1 SHARED ${D1X_MAIN_SOURCES})
else()
    add_executable(dxx-redux-d1 ${D1X_MAIN_SOURCES})
    set_target_properties(dxx-redux-d1 PROPERTIES OUTPUT_NAME d1x-redux)
endif()

include_directories(${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/arch/include)
include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-game-targets.cmake)
dxx_configure_game_target(dxx-redux-d1 d1x-rebirth)

if(NOT ANDROID)
    include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-headless-targets.cmake)
    set(D1X_SECRET_AREA_SOURCES ${D1X_MAIN_SOURCES})
    list(REMOVE_ITEM D1X_SECRET_AREA_SOURCES inferno.c)

    dxx_add_headless_target(
        dxx-redux-d1-headless
        ../../android/app/src/main/cpp/headless/input_demo_headless_main.cpp
        GAME_SOURCES ${D1X_SECRET_AREA_SOURCES})
    dxx_add_headless_target(
        dxx-redux-d1-headless-metadata
        ../../android/app/src/main/cpp/headless/headless_metadata_dump_main.cpp
        GAME_SOURCES ${D1X_SECRET_AREA_SOURCES}
        AUDIO_TAG_METADATA
        INCLUDE_GAME_DIR)
    dxx_add_headless_target(
        dxx-redux-d1-metadata-worker
        ../../android/app/src/main/cpp/headless/level_metadata_worker_main.cpp
        GAME_SOURCES ${D1X_SECRET_AREA_SOURCES} ../../android/app/src/main/cpp/jni_level_metadata.cpp
        AUDIO_TAG_METADATA
        INCLUDE_GAME_DIR)
    if(BUILD_TESTING)
        dxx_add_headless_target(
            test_upstream_compat
            ../../android/tests/test_upstream_compat.cpp
            GAME_SOURCES ../../android/tests/test_autoselect.cpp ${D1X_SECRET_AREA_SOURCES}
            INCLUDE_GAME_DIR)
        if(UNIX AND NOT APPLE AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            if(UDP)
                target_sources(test_upstream_compat PRIVATE
                    ../../android/tests/test_net_udp_selection_menu.c)
                target_link_options(test_upstream_compat PRIVATE
                    "-Wl,--wrap=main" "-Wl,--wrap=newmenu_do1" "-Wl,--wrap=multi_send_message_dialog")
                add_test(NAME test_net_udp_selection_menu
                    COMMAND test_upstream_compat --udp-selection-menu)
            endif()
            dxx_add_headless_target(
                test_d1_level_load_failure
                ../../android/tests/test_d1_level_load_failure.c
                GAME_SOURCES ${D1X_SECRET_AREA_SOURCES}
                INCLUDE_GAME_DIR)
            target_link_options(test_d1_level_load_failure PRIVATE
                "-Wl,--wrap=load_level" "-Wl,--wrap=Error"
                "-Wl,--wrap=gr_use_palette_table" "-Wl,--wrap=secret_area_rescan_current_level")
            add_test(NAME test_d1_level_load_failure COMMAND test_d1_level_load_failure)
        endif()
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        add_test(NAME test_upstream_compat COMMAND test_upstream_compat)
        set_tests_properties(test_upstream_compat PROPERTIES
            FAIL_REGULAR_EXPRESSION "MEM_FREE_NULL"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        if(SDLMIXER)
            add_test(NAME test_mixed_rate_sound COMMAND test_upstream_compat --sound-mixer-test)
            set_tests_properties(test_mixed_rate_sound PROPERTIES
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/upstream-compat-fixtures")
        endif()
    endif()

endif()

install(TARGETS dxx-redux-d1 RUNTIME DESTINATION .)

include(${CMAKE_CURRENT_LIST_DIR}/../../cmake/dxx-sdl-mixer-runtime.cmake)
dxx_copy_sdl_mixer_runtime(dxx-redux-d1)
