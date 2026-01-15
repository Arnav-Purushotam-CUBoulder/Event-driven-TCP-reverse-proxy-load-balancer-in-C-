cmake_minimum_required(VERSION 3.20)

project(PulseProxy VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "PulseProxy uses epoll and must be built on Linux. Use a Linux host or the provided Dockerfile.")
endif()

option(PULSEPROXY_BUILD_BENCH "Build benchmarking utilities" ON)

add_library(
  pulseproxy_lib
  src/config/config.cpp
  src/lb/backend_pool.cpp
  src/metrics/metrics.cpp
  src/net/buffer.cpp
  src/net/socket_ops.cpp
  src/proxy/proxy_server.cpp
  src/proxy/proxy_session.cpp
  src/reactor/epoll_reactor.cpp
)

target_include_directories(pulseproxy_lib PUBLIC include)

target_compile_options(
  pulseproxy_lib
  PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Wconversion
    -Wshadow
    -Wnon-virtual-dtor
)

add_executable(pulseproxy src/main.cpp)
target_link_libraries(pulseproxy PRIVATE pulseproxy_lib)

if(PULSEPROXY_BUILD_BENCH)
  add_executable(echo_backend bench/echo_backend.cpp)
  add_executable(load_generator bench/load_generator.cpp)
  add_executable(threaded_echo_server bench/threaded_echo_server.cpp)

  foreach(target echo_backend load_generator threaded_echo_server)
    target_compile_options(
      ${target}
      PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wshadow
    )
  endforeach()
endif()
