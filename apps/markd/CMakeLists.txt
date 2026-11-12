add_library(markd_lib STATIC
  src/store.cpp
  src/server.cpp)
target_include_directories(markd_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(markd_lib
  PUBLIC sqlitepp portfolio_warnings httplib::httplib spdlog::spdlog Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json CLI11::CLI11)
target_compile_definitions(markd_lib PRIVATE "MARKD_VERSION=\"${PROJECT_VERSION}\"")
target_compile_features(markd_lib PUBLIC cxx_std_23)

add_executable(markd src/main.cpp)
target_link_libraries(markd PRIVATE markd_lib)
install(TARGETS markd RUNTIME DESTINATION bin)

if(BUILD_TESTING)
  add_executable(markd_tests
    tests/store_test.cpp
    tests/server_test.cpp)
  target_link_libraries(markd_tests PRIVATE markd_lib nlohmann_json::nlohmann_json GTest::gtest_main)
  gtest_discover_tests(markd_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1:detect_leaks=1;UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
endif()
