include_guard(GLOBAL)

include(${CMAKE_CURRENT_LIST_DIR}/dxx-game-targets.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/audio-tag-metadata-deps.cmake)

function(dxx_add_headless_target target main_source)
    set(options AUDIO_TAG_METADATA INCLUDE_GAME_DIR)
    set(multi_value_args GAME_SOURCES PRIVATE_DEFINITIONS PRIVATE_LIBRARIES)
    cmake_parse_arguments(PARSE_ARGV 2 arg "${options}" "" "${multi_value_args}")

    add_executable(
        ${target}
        ${arg_GAME_SOURCES}
        vers_id.c
        ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../android/app/src/main/cpp/headless/d2_headless_runtime.c
        ${main_source}
        ${DXX_SHARED_GAME_DIR}/input_demo_rng_mode.c
        ${DXX_INPUT_DEMO_SOURCES}
        ${DXX_SHARED_GAME_DIR}/hmp_android_shared.c
        ${DXX_SHARED_GAME_DIR}/midi_metadata.c
        ${DXX_SHARED_GAME_DIR}/midi_metadata_physfs.c)

    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PRIVATE ${arg_PRIVATE_DEFINITIONS} ${DXX_GAME_DEFINITIONS}
                                                 DXX_HEADLESS_CONSOLE=1)

    target_include_directories(${target} PUBLIC ${SDL_INCLUDE_DIR} ${PHYSFS_INCLUDE_DIR})
    if(arg_INCLUDE_GAME_DIR)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    endif()
    target_link_libraries(
        ${target}
        PRIVATE ${DXX_TARGET_PREFIX}2d
                ${DXX_TARGET_PREFIX}3d
                ${DXX_TARGET_PREFIX}arch_sdl
                ${DXX_TARGET_PREFIX}iff
                ${arg_PRIVATE_LIBRARIES}
                ${DXX_TARGET_PREFIX}maths
                ${DXX_TARGET_PREFIX}mem
                ${DXX_TARGET_PREFIX}texmap
                nlohmann_json::nlohmann_json
                ZLIB::ZLIB)
    if(arg_AUDIO_TAG_METADATA)
        dxx_audio_tag_apply(${target})
    endif()
    if(OPENGL)
        target_link_libraries(${target} PRIVATE ${DXX_TARGET_PREFIX}arch_ogl
                                                ${DXX_TARGET_PREFIX}xmodel)
    endif()
    target_link_libraries(${target} PRIVATE ${DXX_TARGET_PREFIX}misc)
    if(SDLMIXER)
        target_link_libraries(${target} PUBLIC ${SDL_MIXER_LIBRARIES})
    endif()
    if(UDP)
        dxx_add_udp_sources(${target})
    endif()
    target_link_libraries(${target} PRIVATE ${DXX_PLATFORM_LIBRARIES} PUBLIC ${DXX_GAME_LIBRARIES})
    dxx_input_demo_apply_codec_deps(${target})
    dxx_input_demo_apply_build_metadata(${target})
endfunction()
