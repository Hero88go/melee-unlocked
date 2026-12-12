# The plugin loader (mu_plugin.h): SHFFL's API 1 table beside an API 2 plugin, on every platform (LoadLibraryExW on
# Windows, dlopen elsewhere). Two test libraries from one source. Shared by the default test configuration and the
# native Linux build.
if(TARGET port_mu_plugin_test)
  return()
endif()
set(MU_PLUGIN_TEST_PORT "${CMAKE_CURRENT_LIST_DIR}/..")
foreach(api 1 2)
  add_library(mu_plugin_test_v${api} SHARED "${MU_PLUGIN_TEST_PORT}/tests/mu_plugin_test_dll.cpp")
  target_include_directories(mu_plugin_test_v${api} PRIVATE "${MU_PLUGIN_TEST_PORT}/runtime/host")
  target_compile_definitions(mu_plugin_test_v${api} PRIVATE MU_TEST_PLUGIN_API=${api})
  target_compile_features(mu_plugin_test_v${api} PRIVATE cxx_std_17)
  # Only what MU_PLUGIN_EXPORT marks is visible, as in a real plugin.
  set_target_properties(mu_plugin_test_v${api} PROPERTIES CXX_VISIBILITY_PRESET hidden)
endforeach()
add_executable(port_mu_plugin_test "${MU_PLUGIN_TEST_PORT}/tests/mu_plugin_test.cpp" "${MU_PLUGIN_TEST_PORT}/runtime/host/mu_plugin.cpp"
  "${MU_PLUGIN_TEST_PORT}/third_party/imgui/imgui.cpp" "${MU_PLUGIN_TEST_PORT}/third_party/imgui/imgui_draw.cpp"
  "${MU_PLUGIN_TEST_PORT}/third_party/imgui/imgui_tables.cpp" "${MU_PLUGIN_TEST_PORT}/third_party/imgui/imgui_widgets.cpp")
target_include_directories(port_mu_plugin_test PRIVATE "${MU_PLUGIN_TEST_PORT}/runtime/host" "${MU_PLUGIN_TEST_PORT}/runtime/hle"
  "${MU_PLUGIN_TEST_PORT}/third_party/imgui")
target_compile_definitions(port_mu_plugin_test PRIVATE NOMINMAX)
target_compile_features(port_mu_plugin_test PRIVATE cxx_std_17)
target_link_libraries(port_mu_plugin_test PRIVATE ${CMAKE_DL_LIBS})
add_dependencies(port_mu_plugin_test mu_plugin_test_v1 mu_plugin_test_v2)
add_test(NAME port_mu_plugin COMMAND port_mu_plugin_test "$<TARGET_FILE_DIR:mu_plugin_test_v1>")
