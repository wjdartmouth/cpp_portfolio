add_library(spend_lib STATIC
  src/parse.cpp
  src/store.cpp
  src/format.cpp
  src/commands.cpp)
target_include_directories(spend_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(spend_lib
  PUBLIC sqlitepp portfolio_warnings
  PRIVATE CLI11::CLI11)
target_compile_definitions(spend_lib PRIVATE "SPEND_VERSION=\"${PROJECT_VERSION}\"")
target_compile_features(spend_lib PUBLIC cxx_std_23)

add_executable(spend src/main.cpp)
target_link_libraries(spend PRIVATE spend_lib)
install(TARGETS spend RUNTIME DESTINATION bin)

if(BUILD_TESTING)
  add_executable(spend_tests
    tests/parse_test.cpp
    tests/store_test.cpp
    tests/commands_test.cpp)
  target_link_libraries(spend_tests PRIVATE spend_lib GTest::gtest_main)
  gtest_discover_tests(spend_tests
    DISCOVERY_MODE PRE_TEST
    PROPERTIES
      TIMEOUT 60
      ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1:detect_leaks=1;UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")
endif()
