add_library(sqlitepp STATIC src/database.cpp)
target_include_directories(sqlitepp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(sqlitepp PUBLIC SQLite::SQLite3 portfolio_warnings)
target_compile_features(sqlitepp PUBLIC cxx_std_23)

if(BUILD_TESTING)
  add_executable(sqlitepp_tests tests/database_test.cpp)
  target_link_libraries(sqlitepp_tests PRIVATE sqlitepp GTest::gtest_main)
  gtest_discover_tests(sqlitepp_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES
      TIMEOUT 30
      ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1:detect_leaks=1;UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
endif()
