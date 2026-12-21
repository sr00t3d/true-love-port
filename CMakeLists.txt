cmake_minimum_required(VERSION 3.10)
project(TrueLoveLinuxPort VERSION 0.1.37)

# SDL2 é necessário para o app jogável e o adaptador de UI; o inspetor
# DAT é standalone (headless).
find_package(SDL2 QUIET)

# libfluidsynth opcional (§29): com ela e uma soundfont GM do sistema
# (dependência opcional, nunca empacotada), a música MIDI é
# renderizada pela soundfont; sem ela, o build segue como antes e o
# timbre é o sintetizador modelo. Desligar: -DTRUELOVE_WITH_FLUIDSYNTH=OFF
option(TRUELOVE_WITH_FLUIDSYNTH "Render MIDI via libfluidsynth + soundfont GM do sistema" ON)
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
    message(STATUS "libfluidsynth encontrada: timbre MIDI via soundfont GM do sistema quando presente")
else()
    message(STATUS "libfluidsynth ausente/desligada: timbre MIDI modelo (fallback)")
endif()

# BGM assíncrono (§30): render da faixa em thread de fundo.
find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(TRUELOVE_CORE src/dat_reader.cpp src/script_vm.cpp src/save_reader.cpp
    src/save_service.cpp src/resource_service.cpp src/ui_service.cpp
    src/render_service.cpp src/audio_service.cpp)

set(TRUELOVE_TARGETS truelove_dat_inspect truelove_vm_selftest)

# Inspetor/tracer dos containers de script (ferramenta de RE e testes).
add_executable(truelove_dat_inspect src/dat_inspect.cpp ${TRUELOVE_CORE})
target_include_directories(truelove_dat_inspect PRIVATE src)
target_compile_options(truelove_dat_inspect PRIVATE -Wall -Wextra -Wpedantic)

# Selftest da VM (Fase K): snapshot/profundidade/0xc000/evento inválido.
add_executable(truelove_vm_selftest src/vm_selftest.cpp ${TRUELOVE_CORE})
target_include_directories(truelove_vm_selftest PRIVATE src)
target_compile_options(truelove_vm_selftest PRIVATE -Wall -Wextra -Wpedantic)

if(SDL2_FOUND)
    # Fase J: aplicação jogável — VM real + UI + render + áudio + SAVE
    # do jogador em diretório de estado (originais nunca escritos).
    # O protótipo que lia o PE como bytecode foi aposentado para
    # src/legacy/ e não faz parte do build.
    add_executable(truelove src/app_main.cpp ${TRUELOVE_CORE})
    target_include_directories(truelove PRIVATE src)
    target_compile_options(truelove PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(truelove SDL2::SDL2 SDL2::SDL2main)
    # Adaptador SDL da camada de UI (Fase G): janela/eventos reais
    # alimentando o UiService e apresentando o framebuffer do
    # RenderService (Fase H). Ferramenta de teste, não o app final.
    add_executable(truelove_ui src/ui_main.cpp ${TRUELOVE_CORE})
    target_include_directories(truelove_ui PRIVATE src)
    target_compile_options(truelove_ui PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(truelove_ui SDL2::SDL2 SDL2::SDL2main)
    # Backend de áudio real (Fases I/J): SDL2_mixer opcional; sem ele o
    # AudioService segue offline/silencioso explícito.
    find_library(SDL2_MIXER_LIBRARY NAMES SDL2_mixer)
    if(SDL2_MIXER_LIBRARY)
        target_compile_definitions(truelove PRIVATE HAVE_SDL_MIXER)
        target_link_libraries(truelove ${SDL2_MIXER_LIBRARY})
        target_compile_definitions(truelove_ui PRIVATE HAVE_SDL_MIXER)
        target_link_libraries(truelove_ui ${SDL2_MIXER_LIBRARY})
    endif()
    install(TARGETS truelove RUNTIME DESTINATION bin)
    # Traducao PT-BR propria incluida na distribuicao (secao 59):
    # presente no repo/tarball em
    # lang/pt-br-propria/, ausente na arvore de desenvolvimento.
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
