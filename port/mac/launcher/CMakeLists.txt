# Melee Unlocked Launcher for macOS (Apple Silicon): the Linux launcher (port/linux/launcher: its UI-free core and
# the Qt 6 window) built natively for arm64. It starts the Mac game (MeleeUnlocked.app's x86_64 host) through Rosetta.
#   cmake -S port/mac/launcher -B build-mac-launcher -G Ninja -DCMAKE_PREFIX_PATH=$(brew --prefix qt)
#   cmake --build build-mac-launcher --target melee_launcher
cmake_minimum_required(VERSION 3.21)
project(MeleeUnlockedMacLauncher C CXX)
if(NOT APPLE)
  message(FATAL_ERROR "port/mac/launcher builds the macOS launcher only; Linux uses port/linux/full.")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET 15.0 CACHE STRING "")
set(PROJECT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../..")   # the repository root: VERSION, port/
set(MELEE_MAC_LAUNCHER ON)

find_package(SDL2 REQUIRED)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

set(PORT "${PROJECT_SOURCE_DIR}/port")
add_library(full_monocypher STATIC "${PORT}/third_party/monocypher/monocypher.c" "${PORT}/third_party/monocypher/monocypher-ed25519.c")
target_include_directories(full_monocypher PUBLIC "${PORT}/third_party/monocypher")

add_subdirectory("${PORT}/linux/launcher" "${CMAKE_CURRENT_BINARY_DIR}/launcher")

# Optional integration harness. Needs a user-provided vanilla disc, never a build input.
add_executable(test_mac_looks EXCLUDE_FROM_ALL test-looks.cpp)
target_link_libraries(test_mac_looks PRIVATE melee_launcher_core)
