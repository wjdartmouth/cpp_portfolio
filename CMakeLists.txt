cmake_minimum_required(VERSION 3.24)

project(cpp_portfolio
  VERSION 0.1.0
  DESCRIPTION "Concurrent HTTP client, bookmark service, and expense ledger"
  LANGUAGES CXX)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/Sanitizers.cmake)
include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)
include(CTest)
include(GoogleTest)

message(STATUS "cpp_portfolio ${PROJECT_VERSION}")
message(STATUS "cpp_portfolio C++ standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "cpp_portfolio build type: ${CMAKE_BUILD_TYPE}")

add_subdirectory(libs/sqlitepp)
add_subdirectory(apps/httpget)
add_subdirectory(apps/markd)
add_subdirectory(apps/spend)
