# The Flutter tooling requires that developers have a version of Visual Studio
# installed that includes CMake 3.14 or later. You should not increase this
# version, as doing so will cause the plugin to fail to compile for some
# customers of the plugin.
cmake_minimum_required(VERSION 3.14)

# Project-level configuration.
set(PROJECT_NAME "flutter_wns_push")
project(${PROJECT_NAME} LANGUAGES CXX)

# Explicitly opt in to modern CMake behaviors to avoid warnings with recent
# versions of CMake.
cmake_policy(VERSION 3.14...3.25)

# This value is used when generating builds using this plugin, so it must
# not be changed
set(PLUGIN_NAME "flutter_wns_push_plugin")

# -----------------------------------------------------------------------------
# Windows App SDK
#
# The plugin needs only the "Foundation" part of the Windows App SDK
# (PushNotifications, AppLifecycle and the bootstrapper) for WNS push. Toasts
# use the Windows.UI.Notifications API of Windows itself, not the SDK,
# so it pulls the Microsoft.WindowsAppSDK.Foundation NuGet package (~6 MB)
# instead of the full Microsoft.WindowsAppSDK meta package.
#
# Push needs the matching Windows App Runtime (major.minor, see
# WNS_WINAPPSDK_MAJOR_MINOR) installed on the machine; toasts do not.
# -----------------------------------------------------------------------------
set(WNS_WINAPPSDK_FOUNDATION_VERSION "1.8.260803002" CACHE STRING
  "Version of the Microsoft.WindowsAppSDK.Foundation NuGet package")
# 0xMMMMNNNN: major 1, minor 8. Must match WNS_WINAPPSDK_FOUNDATION_VERSION.
set(WNS_WINAPPSDK_MAJOR_MINOR "0x00010008" CACHE STRING
  "Windows App SDK release (0xMMMMNNNN) the bootstrapper asks for")
# Optional: a folder with the already extracted package (offline builds).
set(WNS_WINAPPSDK_FOUNDATION_DIR "" CACHE PATH
  "Extracted Microsoft.WindowsAppSDK.Foundation package (skips the download)")

set(WNS_DEPS_DIR "${CMAKE_BINARY_DIR}/flutter_wns_push_deps")

if(WNS_WINAPPSDK_FOUNDATION_DIR)
  set(WNS_FOUNDATION_DIR "${WNS_WINAPPSDK_FOUNDATION_DIR}")
else()
  set(WNS_FOUNDATION_DIR
    "${WNS_DEPS_DIR}/foundation-${WNS_WINAPPSDK_FOUNDATION_VERSION}")
  if(NOT EXISTS "${WNS_FOUNDATION_DIR}/include/MddBootstrap.h")
    set(_pkg "microsoft.windowsappsdk.foundation")
    set(_ver "${WNS_WINAPPSDK_FOUNDATION_VERSION}")
    set(_nupkg "${WNS_DEPS_DIR}/${_pkg}.${_ver}.zip")
    set(_url "https://api.nuget.org/v3-flatcontainer/${_pkg}/${_ver}/${_pkg}.${_ver}.nupkg")
    message(STATUS "flutter_wns_push: downloading ${_pkg} ${_ver}")
    file(DOWNLOAD "${_url}" "${_nupkg}" STATUS _status TLS_VERIFY ON)
    list(GET _status 0 _code)
    if(NOT _code EQUAL 0)
      message(FATAL_ERROR "flutter_wns_push: download of ${_url} failed: ${_status}")
    endif()
    file(MAKE_DIRECTORY "${WNS_FOUNDATION_DIR}")
    execute_process(
      COMMAND ${CMAKE_COMMAND} -E tar xf "${_nupkg}"
      WORKING_DIRECTORY "${WNS_FOUNDATION_DIR}"
      RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
      message(FATAL_ERROR "flutter_wns_push: could not extract ${_nupkg}")
    endif()
    file(REMOVE "${_nupkg}")
  endif()
endif()

# Target architecture (Flutter builds x64 and ARM64).
if(CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]64$" OR
   MSVC_CXX_ARCHITECTURE_ID MATCHES "^[Aa][Rr][Mm]64$")
  set(WNS_ARCH "arm64")
else()
  set(WNS_ARCH "x64")
endif()

# C++/WinRT projection for the Windows App SDK metadata. The Windows SDK
# already ships the projection of the Windows.* namespaces (Include/<ver>/
# cppwinrt, on the default include path), so only the Microsoft.Windows.*
# namespaces are generated here, with the cppwinrt.exe of the same Windows SDK
# so that the generated headers match its base.h.
if(CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION)
  set(WNS_WINSDK_VERSION "${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}")
else()
  set(WNS_WINSDK_VERSION "$ENV{WindowsSDKVersion}")
  string(REGEX REPLACE "[\\/]$" "" WNS_WINSDK_VERSION "${WNS_WINSDK_VERSION}")
endif()
get_filename_component(WNS_KITS_ROOT
  "[HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots;KitsRoot10]"
  ABSOLUTE)
find_program(WNS_CPPWINRT_EXE cppwinrt
  HINTS
    "${WNS_KITS_ROOT}/bin/${WNS_WINSDK_VERSION}/x64"
    "${WNS_KITS_ROOT}/bin/${WNS_WINSDK_VERSION}/x86"
  NO_DEFAULT_PATH)
if(NOT WNS_CPPWINRT_EXE)
  message(FATAL_ERROR
    "flutter_wns_push: cppwinrt.exe not found for Windows SDK "
    "'${WNS_WINSDK_VERSION}' under '${WNS_KITS_ROOT}'. Install the Windows 10/11 "
    "SDK (10.0.19041 or later) with Visual Studio.")
endif()

set(WNS_GENERATED_DIR
  "${WNS_DEPS_DIR}/cppwinrt-${WNS_WINAPPSDK_FOUNDATION_VERSION}-${WNS_WINSDK_VERSION}")
if(NOT EXISTS "${WNS_GENERATED_DIR}/winrt/Microsoft.Windows.PushNotifications.h")
  set(_md "${WNS_FOUNDATION_DIR}/metadata")
  message(STATUS "flutter_wns_push: generating C++/WinRT projection")
  execute_process(
    COMMAND "${WNS_CPPWINRT_EXE}"
      -input "${_md}/Microsoft.Windows.PushNotifications.winmd"
      -input "${_md}/Microsoft.Windows.AppNotifications.winmd"
      -input "${_md}/Microsoft.Windows.AppLifecycle.winmd"
      -reference "${_md}"
      -reference sdk
      -output "${WNS_GENERATED_DIR}"
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    file(REMOVE_RECURSE "${WNS_GENERATED_DIR}")
    message(FATAL_ERROR "flutter_wns_push: cppwinrt failed (${_rc}): ${_out}")
  endif()
endif()

# Any new source files that you add to the plugin should be added here.
list(APPEND PLUGIN_SOURCES
  "classic_toast.cpp"
  "classic_toast.h"
  "flutter_wns_push_plugin.cpp"
  "flutter_wns_push_plugin.h"
  "main_thread_dispatcher.cpp"
  "main_thread_dispatcher.h"
  "plugin_utils.cpp"
  "plugin_utils.h"
  "toast_content.cpp"
  "toast_content.h"
  "toast_registry.cpp"
  "toast_registry.h"
)

# Define the plugin library target. Its name must not be changed (see comment
# on PLUGIN_NAME above).
add_library(${PLUGIN_NAME} SHARED
  "include/flutter_wns_push/flutter_wns_push_plugin_c_api.h"
  "flutter_wns_push_plugin_c_api.cpp"
  ${PLUGIN_SOURCES}
)

# Apply a standard set of build settings that are configured in the
# application-level CMakeLists.txt. This can be removed for plugins that want
# full control over build settings.
apply_standard_settings(${PLUGIN_NAME})

# Symbols are hidden by default to reduce the chance of accidental conflicts
# between plugins. This should not be removed; any symbols that should be
# exported should be explicitly exported with the FLUTTER_PLUGIN_EXPORT macro.
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE
  FLUTTER_PLUGIN_IMPL
  WNS_WINAPPSDK_MAJOR_MINOR=${WNS_WINAPPSDK_MAJOR_MINOR}
  WNS_WINAPPSDK_FOUNDATION_VERSION="${WNS_WINAPPSDK_FOUNDATION_VERSION}"
  WIN32_LEAN_AND_MEAN
  NOMINMAX)
target_compile_options(${PLUGIN_NAME} PRIVATE /bigobj /permissive- /Zc:__cplusplus)
# C++/WinRT pulls in <experimental/coroutine> in C++17 mode, which newer MSVC
# STL versions reject unless this is defined.
target_compile_definitions(${PLUGIN_NAME} PRIVATE _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
target_include_directories(${PLUGIN_NAME} PRIVATE
  "${WNS_GENERATED_DIR}"
  "${WNS_FOUNDATION_DIR}/include")

# Source include directories and library dependencies. Add any plugin-specific
# dependencies here.
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(${PLUGIN_NAME} PRIVATE
  flutter flutter_wrapper_plugin
  "${WNS_FOUNDATION_DIR}/lib/native/${WNS_ARCH}/Microsoft.WindowsAppRuntime.Bootstrap.lib"
  windowsapp bcrypt shell32 windowscodecs)

# List of absolute paths to libraries that should be bundled with the plugin.
# The bootstrapper DLL must sit next to the app's exe.
set(flutter_wns_push_bundled_libraries
  "${WNS_FOUNDATION_DIR}/runtimes/win-${WNS_ARCH}/native/Microsoft.WindowsAppRuntime.Bootstrap.dll"
  PARENT_SCOPE
)

# === Tests ===
# Unit tests for the logic that does not need the Windows App SDK (argument
# validation, toast XML, main-thread dispatcher). The target is built when the
# app sets include_flutter_wns_push_tests (the example does) and the test
# runner ends up next to the example's exe.
if (${include_${PROJECT_NAME}_tests})
set(TEST_RUNNER "${PROJECT_NAME}_test")
enable_testing()

# Add the Google Test dependency.
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/release-1.11.0.zip
)
# Prevent overriding the parent project's compiler/linker settings.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
# Disable install commands for gtest so it doesn't end up in the bundle.
set(INSTALL_GTEST OFF CACHE BOOL "Disable installation of googletest" FORCE)
# googletest 1.11 declares an old cmake_minimum_required, which CMake 4 rejects.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
FetchContent_MakeAvailable(googletest)

# The plugin's own sources need the Windows App SDK, so the tests only build
# the pure-logic sources.
add_executable(${TEST_RUNNER}
  test/plugin_utils_test.cpp
  test/main_thread_dispatcher_test.cpp
  test/toast_content_test.cpp
  test/toast_registry_test.cpp
  "plugin_utils.cpp"
  "plugin_utils.h"
  "toast_content.cpp"
  "toast_content.h"
  "toast_registry.cpp"
  "toast_registry.h"
  "main_thread_dispatcher.cpp"
  "main_thread_dispatcher.h"
)
apply_standard_settings(${TEST_RUNNER})
target_include_directories(${TEST_RUNNER} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(${TEST_RUNNER} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(${TEST_RUNNER} PRIVATE flutter_wrapper_plugin)
target_link_libraries(${TEST_RUNNER} PRIVATE gtest_main ole32 bcrypt shell32)

# flutter_wrapper_plugin has link dependencies on the Flutter DLL.
add_custom_command(TARGET ${TEST_RUNNER} POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${FLUTTER_LIBRARY}" $<TARGET_FILE_DIR:${TEST_RUNNER}>
  VERBATIM)

# Enable automatic test discovery.
include(GoogleTest)
gtest_discover_tests(${TEST_RUNNER})
endif()
