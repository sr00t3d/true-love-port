# Toolchain cross Windows x86_64 com llvm-mingw em pasta do usuario
# (sem pacote de sistema). Uso:
#   LLVM_MINGW=/caminho/llvm-mingw-AAAAMMDD-ucrt-ubuntu-22.04-x86_64 \
#   cmake -S windows -B build-windows \
#         -DCMAKE_TOOLCHAIN_FILE=windows/toolchain-llvm-mingw.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(DEFINED ENV{LLVM_MINGW})
    set(LLVM_MINGW $ENV{LLVM_MINGW})
endif()
if(NOT LLVM_MINGW)
    message(FATAL_ERROR "Defina LLVM_MINGW com a pasta do llvm-mingw")
endif()

set(CMAKE_C_COMPILER   ${LLVM_MINGW}/bin/x86_64-w64-mingw32-clang)
set(CMAKE_CXX_COMPILER ${LLVM_MINGW}/bin/x86_64-w64-mingw32-clang++)
set(CMAKE_RC_COMPILER  ${LLVM_MINGW}/bin/x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH ${LLVM_MINGW}/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
