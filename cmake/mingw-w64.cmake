# Windows cross-compile (batch 17).  Usage:
#   cmake -S . -B build-win \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake \
#     -DSDL2_DIR=/path/to/SDL2-2.30.9/x86_64-w64-mingw32/lib/cmake/SDL2
# SDL2 comes from the official SDL2-devel-*-mingw tarball
# (libsdl.org / github.com/libsdl-org/SDL releases); ship
# its bin/SDL2.dll beside incoming.exe.  libvorbisfile has
# no mingw package here, so Windows builds run with silent
# CD music (state machine intact) until one is vendored.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
