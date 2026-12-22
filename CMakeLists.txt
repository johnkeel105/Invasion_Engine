cmake_minimum_required(VERSION 3.16)
project(incoming VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(asc STATIC
    src/asc_reader.c
    src/asc_parse.c
    src/wdl.c
    src/odl.c
    src/mdl.c
)
target_include_directories(asc PUBLIC include)
target_compile_options(asc PRIVATE -Wall -Wextra)

add_library(vm STATIC
    src/cond.c
    src/object.c
    src/mdl_vm.c
    src/move.c
    src/operate.c
    src/projectile.c
    src/terrain.c
    src/player.c
    src/camera.c
    src/present.c
    src/env.c
    src/sound.c
    src/ian.c
    src/render.c
    src/level.c
    src/menu.c
    src/input.c
    src/demo.c
    src/fileio.c
    src/net.c
    src/snapshot.c
)
target_include_directories(vm PUBLIC include)
target_compile_options(vm PRIVATE -Wall -Wextra)
target_link_libraries(vm PUBLIC asc m)
if(WIN32)
    # Batch 17 Winsock port (src/net.c).
    target_link_libraries(vm PUBLIC ws2_32)
endif()

# Ogg music decode (batch 11): libvorbisfile when available,
# mirroring the GOG win32.dll shim's TrackNN.ogg playback.
# Without it the CD-track state still works, silently.
find_path(VORBISFILE_INCLUDE_DIR vorbis/vorbisfile.h)
find_library(VORBISFILE_LIBRARY vorbisfile)
if(VORBISFILE_INCLUDE_DIR AND VORBISFILE_LIBRARY)
    target_compile_definitions(vm PRIVATE HAVE_VORBISFILE)
    target_include_directories(vm PRIVATE
        ${VORBISFILE_INCLUDE_DIR})
    target_link_libraries(vm PUBLIC ${VORBISFILE_LIBRARY})
    message(STATUS "libvorbisfile: ${VORBISFILE_LIBRARY}")
else()
    message(STATUS "libvorbisfile not found: music silent")
endif()

add_executable(test_parse tests/test_parse.c)
target_link_libraries(test_parse PRIVATE asc)
target_compile_options(test_parse PRIVATE -Wall -Wextra)

add_executable(test_cond tests/test_cond.c)
target_link_libraries(test_cond PRIVATE vm)
target_compile_options(test_cond PRIVATE -Wall -Wextra)

add_executable(test_vm tests/test_vm.c)
target_link_libraries(test_vm PRIVATE vm)
target_compile_options(test_vm PRIVATE -Wall -Wextra)

add_executable(test_ian tests/test_ian.c)
target_link_libraries(test_ian PRIVATE vm)
target_compile_options(test_ian PRIVATE -Wall -Wextra)

add_executable(test_present tests/test_present.c)
target_link_libraries(test_present PRIVATE vm)
target_compile_options(test_present PRIVATE -Wall -Wextra)

add_executable(test_level tests/test_level.c)
target_link_libraries(test_level PRIVATE vm)
target_compile_options(test_level PRIVATE -Wall -Wextra)

add_executable(test_menu tests/test_menu.c)
target_link_libraries(test_menu PRIVATE vm)
target_compile_options(test_menu PRIVATE -Wall -Wextra)

add_executable(test_sound tests/test_sound.c)
target_link_libraries(test_sound PRIVATE vm)
target_compile_options(test_sound PRIVATE -Wall -Wextra)

add_executable(test_core tests/test_core.c)
target_link_libraries(test_core PRIVATE vm)
target_compile_options(test_core PRIVATE -Wall -Wextra)

add_executable(test_net tests/test_net.c)
target_link_libraries(test_net PRIVATE vm)
target_compile_options(test_net PRIVATE -Wall -Wextra)

add_executable(test_render tests/test_render.c)
target_link_libraries(test_render PRIVATE vm)
target_compile_options(test_render PRIVATE -Wall -Wextra)

# SDL2 windowed presentation (batch 9).  Optional: the core
# libraries and tests build without it.
find_package(SDL2 QUIET)
if(NOT SDL2_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SDL2 sdl2)
    endif()
endif()
if(SDL2_FOUND)
    add_executable(incoming src/main_sdl.c)
    target_link_libraries(incoming PRIVATE vm)
    target_compile_options(incoming PRIVATE -Wall -Wextra)
    if(TARGET SDL2::SDL2)
        target_link_libraries(incoming PRIVATE SDL2::SDL2)
    else()
        target_include_directories(incoming PRIVATE
            ${SDL2_INCLUDE_DIRS})
        target_link_libraries(incoming PRIVATE ${SDL2_LIBRARIES})
    endif()
endif()

# Screenshot-writing tests need this; it is gitignored
# (retail textures) so a fresh tree may not have it.
file(MAKE_DIRECTORY ${CMAKE_SOURCE_DIR}/docs/images)
enable_testing()
add_test(NAME parse_shipped_data
         COMMAND test_parse ${CMAKE_SOURCE_DIR}/data/extracted/app/asc)
add_test(NAME cond_shipped_data
         COMMAND test_cond ${CMAKE_SOURCE_DIR}/data/extracted/app/asc)
add_test(NAME vm_execution
         COMMAND test_vm ${CMAKE_SOURCE_DIR}/data/extracted/app)
add_test(NAME ian_render
         COMMAND test_ian ${CMAKE_SOURCE_DIR}/data/extracted/app
                 ${CMAKE_SOURCE_DIR}/docs/images)
add_test(NAME present
         COMMAND test_present ${CMAKE_SOURCE_DIR}/data/extracted/app
                 ${CMAKE_SOURCE_DIR})
add_test(NAME level_load
         COMMAND test_level ${CMAKE_SOURCE_DIR}/data/extracted/app)
add_test(NAME menu
         COMMAND test_menu ${CMAKE_SOURCE_DIR}/data/extracted/app
                 ${CMAKE_SOURCE_DIR}/docs/images)
add_test(NAME sound
         COMMAND test_sound ${CMAKE_SOURCE_DIR}/data/extracted/app)
add_test(NAME core_depth
         COMMAND test_core)
add_test(NAME net_loopback
         COMMAND test_net)
add_test(NAME render_depth
         COMMAND test_render ${CMAKE_SOURCE_DIR}/data/extracted/app)
if(SDL2_FOUND)
    # Headless SDL smoke: dummy video driver, scripted pilot,
    # 90 fixed frames of Africa phase 0, screenshot saved.
    add_test(NAME sdl_smoke
             COMMAND incoming
                     --app ${CMAKE_SOURCE_DIR}/data/extracted/app
                     --level 0 --frames 90 --pilot
                     --screenshot
                     ${CMAKE_BINARY_DIR}/sdl-smoke.ppm)
    set_tests_properties(sdl_smoke PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    # Menu shell flow: boot to menu, scripted keys through
    # mode/phase/briefing into Africa campaign action, back
    # to pause (batch 12).
    add_test(NAME sdl_menu_smoke
             COMMAND incoming
                     --app ${CMAKE_SOURCE_DIR}/data/extracted/app
                     --menu --frames 200
                     --keys enter,down,enter,enter,enter,back
                     --save-dir ${CMAKE_BINARY_DIR}/menu-save
                     --screenshot
                     ${CMAKE_BINARY_DIR}/sdl-menu-smoke.ppm)
    set_tests_properties(sdl_menu_smoke PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
    # Batch 18/60 pages flow: main -> options (retail
    # rows) -> Controller hub -> keyboard rebind
    # (capture G) -> back -> Video page -> back ->
    # scoreboard -> main.
    add_test(NAME sdl_pages_smoke
             COMMAND incoming
                     --app ${CMAKE_SOURCE_DIR}/data/extracted/app
                     --menu --frames 460
                     --keys down,down,enter,down,down,down,down,enter,down,down,enter,enter,capture:10,back,back,down,enter,right,back,back,down,down,down,down,down,enter,back
                     --save-dir ${CMAKE_BINARY_DIR}/pages-save
                     --screenshot
                     ${CMAKE_BINARY_DIR}/sdl-pages-smoke.ppm)
    set_tests_properties(sdl_pages_smoke PROPERTIES
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")
endif()
