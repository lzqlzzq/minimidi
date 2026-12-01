cmake_minimum_required(VERSION 3.21)
project(minimidi_consumer_find_package LANGUAGES CXX)

find_package(minimidi 0.10 CONFIG REQUIRED)

add_executable(consumer_find_package ../main.cpp)
target_link_libraries(consumer_find_package PRIVATE minimidi::minimidi)
if(MSVC)
    target_compile_options(consumer_find_package PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(
        consumer_find_package PRIVATE -Wall -Wextra -Wpedantic -pedantic-errors -Werror
    )
endif()
