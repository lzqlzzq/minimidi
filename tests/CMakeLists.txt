include(FetchContent)

if(NOT TARGET Catch2::Catch2WithMain)
    find_package(Catch2 3 QUIET)
    if(NOT Catch2_FOUND)
        # Ensure FetchContent Catch2 compiles with C++20 so std::string_view StringMaker symbols match.
        set(CMAKE_CXX_STANDARD 20)
        set(CMAKE_CXX_STANDARD_REQUIRED ON)
        FetchContent_Declare(
            Catch2
            GIT_REPOSITORY https://github.com/catchorg/Catch2.git
            GIT_TAG v3.8.1
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(Catch2)
    endif()
endif()

function(minimidi_apply_strict_warnings target strict_pedantic)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive-)
    elseif(strict_pedantic)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -pedantic-errors -Werror)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    endif()
endfunction()

add_executable(
    minimidi_tests
    test_wire.cpp
    test_reader.cpp
    test_writer.cpp
    test_dom.cpp
)
target_link_libraries(minimidi_tests PRIVATE minimidi::minimidi Catch2::Catch2WithMain)
target_compile_definitions(
    minimidi_tests
    PRIVATE MINIMIDI_TESTDATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/testdata"
)
minimidi_apply_strict_warnings(minimidi_tests OFF)

add_executable(minimidi_header_audit header_audit.cpp)
target_link_libraries(minimidi_header_audit PRIVATE minimidi::minimidi)
minimidi_apply_strict_warnings(minimidi_header_audit ON)

add_test(NAME minimidi_tests COMMAND minimidi_tests)
add_test(NAME minimidi_header_audit COMMAND minimidi_header_audit)
