# 32-bit Windows build with MinGW-w64 GCC.
# System packages install SDL3 under /usr/i686-w64-mingw32.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR i686)

set(CMAKE_C_COMPILER i686-w64-mingw32-gcc CACHE FILEPATH "C compiler")
set(CMAKE_CXX_COMPILER i686-w64-mingw32-g++ CACHE FILEPATH "C++ compiler")
set(CMAKE_RC_COMPILER i686-w64-mingw32-windres CACHE FILEPATH "Windows resource compiler")

set(CMAKE_FIND_ROOT_PATH /usr/i686-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_PREFIX_PATH "/usr/i686-w64-mingw32" CACHE PATH "MinGW dependency prefix")
