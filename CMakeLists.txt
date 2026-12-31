cmake_minimum_required(VERSION 3.20)
project(NetScope VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF) # enabled only for the optional Qt GUI target
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NETSCOPE_ENABLE_GUI "Build Qt6 Widgets GUI when Qt6 is available" ON)
option(NETSCOPE_ENABLE_ANALYZE "Enable MSVC /analyze static analysis (Debug)" ON)
option(NETSCOPE_BUILD_TESTS "Build unit tests and offline mocks" ON)

if(MSVC)
  add_compile_options(/W4 /WX /permissive- /utf-8 /Zc:__cplusplus)
  if(NETSCOPE_ENABLE_ANALYZE AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(/analyze:quiet)
  endif()
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Werror)
endif()

add_library(netscope_core STATIC
  src/core/Error.cpp
  src/core/Types.cpp
  src/core/CancellationToken.cpp
  src/core/TaskScheduler.cpp
  src/core/Statistics.cpp
  src/core/Engine.cpp
  src/core/Redaction.cpp
  src/core/Validation.cpp
)
target_include_directories(netscope_core PUBLIC src/core)

if(WIN32)
  add_library(netscope_platform STATIC
    src/platform/WinHandle.cpp
    src/platform/AsyncProbeProvider.cpp
    src/platform/SnapshotWin32.cpp
    src/platform/DnsWin32.cpp
    src/platform/IcmpWin32.cpp
    src/platform/TcpWin32.cpp
    src/platform/WinHttpAdapter.cpp
    src/platform/HttpProxyAdapter.cpp
    src/platform/Socks5Adapter.cpp
    src/platform/ProbeBackendWin32.cpp
  )
  target_include_directories(netscope_platform PUBLIC src/platform)
  target_link_libraries(netscope_platform PUBLIC netscope_core
    ws2_32 iphlpapi winhttp schannel crypt32 secur32)
endif()

add_library(netscope_storage STATIC
  src/storage/HistoryStore.cpp
  src/storage/Exporter.cpp
  src/storage/Json.cpp
)
target_include_directories(netscope_storage PUBLIC src/storage)
target_link_libraries(netscope_storage PUBLIC netscope_core)

add_executable(netscope_cli src/cli/main.cpp)
target_link_libraries(netscope_cli PRIVATE netscope_core netscope_storage)
if(WIN32)
  target_link_libraries(netscope_cli PRIVATE netscope_platform)
  target_compile_definitions(netscope_cli PRIVATE NETSCOPE_HAVE_PLATFORM)
endif()

if(NETSCOPE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

set(NETSCOPE_GUI_STATUS "disabled by option")
if(NETSCOPE_ENABLE_GUI)
  find_package(Qt6 QUIET COMPONENTS Widgets)
  if(Qt6_FOUND)
    message(STATUS "NetScope: Qt6 Widgets found, GUI target enabled")
    add_subdirectory(src/gui)
    set(NETSCOPE_GUI_STATUS "enabled (Qt6 ${Qt6_VERSION})")
  else()
    message(STATUS "NetScope: Qt6 Widgets NOT installed; GUI target skipped (CLI core only)")
    set(NETSCOPE_GUI_STATUS "skipped: Qt6 Widgets not installed")
  endif()
endif()
message(STATUS "NetScope GUI: ${NETSCOPE_GUI_STATUS}")

# Install only NetScope's own binaries and license; Qt is supplied separately.
install(TARGETS netscope_cli RUNTIME DESTINATION .)
if(TARGET netscope_gui)
  install(TARGETS netscope_gui RUNTIME DESTINATION .)
endif()
install(FILES LICENSE DESTINATION .)
