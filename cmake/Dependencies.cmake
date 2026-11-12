include(FetchContent)

# Release tags are pinned below. The comment on each tag is the peeled commit
# so the exact tree is visible without trusting a moving branch.

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.12.0 # 55f93686c01528224f448c19128836e7df245f72
  GIT_SHALLOW TRUE)

set(CLI11_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CLI11_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CLI11_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(CLI11_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  CLI11
  GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
  GIT_TAG v2.7.2 # cbd58a3696887b34c70949aef21a71735a0c2ad5
  GIT_SHALLOW TRUE)

set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.16.0 # 6910c9d9165801d8827d628cb72eb7ea9dd538c5
  GIT_SHALLOW TRUE)

# markd is a loopback HTTP service. TLS and compression stay off so the build
# does not depend on which optional libraries happen to be installed.
set(HTTPLIB_INSTALL OFF CACHE BOOL "" FORCE)
set(HTTPLIB_TEST OFF CACHE BOOL "" FORCE)
set(HTTPLIB_COMPILE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_REQUIRE_OPENSSL OFF CACHE BOOL "" FORCE)
set(HTTPLIB_REQUIRE_ZLIB OFF CACHE BOOL "" FORCE)
set(HTTPLIB_REQUIRE_BROTLI OFF CACHE BOOL "" FORCE)
set(HTTPLIB_REQUIRE_ZSTD OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZLIB_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_BROTLI_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
set(HTTPLIB_USE_ZSTD_IF_AVAILABLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  httplib
  GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
  GIT_TAG v0.66.0 # cdcd2ac6e6d5548b5a9130fb39ab76d2c6c614b0
  GIT_SHALLOW TRUE)

set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_BENCH OFF CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  spdlog
  GIT_REPOSITORY https://github.com/gabime/spdlog.git
  GIT_TAG v1.15.3 # 6fa36017cfd5731d617e1a934f0e5ea9c4445b13
  GIT_SHALLOW TRUE)

FetchContent_MakeAvailable(nlohmann_json CLI11 googletest httplib spdlog)

find_package(CURL REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

# Fetched headers are not system headers by default, so -Werror on our targets
# would fail the build on diagnostics inside dependencies.
function(portfolio_third_party target)
  if(NOT TARGET "${target}")
    return()
  endif()
  get_target_property(_incs "${target}" INTERFACE_INCLUDE_DIRECTORIES)
  if(NOT _incs OR _incs STREQUAL "_incs-NOTFOUND")
    return()
  endif()
  set_target_properties("${target}" PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_incs}")
endfunction()

portfolio_third_party(nlohmann_json)
portfolio_third_party(CLI11)
portfolio_third_party(httplib)
portfolio_third_party(spdlog)
portfolio_third_party(gtest)
portfolio_third_party(gtest_main)
