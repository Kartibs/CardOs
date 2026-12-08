# Compilation croisee pour le CardputerZero avec la toolchain Bootlin
# (la meme que celle de l'image Buildroot : aarch64 glibc stable).
#   CARDOS_TOOLCHAIN=/chemin/aarch64--glibc--stable-2025.08-1 \
#   cmake -S src -B build-arm -DCMAKE_TOOLCHAIN_FILE=src/cmake/aarch64-bootlin.cmake -DCARDOS_TARGET=device
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(_tc "$ENV{CARDOS_TOOLCHAIN}")
if(NOT _tc)
    message(FATAL_ERROR "Definir CARDOS_TOOLCHAIN (dossier de la toolchain Bootlin)")
endif()
set(CMAKE_C_COMPILER   "${_tc}/bin/aarch64-buildroot-linux-gnu-gcc")
set(CMAKE_CXX_COMPILER "${_tc}/bin/aarch64-buildroot-linux-gnu-g++")
set(CMAKE_SYSROOT      "${_tc}/aarch64-buildroot-linux-gnu/sysroot")
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-a53")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
