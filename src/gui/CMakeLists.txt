# Optional Qt6 Widgets GUI (Phase 3). Activated only when Qt6 is installed.
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(netscope_widgets STATIC
  MainWindow.cpp
  Motion.cpp
  SessionModel.cpp
  SnapshotCards.cpp
  Theme.cpp
  TrendChart.cpp
  Visuals.cpp
  Widgets.cpp
  Workspace.cpp
)
target_include_directories(netscope_widgets PUBLIC .)
target_link_libraries(netscope_widgets PUBLIC
  Qt6::Widgets netscope_core netscope_storage netscope_platform)
target_compile_definitions(netscope_widgets PRIVATE NETSCOPE_HAVE_PLATFORM)

add_executable(netscope_gui WIN32 main.cpp)
target_link_libraries(netscope_gui PRIVATE netscope_widgets)

if(NETSCOPE_BUILD_TESTS)
  add_executable(netscope_gui_tests ../../tests/test_gui.cpp)
  target_link_libraries(netscope_gui_tests PRIVATE netscope_widgets netscope_mock_lib)
  add_test(NAME gui.offline COMMAND "${CMAKE_COMMAND}" -E env
    "PATH=$<TARGET_FILE_DIR:Qt6::Core>" "QT_QPA_PLATFORM=offscreen"
    "$<TARGET_FILE:netscope_gui_tests>")
endif()
