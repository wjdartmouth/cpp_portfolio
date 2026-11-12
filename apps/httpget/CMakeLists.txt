add_library(httpget_lib STATIC
  src/retry.cpp
  src/client.cpp
  src/format.cpp
  src/options.cpp
  src/run.cpp)
target_include_directories(httpget_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(httpget_lib
  PUBLIC portfolio_warnings CURL::libcurl Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json CLI11::CLI11)
target_compile_definitions(httpget_lib PRIVATE "HTTPGET_VERSION=\"${PROJECT_VERSION}\"")
target_compile_features(httpget_lib PUBLIC cxx_std_23)

add_executable(httpget src/main.cpp)
target_link_libraries(httpget PRIVATE httpget_lib)
install(TARGETS httpget RUNTIME DESTINATION bin)

if(BUILD_TESTING)
  add_executable(httpget_tests
    tests/retry_test.cpp
    tests/options_test.cpp
    tests/format_test.cpp
    tests/client_test.cpp)
  target_link_libraries(httpget_tests PRIVATE httpget_lib httplib::httplib nlohmann_json::nlohmann_json GTest::gtest_main)
  gtest_discover_tests(httpget_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1:detect_leaks=1;UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
endif()
