# minimidi

`minimidi` (v0.10) is a standalone, zero-dependency, C++20 single-header Standard MIDI File (SMF 1.0) wire library (`<minimidi/minimidi.hpp>`).

## Highlights

- **Single zero-dependency C++20 header**: `<minimidi/minimidi.hpp>` uses only the C++20 standard library (no third-party containers, no `<iostream>`, no `std::ios_base::failure`).
- **One unified `Event` model**: Both streaming `MidiTrackReader` and owning `MidiTrack` yield the exact same `Event { std::uint64_t tick; EventBody body; }` (`ChannelMessage` 4 B + zero-copy `Meta` + `SysEx`).
- **Zero-allocation streaming reader**: `MidiFileReader::from_bytes(ByteSpan)` validates `MThd` in O(1) without heap allocation and iterates lazily over `MidiTrackReader` chunks. `track.for_each(fn)` returns `std::optional<std::uint32_t>` (`eot_delta` on End-of-Track, `std::nullopt` on early stop or missing EOT) and preserves `>127` channel data bytes verbatim.
- **Scoped checked writer**: `MidiFileWriter::write_track(fn, eot_delta)` owns the `MTrk` lifecycle—auto-emitting `EndOfTrack`, backfilling chunk length, validating all SMF limits on wide inputs before narrowing, and atomically rolling back on throw.
- **24-byte arena-backed lossless DOM**: `MidiFile` / `MidiTrack` stores 24-byte trivially copyable/destructible records plus one contiguous `bytes_` arena per track, returns `const Event` from indexing/iteration, supports self-alias-safe `push`/`replace`, `compact()`, and `sort()`, and pairs checked `to_bytes()`/`write_file()` with raw-payload replay `to_bytes_raw()`/`write_file_raw()`.

## Quick start

### Streaming parse

```cpp
#include <minimidi/minimidi.hpp>

void scan(minimidi::ByteSpan bytes) {
    const auto reader = minimidi::MidiFileReader::from_bytes(bytes);
    for (minimidi::MidiTrackReader track : reader) {
        const auto eot_delta = track.for_each([](const minimidi::Event& ev) {
            if (const auto* ch = std::get_if<minimidi::ChannelMessage>(&ev.body)) {
                if (ch->is_note_off()) {
                    // NoteOff or NoteOn with velocity == 0
                }
            }
            return true; // return false to stop early
        });
        (void)eot_delta;
    }
}
```

### Scoped writing

```cpp
#include <minimidi/minimidi.hpp>

std::vector<std::uint8_t> build_midi() {
    minimidi::MidiFileWriter writer(/*format=*/1, /*ticks_per_quarter=*/960);
    writer.write_track([](minimidi::MidiTrackWriter& w) {
        w.write_tempo(0, 500000);
        w.write_time_signature(0, minimidi::TimeSignatureData{4, 4, 24, 8});
        w.write_text(0, minimidi::MetaType::TrackName, "Piano");
        w.write(0, minimidi::ChannelMessage{0, minimidi::NoteOn{60, 100}});
        w.write(480, minimidi::ChannelMessage{0, minimidi::NoteOff{60, 0}});
    }, /*eot_delta=*/0);
    return writer.finish();
}
```

### Materialized `MidiFile` & raw-payload replay

```cpp
#include <minimidi/minimidi.hpp>

void roundtrip(const std::filesystem::path& in_path, const std::filesystem::path& out_path) {
    const auto file = minimidi::MidiFile::read_file(in_path);
    file.write_file_raw(out_path);  // replays payload bytes as read, including data bytes above 127
    // file.write_file(out_path);   // validates every message and rejects out-of-range data bytes
}
```

## CMake integration (CMake 3.21+)

### Options

| Option | Default | Description |
|---|---|---|
| `MINIMIDI_BUILD_TESTS` | `OFF` | Build Catch2 unit, malformed-SMF, and header-audit tests |
| `MINIMIDI_BUILD_BENCHMARKS` | `OFF` | Build streaming vs materialized parse benchmark |
| `MINIMIDI_INSTALL` | `${PROJECT_IS_TOP_LEVEL}` | Install `<minimidi/minimidi.hpp>` and `minimidiConfig.cmake` |

### `find_package`

```cmake
find_package(minimidi 0.10 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE minimidi::minimidi)
```

### `add_subdirectory`

```cmake
add_subdirectory(3rdparty/minimidi)
target_link_libraries(my_app PRIVATE minimidi::minimidi)
```

### `FetchContent`

```cmake
include(FetchContent)
FetchContent_Declare(
    minimidi
    GIT_REPOSITORY https://github.com/lzqlzzq/minimidi.git
    GIT_TAG v0.10.0
)
FetchContent_MakeAvailable(minimidi)
target_link_libraries(my_app PRIVATE minimidi::minimidi)
```

## Building tests & benchmarks

```sh
cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure
cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan --output-on-failure
cmake -S . -B build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DMINIMIDI_BUILD_BENCHMARKS=ON \
  && cmake --build build/bench -j && ./build/bench/bench/minimidi_bench
```

## License

MIT License. See [LICENSE](LICENSE).
