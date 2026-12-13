cmake_minimum_required(VERSION 3.20)
project(Walley VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ---------------------------------------------------------------------------
# WebView2 SDK (headers + loader DLL), downloaded from NuGet at configure time.
set(WEBVIEW2_VERSION "1.0.3912.50" CACHE STRING "Microsoft.Web.WebView2 NuGet package version")
set(WEBVIEW2_DIR "${CMAKE_BINARY_DIR}/_deps/webview2-${WEBVIEW2_VERSION}")
if(NOT EXISTS "${WEBVIEW2_DIR}/build/native/include/WebView2.h")
  set(_pkg "${CMAKE_BINARY_DIR}/_deps/webview2.nupkg")
  message(STATUS "Downloading Microsoft.Web.WebView2 ${WEBVIEW2_VERSION}")
  file(DOWNLOAD
    "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${WEBVIEW2_VERSION}/microsoft.web.webview2.${WEBVIEW2_VERSION}.nupkg"
    "${_pkg}" STATUS _st TLS_VERIFY ON)
  list(GET _st 0 _code)
  if(NOT _code EQUAL 0)
    message(FATAL_ERROR "Could not download the WebView2 SDK: ${_st}")
  endif()
  file(MAKE_DIRECTORY "${WEBVIEW2_DIR}")
  file(ARCHIVE_EXTRACT INPUT "${_pkg}" DESTINATION "${WEBVIEW2_DIR}")
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64" OR CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64")
  set(WEBVIEW2_ARCH arm64)
else()
  set(WEBVIEW2_ARCH x64)
endif()

# ---------------------------------------------------------------------------
add_executable(Walley WIN32
  src/main.cpp
  src/app.cpp
  src/audio.cpp
  src/desktop.cpp
  src/gfx.cpp
  src/image_wallpaper.cpp
  src/gpu.cpp
  src/json.cpp
  src/log.cpp
  src/scene_wallpaper.cpp
  src/settings.cpp
  src/ui.cpp
  src/util.cpp
  src/video_wallpaper.cpp
  src/web_wallpaper.cpp
  res/walley.rc
)

target_include_directories(Walley PRIVATE src "${WEBVIEW2_DIR}/build/native/include")
target_compile_definitions(Walley PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00)

target_link_libraries(Walley PRIVATE
  d3d11 dxgi dcomp d2d1 windowscodecs mfplat mfuuid ole32 oleaut32 shell32 shlwapi comctl32 dwmapi
  wtsapi32 uuid user32 gdi32 advapi32 propsys)

if(MSVC)
  target_compile_options(Walley PRIVATE /W4 /permissive- /utf-8 /GS /guard:cf /Gy /Gw)
  target_link_options(Walley PRIVATE /MANIFEST:NO /OPT:REF /OPT:ICF /GUARD:CF /DYNAMICBASE /NXCOMPAT)
  # Static CRT: one self-contained exe besides the WebView2 loader.
  set_property(TARGET Walley PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
  # MinGW: case-sensitive include shim and a static runtime.
  target_include_directories(Walley PRIVATE third_party/compat)
  target_compile_options(Walley PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-cast-function-type)
  target_link_options(Walley PRIVATE -municode -static -static-libgcc -static-libstdc++ -s)
endif()

add_custom_command(TARGET Walley POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${WEBVIEW2_DIR}/build/native/${WEBVIEW2_ARCH}/WebView2Loader.dll"
    "$<TARGET_FILE_DIR:Walley>/WebView2Loader.dll")

install(TARGETS Walley RUNTIME DESTINATION .)
install(FILES "${WEBVIEW2_DIR}/build/native/${WEBVIEW2_ARCH}/WebView2Loader.dll" README.md DESTINATION .)
install(DIRECTORY wallpapers/ DESTINATION wallpapers)

# Bundled wallpapers are loaded from <exe dir>\wallpapers.
add_custom_command(TARGET Walley POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/wallpapers" "$<TARGET_FILE_DIR:Walley>/wallpapers")
