add_library(netscope_mock_lib STATIC MockServer.cpp)
target_include_directories(netscope_mock_lib PUBLIC .)
target_link_libraries(netscope_mock_lib PUBLIC netscope_platform)

# Local isolated loopback server harness for manual / real-machine GUI acceptance.
add_executable(netscope_mock_harness mock_harness.cpp)
target_link_libraries(netscope_mock_harness PRIVATE netscope_mock_lib netscope_core)

add_executable(netscope_unit_tests
  main.cpp
  test_core.cpp
  test_storage.cpp
  test_probes.cpp
  test_cancel_async.cpp
  test_cli.cpp
  test_session.cpp
  test_fixture_abc.cpp
  ../src/gui/SessionModel.cpp
)
target_include_directories(netscope_unit_tests PRIVATE . ../src/gui)
target_compile_definitions(netscope_unit_tests PRIVATE
  NETSCOPE_CLI_PATH="$<TARGET_FILE:netscope_cli>")
target_link_libraries(netscope_unit_tests PRIVATE
  netscope_core netscope_platform netscope_storage netscope_mock_lib)

add_test(NAME core.unit COMMAND netscope_unit_tests core)
add_test(NAME session.unit COMMAND netscope_unit_tests session)
add_test(NAME fixture.abc_stats COMMAND netscope_unit_tests fixture)
add_test(NAME storage.unit COMMAND netscope_unit_tests storage)
add_test(NAME probes.offline COMMAND netscope_unit_tests probes)
add_test(NAME cancel_async.offline COMMAND netscope_unit_tests cancel_async)

# End-to-end CLI test launches an offline loopback mock via the unit-test harness.
add_test(NAME cli.offline_mock COMMAND netscope_unit_tests cli)
