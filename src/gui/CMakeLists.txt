# Optional Qt6 Widgets GUI (Phase 3). Activated only when Qt6 is installed.
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(netscope_gui WIN32
  main.cpp
  MainWindow.cpp
  SessionModel.cpp
  SnapshotCards.cpp
  Theme.cpp
  TrendChart.cpp
)
target_link_libraries(netscope_gui PRIVATE
  Qt6::Widgets netscope_core netscope_storage netscope_platform)
target_compile_definitions(netscope_gui PRIVATE NETSCOPE_HAVE_PLATFORM)
