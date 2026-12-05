# CMake toolchain file for cross-compiling Kujira Image to 64-bit Windows from Linux
# Usage:
#   cmake -B build-win64 -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake \
#     -DCMAKE_BUILD_TYPE=Release -DKUJIRA_WIN32_GUI=ON
#   cmake --build build-win64

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

# Use the POSIX thread model compiler so C++20 std::thread / std::mutex work properly on MinGW-w64
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++-posix)
set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)

set(KUJIRA_WIN64_DEPS "${CMAKE_CURRENT_LIST_DIR}/../third_party/win64-deps/prefix")
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 "${KUJIRA_WIN64_DEPS}")
list(APPEND CMAKE_PREFIX_PATH "${KUJIRA_WIN64_DEPS}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
