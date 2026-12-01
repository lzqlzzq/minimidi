cmake_minimum_required(VERSION 3.21)
project(minimidi_consumer_add_subdirectory LANGUAGES CXX)

set(MINIMIDI_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." CACHE PATH "Path to minimidi source")
add_subdirectory("${MINIMIDI_SOURCE_DIR}" minimidi_sub)

if(MINIMIDI_BUILD_BENCHMARKS)
    get_filename_component(minimidi_fixture "${MINIMIDI_SOURCE_DIR}/tests/testdata/mahler.mid" ABSOLUTE)
    get_target_property(benchmark_definitions minimidi_bench COMPILE_DEFINITIONS)
    if(NOT "MINIMIDI_BENCH_DEFAULT_MIDI=\"${minimidi_fixture}\"" IN_LIST benchmark_definitions)
        message(FATAL_ERROR "The benchmark fixture must resolve inside the minimidi source tree")
    endif()
endif()

add_executable(consumer_add_subdirectory ../main.cpp)
target_link_libraries(consumer_add_subdirectory PRIVATE minimidi::minimidi)
if(MSVC)
    target_compile_options(consumer_add_subdirectory PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(
        consumer_add_subdirectory PRIVATE -Wall -Wextra -Wpedantic -pedantic-errors -Werror
    )
endif()
