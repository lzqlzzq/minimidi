add_executable(minimidi_bench bench_parse.cpp)
target_link_libraries(minimidi_bench PRIVATE minimidi::minimidi)
target_compile_definitions(
    minimidi_bench
    PRIVATE MINIMIDI_BENCH_DEFAULT_MIDI="${minimidi_SOURCE_DIR}/tests/testdata/mahler.mid"
)
if(MSVC)
    target_compile_options(minimidi_bench PRIVATE /W4 /WX /permissive-)
else()
    target_compile_options(minimidi_bench PRIVATE -Wall -Wextra -Wpedantic -pedantic-errors -Werror)
endif()
