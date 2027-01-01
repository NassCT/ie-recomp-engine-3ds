cmake_minimum_required(VERSION 3.24)
project(ie_recomp_3ds C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

# The C and C++ runtimes go inside the Windows program: a PC without Microsoft's "Visual C++ Redistributable"
# has no MSVCP140.dll or VCRUNTIME140.dll, and Windows then refuses to start it (tools/check_package.py checks it).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(CLOCKWORK_TESTS_ONLY "Build only standalone C++ unit tests (no SDL3 required)" OFF)

# The fibers guest threads and Level-5's tasks run on (runtime/src/kernel/fiber.cpp); MSVC has no
# inline assembly for x64, so its context switch is a MASM file.
set(FIBER_SOURCES runtime/src/kernel/fiber.cpp)
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    enable_language(ASM_MASM)
    list(APPEND FIBER_SOURCES runtime/src/kernel/fiber_win64.asm)
endif()

# No fused multiply-add: Clang makes them by default on ARM, and the renderer would no longer draw the
# same bits on every machine.
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()

if(NOT CLOCKWORK_TESTS_ONLY)

# Each game is its own executable: the shared runtime plus that game's recompiled code (the
# output of `recomp emit`, generated from the player's own dump; never committed). A game is
# built when its generated code is there. The launcher hands a dump to whichever one runs it.
# Each executable's folder is the cache variable <NAME>_GENERATED_DIR (the launcher's builder reads
# it): build/generated-<name>. One executable per region's release (see KNOWN_DUMPS in
# runtime/src/frontend/games.h), and one more, <name>_upd, for its code as updated (code_binary in
# runtime/src/frontend/handoff.h).
set(CLOCKWORK_EXECUTABLES
    "ie3_eur|Inazuma Eleven 3: Bomb Blast, Lightning Bolt and Team Ogre Attacks! (Europe)"
    "iego_eur|Inazuma Eleven GO: Light and Shadow (Europe)")
set(CLOCKWORK_GAMES "")
foreach(entry IN LISTS CLOCKWORK_EXECUTABLES)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 0 name)
    list(GET parts 1 what)
    string(TOUPPER "${name}" var)
    set(default_dir "${CMAKE_SOURCE_DIR}/build/generated-${name}")
    set(${var}_GENERATED_DIR "${default_dir}" CACHE PATH "Generated C for ${what} (the ${name} executable)")
    set(${var}_UPD_GENERATED_DIR "${CMAKE_SOURCE_DIR}/build/generated-${name}_upd" CACHE PATH
        "Generated C for ${what}, updated (the ${name}_upd executable)")
    list(APPEND CLOCKWORK_GAMES "${name}=${${var}_GENERATED_DIR}" "${name}_upd=${${var}_UPD_GENERATED_DIR}")
endforeach()

if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN) # windows.h's min/max macros break std::min
endif()

add_library(runtime OBJECT
    runtime/src/arm_ops.c
    runtime/src/audio/bcstm.cpp
    runtime/src/audio/dsp_hle.cpp
    runtime/src/audio/sad.cpp
    runtime/src/dump.cpp
    runtime/src/fault_report.cpp
    runtime/src/frontend/achievements.cpp
    runtime/src/frontend/autobuild.cpp
    runtime/src/game_code.cpp
    runtime/src/level5.cpp
    runtime/src/frontend/discord.cpp
    runtime/src/frontend/handoff.cpp
    runtime/src/frontend/ie_config.cpp
    runtime/src/frontend/ie3_save.cpp
    runtime/src/game/button_play.cpp
    runtime/src/game/match_ai.cpp
    runtime/src/game/match_legend.cpp
    runtime/src/game/music_volume.cpp
    runtime/src/game/match_duel.cpp
    runtime/src/game/button_play_hook.cpp
    runtime/src/game/match_view.cpp
    runtime/src/game/match_hide.cpp
    runtime/src/game/cartridge_names.cpp
    runtime/src/game/cartridge_names_file.cpp
    runtime/src/frontend/match_hud.cpp
    runtime/src/game/dialogue_view.cpp
    runtime/src/game/dialogue_view_hook.cpp
    runtime/src/game/capsule_page.cpp
    runtime/src/game/transfer_page.cpp
    runtime/src/game/join_page.cpp
    runtime/src/game/lineup_page.cpp
    runtime/src/game/friendly_page.cpp
    runtime/src/game/map_page.cpp
    runtime/src/game/name_page.cpp
    runtime/src/game/cartridge_files.cpp
    runtime/src/game/packed_files.cpp
    runtime/src/game/roster.cpp
    runtime/src/game/units.cpp
    runtime/src/game/outlines.cpp
    runtime/src/game/portrait.cpp
    runtime/src/game/native_page.cpp
    runtime/src/game/team_page.cpp
    runtime/src/game/techniques_page.cpp
    runtime/src/game/binder_page.cpp
    runtime/src/game/index_page.cpp
    runtime/src/game/blog_page.cpp
    runtime/src/game/records_page.cpp
    runtime/src/game/help_page.cpp
    runtime/src/game/relations_page.cpp
    runtime/src/game/shirts_page.cpp
    runtime/src/game/tournament_page.cpp
    runtime/src/game/train_page.cpp
    runtime/src/game/save_page.cpp
    runtime/src/game/shop_page.cpp
    runtime/src/game/items_page.cpp
    runtime/src/game/equipment_page.cpp
    runtime/src/game/formation_page.cpp
    runtime/src/game/field_menu.cpp
    runtime/src/game/game_settings.cpp
    runtime/src/game/closed_services.cpp
    runtime/src/game/link_plus.cpp
    runtime/src/game/one_eye.cpp
    runtime/src/game/screen_wait.cpp
    runtime/src/game/wide_field.cpp
    runtime/src/game/go_walk.cpp
    runtime/src/game/ground_marks_hook.cpp
    runtime/src/game/pages.cpp
    runtime/src/game/hidden_sprites.cpp
    runtime/src/game/control_words.cpp
    runtime/src/game/save_file.cpp
    runtime/src/game/save_store.cpp
    runtime/src/game/save_vault.cpp
    runtime/src/frontend/launcher.cpp
    runtime/src/frontend/menu_music.cpp
    runtime/src/frontend/pause_menu.cpp
    runtime/src/frontend/control_art.cpp
    runtime/src/frontend/proc_exec.cpp
    runtime/src/frontend/saves.cpp
    runtime/src/frontend/sdl.cpp
    runtime/src/frontend/on_screen.cpp
    runtime/src/frontend/goal_replay.cpp
    runtime/src/frontend/speedrun.cpp
    runtime/src/frontend/speedrun_run.cpp
    runtime/src/frontend/speedrun_game.cpp
    runtime/src/frontend/session.cpp
    runtime/src/frontend/settings.cpp
    runtime/src/frontend/ui/ui_lang.cpp
    runtime/src/hle/apt.cpp
    runtime/src/hle/cecd.cpp
    runtime/src/hle/cfg.cpp
    runtime/src/hle/cro.cpp
    runtime/src/hle/dsp.cpp
    runtime/src/hle/err.cpp
    runtime/src/hle/frd.cpp
    runtime/src/hle/fs.cpp
    runtime/src/hle/gsp.cpp
    runtime/src/hle/hid.cpp
    runtime/src/hle/ldr_ro.cpp
    runtime/src/hle/offline.cpp
    runtime/src/hle/ptm.cpp
    runtime/src/hle/service.cpp
    runtime/src/hle/shared_font.cpp
    runtime/src/hle/soc.cpp
    runtime/src/hle/srv.cpp
    runtime/src/hle/stubs.cpp
    runtime/src/hle/task.cpp
    runtime/src/hle/uds.cpp
    runtime/src/hle/y2r.cpp
    ${FIBER_SOURCES}
    runtime/src/kernel/kernel.cpp
    runtime/src/kernel/svc.cpp
    runtime/src/loader.cpp
    runtime/src/log.cpp
    runtime/src/main.cpp
    runtime/src/memory.cpp
    runtime/src/mods.cpp
    runtime/src/platform.cpp
    runtime/src/resume_file.cpp
    runtime/src/savestate.cpp
    runtime/src/video/gpu/gpu.cpp
    runtime/src/video/letters.cpp
    runtime/src/video/lighting.cpp
    runtime/src/video/pica.cpp
    runtime/src/video/picture_labels.cpp
    runtime/src/video/picture_lines.cpp
    runtime/src/video/pitch_marks.cpp
    runtime/src/video/soft_shadows.cpp
    runtime/src/video/picture_words.cpp
    runtime/src/video/gx_capture.cpp
    runtime/src/video/clean_pictures.cpp
    runtime/src/video/raster.cpp
    runtime/src/video/shader.cpp
    runtime/src/video/texture.cpp
    runtime/src/video/transfer.cpp
    runtime/src/video/redraw.cpp
    runtime/src/video/upscale.cpp
    runtime/src/video/widescreen.cpp
    runtime/src/video/post/post.cpp
)
target_include_directories(runtime PUBLIC runtime/src runtime/include)

# Dear ImGui (launcher UI), vendored
add_library(imgui STATIC
    runtime/third_party/imgui/imgui.cpp
    runtime/third_party/imgui/imgui_draw.cpp
    runtime/third_party/imgui/imgui_tables.cpp
    runtime/third_party/imgui/imgui_widgets.cpp
    runtime/third_party/imgui/backends/imgui_impl_sdl3.cpp
    runtime/third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp
)
target_include_directories(imgui PUBLIC runtime/third_party/imgui runtime/third_party/imgui/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)
target_link_libraries(runtime PUBLIC imgui)
find_package(Threads REQUIRED)
find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3)
target_link_libraries(runtime PUBLIC Threads::Threads SDL3::SDL3)
if(WIN32)
    target_link_libraries(runtime PUBLIC gdi32 user32) # frontend/on_screen.cpp
endif()
# the version the session log's start line shows when no version.txt is near the executable (the
# launcher runs a copy of clockwork from its game folder)
file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" CLOCKWORK_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")
target_compile_definitions(runtime PRIVATE CLOCKWORK_VERSION="${CLOCKWORK_VERSION}")
# and the commit it was built from (as of the last configuration), for the same line
execute_process(COMMAND git rev-parse --short=8 HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE CLOCKWORK_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE CLOCKWORK_NO_COMMIT)
if(CLOCKWORK_NO_COMMIT EQUAL 0)
    set_source_files_properties(runtime/src/frontend/sdl.cpp PROPERTIES COMPILE_DEFINITIONS CLOCKWORK_COMMIT="${CLOCKWORK_COMMIT}")
endif()
if(MSVC)
    target_compile_options(runtime PRIVATE /W4 /utf-8)
else()
    target_compile_options(runtime PRIVATE -Wall -Wextra)
    target_link_libraries(runtime PUBLIC m)
endif()

# Recompiled game code. VFP multiply-accumulate rounds the product separately, so no FMA
# contraction; wrapping signed arithmetic matches the ARM instructions it came from.
set(built_games "")
foreach(entry IN LISTS CLOCKWORK_GAMES)
    string(REPLACE "=" ";" parts "${entry}")
    list(GET parts 0 name)
    list(GET parts 1 dir)
    file(GLOB sources CONFIGURE_DEPENDS "${dir}/*.c")
    if(NOT sources)
        continue()
    endif()
    add_library(${name}_code OBJECT ${sources})
    target_include_directories(${name}_code PUBLIC runtime/include ${dir})
    if(MSVC)
        if(CMAKE_C_COMPILER_ID MATCHES "Clang")
            target_compile_options(${name}_code PRIVATE /fp:precise /clang:-ffp-contract=off /clang:-fwrapv /w)
        else()
            # MSVC has no -fwrapv flag; /fp:precise /fp:contract- disables FMA contraction while
            # MSVC preserves two's-complement wrapping for signed arithmetic.
            target_compile_options(${name}_code PRIVATE /fp:precise /fp:contract- /w)
        endif()
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(${name}_code PRIVATE -ffp-contract=off -fwrapv -w)
    endif()
    # its CRO modules' code (cro_lookup.c, from recomp emit; older generated folders have none)
    if(EXISTS "${dir}/cro_lookup.c")
        set(cro_modules "recomp_cro_modules")
        set(cro_count "&recomp_cro_module_count")
    else()
        set(cro_modules "0")
        set(cro_count "0")
    endif()
    # which executable this is, for handing dumps to the right one, and its code
    file(WRITE "${CMAKE_BINARY_DIR}/${name}_binary.c"
         "/* generated by CMakeLists.txt */\n#include \"recomp.h\"\n"
         "const char *const clockwork_binary = \"${name}\";\n"
         "const RecompEntry *const clockwork_linked_functions = recomp_functions;\n"
         "const size_t *const clockwork_linked_function_count = &recomp_function_count;\n"
         "const RecompModule *const clockwork_linked_cro_modules = ${cro_modules};\n"
         "const size_t *const clockwork_linked_cro_module_count = ${cro_count};\n")
    add_executable(${name} "${CMAKE_BINARY_DIR}/${name}_binary.c")
    target_link_libraries(${name} PRIVATE runtime ${name}_code)
    if(WIN32)
        set_target_properties(${name} PROPERTIES WIN32_EXECUTABLE TRUE)
        if(MSVC)
            target_link_options(${name} PRIVATE /ENTRY:mainCRTStartup)
        elseif(MINGW)
            target_link_options(${name} PRIVATE -Wl,-e,mainCRTStartup)
        endif()
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/config/ie3_eur/achievements/achievements.json")
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/config/ie3_eur/achievements"
                "$<TARGET_FILE_DIR:${name}>/achievements")
    endif()
    list(APPEND built_games ${name})
endforeach()
message(STATUS "Games: ${built_games}")

# The clockwork program: the launcher and runtime with no game in it. It plays the game modules
# the launcher builds from the player's dumps (see recomp_module.h), and is what a packaged release
# ships. The module's own sources (runtime/module/module.c, arm_ops.c, recomp*.h) go with it
file(WRITE "${CMAKE_BINARY_DIR}/clockwork_binary.c"
     "/* generated by CMakeLists.txt */\n#include \"recomp.h\"\n"
     "const char *const clockwork_binary = \"clockwork\";\n"
     "const RecompEntry *const clockwork_linked_functions = 0;\n"
     "const size_t *const clockwork_linked_function_count = 0;\n"
     "const RecompModule *const clockwork_linked_cro_modules = 0;\n"
     "const size_t *const clockwork_linked_cro_module_count = 0;\n")
# Android's signed application loads this game-free runtime through SDLActivity.
# Its launcher owns the paths and the process; Android cannot launch an unpacked
# desktop executable from the application's writable storage.
if(ANDROID)
    add_library(clockwork SHARED "${CMAKE_BINARY_DIR}/clockwork_binary.c")
    set_target_properties(clockwork PROPERTIES OUTPUT_NAME ie_recomp_3ds_host)
else()
    add_executable(clockwork "${CMAKE_BINARY_DIR}/clockwork_binary.c")
endif()
target_include_directories(clockwork PRIVATE runtime/include)
target_link_libraries(clockwork PRIVATE runtime)
if(WIN32)
    set_target_properties(clockwork PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
        target_link_options(clockwork PRIVATE /ENTRY:mainCRTStartup)
    elseif(MINGW)
        target_link_options(clockwork PRIVATE -Wl,-e,mainCRTStartup)
    endif()
endif()
if(MSVC)
    target_sources(clockwork PRIVATE runtime/src/clockwork.manifest)
endif()
if(APPLE)
    # SDL3 is looked for beside the program (the launcher's game folder), then in the kit's lib/
    set_target_properties(clockwork PROPERTIES BUILD_WITH_INSTALL_RPATH ON
        INSTALL_RPATH "@executable_path;@executable_path/../lib")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/config/ie3_eur/achievements/achievements.json")
    add_custom_command(TARGET clockwork POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/config/ie3_eur/achievements"
            "$<TARGET_FILE_DIR:clockwork>/achievements")
endif()
endif() # NOT CLOCKWORK_TESTS_ONLY

enable_testing()
if(NOT WIN32)
    # guest memory on the system's own pages, then on 16 KiB ones (Apple silicon's)
    add_executable(test_host_pages runtime/tests/test_host_pages.cpp runtime/src/memory.cpp)
    target_include_directories(test_host_pages PRIVATE runtime/src runtime/include)
    target_compile_options(test_host_pages PRIVATE -Wall -Wextra)
    add_test(NAME test_host_pages COMMAND test_host_pages)
    add_test(NAME test_host_pages_16k COMMAND test_host_pages)
    set_tests_properties(test_host_pages_16k PROPERTIES ENVIRONMENT "NTR_HOST_PAGE=16384")
endif()
add_executable(test_weather runtime/tests/test_weather.cpp)
target_include_directories(test_weather PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_weather PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_weather PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME test_weather COMMAND test_weather)
add_executable(test_picture_hold runtime/tests/test_picture_hold.cpp)
target_include_directories(test_picture_hold PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_picture_hold PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_picture_hold PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME test_picture_hold COMMAND test_picture_hold)
add_executable(test_weather_volume runtime/tests/test_weather_volume.cpp)
target_include_directories(test_weather_volume PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_weather_volume PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_weather_volume PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME test_weather_volume COMMAND test_weather_volume)

add_executable(test_weather_sound runtime/tests/test_weather_sound.cpp)
target_include_directories(test_weather_sound PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_weather_sound PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_weather_sound PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME test_weather_sound COMMAND test_weather_sound)

add_executable(test_daylight runtime/tests/test_daylight.cpp)
target_include_directories(test_daylight PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_daylight PRIVATE /W4 /UNDEBUG)
else()
    target_compile_options(test_daylight PRIVATE -Wall -Wextra -UNDEBUG)
endif()
add_test(NAME test_daylight COMMAND test_daylight)

add_executable(test_ie_config
    runtime/tests/test_ie_config.cpp
    runtime/src/frontend/ie_config.cpp
)
target_include_directories(test_ie_config PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_ie_config PRIVATE /W4)
else()
    target_compile_options(test_ie_config PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_ie_config COMMAND test_ie_config)

add_executable(test_audio_bcstm
    runtime/tests/test_audio_bcstm.cpp
    runtime/src/audio/bcstm.cpp
)
target_include_directories(test_audio_bcstm PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_audio_bcstm PRIVATE /W4)
else()
    target_compile_options(test_audio_bcstm PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_audio_bcstm COMMAND test_audio_bcstm)

add_executable(test_shared_font
    runtime/tests/test_shared_font.cpp
    runtime/src/hle/shared_font.cpp
)
target_include_directories(test_shared_font PRIVATE runtime/src runtime/third_party/imgui)
if(MSVC)
    target_compile_options(test_shared_font PRIVATE /W4)
else()
    target_compile_options(test_shared_font PRIVATE -Wall -Wextra)
    target_link_libraries(test_shared_font PRIVATE m)
endif()
add_test(NAME test_shared_font COMMAND test_shared_font)

add_executable(test_audio_pacer
    runtime/tests/test_audio_pacer.cpp
)
target_include_directories(test_audio_pacer PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_audio_pacer PRIVATE /W4)
else()
    target_compile_options(test_audio_pacer PRIVATE -Wall -Wextra)
    target_link_libraries(test_audio_pacer PRIVATE m)
endif()
add_test(NAME test_audio_pacer COMMAND test_audio_pacer)

add_executable(test_sound_stretch
    runtime/tests/test_sound_stretch.cpp
)
target_include_directories(test_sound_stretch PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_sound_stretch PRIVATE /W4)
else()
    target_compile_options(test_sound_stretch PRIVATE -Wall -Wextra)
    target_link_libraries(test_sound_stretch PRIVATE m)
endif()
add_test(NAME test_sound_stretch COMMAND test_sound_stretch)

add_executable(test_linear_alloc
    runtime/tests/test_linear_alloc.cpp
)
target_include_directories(test_linear_alloc PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_linear_alloc PRIVATE /W4)
else()
    target_compile_options(test_linear_alloc PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_linear_alloc COMMAND test_linear_alloc)

find_package(Threads REQUIRED)
add_executable(test_kernel_fs
    runtime/tests/test_kernel_fs.cpp
    runtime/src/memory.cpp
    ${FIBER_SOURCES}
    runtime/src/kernel/kernel.cpp
    runtime/src/kernel/svc.cpp
    runtime/src/hle/apt.cpp
    runtime/src/hle/fs.cpp
    runtime/src/hle/task.cpp
    runtime/src/frontend/ie3_save.cpp
    runtime/src/game/save_file.cpp
    runtime/src/game/screen_wait.cpp
    runtime/src/game/save_store.cpp
    runtime/src/game/save_vault.cpp
)
target_include_directories(test_kernel_fs PRIVATE runtime/src runtime/include)
target_compile_definitions(test_kernel_fs PRIVATE CLOCKWORK_NO_SDL)
target_link_libraries(test_kernel_fs PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_kernel_fs PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_kernel_fs PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_kernel_fs PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_kernel_fs COMMAND test_kernel_fs)

add_executable(test_resume_file runtime/tests/test_resume_file.cpp runtime/src/resume_file.cpp)
target_include_directories(test_resume_file PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_resume_file PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_resume_file PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_resume_file COMMAND test_resume_file)

add_executable(test_video_cro
    runtime/tests/test_video_cro.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/hle/cro.cpp
    runtime/src/hle/ldr_ro.cpp
    runtime/src/hle/task.cpp
    ${FIBER_SOURCES}
    runtime/src/hle/y2r.cpp
    runtime/src/hle/gsp.cpp
    runtime/src/video/lighting.cpp
    runtime/src/video/pica.cpp
    runtime/src/video/pitch_marks.cpp
    runtime/src/video/soft_shadows.cpp
    runtime/src/video/gx_capture.cpp
    runtime/src/video/transfer.cpp
    runtime/src/video/shader.cpp
    runtime/src/video/texture.cpp
    runtime/src/game/control_words.cpp
    runtime/src/video/clean_pictures.cpp
    runtime/src/video/raster.cpp
)
target_include_directories(test_video_cro PRIVATE runtime/src runtime/include)
target_link_libraries(test_video_cro PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_video_cro PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_video_cro PRIVATE /W4)
else()
    target_compile_options(test_video_cro PRIVATE -Wall -Wextra)
    target_link_libraries(test_video_cro PRIVATE m)
endif()
add_test(NAME test_video_cro COMMAND test_video_cro)

add_executable(test_wave4_hle
    runtime/tests/test_wave4_hle.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/dump.cpp
    runtime/src/level5.cpp
    runtime/src/hle/apt.cpp
    runtime/src/hle/cfg.cpp
    runtime/src/hle/frd.cpp
    runtime/src/hle/shared_font.cpp
    runtime/src/hle/hid.cpp
    runtime/src/game/go_walk.cpp
    runtime/src/hle/dsp.cpp
    runtime/src/audio/dsp_hle.cpp
)
target_include_directories(test_wave4_hle PRIVATE runtime/src runtime/include runtime/third_party/imgui)
target_compile_definitions(test_wave4_hle PRIVATE CLOCKWORK_NO_SDL)
target_link_libraries(test_wave4_hle PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_wave4_hle PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_wave4_hle PRIVATE /W4)
else()
    target_compile_options(test_wave4_hle PRIVATE -Wall -Wextra)
    target_link_libraries(test_wave4_hle PRIVATE m)
endif()
add_test(NAME test_wave4_hle COMMAND test_wave4_hle)

add_executable(test_res_auto
    runtime/tests/test_res_auto.cpp
)
target_include_directories(test_res_auto PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_res_auto PRIVATE /W4)
else()
    target_compile_options(test_res_auto PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_res_auto COMMAND test_res_auto)

add_executable(test_sky_effort
    runtime/tests/test_sky_effort.cpp
)
target_include_directories(test_sky_effort PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_sky_effort PRIVATE /W4)
else()
    target_compile_options(test_sky_effort PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_sky_effort COMMAND test_sky_effort)

add_executable(test_proc_exec
    runtime/tests/test_proc_exec.cpp
    runtime/src/frontend/proc_exec.cpp
)
target_include_directories(test_proc_exec PRIVATE runtime/src)
target_link_libraries(test_proc_exec PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_proc_exec PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_proc_exec PRIVATE /W4)
else()
    target_compile_options(test_proc_exec PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_proc_exec COMMAND test_proc_exec)

add_executable(test_screen_layout
    runtime/tests/test_screen_layout.cpp
)
target_include_directories(test_screen_layout PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_screen_layout PRIVATE /W4)
else()
    target_compile_options(test_screen_layout PRIVATE -Wall -Wextra)
    target_link_libraries(test_screen_layout PRIVATE m)
endif()
add_test(NAME test_screen_layout COMMAND test_screen_layout)

add_executable(test_match_marker_geometry runtime/tests/test_match_marker_geometry.cpp)
target_include_directories(test_match_marker_geometry PRIVATE runtime/src)
add_test(NAME test_match_marker_geometry COMMAND test_match_marker_geometry)

add_executable(test_sound_levels runtime/tests/test_sound_levels.cpp)
target_include_directories(test_sound_levels PRIVATE runtime/src)
add_test(NAME test_sound_levels COMMAND test_sound_levels)

add_executable(test_picture_fade runtime/tests/test_picture_fade.cpp)
target_include_directories(test_picture_fade PRIVATE runtime/src)
add_test(NAME test_picture_fade COMMAND test_picture_fade)

add_executable(test_phone_words runtime/tests/test_phone_words.cpp)
target_include_directories(test_phone_words PRIVATE runtime/src)
add_test(NAME test_phone_words COMMAND test_phone_words)

add_executable(test_phone_controls runtime/tests/test_phone_controls.cpp)
target_include_directories(test_phone_controls PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_phone_controls PRIVATE /W4)
else()
    target_compile_options(test_phone_controls PRIVATE -Wall -Wextra)
    target_link_libraries(test_phone_controls PRIVATE m)
endif()
add_test(NAME test_phone_controls COMMAND test_phone_controls)

add_executable(test_stylus_cursor
    runtime/tests/test_stylus_cursor.cpp
)
target_include_directories(test_stylus_cursor PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_stylus_cursor PRIVATE /W4)
else()
    target_compile_options(test_stylus_cursor PRIVATE -Wall -Wextra)
    target_link_libraries(test_stylus_cursor PRIVATE m)
endif()
add_test(NAME test_stylus_cursor COMMAND test_stylus_cursor)

add_executable(test_pad_holds
    runtime/tests/test_pad_holds.cpp
)
target_include_directories(test_pad_holds PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_pad_holds PRIVATE /W4)
else()
    target_compile_options(test_pad_holds PRIVATE -Wall -Wextra)
    target_link_libraries(test_pad_holds PRIVATE m)
endif()
add_test(NAME test_pad_holds COMMAND test_pad_holds)

add_executable(test_rumble
    runtime/tests/test_rumble.cpp
)
target_include_directories(test_rumble PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_rumble PRIVATE /W4)
else()
    target_compile_options(test_rumble PRIVATE -Wall -Wextra)
    target_link_libraries(test_rumble PRIVATE m)
endif()
add_test(NAME test_rumble COMMAND test_rumble)

add_executable(test_perf_warning
    runtime/tests/test_perf_warning.cpp
)
target_include_directories(test_perf_warning PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_perf_warning PRIVATE /W4)
else()
    target_compile_options(test_perf_warning PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_perf_warning COMMAND test_perf_warning)

add_executable(test_session
    runtime/tests/test_session.cpp
    runtime/src/frontend/session.cpp
    runtime/src/log.cpp
)
target_include_directories(test_session PRIVATE runtime/src runtime/include)
target_link_libraries(test_session PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_session PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_session PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_session PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_session COMMAND test_session)

# crashes itself in every way, in child processes, and reads what the session log kept
add_executable(test_fault_report
    runtime/tests/test_fault_report.cpp
    runtime/src/fault_report.cpp
    runtime/src/frontend/proc_exec.cpp
    runtime/src/frontend/session.cpp
    ${FIBER_SOURCES}
    runtime/src/log.cpp
)
target_include_directories(test_fault_report PRIVATE runtime/src runtime/include)
target_link_libraries(test_fault_report PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
    target_compile_definitions(test_fault_report PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_fault_report PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_fault_report PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_fault_report COMMAND test_fault_report)

add_executable(test_controls_diagram
    runtime/tests/test_controls_diagram.cpp
)
target_include_directories(test_controls_diagram PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_controls_diagram PRIVATE /W4)
else()
    target_compile_options(test_controls_diagram PRIVATE -Wall -Wextra)
    target_link_libraries(test_controls_diagram PRIVATE m)
endif()
add_test(NAME test_controls_diagram COMMAND test_controls_diagram)

add_executable(test_nav_ring
    runtime/tests/test_nav_ring.cpp
)
target_include_directories(test_nav_ring PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_nav_ring PRIVATE /W4)
else()
    target_compile_options(test_nav_ring PRIVATE -Wall -Wextra)
    target_link_libraries(test_nav_ring PRIVATE m)
endif()
add_test(NAME test_nav_ring COMMAND test_nav_ring)

add_executable(test_text_lines
    runtime/tests/test_text_lines.cpp
)
target_include_directories(test_text_lines PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_text_lines PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_text_lines PRIVATE -Wall -Wextra)
    target_link_libraries(test_text_lines PRIVATE m)
endif()
add_test(NAME test_text_lines COMMAND test_text_lines)

add_executable(test_display_preview
    runtime/tests/test_display_preview.cpp
)
target_include_directories(test_display_preview PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_display_preview PRIVATE /W4)
else()
    target_compile_options(test_display_preview PRIVATE -Wall -Wextra)
    target_link_libraries(test_display_preview PRIVATE m)
endif()
add_test(NAME test_display_preview COMMAND test_display_preview)

add_executable(test_ui_lang
    runtime/tests/test_ui_lang.cpp
    runtime/src/frontend/ui/ui_lang.cpp
)
target_include_directories(test_ui_lang PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_ui_lang PRIVATE /W4)
else()
    target_compile_options(test_ui_lang PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_ui_lang COMMAND test_ui_lang)

add_executable(test_savestate_codec
    runtime/tests/test_savestate_codec.cpp
)
target_include_directories(test_savestate_codec PRIVATE runtime/src)
target_link_libraries(test_savestate_codec PRIVATE Threads::Threads)
if(MSVC)
    target_compile_options(test_savestate_codec PRIVATE /W4)
else()
    target_compile_options(test_savestate_codec PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_savestate_codec COMMAND test_savestate_codec)

add_executable(test_rewind_memory runtime/tests/test_rewind_memory.cpp)
target_include_directories(test_rewind_memory PRIVATE runtime/src)
add_test(NAME test_rewind_memory COMMAND test_rewind_memory)

add_executable(test_task_fiber
    runtime/tests/test_task_fiber.cpp
    runtime/src/hle/task.cpp
    ${FIBER_SOURCES}
    runtime/src/memory.cpp
    runtime/src/log.cpp
)
target_include_directories(test_task_fiber PRIVATE runtime/src runtime/include)
target_link_libraries(test_task_fiber PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_task_fiber PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_task_fiber PRIVATE /W4)
else()
    target_compile_options(test_task_fiber PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_task_fiber COMMAND test_task_fiber)

add_executable(test_discord_rpc
    runtime/tests/test_discord_rpc.cpp
    runtime/src/frontend/discord.cpp
    runtime/src/frontend/ie3_save.cpp
    runtime/src/frontend/ui/ui_lang.cpp
    runtime/src/hle/cro.cpp
    runtime/src/memory.cpp
    runtime/src/log.cpp
)
target_include_directories(test_discord_rpc PRIVATE runtime/src runtime/include)
target_compile_definitions(test_discord_rpc PRIVATE CLOCKWORK_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_discord_rpc PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_discord_rpc PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_discord_rpc PRIVATE /W4)
else()
    target_compile_options(test_discord_rpc PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_discord_rpc COMMAND test_discord_rpc)

add_executable(test_gpu_shader_select
    runtime/tests/test_gpu_shader_select.cpp
)
target_include_directories(test_gpu_shader_select PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_gpu_shader_select PRIVATE /W4)
else()
    target_compile_options(test_gpu_shader_select PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gpu_shader_select COMMAND test_gpu_shader_select)

add_executable(test_gpu_in_flight runtime/tests/test_gpu_in_flight.cpp)
target_include_directories(test_gpu_in_flight PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_gpu_in_flight PRIVATE /W4)
else()
    target_compile_options(test_gpu_in_flight PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gpu_in_flight COMMAND test_gpu_in_flight)

add_executable(test_gpu_card_loss runtime/tests/test_gpu_card_loss.cpp)
target_include_directories(test_gpu_card_loss PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_gpu_card_loss PRIVATE /W4)
else()
    target_compile_options(test_gpu_card_loss PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gpu_card_loss COMMAND test_gpu_card_loss)

add_executable(test_gpu_pipelines_ahead runtime/tests/test_gpu_pipelines_ahead.cpp)
target_include_directories(test_gpu_pipelines_ahead PRIVATE runtime/src)
target_link_libraries(test_gpu_pipelines_ahead PRIVATE Threads::Threads)
if(MSVC)
    target_compile_options(test_gpu_pipelines_ahead PRIVATE /W4)
else()
    target_compile_options(test_gpu_pipelines_ahead PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gpu_pipelines_ahead COMMAND test_gpu_pipelines_ahead)

add_executable(test_gpu_self_test runtime/tests/test_gpu_self_test.cpp)
target_include_directories(test_gpu_self_test PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_gpu_self_test PRIVATE /W4)
else()
    target_compile_options(test_gpu_self_test PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gpu_self_test COMMAND test_gpu_self_test)

add_executable(test_smooth_clock runtime/tests/test_smooth_clock.cpp)
target_include_directories(test_smooth_clock PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_smooth_clock PRIVATE /W4)
else()
    target_compile_options(test_smooth_clock PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_smooth_clock COMMAND test_smooth_clock)

add_executable(test_pica_padded_targets
    runtime/tests/test_pica_padded_targets.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/video/lighting.cpp
    runtime/src/video/pica.cpp
    runtime/src/video/pitch_marks.cpp
    runtime/src/video/soft_shadows.cpp
    runtime/src/video/gx_capture.cpp
    runtime/src/video/transfer.cpp
    runtime/src/video/shader.cpp
    runtime/src/video/texture.cpp
    runtime/src/game/control_words.cpp
    runtime/src/video/clean_pictures.cpp
    runtime/src/video/raster.cpp
    runtime/src/video/widescreen.cpp
)
target_include_directories(test_pica_padded_targets PRIVATE runtime/src runtime/include)
target_compile_definitions(test_pica_padded_targets PRIVATE CLOCKWORK_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_pica_padded_targets PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_pica_padded_targets PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_pica_padded_targets PRIVATE /W4)
else()
    target_compile_options(test_pica_padded_targets PRIVATE -Wall -Wextra)
    target_link_libraries(test_pica_padded_targets PRIVATE m)
endif()
add_test(NAME test_pica_padded_targets COMMAND test_pica_padded_targets)

add_executable(test_soft_shadows
    runtime/tests/test_soft_shadows.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/video/lighting.cpp
    runtime/src/video/pica.cpp
    runtime/src/video/pitch_marks.cpp
    runtime/src/video/soft_shadows.cpp
    runtime/src/video/gx_capture.cpp
    runtime/src/video/transfer.cpp
    runtime/src/video/shader.cpp
    runtime/src/video/texture.cpp
    runtime/src/game/control_words.cpp
    runtime/src/video/clean_pictures.cpp
    runtime/src/video/raster.cpp
    runtime/src/video/widescreen.cpp
)
target_include_directories(test_soft_shadows PRIVATE runtime/src runtime/include)
target_compile_definitions(test_soft_shadows PRIVATE CLOCKWORK_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_soft_shadows PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_soft_shadows PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_soft_shadows PRIVATE /W4)
else()
    target_compile_options(test_soft_shadows PRIVATE -Wall -Wextra)
    target_link_libraries(test_soft_shadows PRIVATE m)
endif()
add_test(NAME test_soft_shadows COMMAND test_soft_shadows)

add_executable(test_second_window
    runtime/tests/test_second_window.cpp
    runtime/src/frontend/ie_config.cpp
)
target_include_directories(test_second_window PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_second_window PRIVATE /W4)
else()
    target_compile_options(test_second_window PRIVATE -Wall -Wextra)
    target_link_libraries(test_second_window PRIVATE m)
endif()
add_test(NAME test_second_window COMMAND test_second_window)

add_executable(test_benchmark
    runtime/tests/test_benchmark.cpp
)
target_include_directories(test_benchmark PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_benchmark PRIVATE /W4)
else()
    target_compile_options(test_benchmark PRIVATE -Wall -Wextra)
    target_link_libraries(test_benchmark PRIVATE m)
endif()
add_test(NAME test_benchmark COMMAND test_benchmark)

add_executable(test_comfort
    runtime/tests/test_comfort.cpp
    runtime/src/frontend/ie_config.cpp
)
target_include_directories(test_comfort PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_comfort PRIVATE /W4)
else()
    target_compile_options(test_comfort PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_comfort COMMAND test_comfort)

# accessibility filters (colour-vision correction, flash limiter), header-only
add_executable(test_accessibility runtime/tests/test_accessibility.cpp)
target_include_directories(test_accessibility PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_accessibility PRIVATE /W4)
else()
    target_compile_options(test_accessibility PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_accessibility COMMAND test_accessibility)

# photo mode's looks and the photo's picture, header-only
add_executable(test_photo_look runtime/tests/test_photo_look.cpp)
target_include_directories(test_photo_look PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_photo_look PRIVATE /W4)
else()
    target_compile_options(test_photo_look PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_photo_look COMMAND test_photo_look)

# photo mode's free camera (the math)
add_executable(test_photo_camera runtime/tests/test_photo_camera.cpp)
target_include_directories(test_photo_camera PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_photo_camera PRIVATE /W4)
else()
    target_compile_options(test_photo_camera PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_photo_camera COMMAND test_photo_camera)

add_executable(test_round_models runtime/tests/test_round_models.cpp)
target_include_directories(test_round_models PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_round_models PRIVATE /W4)
else()
    target_compile_options(test_round_models PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_round_models COMMAND test_round_models)

# the software renderer against its plain references; the second time with simd4.h's loops, as on a processor without SSE2
foreach(equiv test_pica_perf_equiv test_pica_perf_equiv_plain)
    add_executable(${equiv}
        runtime/tests/test_pica_perf_equiv.cpp
        runtime/src/log.cpp
        runtime/src/memory.cpp
        runtime/src/video/lighting.cpp
        runtime/src/video/pica.cpp
        runtime/src/video/pitch_marks.cpp
        runtime/src/video/soft_shadows.cpp
        runtime/src/video/gx_capture.cpp
        runtime/src/video/transfer.cpp
        runtime/src/video/shader.cpp
        runtime/src/video/texture.cpp
    runtime/src/game/control_words.cpp
        runtime/src/video/clean_pictures.cpp
        runtime/src/video/raster.cpp
        runtime/src/video/widescreen.cpp
    )
    target_include_directories(${equiv} PRIVATE runtime/src runtime/include)
    target_link_libraries(${equiv} PRIVATE Threads::Threads)
    if(WIN32)
        target_compile_definitions(${equiv} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
    if(MSVC)
        target_compile_options(${equiv} PRIVATE /W4)
    else()
        target_compile_options(${equiv} PRIVATE -Wall -Wextra)
        target_link_libraries(${equiv} PRIVATE m)
    endif()
    add_test(NAME ${equiv} COMMAND ${equiv})
endforeach()
target_compile_definitions(test_pica_perf_equiv_plain PRIVATE PICA_PLAIN_SIMD)

add_executable(test_simd4 runtime/tests/test_simd4.cpp runtime/tests/simd4_plain.cpp)
target_include_directories(test_simd4 PRIVATE runtime/src)
add_test(NAME test_simd4 COMMAND test_simd4)

# Draws a recording of the game's GPU work (docs/development/RENDERER-BENCH.md); built on request:
# cmake --build build --target bench_gx
add_executable(bench_gx EXCLUDE_FROM_ALL
    runtime/tests/bench_gx.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/video/lighting.cpp
    runtime/src/video/pica.cpp
    runtime/src/video/pitch_marks.cpp
    runtime/src/video/soft_shadows.cpp
    runtime/src/video/gx_capture.cpp
    runtime/src/video/transfer.cpp
    runtime/src/video/shader.cpp
    runtime/src/video/texture.cpp
    runtime/src/game/control_words.cpp
    runtime/src/video/clean_pictures.cpp
    runtime/src/video/raster.cpp
    runtime/src/video/widescreen.cpp
)
target_include_directories(bench_gx PRIVATE runtime/src runtime/include)
target_link_libraries(bench_gx PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(bench_gx PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

add_executable(test_achievements
    runtime/tests/test_achievements.cpp
    runtime/src/log.cpp
    runtime/src/frontend/achievements.cpp
    runtime/src/frontend/ie3_save.cpp
)
target_include_directories(test_achievements PRIVATE runtime/src runtime/include)
target_compile_definitions(test_achievements PRIVATE CLOCKWORK_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(test_achievements PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_achievements PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_achievements PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_achievements PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_achievements COMMAND test_achievements)

add_executable(test_ie3_save
    runtime/tests/test_ie3_save.cpp
    runtime/src/frontend/ie3_save.cpp
)
target_include_directories(test_ie3_save PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_ie3_save PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_ie3_save PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_ie3_save COMMAND test_ie3_save)

# the project's own save file (.iesave) and the two files kept on the disk
add_executable(test_save_file
    runtime/tests/test_save_file.cpp
    runtime/src/frontend/ie3_save.cpp
    runtime/src/game/save_file.cpp
    runtime/src/game/save_vault.cpp
)
target_include_directories(test_save_file PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_save_file PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_save_file PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_save_file PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_save_file COMMAND test_save_file ${CMAKE_BINARY_DIR}/test-save-file)

# the player's controls in the game's words and pictures
add_executable(test_control_words
    runtime/tests/test_control_words.cpp
    runtime/src/game/control_words.cpp
    runtime/third_party/imgui/imgui.cpp
    runtime/third_party/imgui/imgui_draw.cpp
    runtime/third_party/imgui/imgui_tables.cpp
    runtime/third_party/imgui/imgui_widgets.cpp
)
target_include_directories(test_control_words PRIVATE runtime/src runtime/third_party/imgui)
if(WIN32)
    target_compile_definitions(test_control_words PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_control_words PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_control_words PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_control_words COMMAND test_control_words)

# the game's pictures drawn again larger
add_executable(test_redraw runtime/tests/test_redraw.cpp runtime/src/video/redraw.cpp)
target_include_directories(test_redraw PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_redraw PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_redraw PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_redraw COMMAND test_redraw)
add_executable(test_letters runtime/tests/test_letters.cpp runtime/src/video/letters.cpp runtime/src/video/picture_words.cpp
    runtime/src/video/picture_lines.cpp runtime/src/video/picture_labels.cpp)
target_include_directories(test_letters PRIVATE runtime/src runtime/third_party/imgui)
if(MSVC)
    target_compile_options(test_letters PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_letters PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_letters COMMAND test_letters)

# IE3 command capability metadata, without the runtime or a cartridge
add_executable(test_technique_sign runtime/tests/test_technique_sign.cpp)
target_include_directories(test_technique_sign PRIVATE runtime/src)
add_test(NAME test_technique_sign COMMAND test_technique_sign)

# the match as our own display reads it, over a made-up memory
add_executable(test_match_view
    runtime/tests/test_match_view.cpp
    runtime/src/game/button_play.cpp
    runtime/src/game/match_ai.cpp
    runtime/src/game/match_legend.cpp
    runtime/src/game/match_view.cpp
    runtime/src/game/cartridge_names.cpp
    runtime/src/frontend/match_hud.cpp
    runtime/src/frontend/ie3_save.cpp
    runtime/src/frontend/ui/ui_lang.cpp
    runtime/third_party/imgui/imgui.cpp
    runtime/third_party/imgui/imgui_draw.cpp
    runtime/third_party/imgui/imgui_tables.cpp
    runtime/third_party/imgui/imgui_widgets.cpp
)
target_include_directories(test_match_view PRIVATE runtime/src runtime/third_party/imgui)
if(WIN32)
    target_compile_definitions(test_match_view PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_match_view PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_match_view PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_match_view COMMAND test_match_view)

# what the techniques leave on the pitch: the rules alone
add_executable(test_ground_marks runtime/tests/test_ground_marks.cpp)
target_include_directories(test_ground_marks PRIVATE runtime/src)
if(NOT MSVC)
    target_compile_options(test_ground_marks PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_ground_marks COMMAND test_ground_marks)

# the matches from the buttons: the logic, over a made-up memory
add_executable(test_button_play
    runtime/tests/test_button_play.cpp
    runtime/src/game/button_play.cpp
    runtime/src/game/match_ai.cpp
    runtime/src/game/match_legend.cpp
    runtime/src/game/music_volume.cpp
    runtime/src/game/match_duel.cpp
)
target_include_directories(test_button_play PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_button_play PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_button_play PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_button_play PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_button_play COMMAND test_button_play)

# the rivals' commands on Hard and Expert
add_executable(test_match_duel
    runtime/tests/test_match_duel.cpp
    runtime/src/game/match_duel.cpp
    runtime/src/game/match_legend.cpp
)
target_include_directories(test_match_duel PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_match_duel PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_match_duel PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_match_duel PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_match_duel COMMAND test_match_duel)

# the Players page: its rules, and the packed files its pictures come from
add_executable(test_team_rules
    runtime/tests/test_team_rules.cpp
    runtime/src/game/packed_files.cpp
)
target_include_directories(test_team_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_team_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_team_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_team_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_team_rules COMMAND test_team_rules)

# the boards of friendly matches: their rules
add_executable(test_friendly_rules
    runtime/tests/test_friendly_rules.cpp
)
target_include_directories(test_friendly_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_friendly_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_friendly_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_friendly_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_friendly_rules COMMAND test_friendly_rules)

# the entry of a name: its keys
add_executable(test_name_rules
    runtime/tests/test_name_rules.cpp
)
target_include_directories(test_name_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_name_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_name_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_name_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_name_rules COMMAND test_name_rules)

# the Items page: its rules
add_executable(test_items_rules
    runtime/tests/test_items_rules.cpp
)
target_include_directories(test_items_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_items_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_items_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_items_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_items_rules COMMAND test_items_rules)

# the Equipment page: its rules
add_executable(test_equipment_rules
    runtime/tests/test_equipment_rules.cpp
)
target_include_directories(test_equipment_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_equipment_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_equipment_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_equipment_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_equipment_rules COMMAND test_equipment_rules)

# the Formation page: its rules
add_executable(test_formation_rules
    runtime/tests/test_formation_rules.cpp
)
target_include_directories(test_formation_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_formation_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_formation_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_formation_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_formation_rules COMMAND test_formation_rules)

# the Techniques page: its rules
add_executable(test_techniques_rules
    runtime/tests/test_techniques_rules.cpp
)
target_include_directories(test_techniques_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_techniques_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_techniques_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_techniques_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_techniques_rules COMMAND test_techniques_rules)

# the Save page: its rules
add_executable(test_save_rules
    runtime/tests/test_save_rules.cpp
)
target_include_directories(test_save_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_save_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_save_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_save_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_save_rules COMMAND test_save_rules)

add_executable(test_shop_rules
    runtime/tests/test_shop_rules.cpp
)
target_include_directories(test_shop_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_shop_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_shop_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_shop_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_shop_rules COMMAND test_shop_rules)

add_executable(test_goal_hold
    runtime/tests/test_goal_hold.cpp
)
target_include_directories(test_goal_hold PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_goal_hold PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_goal_hold PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_goal_hold PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_goal_hold COMMAND test_goal_hold)

add_executable(test_train_rules
    runtime/tests/test_train_rules.cpp
)
target_include_directories(test_train_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_train_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_train_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_train_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_train_rules COMMAND test_train_rules)

add_executable(test_tournament_rules
    runtime/tests/test_tournament_rules.cpp
)
target_include_directories(test_tournament_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_tournament_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_tournament_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_tournament_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_tournament_rules COMMAND test_tournament_rules)

add_executable(test_help_rules
    runtime/tests/test_help_rules.cpp
)
target_include_directories(test_help_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_help_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_help_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_help_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_help_rules COMMAND test_help_rules)

add_executable(test_blog_rules
    runtime/tests/test_blog_rules.cpp
)
target_include_directories(test_blog_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_blog_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_blog_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_blog_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_blog_rules COMMAND test_blog_rules)

add_executable(test_index_rules
    runtime/tests/test_index_rules.cpp
)
target_include_directories(test_index_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_index_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_index_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_index_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_index_rules COMMAND test_index_rules)

add_executable(test_relations_rules
    runtime/tests/test_relations_rules.cpp
)
target_include_directories(test_relations_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_relations_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_relations_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_relations_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_relations_rules COMMAND test_relations_rules)

add_executable(test_binder_rules
    runtime/tests/test_binder_rules.cpp
)
target_include_directories(test_binder_rules PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_binder_rules PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_binder_rules PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_binder_rules PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_binder_rules COMMAND test_binder_rules)

# the field's menu: what a click is
add_executable(test_field_menu
    runtime/tests/test_field_menu.cpp
)
target_include_directories(test_field_menu PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_field_menu PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_field_menu PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_field_menu PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_field_menu COMMAND test_field_menu)

# the story's dialogue box: what is read of it, over a made-up memory
add_executable(test_dialogue_view
    runtime/tests/test_dialogue_view.cpp
    runtime/src/game/dialogue_view.cpp
)
target_include_directories(test_dialogue_view PRIVATE runtime/src)
if(WIN32)
    target_compile_definitions(test_dialogue_view PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_dialogue_view PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_dialogue_view PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_dialogue_view COMMAND test_dialogue_view)

add_executable(test_dsp_hle
    runtime/tests/test_dsp_hle.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/hle/dsp.cpp
    runtime/src/audio/dsp_hle.cpp
)
target_include_directories(test_dsp_hle PRIVATE runtime/src runtime/include)
target_link_libraries(test_dsp_hle PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_dsp_hle PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_dsp_hle PRIVATE /W4)
else()
    target_compile_options(test_dsp_hle PRIVATE -Wall -Wextra)
    target_link_libraries(test_dsp_hle PRIVATE m)
endif()
add_test(NAME test_dsp_hle COMMAND test_dsp_hle)

add_executable(test_gsp_irq
    runtime/tests/test_gsp_irq.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    runtime/src/hle/gsp.cpp
)
target_include_directories(test_gsp_irq PRIVATE runtime/src runtime/include)
target_link_libraries(test_gsp_irq PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_gsp_irq PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_gsp_irq PRIVATE /W4)
else()
    target_compile_options(test_gsp_irq PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gsp_irq COMMAND test_gsp_irq)

# two guest threads at the GPU's door, on the real kernel
add_executable(test_gx_threads
    runtime/tests/test_gx_threads.cpp
    runtime/src/log.cpp
    runtime/src/memory.cpp
    ${FIBER_SOURCES}
    runtime/src/kernel/kernel.cpp
    runtime/src/kernel/svc.cpp
    runtime/src/hle/gsp.cpp
    runtime/src/hle/task.cpp
)
target_include_directories(test_gx_threads PRIVATE runtime/src runtime/include)
target_link_libraries(test_gx_threads PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_gx_threads PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_gx_threads PRIVATE /W4)
else()
    target_compile_options(test_gx_threads PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_gx_threads COMMAND test_gx_threads)

# the speedrun timer and the match statistics (pure parts), as on the DS games
add_executable(test_speedrun
    runtime/tests/test_speedrun.cpp
    runtime/src/frontend/speedrun.cpp
    runtime/src/frontend/speedrun_run.cpp
)
target_include_directories(test_speedrun PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_speedrun PRIVATE /W4 /utf-8)
else()
    target_compile_options(test_speedrun PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_speedrun COMMAND test_speedrun)

add_executable(test_closed_services runtime/tests/test_closed_services.cpp)
target_include_directories(test_closed_services PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_closed_services PRIVATE /W4)
else()
    target_compile_options(test_closed_services PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_closed_services COMMAND test_closed_services)

add_executable(test_wide_field runtime/tests/test_wide_field.cpp)
target_include_directories(test_wide_field PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_wide_field PRIVATE /W4)
else()
    target_compile_options(test_wide_field PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_wide_field COMMAND test_wide_field)
add_executable(test_page_surround runtime/tests/test_page_surround.cpp)
target_include_directories(test_page_surround PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_page_surround PRIVATE /W4)
else()
    target_compile_options(test_page_surround PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_page_surround COMMAND test_page_surround)
add_executable(test_map_sides runtime/tests/test_map_sides.cpp)
if(MSVC)
    target_compile_options(test_map_sides PRIVATE /W4)
else()
    target_compile_options(test_map_sides PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_map_sides COMMAND test_map_sides)

add_executable(test_link_plus runtime/tests/test_link_plus.cpp)
target_include_directories(test_link_plus PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_link_plus PRIVATE /W4)
else()
    target_compile_options(test_link_plus PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_link_plus COMMAND test_link_plus)

add_executable(test_go runtime/tests/test_go.cpp)
target_include_directories(test_go PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_go PRIVATE /W4)
else()
    target_compile_options(test_go PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_go COMMAND test_go)

add_executable(test_level5
    runtime/tests/test_level5.cpp
    runtime/src/level5.cpp
)
target_include_directories(test_level5 PRIVATE runtime/src)
if(MSVC)
    target_compile_options(test_level5 PRIVATE /W4)
else()
    target_compile_options(test_level5 PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_level5 COMMAND test_level5)

add_executable(test_mods
    runtime/tests/test_mods.cpp
    runtime/src/audio/sad.cpp
    runtime/src/mods.cpp
    runtime/src/resume_file.cpp
    runtime/src/frontend/session.cpp
    runtime/src/frontend/ie_config.cpp
    runtime/src/dump.cpp
    runtime/src/level5.cpp
    runtime/src/platform.cpp
    runtime/src/log.cpp
)
target_include_directories(test_mods PRIVATE runtime/src runtime/include)
target_link_libraries(test_mods PRIVATE Threads::Threads)
if(WIN32)
    target_compile_definitions(test_mods PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(test_mods PRIVATE /W4)
else()
    target_compile_options(test_mods PRIVATE -Wall -Wextra)
endif()
add_test(NAME test_mods COMMAND test_mods)

# Exercise the exact Android descriptor path on POSIX without an APK, SDL,
# cartridge files or Android SDK. The desktop executable has no such option.
if(UNIX AND NOT ANDROID)
    add_executable(test_cartridge_fd
        runtime/tests/test_cartridge_fd.cpp
        runtime/src/dump.cpp
        runtime/src/level5.cpp
        runtime/src/log.cpp
    )
    target_include_directories(test_cartridge_fd PRIVATE runtime/src runtime/include)
    target_compile_definitions(test_cartridge_fd PRIVATE IE3_TEST_ANDROID_FD CLOCKWORK_NO_SDL)
    target_compile_options(test_cartridge_fd PRIVATE -Wall -Wextra)
    target_link_libraries(test_cartridge_fd PRIVATE Threads::Threads)
    add_test(NAME test_cartridge_fd COMMAND test_cartridge_fd)
endif()
