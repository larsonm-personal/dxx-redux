include_guard(DIRECTORY)

include(${CMAKE_CURRENT_LIST_DIR}/input-demo-targets.cmake)

# Both the game and its headless targets are built in each engine's main directory
include(CheckTypeSize)
check_type_size("ssize_t" SIZEOF_SSIZE_T LANGUAGE C)
set(DXX_GAME_DEFINITIONS
    DXX_VERSION_MAJORi=${PROJECT_VERSION_MAJOR} DXX_VERSION_MINORi=${PROJECT_VERSION_MINOR}
    DXX_VERSION_MICROi=$<IF:$<BOOL:${PROJECT_VERSION_MICRO}>,${PROJECT_VERSION_MICRO},0>)
if(NOT "${SIZEOF_SSIZE_T}" STREQUAL "")
    list(APPEND DXX_GAME_DEFINITIONS HAVE_SSIZE_T=1)
endif()

set(DXX_PLATFORM_LIBRARIES)
if(WIN32)
    set(DXX_PLATFORM_LIBRARIES ${DXX_TARGET_PREFIX}arch_win32)
    list(APPEND EXTRA_LIBRARIES glu32 winmm ws2_32 dbghelp)
    # The MSVC address sanitizer uses the release CRT even in Debug
    if(MSVC AND NOT DXX_SANITIZERS)
        set(CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG} /NODEFAULTLIB:msvcrt.lib")
    endif()
elseif(APPLE)
    set(DXX_PLATFORM_LIBRARIES ${DXX_TARGET_PREFIX}arch_cocoa)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(DXX_PLATFORM_LIBRARIES ${DXX_TARGET_PREFIX}arch_x11)
    list(APPEND EXTRA_LIBRARIES X11)
endif()
if(NOT WIN32)
    list(APPEND EXTRA_LIBRARIES m)
endif()

find_package(SDL 1.2 REQUIRED)
find_package(PhysFS REQUIRED)
if(OPENGL)
    find_package(OpenGL REQUIRED)
    find_package(GLEW REQUIRED)
    list(APPEND EXTRA_LIBRARIES GLEW::GLEW)
endif()
if(PNG)
    find_package(PNG REQUIRED)
endif()
set(DXX_GAME_LIBRARIES ${OPENGL_LIBRARY} ${SDL_LIBRARY} ${SDL_MIXER_LIBRARY} ${PHYSFS_LIBRARY}
                       ${PNG_LIBRARY} ${EXTRA_LIBRARIES})

function(dxx_add_udp_sources target)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_sources(
        ${target}
        PRIVATE net_udp.c ${DXX_SHARED_GAME_DIR}/net/net_udp_android.c
                ${DXX_SHARED_GAME_DIR}/net/net_udp_reconnect_auth.c
                ${DXX_SHARED_GAME_DIR}/net/net_udp_p2p_proxy_shared.c)
    if(ANDROID)
        target_include_directories(${target} PRIVATE ${DXX_SHARED_GAME_DIR}/net)
        target_sources(
            ${target}
            PRIVATE ${DXX_SHARED_GAME_DIR}/net/auto_net.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_save.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_restore_choice.cpp
                    ${DXX_SHARED_GAME_DIR}/coop/coop_save_history.cpp
                    ${DXX_SHARED_GAME_DIR}/coop/coop_level_restart.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_warp.c
                    ${DXX_SHARED_GAME_DIR}/net/net_udp_android_autonet_shared.c)
    endif()
endfunction()

function(dxx_configure_windows_game target resource_name)
    set(resource "${PROJECT_SOURCE_DIR}/arch/win32/${resource_name}")
    target_sources(${target} PRIVATE "${resource}.ico" "${resource}.rc")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        # The manifest has to be included through the .rc for compatibility with MSYS. However MSVC
        # will automatically generate a manifest using this method - which will cause a collision -
        # so we need to tell it not to.
        target_link_options(${target} PRIVATE "/MANIFEST:NO")
        # Hot Reload requires incremental linking and conflicts with the address sanitizer
        if(NOT DXX_SANITIZERS AND NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
            target_link_options(${target} PRIVATE $<$<CONFIG:Debug>:/INCREMENTAL>)
            if(POLICY CMP0141)
                set_property(
                    TARGET ${target}
                    PROPERTY
                        MSVC_DEBUG_INFORMATION_FORMAT
                        "$<$<CONFIG:Debug>:EditAndContinue>$<$<CONFIG:RelWithDebInfo>:ProgramDatabase>"
                )
            else()
                target_compile_options(${target} PRIVATE $<$<CONFIG:Debug>:/ZI>)
            endif()
        endif()
    endif()

    set(runtime "$<TARGET_FILE_DIR:${target}>")
    set(debug_suffix "$<$<CONFIG:Debug>:d>")
    install(FILES "${runtime}/SDL.dll" "${runtime}/physfs.dll" "${runtime}/zlib${debug_suffix}1.dll"
            DESTINATION .)
    if(SDLMIXER)
        install(FILES "${runtime}/SDL_mixer.dll" DESTINATION .)
    endif()
    if(OPENGL)
        install(FILES "${runtime}/glew32${debug_suffix}.dll" DESTINATION .)
    endif()
    if(PNG)
        install(FILES "${runtime}/libpng16${debug_suffix}.dll" DESTINATION .)
    endif()
endfunction()

# Keep the engine-specific libraries (libmve for D2) in their original link order
function(dxx_configure_game_target target resource_name)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PUBLIC ${DXX_GAME_DEFINITIONS})
    if(OPENGL)
        target_link_libraries(${target} PRIVATE ${DXX_TARGET_PREFIX}arch_ogl
                                                ${DXX_TARGET_PREFIX}xmodel)
    endif()
    if(SDLMIXER)
        target_link_libraries(${target} PUBLIC ${SDL_MIXER_LIBRARIES})
    endif()
    dxx_input_demo_apply_build_metadata(${target})

    if(ANDROID)
        target_sources(
            ${target}
            PRIVATE ${DXX_SHARED_GAME_DIR}/coop/coop_host_migration.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_host_migration_policy.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_powerup_duplication.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_recovery.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_transition_policy.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_briefing.c
                    ${DXX_SHARED_GAME_DIR}/net/net_udp_join_wait.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_endgame.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_travel.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_campaign.c
                    ${DXX_SHARED_GAME_DIR}/coop/coop_world_visit.c
                    ${DXX_SHARED_GAME_DIR}/kconfig_android_shared.c
                    ${DXX_SHARED_GAME_DIR}/multi_save_transfer.c
                    ${DXX_SHARED_GAME_DIR}/state_android_shared.c
                    ${DXX_SHARED_GAME_DIR}/playsave_android_shared.c
                    ${DXX_SHARED_GAME_DIR}/playsave_layout.c
                    ${DXX_SHARED_GAME_DIR}/playsave_text.c
                    ${DXX_SHARED_GAME_DIR}/playsave_transaction.c)
    else()
        target_sources(${target} PRIVATE ${DXX_SHARED_GAME_DIR}/input_demo_rng_mode.c
                                         ${DXX_INPUT_DEMO_SOURCES})
        target_link_libraries(${target} PRIVATE nlohmann_json::nlohmann_json ZLIB::ZLIB)
        dxx_input_demo_apply_codec_deps(${target})
    endif()

    if(EDITOR)
        target_sources(${target} PRIVATE bmread.c)
        target_link_libraries(${target} PRIVATE ${DXX_TARGET_PREFIX}editor ${DXX_TARGET_PREFIX}ui)
    endif()
    if(UDP)
        dxx_add_udp_sources(${target})
    endif()
    if(WIN32)
        dxx_configure_windows_game(${target} ${resource_name})
    endif()

    target_include_directories(${target} PUBLIC ${SDL_INCLUDE_DIR} ${PHYSFS_INCLUDE_DIR})
    target_link_libraries(
        ${target}
        PRIVATE ${DXX_PLATFORM_LIBRARIES}
                ${DXX_TARGET_PREFIX}2d
                ${DXX_TARGET_PREFIX}3d
                ${DXX_TARGET_PREFIX}arch_sdl
                ${DXX_TARGET_PREFIX}iff
                ${ARGN}
                ${DXX_TARGET_PREFIX}maths
                ${DXX_TARGET_PREFIX}mem
                ${DXX_TARGET_PREFIX}misc
                ${DXX_TARGET_PREFIX}texmap
        PUBLIC ${DXX_GAME_LIBRARIES})
    target_sources(${target} PRIVATE vers_id.c)
endfunction()
