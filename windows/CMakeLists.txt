# TrueLove para Windows x86_64 — mesmo nucleo C++17 do port Linux
# (../src), sem duplicar logica. Cross-compile com llvm-mingw
# (clang) ou MinGW-w64; ver README.md e build-windows.sh.
#
# Dependencias (DLLs ao lado do .exe no zip):
#   SDL2 2.32.10 (oficial, mingw) e SDL2_mixer 2.8.2 (oficial, mingw).
# Sem libfluidsynth e sem soundfont: o timbre padrao no Windows e o
# FM/OPL ajustado do nucleo.
cmake_minimum_required(VERSION 3.16)
project(TrueLoveWindows VERSION 0.1.37 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR
        "Este CMake e so para Windows (use o toolchain cross). "
        "Linux: CMakeLists.txt da raiz do repo.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Prefixos das dependencias oficiais para MinGW. build-windows.sh
# aponta SDL2_PREFIX/SDL2_MIXER_PREFIX para as pastas extraidas
# (SDL2-2.32.10/x86_64-w64-mingw32 e idem mixer).
set(SDL2_PREFIX "" CACHE PATH "Prefixo SDL2 mingw (x86_64-w64-mingw32)")
set(SDL2_MIXER_PREFIX "" CACHE PATH "Prefixo SDL2_mixer mingw")
foreach(prefix SDL2_PREFIX SDL2_MIXER_PREFIX)
    if(NOT ${prefix})
        message(FATAL_ERROR "${prefix} nao definido (ver build-windows.sh)")
    endif()
endforeach()

set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../src)
set(TRUELOVE_CORE
    ${CORE_DIR}/dat_reader.cpp ${CORE_DIR}/script_vm.cpp
    ${CORE_DIR}/save_reader.cpp ${CORE_DIR}/save_service.cpp
    ${CORE_DIR}/resource_service.cpp ${CORE_DIR}/ui_service.cpp
    ${CORE_DIR}/render_service.cpp ${CORE_DIR}/audio_service.cpp)

# Icone da arte do titulo (ver README) embutido
# via recurso; truelove.ico e gerado por gerar_icone.py.
add_executable(TrueLove WIN32
    ${CORE_DIR}/app_main.cpp ${TRUELOVE_CORE} truelove.rc)
target_include_directories(TrueLove PRIVATE
    ${CORE_DIR}
    ${SDL2_PREFIX}/include/SDL2
    ${SDL2_MIXER_PREFIX}/include/SDL2)
target_compile_definitions(TrueLove PRIVATE HAVE_SDL_MIXER)
target_compile_options(TrueLove PRIVATE -Wall -Wextra -O2)
# SDL2main primeiro (WinMain -> main), depois SDL2/SDL2_mixer.
# Runtime C++ estatico: o zip nao carrega libc++/libunwind/libgcc.
target_link_options(TrueLove PRIVATE -static-libgcc -static-libstdc++)
target_link_libraries(TrueLove PRIVATE
    ${SDL2_PREFIX}/lib/libSDL2main.a
    ${SDL2_MIXER_PREFIX}/lib/libSDL2_mixer.dll.a
    ${SDL2_PREFIX}/lib/libSDL2.dll.a)
