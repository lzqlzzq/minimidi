# Instructions for coding agents

`minimidi` is a standalone, zero-dependency C++20 Standard MIDI File (SMF 1.0) wire library shipped as one stdlib-only header: `include/minimidi/minimidi.hpp`. Keep code, comments, logs, and documentation in English.

Read the [code style](docs/style.md) before writing or changing code.

## Architecture & invariants

- **Single zero-dependency header (`include/minimidi/minimidi.hpp`)**:
  - `#pragma once` only; C++20 standard library headers only (no `<iostream>`, no vendored third-party headers, no `using namespace`).
  - Unified `Event` (`std::uint64_t tick` + `EventBody = std::variant<ChannelMessage, Meta, SysEx>`) shared identically by streaming `MidiTrackReader` and owning `MidiTrack`.
  - `ChannelMessage` is 4 bytes, trivially copyable/destructible, with MIDI 1.0 `is_note_off()` (`NoteOff` or `NoteOn` with `velocity == 0`).
  - `MidiFileReader::from_bytes(ByteSpan)` validates `MThd` in O(1) with zero heap allocations and is directly range-iterable over `MidiTrackReader`. `MidiTrackReader::for_each(fn)` returns `std::optional<std::uint32_t>` (`eot_delta` on EOT, `std::nullopt` on early stop or missing EOT), never mutates its input, and preserves `>127` channel data bytes verbatim.
  - `MidiFileWriter::write_track(fn, eot_delta)` owns the track lifecycle (auto-EOT, length backfill, atomic rollback on throw), validates wide inputs before narrowing, and consumes the writer on `finish()` / `write_file()` (`std::logic_error` on subsequent calls or moved-from writers).
  - `MidiTrack` stores 24-byte trivially copyable/destructible `Record`s plus one contiguous `bytes_` arena. `operator[]`, `at()`, and `Iterator::operator*()` return `const Event` (blocking `track[0] = ev` at compile time). `push()` and `replace()` are self-alias safe against `bytes_` reallocation.
  - `MidiFile` pairs checked `to_bytes()`/`write_file()` with lossless raw-payload replay `to_bytes_raw()`/`write_file_raw()`. Both reject unsorted ticks with `std::invalid_argument` before unsigned delta subtraction.
- **Fixed error taxonomy**: `ParseError`, `std::invalid_argument`, `std::overflow_error`, `std::out_of_range` (indexes only), `std::filesystem::filesystem_error` (file I/O; never `std::ios_base::failure`), `std::runtime_error`, `std::logic_error` (consumed/moved-from `MidiFileWriter`), and implicit `std::bad_alloc`.
- **MIDI policy boundary**: `minimidi` models SMF wire messages only; note pairing, track/channel grouping, `i32` tick limits, and `overflow="raise"|"clamp"` policy belong to downstream callers (such as `symusic`).

## Build & test commands

```sh
cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure
cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan --output-on-failure
cmake -S . -B build/bench -G Ninja -DCMAKE_BUILD_TYPE=Release -DMINIMIDI_BUILD_BENCHMARKS=ON \
  && cmake --build build/bench -j && ./build/bench/bench/minimidi_bench
```

Strict single-header audit:

```sh
clang++ -std=c++20 -Wall -Wextra -Wpedantic -pedantic-errors -Werror -Iinclude tests/header_audit.cpp -o /tmp/audit && /tmp/audit
g++ -std=c++20 -Wall -Wextra -Wpedantic -pedantic-errors -Werror -Iinclude tests/header_audit.cpp -o /tmp/audit && /tmp/audit
```

## Commits & PRs

Follow Conventional Commits (`<type>(<scope>): <summary>`, imperative, lowercase, no trailing period, `<= 64` chars preferred, `<= 72` max). Allowed scopes: `stream`, `dom`, `writer`, `wire`, `cmake`, `bench`, `docs`, `ci`. Keep behavior changes, refactors, and performance optimizations in separate commits.
