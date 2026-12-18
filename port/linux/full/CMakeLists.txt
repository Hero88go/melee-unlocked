# The whole Source Port on Linux: the same host sources as the Windows melee_source (Slippi online,
# replays, spectating, mods, cosmetics, the settings panel, Gecko codes, the GameCube adapter), with
# Linux implementations where Windows does the work: the SDL2 window and input, OpenGL rendering,
# SDL2 audio, hidraw controllers, FFmpeg media, and port/linux/compat for the small Win32 API surface
# the portable files use. The game comes from the same melee_game.so the Linux build makes.
cmake_minimum_required(VERSION 3.25)
set(PORT "${PROJECT_SOURCE_DIR}/port")
set(MELEE_PORT_GEN "" CACHE PATH "The guest translation's generated headers (hle_decls.h, guest_symbols.h)")
if(NOT EXISTS "${MELEE_PORT_GEN}/hle_decls.h" OR NOT EXISTS "${MELEE_PORT_GEN}/guest_symbols.h")
  message(FATAL_ERROR "MELEE_PORT_GEN must name a folder with hle_decls.h and guest_symbols.h (python port/recomp/recomp.py)")
endif()
find_package(SDL2 REQUIRED)
find_package(X11 REQUIRED COMPONENTS Xext Xshape)
find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libswscale libswresample libavutil)

file(STRINGS "${PROJECT_SOURCE_DIR}/VERSION" MELEE_PORT_VERSION LIMIT_COUNT 1)
string(REPLACE "." ";" MELEE_VERSION_PARTS "${MELEE_PORT_VERSION}")
list(LENGTH MELEE_VERSION_PARTS MELEE_VERSION_PART_COUNT)
while(MELEE_VERSION_PART_COUNT LESS 4)
  list(APPEND MELEE_VERSION_PARTS "0")
  list(LENGTH MELEE_VERSION_PARTS MELEE_VERSION_PART_COUNT)
endwhile()
list(SUBLIST MELEE_VERSION_PARTS 0 4 MELEE_VERSION_PARTS)
list(JOIN MELEE_VERSION_PARTS "," MELEE_VERSION_COMMAS)
# The compatibility build (any other baseline) sits beside the AVX2 one under its own names, and the
# launcher picks between them by asking the processor.
if(MELEE_CPU_BASELINE STREQUAL "AVX2")
  set(MELEE_GAME_FILE melee_game.so)
  set(MELEE_SOURCE_NAME melee_source)
else()
  set(MELEE_GAME_FILE melee_game_compat.so)
  set(MELEE_SOURCE_NAME melee_source_compat)
endif()
if(MELEE_CPU_BASELINE STREQUAL "AVX2")
  set(MELEE_HOST_ARCH -mavx2 -mfma)
elseif(MELEE_CPU_BASELINE STREQUAL "AVX")
  set(MELEE_HOST_ARCH -mavx)
else()
  set(MELEE_HOST_ARCH "")
endif()
set(COMPAT "${CMAKE_CURRENT_SOURCE_DIR}/../compat")
set(MELEE_LINUX_COMMON_FLAGS -include "${COMPAT}/windows.h" ${MELEE_HOST_ARCH} -ffp-contract=off -fno-strict-aliasing
    -Wno-unknown-pragmas -Wno-multichar -pthread)

# Generated sources, as the Windows build makes them.
set(FULL_FOBJ "${CMAKE_CURRENT_BINARY_DIR}/generated/FObjHost.cpp")
add_custom_command(OUTPUT "${FULL_FOBJ}"
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/generate_fobj_host.py" "${FULL_FOBJ}"
  DEPENDS "${PROJECT_SOURCE_DIR}/tools/generate_fobj_host.py" VERBATIM)
add_library(full_native_animation STATIC "${FULL_FOBJ}")
target_include_directories(full_native_animation PUBLIC "${PROJECT_SOURCE_DIR}/native")
target_compile_features(full_native_animation PUBLIC cxx_std_14)
target_compile_options(full_native_animation PRIVATE ${MELEE_HOST_ARCH})
set(NATIVE_RECORDING_CODES "${CMAKE_CURRENT_BINARY_DIR}/native_recording_codes.h")
add_custom_command(OUTPUT "${NATIVE_RECORDING_CODES}"
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/native_recording_codes.py" "${NATIVE_RECORDING_CODES}"
  DEPENDS "${PROJECT_SOURCE_DIR}/tools/native_recording_codes.py" "${PORT}/recomp/gecko.py"
          "${PORT}/slippi_sys_general/GameSettings/GALE01r2.ini" "${PORT}/slippi_sys/GameSettings/GALE01r2.ini"
  VERBATIM)

enable_language(C)
file(GLOB FULL_ENET_SOURCES "${PORT}/third_party/enet/*.c")
add_library(full_enet STATIC ${FULL_ENET_SOURCES})
target_include_directories(full_enet PUBLIC "${PORT}/third_party/enet/include")
target_compile_definitions(full_enet PRIVATE HAS_SOCKLEN_T=1 HAS_POLL=1 HAS_FCNTL=1 HAS_MSGHDR_FLAGS=1 HAS_GETADDRINFO=1 HAS_GETNAMEINFO=1 HAS_INET_PTON=1 HAS_INET_NTOP=1)
target_link_libraries(full_enet PUBLIC Threads::Threads)
add_executable(yg_enet_posix_ring_test "${PORT}/tests/yg_enet_posix_ring_test.c")
target_link_libraries(yg_enet_posix_ring_test PRIVATE full_enet)
add_test(NAME yg_enet_posix_ring COMMAND yg_enet_posix_ring_test)
set_tests_properties(yg_enet_posix_ring PROPERTIES TIMEOUT 30)
set(FAKE_RING_ENET_SOURCES ${FULL_ENET_SOURCES})
list(REMOVE_ITEM FAKE_RING_ENET_SOURCES "${PORT}/third_party/enet/unix.c" "${PORT}/third_party/enet/win32.c")
add_executable(yg_enet_socket_test "${PORT}/tests/yg_enet_socket_test.c" ${FAKE_RING_ENET_SOURCES})
target_include_directories(yg_enet_socket_test PRIVATE "${PORT}/third_party/enet/include")
target_link_libraries(yg_enet_socket_test PRIVATE Threads::Threads)
add_test(NAME yg_enet_socket COMMAND yg_enet_socket_test)
add_executable(yg_enet_relay_test "${PORT}/tests/yg_enet_relay_test.c" "${PORT}/third_party/enet/yg_enet_socket.c")
target_include_directories(yg_enet_relay_test PRIVATE "${PORT}/third_party/enet/include")
target_link_libraries(yg_enet_relay_test PRIVATE Threads::Threads)
add_test(NAME yg_enet_relay COMMAND yg_enet_relay_test)
add_executable(yougame_room_relay_test "${PORT}/tests/yougame_room_relay_test.cpp")
target_include_directories(yougame_room_relay_test PRIVATE "${PORT}/runtime/hle" "${PORT}/third_party")
target_compile_features(yougame_room_relay_test PRIVATE cxx_std_17)
target_link_libraries(yougame_room_relay_test PRIVATE Threads::Threads)
add_test(NAME yougame_room_relay COMMAND yougame_room_relay_test)
add_executable(yougame_transport_test "${PORT}/tests/yougame_transport_test.cpp")
target_include_directories(yougame_transport_test PRIVATE "${PORT}/runtime/hle" "${PORT}/third_party")
target_compile_features(yougame_transport_test PRIVATE cxx_std_17)
target_link_libraries(yougame_transport_test PRIVATE Threads::Threads)
add_test(NAME yougame_transport COMMAND yougame_transport_test)
add_library(full_monocypher STATIC "${PORT}/third_party/monocypher/monocypher.c" "${PORT}/third_party/monocypher/monocypher-ed25519.c")
target_include_directories(full_monocypher PUBLIC "${PORT}/third_party/monocypher")

add_library(full_imgui STATIC
  "${PORT}/third_party/imgui/imgui.cpp" "${PORT}/third_party/imgui/imgui_draw.cpp"
  "${PORT}/third_party/imgui/imgui_tables.cpp" "${PORT}/third_party/imgui/imgui_widgets.cpp"
  "${PORT}/third_party/imgui/backends/imgui_impl_sdl2.cpp" "${PORT}/third_party/imgui/backends/imgui_impl_opengl3.cpp"
  "${PORT}/third_party/imgui/backends/imgui_impl_vulkan.cpp")
# The Vulkan renderer (runtime/gx/gx_vulkan.cpp) opens libvulkan at run time: headers only.
target_include_directories(full_imgui PUBLIC "${PORT}/third_party/imgui" "${PORT}/third_party/imgui/backends" "${PORT}/third_party/vulkan-headers/include")
target_compile_definitions(full_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
target_compile_features(full_imgui PUBLIC cxx_std_17)
target_link_libraries(full_imgui PUBLIC SDL2::SDL2 ${CMAKE_DL_LIBS})

# The host runtime: every portable file of runtime/, the Windows renderers and Windows-only GPU
# libraries left out, the Linux implementations added.
file(GLOB FULL_RUNTIME_SOURCES "${PORT}/runtime/ppc/*.cpp" "${PORT}/runtime/hle/*.cpp" "${PORT}/runtime/host/*.cpp" "${PORT}/runtime/gx/*.cpp")
foreach(removed
    runtime/ppc/leaf_stencils.cpp runtime/ppc/leaf_translator.cpp runtime/ppc/ram_translator.cpp
    runtime/gx/gx_d3d11.cpp runtime/gx/gx_d3d12.cpp runtime/gx/gx_dlss5.cpp runtime/gx/gx_dlss5_scaling.cpp
    runtime/gx/gx_dxr_gpu_scene.cpp runtime/gx/gx_dxr_path_tracer.cpp runtime/gx/gx_streamline.cpp runtime/gx/gx_xess.cpp runtime/gx/gx_fsr.cpp runtime/gx/gx_fsr_vk.cpp
    runtime/gx/rtx_scene.cpp runtime/gx/rtx_tracer.cpp runtime/gx/rtx_melee_integrator.cpp
    runtime/gx/gx_backend.cpp runtime/gx/pc_settings_dx11.cpp runtime/host/audio.cpp
    runtime/gx/gx_dxc_linux.cpp)
  list(REMOVE_ITEM FULL_RUNTIME_SOURCES "${PORT}/${removed}")
endforeach()
# DXC's loader (gx_dxc_linux.cpp) without the Win32 compatibility preinclude: DXC's own header defines
# those types.
add_library(full_dxc OBJECT "${PORT}/runtime/gx/gx_dxc_linux.cpp")
target_include_directories(full_dxc PRIVATE "${PORT}/third_party")
target_compile_features(full_dxc PRIVATE cxx_std_17)
set_target_properties(full_dxc PROPERTIES POSITION_INDEPENDENT_CODE ON)
# Chat's hidden-word list as a header, as port/CMakeLists.txt makes it for Windows.
set(MELEE_CHAT_WORDS "${PORT}/runtime/hle/chat_hidden_words.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MELEE_CHAT_WORDS}")
file(READ "${MELEE_CHAT_WORDS}" MELEE_CHAT_WORDS_TEXT)
set(MELEE_CHAT_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/chat_generated")
file(WRITE "${MELEE_CHAT_GENERATED}/chat_hidden_words.h.new"
  "// Generated from runtime/hle/chat_hidden_words.txt by port/linux/full/CMakeLists.txt.
#pragma once
namespace chat {
inline constexpr const char* kHiddenWords = R\"WORDS(${MELEE_CHAT_WORDS_TEXT})WORDS\";
}
")
configure_file("${MELEE_CHAT_GENERATED}/chat_hidden_words.h.new" "${MELEE_CHAT_GENERATED}/chat_hidden_words.h" COPYONLY)
add_library(full_runtime STATIC ${FULL_RUNTIME_SOURCES} $<TARGET_OBJECTS:full_dxc> "${PORT}/third_party/slippilib/SlippiGame.cpp"
  "${COMPAT}/compat.cpp" "${COMPAT}/winhttp_ws.cpp" ../xinput_sdl.cpp ../hid_linux.cpp ../renderer_gl.cpp ../renderer_presenter.cpp
  gx_backend_linux.cpp pc_settings_gl.cpp audio_sdl.cpp voice_device_sdl.cpp linux_media.cpp gpu_features_linux.cpp)
# --extra-gct-base and the list's size when generating port/generated_playback; left at zero, the
# playback build says it has none, which is the honest answer for a build made without them.
set(MELEE_PLAYBACK_GCT_BASE "0" CACHE STRING "Guest address of the replay code list this playback build was translated for")
set(MELEE_PLAYBACK_GCT_SIZE "0" CACHE STRING "Size in bytes of that replay code list")
target_compile_definitions(full_runtime PUBLIC MELEE_LINUX GX_PC_SETTINGS MELEE_LINUX_X11_EMBED
  PRIVATE YOUGAME_COMPAT_TAG="${YOUGAME_COMPAT_TAG}" MELEE_PORT_VERSION="${MELEE_PORT_VERSION}" MELEE_PLAYBACK_GCT_BASE=${MELEE_PLAYBACK_GCT_BASE}u MELEE_PLAYBACK_GCT_SIZE=${MELEE_PLAYBACK_GCT_SIZE}u
  GX_SHADER_CACHE_VERSION="linux-gl-1")
# Based on Squad Strike by Chris (x9x9x9x9x9), https://github.com/x9x9x9x9x9/squad-strike v1.0.0, used with the author's permission (11-03-2026)
include("${PORT}/cmake/squad.cmake")
mu_squad_target(full_runtime)
target_include_directories(full_runtime PUBLIC "${COMPAT}" "${PORT}/runtime/ppc" "${PORT}/runtime/host" "${PORT}/runtime/hle"
  "${PORT}/runtime/gx" "${PORT}/runtime/mu_net" "${PORT}/runtime/abi" "${MELEE_PORT_GEN}" "${PROJECT_SOURCE_DIR}/native"
  "${PORT}/third_party" "${PORT}/third_party/onnxruntime/include" "${CMAKE_CURRENT_SOURCE_DIR}/.." ${LIBUSB_INCLUDE_DIRS}
  "${MELEE_CHAT_GENERATED}")
target_compile_features(full_runtime PUBLIC cxx_std_17)
target_compile_options(full_runtime PRIVATE ${MELEE_LINUX_COMMON_FLAGS})
# Voice chat's codec (runtime/host/voice_*.cpp).
include("${PORT}/cmake/opus.cmake")
melee_opus_library()
target_link_libraries(full_runtime PUBLIC port_opus)
target_link_libraries(full_runtime PUBLIC full_native_animation full_enet full_imgui PkgConfig::LIBUSB SDL2::SDL2 OpenGL::GL
  GLEW::GLEW CURL::libcurl OpenSSL::Crypto PkgConfig::FFMPEG Threads::Threads X11::X11 X11::Xext ${CMAKE_DL_LIBS} m)

# Sys composition needs the delta files beside the program, as the release packaging lays them out
# (tools/package_linux_release.py): sysgen fails any file it must compose without them, and the
# static engine composes GameSetup_gui.dat on boot.
file(GLOB MELEE_SYS_DELTA_FILES "${PORT}/sys_deltas/*.vcdiff")
function(melee_copy_sys_deltas target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>/deltas"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PORT}/sys_deltas/manifest.json" "$<TARGET_FILE_DIR:${target}>/deltas/manifest.json"
    VERBATIM)
  foreach(delta_file ${MELEE_SYS_DELTA_FILES})
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${delta_file}" "$<TARGET_FILE_DIR:${target}>/deltas/"
      VERBATIM)
  endforeach()
endfunction()

# The Static Recomp engine (melee_port): the generated PowerPC translation of the whole game,
# running against the same full_runtime. Proven on Linux by the spike in AGENTS.md: every guest
# unit compiles with g++, the link closes against full_runtime with the rejecting RAM-translator
# stubs, and the boot executes translated guest code. The RAM translator itself (the x64 JIT for
# code appearing in RAM at run time) stays out for now — the interpreter is its correct fallback,
# so RAM-injected Gecko code still runs, at interpreter speed.
include("${MELEE_PORT_GEN}/guest_sources.cmake")
add_library(full_guest STATIC ${GUEST_SOURCES} "${MELEE_PORT_GEN}/function_names.cpp" "${MELEE_PORT_GEN}/gecko_data.cpp")
target_include_directories(full_guest PUBLIC "${MELEE_PORT_GEN}" "${PORT}/runtime/ppc" PRIVATE "${PORT}/runtime/hle" "${COMPAT}")
target_compile_features(full_guest PUBLIC cxx_std_17)
# No windows.h preinclude here: the translation is freestanding C++ — its only MSVC-ism is
# <intrin.h>, which the compat folder answers. The fp flags are the parity-critical ones
# (docs/linux-native-0.9.md): no contraction, no reassociation, exact IEEE at every step.
target_compile_options(full_guest PRIVATE ${MELEE_HOST_ARCH} -ffp-contract=off -fno-strict-aliasing -Wno-unknown-pragmas -Wno-multichar)
set_target_properties(full_guest PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The Vulkan renderer's DXC path (gx_dxc_linux.cpp) against the shipped libdxcompiler.so.
add_executable(linux_dxc_spirv_test "${PORT}/tests/linux_dxc_spirv_test.cpp" "${PORT}/runtime/gx/gx_dxc_linux.cpp")
target_include_directories(linux_dxc_spirv_test PRIVATE "${PORT}/third_party")
target_compile_features(linux_dxc_spirv_test PRIVATE cxx_std_17)
target_link_libraries(linux_dxc_spirv_test PRIVATE ${CMAKE_DL_LIBS})
add_test(NAME linux_dxc_spirv COMMAND linux_dxc_spirv_test)
set_tests_properties(linux_dxc_spirv PROPERTIES ENVIRONMENT "LD_LIBRARY_PATH=${PORT}/third_party/dxc/linux")

add_executable(linux_vcdiff_test "${PORT}/tests/vcdiff_test.cpp" "${PORT}/runtime/host/vcdiff.cpp"
  "${PORT}/third_party/lzma/LzmaDec.c" "${PORT}/third_party/lzma/Lzma2Dec.c")
target_include_directories(linux_vcdiff_test PRIVATE "${PORT}/runtime/host" "${PORT}/third_party")
target_compile_features(linux_vcdiff_test PRIVATE cxx_std_17)
add_test(NAME linux_vcdiff COMMAND linux_vcdiff_test "${PORT}/tests/data/vcdiff")
# The cosmetic catalog and its one-click mod-look install against the compat layer: zip imports,
# the VCDIFF patching and the download/unpack pipeline are all in process on Linux, and this target
# is where a regression in any of them is caught. Its diagnostic modes (--install-official,
# --build-looks) run the real flows end to end by hand.
add_executable(linux_cosmetic_mods_test "${PORT}/tests/cosmetic_mods_test.cpp" "${PORT}/runtime/host/cosmetic_mods.cpp"
  "${PORT}/runtime/host/updater.cpp" "${PORT}/runtime/host/vcdiff.cpp" "${COMPAT}/compat.cpp" "${COMPAT}/winhttp_ws.cpp"
  "${PORT}/third_party/lzma/LzmaDec.c" "${PORT}/third_party/lzma/Lzma2Dec.c")
target_include_directories(linux_cosmetic_mods_test PRIVATE "${PORT}/runtime/host" "${PORT}/runtime/ppc" "${PORT}/runtime/hle"
  "${PORT}/runtime/gx" "${PORT}/third_party" "${COMPAT}")
target_compile_features(linux_cosmetic_mods_test PRIVATE cxx_std_17)
target_link_libraries(linux_cosmetic_mods_test PRIVATE SDL2::SDL2 CURL::libcurl OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})
add_test(NAME linux_cosmetic_mods COMMAND linux_cosmetic_mods_test)

add_executable(linux_ws_frame_test "${COMPAT}/tests/ws_frame_test.cpp")
target_compile_features(linux_ws_frame_test PRIVATE cxx_std_17)
target_link_libraries(linux_ws_frame_test PRIVATE OpenSSL::Crypto)
add_test(NAME linux_ws_frames COMMAND linux_ws_frame_test)
add_executable(linux_video_export_test "${PORT}/tests/video_export_test.cpp" "${PORT}/app/video_export.cpp")
target_include_directories(linux_video_export_test PRIVATE "${PORT}/app" "${PORT}/third_party")
target_compile_features(linux_video_export_test PRIVATE cxx_std_17)
target_link_libraries(linux_video_export_test PRIVATE Threads::Threads)
add_test(NAME linux_video_export COMMAND linux_video_export_test)
add_executable(linux_pc_settings_lang_test "${PORT}/tests/pc_settings_lang_test.cpp")
target_include_directories(linux_pc_settings_lang_test PRIVATE "${PORT}/runtime/gx")
target_compile_features(linux_pc_settings_lang_test PRIVATE cxx_std_17)
add_test(NAME linux_pc_settings_lang COMMAND linux_pc_settings_lang_test "${PROJECT_SOURCE_DIR}/lang/pc-settings")

add_test(NAME port_linux_input_wiring COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/linux_input_wiring_test.py")
add_test(NAME port_linux_window_wiring COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/linux_window_wiring_test.py")
add_test(NAME port_linux_settings_truthfulness COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/linux_settings_truthfulness_test.py")
add_test(NAME port_linux_launcher_wiring COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/linux_launcher_wiring_test.py")
add_test(NAME port_linux_vulkan_recovery COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/linux_vulkan_recovery_test.py")
add_test(NAME port_prewarm_only_wiring COMMAND "${Python3_EXECUTABLE}" -B "${PORT}/tests/prewarm_only_wiring_test.py")
add_executable(linux_launcher_crash_zip_test "${PORT}/tests/launcher_crash_zip_test.cpp")
target_include_directories(linux_launcher_crash_zip_test PRIVATE "${PORT}/app")
target_compile_features(linux_launcher_crash_zip_test PRIVATE cxx_std_17)
target_compile_definitions(linux_launcher_crash_zip_test PRIVATE PRIVACY_VECTORS="${PROJECT_SOURCE_DIR}/tools/crash_relay/test/privacy_vectors.json")
add_test(NAME linux_launcher_crash_zip COMMAND linux_launcher_crash_zip_test)

add_library(full_mu_net STATIC "${PORT}/runtime/mu_net/session_types.cpp" "${PORT}/runtime/mu_net/peer_identity.cpp"
  "${PORT}/runtime/mu_net/session_security.cpp" "${PORT}/runtime/mu_net/input_transport.cpp" "${PORT}/runtime/mu_net/peer_connector.cpp"
  "${PORT}/runtime/mu_net/rollback_session.cpp" "${PORT}/runtime/mu_net/result_outbox.cpp" "${PORT}/runtime/mu_net/nat_discovery.cpp")
target_include_directories(full_mu_net PUBLIC "${PORT}/runtime/mu_net" "${COMPAT}")
target_compile_features(full_mu_net PUBLIC cxx_std_17)
target_compile_definitions(full_mu_net PRIVATE MELEE_LINUX)
target_compile_options(full_mu_net PRIVATE ${MELEE_LINUX_COMMON_FLAGS})
target_link_libraries(full_mu_net PUBLIC full_enet PRIVATE full_monocypher OpenSSL::Crypto)

add_executable(melee_source ../embed/yougame_embed_x11.c "${PORT}/app/main.cpp" settings_window_linux.cpp "${PORT}/app/source_host.cpp"
  "${PORT}/app/source_guest_boundary.cpp" "${PORT}/app/source_p2p.cpp" "${NATIVE_RECORDING_CODES}"
  "${PORT}/app/video_export.cpp" video_export_ffmpeg.cpp)   # --mux-video: Replays page > Export video
target_include_directories(melee_source PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PORT}/runtime/abi" "${PORT}/app")
target_compile_definitions(melee_source PRIVATE MELEE_SOURCE_PORT MELEE_PORT_VERSION="${MELEE_PORT_VERSION}"
  MELEE_CPU_BASELINE_NAME="${MELEE_CPU_BASELINE}" MELEE_VERSION_COMMAS=${MELEE_VERSION_COMMAS}
  MELEE_GAME_LIBRARY_NAME="${MELEE_GAME_FILE}")
set_target_properties(melee_source PROPERTIES OUTPUT_NAME ${MELEE_SOURCE_NAME})
# The shared Win32 compatibility preinclude is C++; never force it into the C99 helper.
target_compile_options(melee_source PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${MELEE_LINUX_COMMON_FLAGS}>")
target_compile_features(melee_source PRIVATE c_std_99)
# .slpz replays given to --replay (app/main.cpp playable_replay).
include("${PORT}/app/disc_rvz.cmake")
target_link_libraries(melee_source PRIVATE full_runtime full_mu_net port_disc_rvz)
if(YOUGAME_RANKED_BRANCH)
  target_compile_definitions(melee_source PRIVATE YOUGAME_RANKED_BRANCH=1)
  target_compile_definitions(full_runtime PRIVATE YOUGAME_RANKED_BRANCH=1)
endif()
option(YOUGAME_AGENT_TEST_HOOK "Staging test builds: read agent-test.json in app-launched YouGame mode" OFF)
if(YOUGAME_AGENT_TEST_HOOK)
  # Windows defines this privately on runtime and both game hosts. Linux has one full host;
  # melee_linux is the separate minimal host and does not contain these hook sources.
  target_compile_definitions(melee_source PRIVATE YOUGAME_AGENT_TEST_HOOK)
  target_compile_definitions(full_runtime PRIVATE YOUGAME_AGENT_TEST_HOOK)
  message(STATUS "YOUGAME_AGENT_TEST_HOOK=ON: staging agent-test build")
else()
  add_test(NAME linux_agent_test_hook_absent COMMAND sh
    "${PORT}/tests/agent_test_hook_absent.sh" $<TARGET_FILE:melee_source> $<TARGET_FILE:melee_linux>)
endif()
set_target_properties(melee_source PROPERTIES POSITION_INDEPENDENT_CODE ON)
# The release carries its own copies of the libraries that differ between distributions, in lib/
# beside the program (tools/package_linux_release.py); without lib/ the system's are used.
target_link_options(melee_source PRIVATE -pie -rdynamic "-Wl,-rpath,\$ORIGIN/lib" -Wl,--enable-new-dtags)
add_custom_command(TARGET melee_source POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PORT}/slippi_sys" "$<TARGET_FILE_DIR:melee_source>/Sys"
  VERBATIM)
if(TARGET melee_game)
  add_dependencies(melee_source melee_game)
  add_custom_command(TARGET melee_source POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:melee_game>" "$<TARGET_FILE_DIR:melee_source>/${MELEE_GAME_FILE}"
    VERBATIM)
elseif(MELEE_LINUX_GAME_LIBRARY AND EXISTS "${MELEE_LINUX_GAME_LIBRARY}")
  get_filename_component(MELEE_LINUX_GAME_DIR "${MELEE_LINUX_GAME_LIBRARY}" DIRECTORY)
  # Copied on every build, not only when the host relinks: a game library rebuilt with no host change
  # stayed stale beside it and the Linux package check refused it (1.0.18).
  add_custom_target(melee_game_copy
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:melee_source>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MELEE_LINUX_GAME_LIBRARY}" "$<TARGET_FILE_DIR:melee_source>/${MELEE_GAME_FILE}"
    VERBATIM)
  add_dependencies(melee_source melee_game_copy)
endif()

# The Static Recomp engine: the same application as melee_source, but the game is the translated
# PowerPC in full_guest instead of melee_game.so — main.cpp without MELEE_SOURCE_PORT is exactly
# that configuration, as on Windows. Gecko codes load through runtime/host/static_gecko.cpp (in
# full_runtime) against the gecko_data tables compiled into full_guest. RAM-injected code runs on
# the interpreter through the rejecting stubs in ram_translator_stub.cpp.
add_executable(melee_port ../embed/yougame_embed_x11.c "${PORT}/app/main.cpp" settings_window_linux.cpp
  "${PORT}/app/source_p2p.cpp" ram_translator_stub.cpp)
target_include_directories(melee_port PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PORT}/runtime/abi" "${PORT}/app")
target_compile_definitions(melee_port PRIVATE MELEE_PORT_VERSION="${MELEE_PORT_VERSION}"
  MELEE_CPU_BASELINE_NAME="${MELEE_CPU_BASELINE}" MELEE_VERSION_COMMAS=${MELEE_VERSION_COMMAS})
target_compile_options(melee_port PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${MELEE_LINUX_COMMON_FLAGS}>")
target_compile_features(melee_port PRIVATE c_std_99)
if(YOUGAME_RANKED_BRANCH)
  target_compile_definitions(melee_port PRIVATE YOUGAME_RANKED_BRANCH=1)
endif()
if(YOUGAME_AGENT_TEST_HOOK)
  target_compile_definitions(melee_port PRIVATE YOUGAME_AGENT_TEST_HOOK)
endif()
set_target_properties(melee_port PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_options(melee_port PRIVATE -pie -rdynamic "-Wl,-rpath,\$ORIGIN/lib" -Wl,--enable-new-dtags)
# full_guest and full_runtime call each other (the translation into the runtime's helpers, the
# dispatch back into the translation): rescan the pair as one group, as the spike's manual link did.
target_link_libraries(melee_port PRIVATE "$<LINK_GROUP:RESCAN,full_guest,full_runtime>" full_mu_net port_disc_rvz)
add_custom_command(TARGET melee_port POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PORT}/slippi_sys" "$<TARGET_FILE_DIR:melee_port>/Sys"
  VERBATIM)
melee_copy_sys_deltas(melee_port)

# The replay playback build: the same application translated against the Slippi Playback code
# set instead of the always-on one — melee_port_playback.exe on Windows, where replay validation
# (tools/replay_batch.py --engine static) runs against it. Generate with:
#   python3 port/recomp/recomp.py --sys-dir port/slippi_sys_playback --out port/generated_playback --gct-base 0x8065CC80
# (the base is the address the game loads the main GCT at, from a melee_port run's log). Only
# built when that generation exists; it is gitignored output, not shipped source.
if(NOT PORT_GEN_PLAYBACK)
  set(PORT_GEN_PLAYBACK "${PORT}/generated_playback")
endif()
if(EXISTS "${PORT_GEN_PLAYBACK}/guest_sources.cmake")
  include("${PORT_GEN_PLAYBACK}/guest_sources.cmake")
  # guest_sources.cmake uses CMAKE_CURRENT_LIST_DIR, so GUEST_SOURCES already points into the
  # playback tree here — the same inclusion trick as the Windows build.
  add_library(full_guest_playback STATIC ${GUEST_SOURCES} "${PORT_GEN_PLAYBACK}/function_names.cpp" "${PORT_GEN_PLAYBACK}/gecko_data.cpp")
  target_include_directories(full_guest_playback PUBLIC "${PORT_GEN_PLAYBACK}" "${PORT}/runtime/ppc" PRIVATE "${PORT}/runtime/hle" "${COMPAT}")
  target_compile_features(full_guest_playback PUBLIC cxx_std_17)
  target_compile_options(full_guest_playback PRIVATE ${MELEE_HOST_ARCH} -ffp-contract=off -fno-strict-aliasing -Wno-unknown-pragmas -Wno-multichar)
  set_target_properties(full_guest_playback PROPERTIES POSITION_INDEPENDENT_CODE ON)

  add_executable(melee_port_playback ../embed/yougame_embed_x11.c "${PORT}/app/main.cpp" settings_window_linux.cpp
    "${PORT}/app/source_p2p.cpp" ram_translator_stub.cpp)
  target_include_directories(melee_port_playback PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PORT}/runtime/abi" "${PORT}/app")
  target_compile_definitions(melee_port_playback PRIVATE MELEE_PORT_VERSION="${MELEE_PORT_VERSION}"
    MELEE_CPU_BASELINE_NAME="${MELEE_CPU_BASELINE}" MELEE_VERSION_COMMAS=${MELEE_VERSION_COMMAS})
  target_compile_options(melee_port_playback PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${MELEE_LINUX_COMMON_FLAGS}>")
  target_compile_features(melee_port_playback PRIVATE c_std_99)
  if(YOUGAME_RANKED_BRANCH)
    target_compile_definitions(melee_port_playback PRIVATE YOUGAME_RANKED_BRANCH=1)
  endif()
  if(YOUGAME_AGENT_TEST_HOOK)
    target_compile_definitions(melee_port_playback PRIVATE YOUGAME_AGENT_TEST_HOOK)
  endif()
  set_target_properties(melee_port_playback PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_link_options(melee_port_playback PRIVATE -pie -rdynamic "-Wl,-rpath,\$ORIGIN/lib" -Wl,--enable-new-dtags)
  target_link_libraries(melee_port_playback PRIVATE "$<LINK_GROUP:RESCAN,full_guest_playback,full_runtime>" full_mu_net port_disc_rvz)
  # No Sys copy here, deliberately: melee_port copies slippi_sys beside the exe for bare runs,
  # and both executables share the output directory — a playback copy would overwrite it whenever
  # this target relinks, handing the netplay engine the playback code set. Playback is a validation
  # tool that always runs with an explicit --sys-dir (tools/replay_compare.py passes
  # port/slippi_sys_playback itself, which is complete in-tree); the Windows build copies nothing
  # for either target and operates the same way.
endif()

# The shipped Gecko code handler executing in the static engine, against in-memory fixtures —
# no disc needed. This is the regression net for RAM-code injection on Linux: C0/C2 hooks,
# interpreted RAM continuations, the write-generation tracking.
add_executable(linux_static_gecko_test "${PORT}/tests/static_gecko_test.cpp" ram_translator_stub.cpp console_test_stubs.cpp ../embed/yougame_embed_x11.c)
target_compile_options(linux_static_gecko_test PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${MELEE_LINUX_COMMON_FLAGS}>")
target_link_libraries(linux_static_gecko_test PRIVATE "$<LINK_GROUP:RESCAN,full_guest,full_runtime>" full_mu_net port_disc_rvz)
set_target_properties(linux_static_gecko_test PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_options(linux_static_gecko_test PRIVATE -pie)
add_test(NAME linux_static_gecko COMMAND linux_static_gecko_test)
set_tests_properties(linux_static_gecko PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)

# Routine-for-routine bit parity between the translation and the GCC-built native routines
# (sourceport/game's mu_parity library): the exact proof that the static engine's floating point
# and integer behavior matches the native game's, without driving menus. Needs the disc, so it
# is not a ctest — run it with --iso <disc> --dll build-linux-game/mu_parity.so.
add_executable(linux_native_parity "${PORT}/tests/native_parity.cpp" ram_translator_stub.cpp console_test_stubs.cpp ../embed/yougame_embed_x11.c)
target_include_directories(linux_native_parity PRIVATE "${PORT}/runtime")
target_compile_options(linux_native_parity PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${MELEE_LINUX_COMMON_FLAGS}>")
target_link_libraries(linux_native_parity PRIVATE "$<LINK_GROUP:RESCAN,full_guest,full_runtime>" full_mu_net port_disc_rvz)
set_target_properties(linux_native_parity PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_options(linux_native_parity PRIVATE -pie)

# The launcher (MeleeUnlocked).
add_subdirectory(../launcher "${CMAKE_CURRENT_BINARY_DIR}/launcher")
