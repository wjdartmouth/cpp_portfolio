option(PORTFOLIO_ENABLE_SANITIZERS
       "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

if(PORTFOLIO_ENABLE_SANITIZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "PORTFOLIO_ENABLE_SANITIZERS supports GCC and Clang")
  endif()
  message(STATUS "cpp_portfolio: AddressSanitizer and UndefinedBehaviorSanitizer enabled")
  add_compile_options(
    -fsanitize=address,undefined
    -fno-omit-frame-pointer
    -fno-sanitize-recover=undefined
    -g)
  add_link_options(-fsanitize=address,undefined)
endif()
