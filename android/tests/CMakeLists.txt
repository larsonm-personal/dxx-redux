if(NOT DXX_TEST_GAME MATCHES "^d[12]$")
    message(FATAL_ERROR "DXX_TEST_GAME must be d1 or d2")
endif()

set(DXX_TEST_GAME_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../${DXX_TEST_GAME}")
set(DXX_TEST_SHARED_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../app/src/main/cpp/shared")

if(TARGET test_upstream_compat)
    if(SDLMIXER)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/music-pcm")
        add_test(NAME test_music_pcm COMMAND test_upstream_compat --music-pcm)
        set_tests_properties(test_music_pcm PROPERTIES TIMEOUT 30 WORKING_DIRECTORY
                                                       "${CMAKE_CURRENT_BINARY_DIR}/music-pcm")
    endif()
    add_test(NAME test_keyboard_rebind
             COMMAND ${CMAKE_COMMAND} -DENGINE=$<TARGET_FILE:test_upstream_compat> -P
                     ${CMAKE_CURRENT_LIST_DIR}/test_keyboard_rebind.cmake)
    set_tests_properties(test_keyboard_rebind PROPERTIES TIMEOUT 90)
    add_test(NAME test_headless_connectivity_warning COMMAND test_upstream_compat
                                                             --headless-connectivity)
    set_tests_properties(test_headless_connectivity_warning PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE
                                                                       77)
    add_test(
        NAME test_headless_audio_lifecycle
        COMMAND ${CMAKE_COMMAND} -DHEADLESS_TEST_EXECUTABLE=$<TARGET_FILE:test_upstream_compat> -P
                ${CMAKE_CURRENT_LIST_DIR}/test_headless_audio_lifecycle.cmake)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/mission-movies")
    add_test(NAME test_mission_movies COMMAND test_upstream_compat --mission-movies)
    set_tests_properties(test_mission_movies
                         PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/mission-movies")
    if(DXX_TEST_GAME STREQUAL "d1")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/d1-text-loader")
        add_test(NAME test_d1_text_loader COMMAND test_upstream_compat --d1-text-loader trace.json)
        set_tests_properties(
            test_d1_text_loader
            PROPERTIES PASS_REGULAR_EXPRESSION "PASS: 6 actual D1 text loader cases"
                       WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/d1-text-loader")
    endif()
    add_test(NAME test_matcen_stations COMMAND test_upstream_compat --matcen-stations
                                               matcen-stations.json)
    add_test(NAME test_config_policy COMMAND test_upstream_compat --config-policy
                                             config-policy.json)
    add_test(NAME test_config_roundtrip
             COMMAND ${CMAKE_COMMAND} -DENGINE=$<TARGET_FILE:test_upstream_compat> -P
                     ${CMAKE_CURRENT_LIST_DIR}/test_config_roundtrip.cmake)
    set_tests_properties(test_config_roundtrip PROPERTIES TIMEOUT 180)
    add_test(NAME test_coop_pickup_rewards COMMAND test_upstream_compat --coop-pickup-rewards
                                                   coop-pickup-rewards.json)
    add_test(NAME test_udp_security_validation COMMAND test_upstream_compat
                                                       --udp-security-validation)
    if(DXX_TEST_GAME STREQUAL "d2")
        add_test(NAME test_fcd_audio_cache COMMAND test_upstream_compat --fcd-audio-cache)
        set_tests_properties(test_fcd_audio_cache PROPERTIES TIMEOUT 30)
        add_test(NAME test_d1_bitmap_replacements COMMAND test_upstream_compat
                                                          --d1-bitmap-replacements)
    endif()
endif()

include_directories("${DXX_TEST_GAME_SOURCE_DIR}/include"
                    "${DXX_TEST_GAME_SOURCE_DIR}/arch/include" "${DXX_TEST_GAME_SOURCE_DIR}/main")

if(NOT TARGET nlohmann_json::nlohmann_json)
    include(FetchContent)
    FetchContent_Declare(nlohmann_json GIT_REPOSITORY https://github.com/nlohmann/json.git
                         GIT_TAG v3.11.3 GIT_SHALLOW TRUE)
    set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
    set(JSON_Install OFF CACHE BOOL "" FORCE)
    set(JSON_MultipleHeaders OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(nlohmann_json)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/game_automate_input.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/input-demo-codec-deps.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/input-demo-build-metadata.cmake")

find_package(PhysFS REQUIRED)
find_package(SDL)
find_package(ZLIB REQUIRED)

add_executable(
    test_guidebot_metadata_snapshot test_guidebot_metadata_snapshot.c
                                    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_metadata_snapshot.c")
target_include_directories(test_guidebot_metadata_snapshot PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                                   ${PHYSFS_INCLUDE_DIR})
target_link_libraries(test_guidebot_metadata_snapshot PRIVATE ${PHYSFS_LIBRARY})
add_test(NAME test_guidebot_metadata_snapshot COMMAND test_guidebot_metadata_snapshot)

find_package(Threads REQUIRED)
add_executable(test_checkpoint_slots test_checkpoint_slots.cpp)
target_include_directories(test_checkpoint_slots PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
target_compile_features(test_checkpoint_slots PRIVATE cxx_std_17)
target_link_libraries(test_checkpoint_slots PRIVATE Threads::Threads)
add_test(NAME test_checkpoint_slots COMMAND test_checkpoint_slots)

add_executable(
    test_checkpoint_file
    test_checkpoint_file.cpp "${DXX_TEST_SHARED_SOURCE_DIR}/checkpoint_file.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/android_file_pair_transaction.c")
target_include_directories(test_checkpoint_file PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
target_compile_features(test_checkpoint_file PRIVATE cxx_std_17)
add_test(NAME test_checkpoint_file COMMAND test_checkpoint_file)

add_executable(test_level_section_io test_level_section_io.c)
target_include_directories(test_level_section_io PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                         ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
target_link_libraries(test_level_section_io PRIVATE ${PHYSFS_LIBRARY})

add_executable(test_iff_safe_decode test_iff_safe_decode.c)
target_include_directories(test_iff_safe_decode PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_mission_descriptor_safe test_mission_descriptor_safe.c)
target_include_directories(test_mission_descriptor_safe PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_d1_custom_validation
    test_d1_custom_validation.c "${DXX_TEST_SHARED_SOURCE_DIR}/d1_custom_validation.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/bounded_rle.c")
target_include_directories(test_d1_custom_validation PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_rng_seed_resume test_rng_seed_resume.c)
add_executable(test_d1_shareware_table test_d1_shareware_table.c)
target_include_directories(test_d1_shareware_table PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
add_test(NAME test_d1_shareware_table COMMAND test_d1_shareware_table)
add_executable(test_d1_shareware_model test_d1_shareware_model.c)
target_include_directories(test_d1_shareware_model PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
add_test(NAME test_d1_shareware_model COMMAND test_d1_shareware_model)
add_executable(test_d1_shareware_sound test_d1_shareware_sound.c)
target_include_directories(test_d1_shareware_sound PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
add_test(NAME test_d1_shareware_sound COMMAND test_d1_shareware_sound)
add_executable(test_rng_seed_trace test_rng_seed_trace.cpp)
target_link_libraries(test_rng_seed_trace PRIVATE ${DXX_TARGET_PREFIX}maths
                                                  nlohmann_json::nlohmann_json)
target_include_directories(test_rng_seed_trace PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
target_compile_features(test_rng_seed_trace PRIVATE cxx_std_17)
add_test(NAME test_rng_seed_trace COMMAND test_rng_seed_trace rng-seed-trace-lcg.jsonl)

add_executable(
    test_rng_seed_trace_libc test_rng_seed_trace.cpp "${DXX_TEST_GAME_SOURCE_DIR}/maths/rand.c"
                             "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_rng_trace.c")
target_compile_definitions(test_rng_seed_trace_libc PRIVATE NO_WATCOM_RAND=1)
target_include_directories(test_rng_seed_trace_libc PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                            ${SDL_INCLUDE_DIR})
target_link_libraries(test_rng_seed_trace_libc PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(test_rng_seed_trace_libc PRIVATE cxx_std_17)
add_test(NAME test_rng_seed_trace_libc COMMAND test_rng_seed_trace_libc rng-seed-trace-libc.jsonl)

add_executable(
    test_multi_gameplay_options
    test_multi_gameplay_options.c "${DXX_TEST_SHARED_SOURCE_DIR}/multi_gameplay_options.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/matcen_mode.c")
target_include_directories(
    test_multi_gameplay_options PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}" ${PHYSFS_INCLUDE_DIR}
                                        ${SDL_INCLUDE_DIR})
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_multi_gameplay_options PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
add_test(NAME test_multi_gameplay_options COMMAND test_multi_gameplay_options)
add_executable(test_sound_trace_fingerprint test_sound_trace_fingerprint.c)
target_include_directories(test_sound_trace_fingerprint PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

if(SDL_FOUND)
    add_executable(test_music_wav_decode test_music_wav_decode.c)
    target_include_directories(test_music_wav_decode PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                             ${SDL_INCLUDE_DIR})
    target_link_libraries(test_music_wav_decode PRIVATE ${SDL_LIBRARY})
    add_test(NAME test_music_wav_decode COMMAND test_music_wav_decode)
endif()
add_executable(test_headless_diagnostics test_headless_diagnostics.cpp)
target_link_libraries(test_rng_seed_resume PRIVATE ${DXX_TARGET_PREFIX}maths)

add_executable(test_deterministic_math test_deterministic_math.c)
target_link_libraries(test_deterministic_math PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_deterministic_math PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

if(DXX_TEST_GAME STREQUAL "d2")
    add_executable(test_guidebot_goal_message test_guidebot_goal_message.c)
    target_include_directories(test_guidebot_goal_message PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                                  ${SDL_INCLUDE_DIR})
    add_test(NAME test_guidebot_goal_message COMMAND test_guidebot_goal_message)
    add_executable(
        test_d1_pig_validation test_d1_pig_validation.c
                               "${DXX_TEST_GAME_SOURCE_DIR}/main/d1_in_d2/d1_pig_validation.c")
    target_include_directories(test_d1_pig_validation PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main"
                                                              "${DXX_TEST_SHARED_SOURCE_DIR}")
    add_executable(
        test_d2_ham_validation
        test_d2_ham_validation.c "${DXX_TEST_GAME_SOURCE_DIR}/main/d2_ham_validation.c"
        "${DXX_TEST_GAME_SOURCE_DIR}/main/d1_in_d2/d1_pig_validation.c"
        "${DXX_TEST_SHARED_SOURCE_DIR}/bounded_rle.c")
    target_include_directories(test_d2_ham_validation PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main"
                                                              "${DXX_TEST_SHARED_SOURCE_DIR}")
endif()

add_executable(test_coop_indicator_lines_math test_coop_indicator_lines_math.c)
target_link_libraries(test_coop_indicator_lines_math PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_coop_indicator_lines_math PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_coop_warp_policy test_coop_warp_policy.c)
target_link_libraries(test_coop_warp_policy PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_coop_warp_policy PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")

add_executable(
    test_coop_powerup_duplication test_coop_powerup_duplication.c
                                  "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_powerup_duplication.c")
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_powerup_duplication PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_link_libraries(test_coop_powerup_duplication PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(
    test_coop_powerup_duplication
    PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}" "${DXX_TEST_SHARED_SOURCE_DIR}/coop"
            ${PHYSFS_INCLUDE_DIR})

add_executable(test_coop_recovery test_coop_recovery.c
                                  "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_recovery.c")
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_recovery PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_include_directories(
    test_coop_recovery PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}" "${DXX_TEST_SHARED_SOURCE_DIR}/coop"
                               ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
set_property(TARGET test_coop_recovery PROPERTY C_STANDARD 11)

add_executable(test_coop_pickup_lock test_coop_pickup_lock.c)
target_include_directories(test_coop_pickup_lock PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")
set_property(TARGET test_coop_pickup_lock PROPERTY C_STANDARD 11)

add_executable(test_coop_robot_door test_coop_robot_door.c)
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_robot_door PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_include_directories(test_coop_robot_door PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                        ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})

add_executable(coop_restore_fixture coop_restore_fixture.c)
set_property(TARGET coop_restore_fixture PROPERTY C_STANDARD 11)
target_include_directories(coop_restore_fixture PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop"
                                                        ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(coop_restore_fixture PRIVATE DXX_BUILD_DESCENT_II=1)
endif()

add_executable(test_hud_layout test_hud_layout.c)
target_include_directories(test_hud_layout PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_hud_counts test_hud_counts.c
                               "${DXX_TEST_SHARED_SOURCE_DIR}/hud_counts_shared.c")
target_include_directories(test_hud_counts PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                   ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
target_compile_definitions(test_hud_counts PRIVATE NETWORK=1)
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_hud_counts PRIVATE DXX_BUILD_DESCENT_II=1)
endif()

add_executable(test_homing_compat test_homing_compat.c)
target_include_directories(test_homing_compat PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_matcen_mode test_matcen_mode.c "${DXX_TEST_SHARED_SOURCE_DIR}/matcen_mode.c")
target_include_directories(test_matcen_mode PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_android_save_meta test_android_save_meta.c
                                      "${DXX_TEST_SHARED_SOURCE_DIR}/android_save_meta.c")
target_link_libraries(test_android_save_meta PRIVATE ${DXX_TARGET_PREFIX}maths ${PHYSFS_LIBRARY})
target_include_directories(test_android_save_meta PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                                          ${PHYSFS_INCLUDE_DIR})

add_executable(test_android_save_set test_android_save_set.c
                                     "${DXX_TEST_SHARED_SOURCE_DIR}/android_save_set.c")
target_include_directories(test_android_save_set PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_coop_save_format test_coop_save_format.c)
target_include_directories(test_coop_save_format PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_coop_campaign test_coop_campaign.c
                                  "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_campaign.c")
target_include_directories(test_coop_campaign PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")

add_executable(test_coop_gameplay_fence test_coop_gameplay_fence.c)
add_executable(test_coop_world_visit test_coop_world_visit.c
                                     "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_world_visit.c")
target_include_directories(test_coop_world_visit PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")
target_include_directories(
    test_coop_gameplay_fence PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop" ${PHYSFS_INCLUDE_DIR}
                                     ${SDL_INCLUDE_DIR})
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_gameplay_fence PRIVATE DXX_BUILD_DESCENT_II=1)
endif()

add_executable(
    test_android_file_pair_transaction
    test_android_file_pair_transaction.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/android_file_pair_transaction.c")
target_include_directories(test_android_file_pair_transaction
                           PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_playsave_transaction test_playsave_transaction.c
                                         "${DXX_TEST_SHARED_SOURCE_DIR}/playsave_transaction.c")
target_compile_definitions(test_playsave_transaction PRIVATE PLAYSAVE_TRANSACTION_TESTING=1)
target_include_directories(test_playsave_transaction PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_playsave_layout test_playsave_layout.c
                                    "${DXX_TEST_SHARED_SOURCE_DIR}/playsave_layout.c")

add_executable(
    test_playsave_text test_playsave_text.c "${DXX_TEST_SHARED_SOURCE_DIR}/playsave_text.c"
                       "${DXX_TEST_SHARED_SOURCE_DIR}/playsave_transaction.c")

add_executable(test_kconfig_android_shared test_kconfig_android_shared.c
                                           "${DXX_TEST_SHARED_SOURCE_DIR}/kconfig_android_shared.c")

add_executable(test_classic_demo_string test_classic_demo_string.c)
target_include_directories(test_classic_demo_string PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_classic_demo_player test_classic_demo_player.c)
target_include_directories(test_classic_demo_player PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_classic_demo_world test_classic_demo_world.c)
target_include_directories(test_classic_demo_world PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_classic_demo_weapon test_classic_demo_weapon.c)
target_include_directories(test_classic_demo_weapon PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_classic_demo_laser test_classic_demo_laser.c)
target_include_directories(test_classic_demo_laser PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_android_virtual_gamepad test_android_virtual_gamepad.c
                                 "${DXX_TEST_SHARED_SOURCE_DIR}/android_virtual_gamepad.c")

if(DXX_TEST_GAME STREQUAL "d2")
    add_executable(test_classic_demo_json test_classic_demo_json.c
                                          "${DXX_TEST_SHARED_SOURCE_DIR}/classic_demo_json.c")
    target_include_directories(test_classic_demo_json PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

    add_executable(test_bounded_rle test_bounded_rle.c
                                    "${DXX_TEST_SHARED_SOURCE_DIR}/bounded_rle.c")
    target_include_directories(test_bounded_rle PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
endif()

add_executable(test_android_rewind_policy test_android_rewind_policy.c
                                          "${DXX_TEST_SHARED_SOURCE_DIR}/android_rewind_policy.c")
target_link_libraries(test_android_rewind_policy PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_android_rewind_policy PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_android_rewind_capture
    test_android_rewind_capture.c "${DXX_TEST_SHARED_SOURCE_DIR}/android_rewind.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/android_rewind_policy.c")
target_compile_definitions(test_android_rewind_capture PRIVATE __ANDROID__ DXX_REWIND_FILE_WRAPPER)
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_android_rewind_capture PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_include_directories(
    test_android_rewind_capture
    PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}" "${DXX_TEST_SHARED_SOURCE_DIR}/coop"
            ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
target_link_libraries(test_android_rewind_capture PRIVATE ${DXX_TARGET_PREFIX}maths)

add_executable(test_android_render_fov test_android_render_fov.c
                                       "${DXX_TEST_SHARED_SOURCE_DIR}/android_render_fov.c")
target_include_directories(test_android_render_fov PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_coop_level_restart_capture test_coop_level_restart_capture.c
                                    "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_level_restart.c")
target_compile_definitions(test_coop_level_restart_capture PRIVATE __ANDROID__)
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_level_restart_capture PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_include_directories(
    test_coop_level_restart_capture
    PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}" "${DXX_TEST_SHARED_SOURCE_DIR}/coop"
            ${PHYSFS_INCLUDE_DIR} ${SDL_INCLUDE_DIR})
target_link_libraries(test_coop_level_restart_capture PRIVATE ${PHYSFS_LIBRARY})
add_test(NAME test_coop_level_restart_capture COMMAND test_coop_level_restart_capture)

add_executable(test_android_gpu_policy test_android_gpu_policy.c)
target_include_directories(test_android_gpu_policy PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_ogl_gpu_timer test_ogl_gpu_timer.c
                                  "${DXX_TEST_SHARED_SOURCE_DIR}/ogl_gpu_timer_android.c")
target_compile_definitions(test_ogl_gpu_timer PRIVATE ANDROID)
target_include_directories(
    test_ogl_gpu_timer BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gpu_timer_stubs"
                                      "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_android_slowdown_detector
    test_android_slowdown_detector.c "${DXX_TEST_SHARED_SOURCE_DIR}/android_slowdown_detector.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/android_network_profile.c")
target_include_directories(test_android_slowdown_detector PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_net_udp_reconnect_auth test_net_udp_reconnect_auth.c
                                "${DXX_TEST_SHARED_SOURCE_DIR}/net/net_udp_reconnect_auth.c")
target_include_directories(test_net_udp_reconnect_auth PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/net")

add_executable(test_online_admission test_online_admission.c)
target_include_directories(test_online_admission PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/net")
add_executable(test_net_udp_startup_faults test_net_udp_startup_faults.c)
target_include_directories(test_net_udp_startup_faults PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/net")
add_executable(test_net_udp_mission_filename test_net_udp_mission_filename.c)
target_include_directories(test_net_udp_mission_filename
                           PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/net")

add_executable(test_net_udp_initial_sync_retry test_net_udp_initial_sync_retry.c)
target_include_directories(test_net_udp_initial_sync_retry
                           PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/net")

add_executable(
    test_coop_host_migration_policy
    test_coop_host_migration_policy.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_host_migration_policy.c")
target_include_directories(test_coop_host_migration_policy
                           PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")

add_executable(test_coop_player_session test_coop_player_session.c)
add_executable(
    test_coop_transition_policy test_coop_transition_policy.c
                                "${DXX_TEST_SHARED_SOURCE_DIR}/coop/coop_transition_policy.c")
target_include_directories(test_coop_transition_policy PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop")
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_coop_player_session PRIVATE DXX_BUILD_DESCENT_II=1)
endif()
target_include_directories(
    test_coop_player_session PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}/coop" ${PHYSFS_INCLUDE_DIR}
                                     ${SDL_INCLUDE_DIR})

add_executable(test_multi_save_transfer_policy test_multi_save_transfer_policy.c)
target_include_directories(test_multi_save_transfer_policy PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_input_demo_rng_mode test_input_demo_rng_mode.c
                                        "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_rng_mode.c")
target_link_libraries(test_input_demo_rng_mode PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_input_demo_rng_mode PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_android_axis_mailbox test_android_axis_mailbox.cpp
                                         "${DXX_TEST_SHARED_SOURCE_DIR}/android_axis_mailbox.cpp")
target_compile_features(test_android_axis_mailbox PRIVATE cxx_std_11)
target_include_directories(test_android_axis_mailbox PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_level_statistics test_level_statistics.cpp)
target_compile_features(test_level_statistics PRIVATE cxx_std_11)
target_include_directories(test_level_statistics PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_level_metadata_scan
    test_level_metadata_scan.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/level_metadata_scan.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_snapshot.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_edge.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_planner.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_decision.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_certifier.c")
target_compile_features(test_level_metadata_scan PRIVATE cxx_std_11)
target_link_libraries(test_level_metadata_scan PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_level_metadata_scan PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_route_snapshot
    test_route_snapshot.cpp
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_snapshot.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_edge.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_planner.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_decision.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_certifier.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_analysis_cache.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/level_metadata_scan.c")
target_compile_features(test_route_snapshot PRIVATE cxx_std_11)
target_link_libraries(test_route_snapshot PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_route_snapshot PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_pilot_controls test_pilot_controls.cpp)
target_compile_features(test_pilot_controls PRIVATE cxx_std_17)
target_include_directories(test_pilot_controls PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(test_route_analysis_cache test_route_analysis_cache.c
                                         "${DXX_TEST_SHARED_SOURCE_DIR}/route_analysis_cache.c")
target_include_directories(test_route_analysis_cache PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_guidebot_route_decision test_guidebot_route_decision.c
                                 "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_decision.c")
target_include_directories(test_guidebot_route_decision PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_guidebot_route_certifier
    test_guidebot_route_certifier.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_goal_search.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_certifier.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/guidebot_route_decision.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/level_metadata_scan.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_snapshot.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_edge.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/route_planner.cpp")
target_compile_features(test_guidebot_route_certifier PRIVATE cxx_std_11)
target_link_libraries(test_guidebot_route_certifier PRIVATE ${DXX_TARGET_PREFIX}maths)
target_include_directories(test_guidebot_route_certifier PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_android_route_metadata_progress
    test_android_route_metadata_progress.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/android_route_metadata_progress_policy.c")
target_include_directories(test_android_route_metadata_progress
                           PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

if(DXX_TEST_GAME STREQUAL "d2")
    add_executable(
        test_escort_owner_policy test_escort_owner_policy.c
                                 "${DXX_TEST_GAME_SOURCE_DIR}/main/escort_owner_policy.c")
    target_include_directories(test_escort_owner_policy PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main")

    add_executable(test_escort_exit_policy test_escort_exit_policy.c)
    target_include_directories(test_escort_exit_policy PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main")

    add_executable(test_escort_goal_policy test_escort_goal_policy.c)
    target_include_directories(test_escort_goal_policy PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main")

    add_executable(test_thief_network_policy test_thief_network_policy.c)
    target_include_directories(test_thief_network_policy PRIVATE "${DXX_TEST_GAME_SOURCE_DIR}/main")
endif()

if(DXX_TEST_GAME STREQUAL "d1")
    set(DXX_INPUT_DEMO_TEST_DEFINITION INPUT_DEMO_TEST_D1=1)
else()
    set(DXX_INPUT_DEMO_TEST_DEFINITION INPUT_DEMO_TEST_D2=1)
endif()

add_executable(test_input_demo_controls test_input_demo_controls.cpp
                                        "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_controls.cpp")
target_compile_features(test_input_demo_controls PRIVATE cxx_std_11)
target_compile_definitions(test_input_demo_controls PRIVATE ${DXX_INPUT_DEMO_TEST_DEFINITION})
target_link_libraries(test_input_demo_controls PRIVATE ${DXX_TARGET_PREFIX}maths
                                                       nlohmann_json::nlohmann_json)
target_include_directories(
    test_input_demo_controls PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}"
                                     "${DXX_TEST_GAME_SOURCE_DIR}/main" ${PHYSFS_INCLUDE_DIR})

add_executable(
    test_input_demo_fixture
    test_input_demo_fixture.cpp
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_controls.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fixture.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_result.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_rng_mode.c")
target_compile_features(test_input_demo_fixture PRIVATE cxx_std_11)
target_compile_definitions(test_input_demo_fixture PRIVATE ${DXX_INPUT_DEMO_TEST_DEFINITION})
target_link_libraries(test_input_demo_fixture PRIVATE ${DXX_TARGET_PREFIX}maths
                                                      nlohmann_json::nlohmann_json)
target_include_directories(test_input_demo_fixture PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
dxx_input_demo_apply_build_metadata(test_input_demo_fixture)

add_executable(
    test_input_demo_recorder
    test_input_demo_recorder.cpp
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_controls.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fixture.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_codec.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_result.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_state_trace.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fp_env.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_replay.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_direct_command_policy.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_recorder.cpp")
target_compile_features(test_input_demo_recorder PRIVATE cxx_std_11)
target_compile_definitions(test_input_demo_recorder PRIVATE ${DXX_INPUT_DEMO_TEST_DEFINITION})
target_link_libraries(test_input_demo_recorder PRIVATE ${DXX_TARGET_PREFIX}maths
                                                       nlohmann_json::nlohmann_json ZLIB::ZLIB)
target_include_directories(test_input_demo_recorder PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
dxx_input_demo_apply_codec_deps(test_input_demo_recorder)
dxx_input_demo_apply_build_metadata(test_input_demo_recorder)

add_executable(test_input_demo_result test_input_demo_result.cpp
                                      "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_result.cpp")
target_compile_features(test_input_demo_result PRIVATE cxx_std_11)
target_link_libraries(test_input_demo_result PRIVATE nlohmann_json::nlohmann_json)
target_include_directories(test_input_demo_result PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")

add_executable(
    test_input_demo_replay
    test_input_demo_replay.cpp
    test_input_demo_policy_pack1.c
    test_input_demo_policy_pack16.c
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_controls.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fixture.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_codec.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_result.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_state_trace.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fp_env.c"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_recorder.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_replay.cpp"
    "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_direct_command_policy.c")
target_compile_features(test_input_demo_replay PRIVATE cxx_std_11)
target_compile_definitions(test_input_demo_replay PRIVATE ${DXX_INPUT_DEMO_TEST_DEFINITION})
target_link_libraries(test_input_demo_replay PRIVATE ${DXX_TARGET_PREFIX}maths
                                                     nlohmann_json::nlohmann_json ZLIB::ZLIB)
target_include_directories(test_input_demo_replay PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
dxx_input_demo_apply_codec_deps(test_input_demo_replay)
dxx_input_demo_apply_build_metadata(test_input_demo_replay)

foreach(fp_variant IN ITEMS environment unqualified fast)
    set(fp_target test_input_demo_fp_${fp_variant})
    add_executable(${fp_target} test_input_demo_fp_environment.cpp
                                "${DXX_TEST_SHARED_SOURCE_DIR}/input_demo_fp_env.c")
    target_compile_features(${fp_target} PRIVATE cxx_std_11)
    target_include_directories(${fp_target} PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
    if(NOT WIN32)
        target_link_libraries(${fp_target} PRIVATE m)
    endif()
    if(fp_variant STREQUAL "environment")
        dxx_input_demo_apply_build_metadata(${fp_target})
        target_compile_definitions(${fp_target}
                                   PRIVATE INPUT_DEMO_FP_EXPECT_SUPPORTED=$<BOOL:${DXX_STRICT_FP}>)
    else()
        target_compile_definitions(${fp_target} PRIVATE INPUT_DEMO_FP_EXPECT_REJECT=1)
        if(fp_variant STREQUAL "fast")
            # Test a real compiler override, without an intentional option-conflict warning
            get_target_property(fp_options ${fp_target} COMPILE_OPTIONS)
            if(NOT fp_options)
                set(fp_options "")
            endif()
            list(REMOVE_ITEM fp_options /fp:strict -ffp-contract=off -fno-fast-math)
            set_property(TARGET ${fp_target} PROPERTY COMPILE_OPTIONS ${fp_options})
            target_compile_definitions(${fp_target} PRIVATE DXX_INPUT_DEMO_STRICT_FP=1)
            if(MSVC)
                target_compile_options(${fp_target} PRIVATE /fp:fast)
            elseif(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
                target_compile_options(${fp_target} PRIVATE -ffast-math)
            endif()
        endif()
    endif()
endforeach()

add_executable(test_args_defaults test_args_defaults.c)
if(DXX_TEST_GAME STREQUAL "d2")
    target_compile_definitions(test_args_defaults PRIVATE DXX_ARGS_TEST_D2=1)
endif()
target_link_libraries(test_args_defaults PRIVATE ${DXX_TARGET_PREFIX}misc ${DXX_TARGET_PREFIX}mem
                                                 ${SDL_LIBRARY} ${PHYSFS_LIBRARY})

set(DXX_HOST_TEST_TARGETS
    test_headless_diagnostics
    test_rng_seed_resume
    test_deterministic_math
    test_coop_indicator_lines_math
    test_coop_warp_policy
    test_coop_powerup_duplication
    test_coop_recovery
    test_coop_pickup_lock
    test_coop_robot_door
    test_hud_layout
    test_hud_counts
    test_homing_compat
    test_android_save_meta
    test_android_save_set
    test_coop_save_format
    test_coop_campaign
    test_coop_gameplay_fence
    test_coop_world_visit
    test_android_file_pair_transaction
    test_playsave_transaction
    test_playsave_layout
    test_playsave_text
    test_kconfig_android_shared
    test_classic_demo_string
    test_classic_demo_player
    test_classic_demo_world
    test_classic_demo_weapon
    test_classic_demo_laser
    test_android_virtual_gamepad
    test_android_rewind_policy
    test_android_rewind_capture
    test_android_render_fov
    test_ogl_gpu_timer
    test_android_gpu_policy
    test_android_slowdown_detector
    test_net_udp_reconnect_auth
    test_net_udp_startup_faults
    test_net_udp_mission_filename
    test_online_admission
    test_net_udp_initial_sync_retry
    test_coop_host_migration_policy
    test_coop_player_session
    test_coop_transition_policy
    test_sound_trace_fingerprint
    test_multi_save_transfer_policy
    test_input_demo_rng_mode
    test_android_axis_mailbox
    test_level_statistics
    test_level_metadata_scan
    test_level_section_io
    test_iff_safe_decode
    test_mission_descriptor_safe
    test_d1_custom_validation
    test_route_snapshot
    test_pilot_controls
    test_route_analysis_cache
    test_guidebot_route_decision
    test_guidebot_route_certifier
    test_android_route_metadata_progress
    test_input_demo_controls
    test_input_demo_fixture
    test_input_demo_recorder
    test_input_demo_result
    test_game_automate_input
    test_input_demo_replay
    test_input_demo_fp_environment
    test_input_demo_fp_unqualified
    test_input_demo_fp_fast
    test_args_defaults)

if(DXX_TEST_GAME STREQUAL "d2")
    list(
        APPEND
        DXX_HOST_TEST_TARGETS
        test_d1_pig_validation
        test_d2_ham_validation
        test_classic_demo_json
        test_bounded_rle
        test_escort_owner_policy
        test_escort_exit_policy
        test_escort_goal_policy
        test_thief_network_policy)
endif()

# These fixtures use standard assert; retain their checks in release packaging builds Keep
# production targets and the remaining test sources' explicit policies unchanged
foreach(test_target IN ITEMS test_android_gpu_policy test_android_axis_mailbox
                             test_net_udp_initial_sync_retry test_game_automate_input)
    if(MSVC)
        target_compile_options(${test_target} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${test_target} PRIVATE -UNDEBUG)
    endif()
endforeach()

foreach(test_target IN LISTS DXX_HOST_TEST_TARGETS)
    add_test(NAME ${test_target} COMMAND ${test_target})
    set_tests_properties(${test_target} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()

add_test(NAME test_guidebot_calculation_benchmark COMMAND test_guidebot_route_certifier --benchmark)
set_tests_properties(test_guidebot_calculation_benchmark PROPERTIES WORKING_DIRECTORY
                                                                    "${CMAKE_CURRENT_BINARY_DIR}")

add_executable(test_secret_area_liquids "${DXX_TEST_SHARED_SOURCE_DIR}/test_secret_area_liquids.c"
                                        "${DXX_TEST_SHARED_SOURCE_DIR}/secret_area_scan.c")
target_include_directories(test_secret_area_liquids PRIVATE "${DXX_TEST_SHARED_SOURCE_DIR}")
add_test(NAME secret_area_liquids COMMAND test_secret_area_liquids)
