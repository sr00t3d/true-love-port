cmake_minimum_required(VERSION 3.10)
project(TrueLoveLinuxPort VERSION 0.1.38)

# SDL2 is required for the playable app and the UI adapter; the DAT
# inspector is standalone (headless).
find_package(SDL2 QUIET)

# Optional libfluidsynth (section 29): with it and a system GM
# soundfont (optional dependency, never packaged), MIDI music is
# rendered by the soundfont; without it, the build proceeds as
# before and the timbre is the model synth.
# Turn off with: -DTRUELOVE_WITH_FLUIDSYNTH=OFF
option(TRUELOVE_WITH_FLUIDSYNTH "Render MIDI via libfluidsynth + system GM soundfont" ON)
set(TRUELOVE_FLUIDSYNTH_FOUND FALSE)
if(TRUELOVE_WITH_FLUIDSYNTH)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(FLUIDSYNTH QUIET fluidsynth)
    endif()
    if(FLUIDSYNTH_FOUND)
        set(TRUELOVE_FLUIDSYNTH_FOUND TRUE)
    else()
        find_path(FLUIDSYNTH_INCLUDE_DIR fluidsynth.h)
        find_library(FLUIDSYNTH_LIBRARY NAMES fluidsynth)
        if(FLUIDSYNTH_INCLUDE_DIR AND FLUIDSYNTH_LIBRARY)
            set(TRUELOVE_FLUIDSYNTH_FOUND TRUE)
            set(FLUIDSYNTH_INCLUDE_DIRS ${FLUIDSYNTH_INCLUDE_DIR})
            set(FLUIDSYNTH_LIBRARIES ${FLUIDSYNTH_LIBRARY})
        endif()
    endif()
endif()
if(TRUELOVE_FLUIDSYNTH_FOUND)
    message(STATUS "libfluidsynth found: MIDI timbre via system GM soundfont when present")
else()
    message(STATUS "libfluidsynth absent/disabled: model MIDI timbre (fallback)")
endif()

# Asynchronous BGM (section 30): track rendering on a background thread.
find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(TRUELOVE_CORE src/dat_reader.cpp src/script_vm.cpp src/save_reader.cpp
    src/save_service.cpp src/resource_service.cpp src/ui_service.cpp
    src/render_service.cpp src/audio_service.cpp)

set(TRUELOVE_TARGETS truelove_dat_inspect truelove_vm_selftest)

# Script container inspector/tracer (RE and test tool).
add_executable(truelove_dat_inspect src/dat_inspect.cpp ${TRUELOVE_CORE})
target_include_directories(truelove_dat_inspect PRIVATE src)
target_compile_options(truelove_dat_inspect PRIVATE -Wall -Wextra -Wpedantic)

# VM selftest (Phase K): snapshot/depth/0xc000/invalid event.
add_executable(truelove_vm_selftest src/vm_selftest.cpp ${TRUELOVE_CORE})
target_include_directories(truelove_vm_selftest PRIVATE src)
target_compile_options(truelove_vm_selftest PRIVATE -Wall -Wextra -Wpedantic)

if(SDL2_FOUND)
    # Phase J: playable application -- real VM + UI + render + audio
    # + player SAVE in a state directory (originals never written).
    # The prototype that read the PE as bytecode was retired to
    # src/legacy/ and is not part of the build.
    add_executable(truelove src/app_main.cpp ${TRUELOVE_CORE})
    target_include_directories(truelove PRIVATE src)
    target_compile_options(truelove PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(truelove SDL2::SDL2 SDL2::SDL2main)
    # SDL adapter for the UI layer (Phase G): real window/events
    # feeding UiService and presenting the RenderService framebuffer
    # (Phase H). A test tool, not the final app.
    add_executable(truelove_ui src/ui_main.cpp ${TRUELOVE_CORE})
    target_include_directories(truelove_ui PRIVATE src)
    target_compile_options(truelove_ui PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(truelove_ui SDL2::SDL2 SDL2::SDL2main)
    # Real audio backend (Phases I/J): SDL2_mixer optional; without
    # it AudioService stays explicitly offline/silent.
    find_library(SDL2_MIXER_LIBRARY NAMES SDL2_mixer)
    if(SDL2_MIXER_LIBRARY)
        target_compile_definitions(truelove PRIVATE HAVE_SDL_MIXER)
        target_link_libraries(truelove ${SDL2_MIXER_LIBRARY})
        target_compile_definitions(truelove_ui PRIVATE HAVE_SDL_MIXER)
        target_link_libraries(truelove_ui ${SDL2_MIXER_LIBRARY})
    endif()
    install(TARGETS truelove RUNTIME DESTINATION bin)
    # Own PT-BR translation included in the distribution (section
    # 59): present in the repo/tarball under
    # lang/pt-br-propria/, absent from the development tree.
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/lang/pt-br-propria/Datebr)
        install(FILES lang/pt-br-propria/Datebr
                DESTINATION share/truelove/lang/pt-br-propria)
    endif()
    list(APPEND TRUELOVE_TARGETS truelove truelove_ui)
else()
    message(STATUS "SDL2 not found; building only truelove_dat_inspect (UiService headless)")
endif()

foreach(target IN LISTS TRUELOVE_TARGETS)
    target_link_libraries(${target} Threads::Threads)
endforeach()

if(TRUELOVE_FLUIDSYNTH_FOUND)
    foreach(target IN LISTS TRUELOVE_TARGETS)
        target_compile_definitions(${target} PRIVATE HAVE_FLUIDSYNTH)
        target_include_directories(${target} PRIVATE ${FLUIDSYNTH_INCLUDE_DIRS})
        target_link_libraries(${target} ${FLUIDSYNTH_LIBRARIES})
        if(FLUIDSYNTH_LIBRARY_DIRS)
            target_link_directories(${target} PRIVATE ${FLUIDSYNTH_LIBRARY_DIRS})
        endif()
    endforeach()
endif()
