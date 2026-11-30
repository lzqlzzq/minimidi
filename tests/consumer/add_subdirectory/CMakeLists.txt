cmake_minimum_required(VERSION 3.21)
project(minimidi_consumer_add_subdirectory LANGUAGES CXX)

set(MINIMIDI_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." CACHE PATH "Path to minimidi source")
add_subdirectory("${MINIMIDI_SOURCE_DIR}" minimidi_sub)

add_executable(consumer_add_subdirectory ../main.cpp)
target_link_libraries(consumer_add_subdirectory PRIVATE minimidi::minimidi)
if(MSVC)
    target_compile_options(consumer_add_subdirectory PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(
        consumer_add_subdirectory PRIVATE -Wall -Wextra -Wpedantic -pedantic-errors -Werror
    )
endif()
