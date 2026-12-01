# Code style

Rules for `include/minimidi/` and its tests, examples and benchmarks. `.clang-format` owns layout; this page covers what the formatter does not decide. symusic follows the same rules, except that it spells integers with its own `u8` aliases and prefixes its macros `SYMUSIC_`.

## One table per closed set

Every fact about a channel message kind, meta type or file format is written once, in one row of an X-macro table, so that adding a kind is one new row:

```cpp
// name, status byte, data length, first field, second field, second default (empty for 1-byte)
#define MIDI_CHANNEL_MESSAGES(X)                               \
    X(NoteOff,              0x80, 2, pitch,      velocity, 0)  \
    X(NoteOn,               0x90, 2, pitch,      velocity, 0)  \
    X(PolyphonicAfterTouch, 0xA0, 2, pitch,      pressure, 0)  \
    X(ControlChange,        0xB0, 2, controller, value,    0)  \
    X(ProgramChange,        0xC0, 1, program,    ,          )  \
    X(ChannelAfterTouch,    0xD0, 1, pressure,   ,          )  \
    X(PitchBend,            0xE0, 2, lsb,        msb,      64)

enum class MessageType : std::uint8_t {
#define MIDI_MESSAGE_ENUM(name, status, n, first, second, second_default) name,
    MIDI_CHANNEL_MESSAGES(MIDI_MESSAGE_ENUM)
#undef MIDI_MESSAGE_ENUM
};

#define MIDI_DATA_FIELDS_1(first, second, second_default) std::uint8_t first = 0;
#define MIDI_DATA_FIELDS_2(first, second, second_default) \
    std::uint8_t first  = 0;                              \
    std::uint8_t second = second_default;

#define MIDI_STRUCT(name, status, n, first, second, second_default) \
    struct name {                                                   \
        static constexpr MessageType TYPE = MessageType::name;      \
        MIDI_DATA_FIELDS_##n(first, second, second_default)         \
        MIDI_EXTRAS_##name                                          \
        bool operator==(const name&) const = default;               \
    };
MIDI_CHANNEL_MESSAGES(MIDI_STRUCT)
#undef MIDI_STRUCT

inline constexpr std::array MESSAGE_INFO{
#define MIDI_INFO(name, status, n, first, second, second_default) \
    MessageInfo{#name, status, #first, #second},
    MIDI_CHANNEL_MESSAGES(MIDI_INFO)
#undef MIDI_INFO
};
```

- The table takes the row macro as its argument, its rows are aligned into columns, and a comment above it names the columns. A row macro is defined at its use and `#undef`ed on the next line; one used in several places is defined next to its table.
- Macros generate only what C++20 cannot compute: enumerators and types. Lookup tables, names and lengths are `constexpr` code over `MESSAGE_INFO`, and per-kind behavior is one template constrained by a concept that reads `T::TYPE`, not an overload per row.
- Variable length is a property of SysEx and Meta, handled by the reader and writer, not a sentinel length in a row.
- Table and row macros carry the `MIDI_` prefix and are the only macros in the header.
- `scripts/expand_xmacro.py FILE [--lines A:B] [-p BUILD_DIR]` prints a file with its macros expanded and formatted.

## Code shape

- **Code lives with the state it uses.** An operation that reads or writes an object's members is a member function and uses them directly. Do not move its body into a `detail::` function that takes the members (`buf_`, `encoding_`, a cursor) as parameters:

  ```cpp
  // Not this: each overload forwards its state to a single-use helper.
  void write(std::uint64_t delta, ChannelMessage msg) {
      detail::ChannelWire::append(buf_, delta, msg, encoding_);
  }
  ```

  The body belongs in `write`. `append_vlq`, `append_be16` and `append_be32` are writer members, because every caller passes `buf_`.
- **A helper earns its name.** A separate function, or a lambda stored in a variable, needs two or more callers, or must name a self-contained concept the caller should not have to read (a VLQ encoding, a big-endian read). A function with one caller whose body is one step of that caller is written in place.
- **Results are return values.** An output parameter is used only to append to a buffer, and then the function is a member of the type that owns the buffer.
- **Shared error context is computed once.** Invalid arguments throw `std::invalid_argument`; malformed input throws `ParseError` with the file offset, track index and event index. The track reader keeps its position and indices in a small cursor type whose members read a VLQ, a byte or a payload and throw `ParseError` with the full context, so the event loop dispatches over event kinds with no position arithmetic and no repeated error arguments.

## Names

| Entity | Style | Example |
|---|---|---|
| Types, concepts, enums, enumerators | `PascalCase` | `MidiFile`, `MessageType::NoteOn` |
| Functions, variables, public data members | `snake_case` | `ticks_per_quarter` |
| Private data members | `snake_case_` | `buf_`, `encoding_` |
| Constants, including `constexpr` tables | `UPPER_CASE` | `MESSAGE_INFO`, `MAX_MSPQ` |
| Macros | `MIDI_UPPER_CASE` | `MIDI_CHANNEL_MESSAGES` |

Fixed-width integers are `std::uint8_t` and its siblings.

- **Use the domain's word**, with the unit when it is ambiguous: `delta_ticks`, not `d`.
- **Abbreviate only as the MIDI specification does:** `tpq`, `mspq`, `vlq` and `smf` stay; other words are spelled out.
- **Do not repeat the context:** `MidiTrack::size()`, not `track_size()`.
- **The part of speech follows the role.** Actions are verbs (`write`, `push`), values are nouns without `get_`, predicates start with `is_` or `has_` and name what they test (`is_note_off()` is true for a NoteOn with velocity 0).
- **Paired operations are symmetric:** `from_bytes`/`to_bytes` in memory; a file reader, when added, is `read_file` to match `write_file`.
- **Options are named after the decision, values after the outcome:** `Encoding::Checked`, not a `bool check`.
- **Singular for one value, plural for several;** a count is `*_count`, a position `*_index`, a length in bytes `*_size`.
- **Length follows scope.** A loop index used over three lines is `i`; a variable that lives through a function is `track_index`; public names are spelled in full.

## Headers

`include/minimidi/minimidi.hpp` uses `#pragma once` only, without an `#ifndef` guard. When two vendored copies of the header meet in a build, it fails with a redefinition instead of silently keeping whichever came first.

## Comments

Comments are written for a reader of the source, human or agent; whether a tool can extract them does not matter.

**Interface comments** are a `/** ... */` block above each public type and function, and above an internal function whose contract its signature does not show. They are as complete as a NumPy docstring: a one-line summary, the behavior a caller relies on, then these sections in order, each only when it has something to say: `Parameters` (meaning, unit, valid range, default), `Returns` (what, and who owns it), `Throws` (each exception and its condition), `Notes` (complexity, invalidated references, thread safety, the reason for a surprising choice), `Examples`. Tags such as `@param` are not used.

```cpp
/**
 * Append a channel message to the current track.
 *
 * Parameters
 * ----------
 * delta : std::uint64_t
 *     Ticks since the previous event, below 2^28 (the VLQ limit).
 * msg : ChannelMessage
 *     Channel in [0, 15]. With `Encoding::Checked`, every data byte is <= 127.
 *
 * Throws
 * ------
 * std::overflow_error
 *     If `delta` is 2^28 or more.
 * std::invalid_argument
 *     If the channel or a checked data byte is out of range.
 *
 * Notes
 * -----
 * All validation checks run before the first byte is appended, so a
 * validation throw leaves the track unchanged.
 */
void write(std::uint64_t delta, ChannelMessage msg);
```

**Body comments** are `//` comments inside a function. They state invariants, units, ownership and the reason for a non-obvious choice, next to the code they constrain.

Neither kind restates the signature, narrates history or keeps commented-out code.

## C++20

Use the standard library where it states the intent: `std::span` for borrowed bytes, `std::ranges` algorithms, concepts for template constraints, `if constexpr` for per-type branches inside one template. A chain of `static_cast`s on one expression means a variable has the wrong type; fix the type.
