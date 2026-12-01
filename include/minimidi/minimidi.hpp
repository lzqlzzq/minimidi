#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace minimidi {

// clang-format off
// name, wire value
#define MIDI_FORMATS(X) \
    X(SingleTrack, 0)   \
    X(MultiTrack,  1)   \
    X(MultiSong,   2)
// clang-format on

namespace detail {

enum class MidiFormat : std::uint16_t {
#define MIDI_FORMAT_ENUM(name, wire) name = wire,
    MIDI_FORMATS(MIDI_FORMAT_ENUM)
#undef MIDI_FORMAT_ENUM
};

inline constexpr std::array FORMAT_VALUES{
#define MIDI_FORMAT_VALUE(name, wire) std::uint16_t{wire},
    MIDI_FORMATS(MIDI_FORMAT_VALUE)
#undef MIDI_FORMAT_VALUE
};

#undef MIDI_FORMATS

[[nodiscard]] constexpr bool is_valid_format(std::uint32_t format) noexcept {
    return std::ranges::find(FORMAT_VALUES, format) != FORMAT_VALUES.end();
}

}   // namespace detail

/** Non-owning read-only view over raw Standard MIDI File (SMF) bytes. */
using ByteSpan = std::span<const std::uint8_t>;

/** Musical timing division in ticks per quarter note (MThd bit 15 == 0; valid range [1, 32767]). */
struct TpqDivision {
    std::uint16_t ticks_per_quarter;
    bool          operator==(const TpqDivision&) const = default;
};

/**
 * SMPTE timecode division (MThd bit 15 == 1).
 *
 * `frames_per_second` is negative two's-complement FPS (-24, -25, -29, or -30 in checked mode);
 * `ticks_per_frame` is sub-frame resolution ([1, 255] in checked mode).
 */
struct SmpteDivision {
    std::int8_t  frames_per_second;
    std::uint8_t ticks_per_frame;
    bool         operator==(const SmpteDivision&) const = default;
};

/** SMF MThd timing division sum type. */
using Division = std::variant<TpqDivision, SmpteDivision>;

/**
 * Parsed Standard MIDI File MThd header.
 *
 * `format` is SMF Format 0, 1, or 2; `track_count` is the declared MTrk count in MThd (which may
 * differ from actual MTrk chunks in non-conforming files).
 */
struct Header {
    std::uint16_t format      = static_cast<std::uint16_t>(detail::MidiFormat::MultiTrack);
    std::uint16_t track_count = 0;
    Division      division    = TpqDivision{960};
    bool          operator==(const Header&) const = default;
};

// clang-format off
// name, wire value
#define MIDI_META_TYPES(X)         \
    X(SequenceNumber,        0x00) \
    X(Text,                  0x01) \
    X(CopyrightNotice,       0x02) \
    X(TrackName,             0x03) \
    X(InstrumentName,        0x04) \
    X(Lyric,                 0x05) \
    X(Marker,                0x06) \
    X(CuePoint,              0x07) \
    X(MidiChannelPrefix,     0x20) \
    X(EndOfTrack,            0x2F) \
    X(SetTempo,              0x51) \
    X(SmpteOffset,           0x54) \
    X(TimeSignature,         0x58) \
    X(KeySignature,          0x59) \
    X(SequencerSpecificMeta, 0x7F)
// clang-format on

/** Well-known SMF Meta event type bytes (status 0xFF). */
enum class MetaType : std::uint8_t {
#define MIDI_META_ENUM(name, wire) name = wire,
    MIDI_META_TYPES(MIDI_META_ENUM)
#undef MIDI_META_ENUM
};

#undef MIDI_META_TYPES

/** Decoded TimeSignature Meta (0xFF 0x58); `denominator` is note value (2^k in [1, 128]). */
struct TimeSignatureData {
    std::uint8_t numerator                                  = 4;
    std::uint8_t denominator                                = 4;
    std::uint8_t clocks_per_click                           = 24;
    std::uint8_t thirty_seconds_per_beat                    = 8;
    bool         operator==(const TimeSignatureData&) const = default;
};

/** Decoded KeySignature Meta (0xFF 0x59); `fifths` in [-7, 7] (sharps > 0, flats < 0). */
struct KeySignatureData {
    std::int8_t fifths                                    = 0;
    bool        minor                                     = false;
    bool        operator==(const KeySignatureData&) const = default;
};

// clang-format off
// name, status byte, data length, first field, second field, second default (empty for 1-byte)
#define MIDI_CHANNEL_MESSAGES(X)                               \
    X(NoteOff,              0x80, 2, pitch,      velocity, 0)  \
    X(NoteOn,               0x90, 2, pitch,      velocity, 0)  \
    X(PolyphonicAfterTouch, 0xA0, 2, pitch,      pressure, 0)  \
    X(ControlChange,        0xB0, 2, controller, value,    0)  \
    X(ProgramChange,        0xC0, 1, program,    ,          )  \
    X(ChannelAfterTouch,    0xD0, 1, pressure,   ,          )  \
    X(PitchBend,            0xE0, 2, lsb,        msb,      64)
// clang-format on

/** Channel voice message kinds, ordered by status high nibble (0x80..0xE0). */
enum class MessageType : std::uint8_t {
#define MIDI_MESSAGE_ENUM(name, status, n, first, second, second_default) name,
    MIDI_CHANNEL_MESSAGES(MIDI_MESSAGE_ENUM)
#undef MIDI_MESSAGE_ENUM
};

#define MIDI_EXTRAS_NoteOff
#define MIDI_EXTRAS_NoteOn [[nodiscard]] bool is_note_off() const noexcept;
#define MIDI_EXTRAS_PolyphonicAfterTouch
#define MIDI_EXTRAS_ControlChange
#define MIDI_EXTRAS_ProgramChange
#define MIDI_EXTRAS_ChannelAfterTouch
#define MIDI_EXTRAS_PitchBend                              \
    [[nodiscard]] std::int16_t     value() const noexcept; \
    [[nodiscard]] static PitchBend from_value(std::int32_t value);

#define MIDI_DATA_FIELDS_1(first, second, second_default) std::uint8_t first = 0;
#define MIDI_DATA_FIELDS_2(first, second, second_default) \
    std::uint8_t first  = 0;                              \
    std::uint8_t second = second_default;

/**
 * Channel voice payload structs (`NoteOff`, `NoteOn`, `PolyphonicAfterTouch`, `ControlChange`,
 * `ProgramChange`, `ChannelAfterTouch`, `PitchBend`).
 *
 * Each holds 1 or 2 raw data bytes (preserving > 127 wire bytes verbatim) and exposes
 * `static constexpr MessageType TYPE`. `PitchBend` defaults to center (`lsb = 0, msb = 64`).
 */
#define MIDI_STRUCT(name, status, n, first, second, second_default)                             \
    struct name {                                                                               \
        static constexpr MessageType TYPE = MessageType::name;                                  \
        MIDI_DATA_FIELDS_##n(first, second, second_default) MIDI_EXTRAS_##name bool operator==( \
            const name&                                                                         \
        ) const = default;                                                                      \
    };
MIDI_CHANNEL_MESSAGES(MIDI_STRUCT)
#undef MIDI_STRUCT
#undef MIDI_DATA_FIELDS_1
#undef MIDI_DATA_FIELDS_2
#undef MIDI_EXTRAS_NoteOff
#undef MIDI_EXTRAS_NoteOn
#undef MIDI_EXTRAS_PolyphonicAfterTouch
#undef MIDI_EXTRAS_ControlChange
#undef MIDI_EXTRAS_ProgramChange
#undef MIDI_EXTRAS_ChannelAfterTouch
#undef MIDI_EXTRAS_PitchBend

/** Return true when `velocity == 0` (MIDI 1.0 NoteOn-as-NoteOff convention). */
inline bool NoteOn::is_note_off() const noexcept { return velocity == 0; }

/** Decode 14-bit pitch bend into [-8192, 8191] (0 = center), masking high bits of lsb/msb. */
inline std::int16_t PitchBend::value() const noexcept {
    const std::int32_t raw
        = static_cast<std::int32_t>(lsb & 0x7Fu) | (static_cast<std::int32_t>(msb & 0x7Fu) << 7);
    return static_cast<std::int16_t>(raw - 8192);
}

/**
 * Encode a signed pitch bend amount into a 14-bit `PitchBend`.
 *
 * Parameters
 * ----------
 * value : std::int32_t
 *     Bend amount in [-8192, 8191] (0 encodes to `lsb = 0, msb = 64`).
 *
 * Throws
 * ------
 * std::invalid_argument
 *     If `value` is outside [-8192, 8191].
 */
inline PitchBend PitchBend::from_value(std::int32_t value) {
    if (value < -8192 || value > 8191) {
        throw std::invalid_argument("PitchBend value must be in [-8192, 8191]");
    }
    const auto encoded = static_cast<std::uint32_t>(value + 8192);
    return PitchBend{
        static_cast<std::uint8_t>(encoded & 0x7Fu),
        static_cast<std::uint8_t>((encoded >> 7) & 0x7Fu),
    };
}

namespace detail {

struct MessageInfo {
    std::string_view name;
    std::uint8_t     status;
    std::string_view first;
    std::string_view second;

    [[nodiscard]] constexpr std::size_t data_bytes() const noexcept {
        return second.empty() ? 1u : 2u;
    }
};

inline constexpr std::array MESSAGE_INFO{
#define MIDI_INFO(name, status, n, first, second, second_default) \
    MessageInfo{#name, status, #first, #second},
    MIDI_CHANNEL_MESSAGES(MIDI_INFO)
#undef MIDI_INFO
};

// Cursor::read_channel indexes MESSAGE_INFO directly via (status - 0x80) >> 4.
static_assert([] {
    if (MESSAGE_INFO.size() != 7u) { return false; }
    for (std::size_t i = 0; i < MESSAGE_INFO.size(); ++i) {
        if (MESSAGE_INFO[i].status != 0x80u + 0x10u * i) { return false; }
    }
    return true;
}());

template<MessageType>
struct ChannelPayloadType;

#define MIDI_PAYLOAD_TYPE(name, status, n, first, second, second_default) \
    template<>                                                            \
    struct ChannelPayloadType<MessageType::name> {                        \
        using Type = name;                                                \
    };
MIDI_CHANNEL_MESSAGES(MIDI_PAYLOAD_TYPE)
#undef MIDI_PAYLOAD_TYPE
#undef MIDI_CHANNEL_MESSAGES

template<typename T>
concept ChannelPayload = std::same_as<T, typename ChannelPayloadType<T::TYPE>::Type>;

}   // namespace detail

/**
 * Tagged 3-byte channel voice payload preserving raw data bytes verbatim.
 *
 * Implicitly constructible from any channel payload struct to support `ChannelMessage`
 * aggregate initialization.
 */
class ChannelBody {
public:
    constexpr ChannelBody() noexcept = default;

    // Implicit conversion supports aggregate init: ChannelMessage{0, NoteOn{60, 100}}.
    template<detail::ChannelPayload T>
    constexpr ChannelBody(T value) noexcept :   // NOLINT(google-explicit-constructor)
        type_(T::TYPE) {
        if constexpr (detail::MESSAGE_INFO[static_cast<std::size_t>(T::TYPE)].data_bytes() == 1) {
            const auto [first] = value;
            data0_             = first;
        } else {
            const auto [first, second] = value;
            data0_                     = first;
            data1_                     = second;
        }
    }

    /** Return a copy of the payload if its active kind is `T`, or `std::nullopt` otherwise. */
    template<detail::ChannelPayload T>
    [[nodiscard]] constexpr std::optional<T> get_if() const noexcept {
        if (type_ != T::TYPE) { return std::nullopt; }
        if constexpr (detail::MESSAGE_INFO[static_cast<std::size_t>(T::TYPE)].data_bytes() == 1) {
            return T{data0_};
        } else {
            return T{data0_, data1_};
        }
    }

    constexpr bool operator==(const ChannelBody&) const = default;

private:
    friend struct ChannelMessage;
    friend class MidiTrackReader;
    friend class MidiTrackWriter;

    constexpr ChannelBody(MessageType type, std::uint8_t first, std::uint8_t second) noexcept :
        type_(type), data0_(first), data1_(second) {}

    MessageType  type_  = MessageType::NoteOff;
    std::uint8_t data0_ = 0;
    std::uint8_t data1_ = 0;
};

/**
 * Composed 4-byte channel voice message shared by streaming readers and owning tracks.
 *
 * `channel` is 0-based in [0, 15] (validated on write, not on construction).
 */
struct ChannelMessage {
    std::uint8_t channel = 0;
    ChannelBody  body    = NoteOff{};

    /** Return true for `NoteOff`, or `NoteOn` with `velocity == 0` (MIDI 1.0 convention). */
    [[nodiscard]] bool is_note_off() const noexcept {
        if (body.type_ == MessageType::NoteOff) { return true; }
        const auto note_on = body.get_if<NoteOn>();
        return note_on && note_on->is_note_off();
    }

    bool operator==(const ChannelMessage&) const = default;
};

static_assert(sizeof(ChannelBody) == 3, "ChannelBody must remain 3 bytes");
static_assert(sizeof(ChannelMessage) == 4, "ChannelMessage must remain 4 bytes");
static_assert(std::is_trivially_copyable_v<ChannelMessage>, "ChannelMessage must be trivial");
static_assert(
    std::is_trivially_destructible_v<ChannelMessage>,
    "ChannelMessage must be trivially destructible"
);

/**
 * Non-owning view of an SMF Meta event (status 0xFF).
 *
 * `data` borrows the unframed payload (excluding the VLQ length) and remains valid only while
 * the backing SMF buffer or `MidiTrack` is alive and unmodified.
 */
struct Meta {
    std::uint8_t type = 0;
    ByteSpan     data = {};

    /** Decode a 3-byte SetTempo (0x51) payload to mspq, or `std::nullopt` on mismatch. */
    [[nodiscard]] std::optional<std::uint32_t> tempo_mspq() const noexcept {
        if (type != static_cast<std::uint8_t>(MetaType::SetTempo) || data.size() != 3) {
            return std::nullopt;
        }
        return (static_cast<std::uint32_t>(data[0]) << 16)
               | (static_cast<std::uint32_t>(data[1]) << 8) | static_cast<std::uint32_t>(data[2]);
    }

    /** Decode 4-byte TimeSignature (0x58), or `std::nullopt` on mismatch / denom > 128. */
    [[nodiscard]] std::optional<TimeSignatureData> time_signature() const noexcept {
        if (type != static_cast<std::uint8_t>(MetaType::TimeSignature) || data.size() != 4) {
            return std::nullopt;
        }
        if (data[1] > 7u) { return std::nullopt; }
        return TimeSignatureData{
            data[0],
            static_cast<std::uint8_t>(1u << data[1]),
            data[2],
            data[3],
        };
    }

    /** Decode 2-byte KeySignature (0x59), or `std::nullopt` on mismatch / invalid fields. */
    [[nodiscard]] std::optional<KeySignatureData> key_signature() const noexcept {
        if (type != static_cast<std::uint8_t>(MetaType::KeySignature) || data.size() != 2) {
            return std::nullopt;
        }
        const auto fifths = static_cast<std::int8_t>(data[0]);
        if (fifths < -7 || fifths > 7 || data[1] > 1u) { return std::nullopt; }
        return KeySignatureData{fifths, data[1] != 0u};
    }

    /** View raw payload bytes as a non-owning `std::string_view` without UTF-8 validation. */
    [[nodiscard]] std::string_view text() const noexcept {
        if (data.empty()) { return {}; }
        return std::string_view(reinterpret_cast<const char*>(data.data()), data.size());
    }

    [[nodiscard]] bool operator==(const Meta& other) const noexcept {
        return type == other.type && std::ranges::equal(data, other.data);
    }
};

/**
 * Non-owning view of an SMF System Exclusive event.
 *
 * `kind` is 0xF0 (normal SysEx) or 0xF7 (escape/continuation packet); `data` borrows the
 * payload without the leading VLQ length.
 */
struct SysEx {
    std::uint8_t kind = 0xF0;
    ByteSpan     data = {};

    [[nodiscard]] bool operator==(const SysEx& other) const noexcept {
        return kind == other.kind && std::ranges::equal(data, other.data);
    }
};

/** Mutually exclusive event payload yielded by readers and tracks. */
using EventBody = std::variant<ChannelMessage, Meta, SysEx>;

/** Unified MIDI event carrying an absolute `tick` and `body` payload. */
struct Event {
    std::uint64_t tick = 0;
    EventBody     body = ChannelMessage{};

    [[nodiscard]] bool operator==(const Event&) const = default;
};

/** Structural SMF parse error carrying file-wide byte, track, and event indices. */
struct ParseError : std::runtime_error {
    std::size_t byte_offset = 0;
    std::size_t track_index = 0;
    std::size_t event_index = 0;

    ParseError(
        const std::string& message,
        std::size_t        byte_offset,
        std::size_t        track_index,
        std::size_t        event_index
    ) :
        std::runtime_error(message), byte_offset(byte_offset), track_index(track_index),
        event_index(event_index) {}
};

namespace detail {

inline constexpr std::uint64_t MAX_VLQ       = 0x10000000ull;   // 2^28 (exclusive upper bound)
inline constexpr std::uint32_t MAX_TPQ       = 32767u;
inline constexpr std::uint32_t MAX_MSPQ      = 16777215u;   // 0xFFFFFF
inline constexpr std::uint16_t MAX_TRACKS    = 65535u;
inline constexpr std::uint8_t  MAX_CHANNEL   = 15u;
inline constexpr std::uint8_t  MAX_DATA_BYTE = 127u;

[[nodiscard]] inline std::uint16_t read_be16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(p[0]) << 8) | static_cast<std::uint16_t>(p[1])
    );
}

[[nodiscard]] inline std::uint32_t read_be32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16)
           | (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

[[nodiscard]] inline std::string format_hex_byte(std::uint8_t byte) {
    static constexpr char HEX_DIGITS[] = "0123456789abcdef";
    std::string           out(2, '0');
    out[0] = HEX_DIGITS[(byte >> 4) & 0x0Fu];
    out[1] = HEX_DIGITS[byte & 0x0Fu];
    return out;
}

inline void check_vlq(std::uint64_t value, const char* label) {
    if (value >= MAX_VLQ) {
        throw std::overflow_error(std::string(label) + " exceeds 28-bit SMF VLQ ceiling (< 2^28)");
    }
}

enum class Encoding { Checked, Raw };

/**
 * Encode `division` to its 16-bit MThd wire word.
 *
 * `Encoding::Raw` still requires TPQ in [1, 32767] and negative SMPTE FPS so bit 15 encodes the
 * variant tag unambiguously; `Encoding::Checked` also enforces standard FPS and non-zero TPF.
 */
[[nodiscard]] inline std::uint16_t encode_division(const Division& division, Encoding encoding) {
    if (const auto* tpq = std::get_if<TpqDivision>(&division)) {
        if (tpq->ticks_per_quarter == 0u || tpq->ticks_per_quarter > MAX_TPQ) {
            throw std::invalid_argument("ticks_per_quarter must be in [1, 32767]");
        }
        return tpq->ticks_per_quarter;
    }
    const auto& smpte = std::get<SmpteDivision>(division);
    if (smpte.frames_per_second >= 0) {
        throw std::invalid_argument("SMPTE frames_per_second must be negative (bit 15 set)");
    }
    if (encoding == Encoding::Checked) {
        constexpr std::array<std::int8_t, 4> FRAME_RATES{-24, -25, -29, -30};
        if (std::ranges::find(FRAME_RATES, smpte.frames_per_second) == FRAME_RATES.end()) {
            throw std::invalid_argument("SMPTE frames_per_second must be -24, -25, -29, or -30");
        }
        if (smpte.ticks_per_frame == 0u) {
            throw std::invalid_argument("SMPTE ticks_per_frame must be in [1, 255]");
        }
    }
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(smpte.frames_per_second)) << 8)
        | static_cast<std::uint16_t>(smpte.ticks_per_frame)
    );
}

inline void check_data_byte(std::uint8_t value, const MessageInfo& info, std::string_view field) {
    if (value > MAX_DATA_BYTE) {
        throw std::invalid_argument(
            std::string("MIDI 7-bit data byte out of range: ")
                .append(info.name)
                .append(".")
                .append(field)
        );
    }
}

[[nodiscard]] inline std::uint8_t encode_time_sig_denominator(std::uint8_t denominator) {
    if (denominator == 0u || denominator > 128u || (denominator & (denominator - 1u)) != 0u) {
        throw std::invalid_argument("TimeSignature denominator must be a power of two in 1..128");
    }
    std::uint8_t power = 0;
    while (denominator > 1u) {
        denominator >>= 1;
        ++power;
    }
    return power;
}

// FileGuard owns the C stream. Its explicit close reports buffered write errors.
// NOLINTBEGIN(cppcoreguidelines-owning-memory)
struct FileGuard {
    std::FILE* fp = nullptr;

    explicit FileGuard(std::FILE* handle) noexcept : fp(handle) {}
    FileGuard(const FileGuard&)            = delete;
    FileGuard& operator=(const FileGuard&) = delete;

    ~FileGuard() {
        if (fp != nullptr) { std::fclose(fp); }
    }

    int close() noexcept {
        if (fp == nullptr) { return 0; }
        std::FILE* handle = fp;
        fp                = nullptr;
        return std::fclose(handle);
    }
};

[[nodiscard]] inline std::FILE* open_file_binary(
    const std::filesystem::path& path, const char* mode
) noexcept {
#ifdef _MSC_VER
    const wchar_t* wmode = (mode[0] == 'w') ? L"wb" : L"rb";
    std::FILE*     file  = nullptr;
    return (_wfopen_s(&file, path.c_str(), wmode) == 0) ? file : nullptr;
#elif defined(_WIN32)
    const wchar_t* wmode = (mode[0] == 'w') ? L"wb" : L"rb";
    return _wfopen(path.c_str(), wmode);
#else
    return std::fopen(path.c_str(), mode);
#endif
}

// NOLINTEND(cppcoreguidelines-owning-memory)

[[nodiscard]] inline std::vector<std::uint8_t> read_all_bytes(const std::filesystem::path& path) {
    // POSIX fopen can succeed on a directory and only fail later on fread.
    std::error_code error;
    if (std::filesystem::is_directory(path, error) && !error) {
        throw std::filesystem::filesystem_error(
            "Cannot read directory as MIDI file",
            path,
            std::make_error_code(std::errc::is_a_directory)
        );
    }

    errno = 0;
    FileGuard guard(open_file_binary(path, "rb"));
    if (guard.fp == nullptr) {
        const int error_code = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to open MIDI file for reading",
            path,
            std::error_code(error_code, std::generic_category())
        );
    }

    std::vector<std::uint8_t> out;
    const auto                file_size = std::filesystem::file_size(path, error);
    if (!error && file_size > 0u && file_size <= out.max_size()) {
        out.reserve(static_cast<std::size_t>(file_size));
    }

    std::array<std::uint8_t, 65536> buffer{};
    for (;;) {
        errno                   = 0;
        const std::size_t chunk = std::fread(buffer.data(), 1, buffer.size(), guard.fp);
        if (chunk > 0u) { out.insert(out.end(), buffer.data(), buffer.data() + chunk); }
        if (chunk < buffer.size()) {
            if (std::feof(guard.fp) != 0) { break; }
            if (std::ferror(guard.fp) != 0) {
#ifdef EINTR
                if (errno == EINTR) {
                    std::clearerr(guard.fp);
                    continue;
                }
#endif
                const int error_code = errno != 0 ? errno : EIO;
                throw std::filesystem::filesystem_error(
                    "Failed to read MIDI file",
                    path,
                    std::error_code(error_code, std::generic_category())
                );
            }
        }
    }
    return out;
}

inline void write_all_bytes(const std::filesystem::path& path, ByteSpan bytes) {
    errno = 0;
    FileGuard guard(open_file_binary(path, "wb"));
    if (guard.fp == nullptr) {
        const int error_code = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to open MIDI file for writing",
            path,
            std::error_code(error_code, std::generic_category())
        );
    }

    std::size_t written = 0;
    while (written < bytes.size()) {
        errno = 0;
        const std::size_t chunk
            = std::fwrite(bytes.data() + written, 1, bytes.size() - written, guard.fp);
        if (chunk > 0u) {
            written += chunk;
            continue;
        }
#ifdef EINTR
        if (errno == EINTR) {
            std::clearerr(guard.fp);
            continue;
        }
#endif
        const int error_code = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to write MIDI file", path, std::error_code(error_code, std::generic_category())
        );
    }

    errno = 0;
    if (guard.close() != 0) {
        const int error_code = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to flush/close MIDI file",
            path,
            std::error_code(error_code, std::generic_category())
        );
    }
}

}   // namespace detail

/**
 * Non-owning, zero-allocation reader for a single SMF MTrk chunk.
 *
 * Borrows the underlying SMF byte buffer; valid only while that buffer remains alive.
 */
class MidiTrackReader {
public:
    MidiTrackReader() = default;

    /** Return the raw MTrk chunk payload bytes (excluding the 8-byte chunk header). */
    [[nodiscard]] ByteSpan raw_bytes() const noexcept { return raw_bytes_; }

    /**
     * Stream decoded events in file order without heap allocation on the success path.
     *
     * Running status persists across Meta and SysEx events for real-world SMF compatibility, and
     * channel data bytes > 127 are preserved verbatim.
     *
     * Parameters
     * ----------
     * fn : Invocable(const Event&) -> convertible to bool
     *     Callback invoked for each event before End-of-Track. Returning `false` stops iteration
     *     immediately; Meta/SysEx payload spans borrow from `raw_bytes()`.
     *
     * Returns
     * -------
     * std::optional<std::uint32_t>
     *     End-of-Track delta ticks when EOT (0xFF 0x2F 0x00) is reached, or `std::nullopt` on
     *     early stop or missing EOT.
     *
     * Throws
     * ------
     * ParseError
     *     On truncated input, over-long VLQ (> 4 bytes), missing running status, unsupported
     *     status byte, or non-zero-length End-of-Track.
     *
     * Notes
     * -----
     * Never mutates the input buffer. Exceptions from `fn` propagate unchanged.
     */
    template<typename Fn>
        requires(
            std::invocable<Fn&, const Event&>
            && std::convertible_to<std::invoke_result_t<Fn&, const Event&>, bool>
        )
    [[nodiscard]] std::optional<std::uint32_t> for_each(Fn&& fn) const {
        Cursor        cursor(raw_bytes_, file_offset_, track_index_);
        std::uint64_t tick = 0;
        while (!cursor.at_end()) {
            const auto delta = cursor.read_delta_ticks();
            tick += delta;
            const auto event = cursor.read_event(tick);
            if (!event) { return delta; }
            if (!static_cast<bool>(std::invoke(fn, *event))) { return std::nullopt; }
            cursor.advance_event();
        }
        return std::nullopt;
    }

private:
    friend class MidiFileReader;

    class Cursor {
    public:
        Cursor(ByteSpan bytes, std::size_t file_offset, std::size_t track_index) noexcept :
            bytes_(bytes), file_offset_(file_offset), track_index_(track_index) {}

        [[nodiscard]] bool at_end() const noexcept { return position_ == bytes_.size(); }

        void advance_event() noexcept { ++event_index_; }

        [[nodiscard]] std::uint32_t read_delta_ticks() {
            event_start_ = position_;
            return read_vlq("delta");
        }

        [[nodiscard]] std::optional<Event> read_event(std::uint64_t tick) {
            const auto status = read_status();
            if (status < 0xF0u) { return Event{tick, read_channel(status)}; }
            if (status == 0xFFu) {
                const auto type    = read_byte("Truncated Meta event type byte");
                const auto payload = read_payload("Meta length", "Meta event payload");
                if (type == static_cast<std::uint8_t>(MetaType::EndOfTrack)) {
                    if (!payload.empty()) {
                        fail("End-of-Track Meta event must have length 0", event_start_);
                    }
                    // Signal EOT to for_each() instead of yielding a Meta event.
                    return std::nullopt;
                }
                return Event{tick, Meta{type, payload}};
            }
            if (status == 0xF0u || status == 0xF7u) {
                return Event{tick, SysEx{status, read_payload("SysEx length", "SysEx payload")}};
            }
            fail(
                "Unknown or unsupported status byte: 0x" + detail::format_hex_byte(status),
                position_ - 1
            );
        }

    private:
        [[nodiscard]] std::uint32_t read_vlq(const char* what) {
            std::uint32_t value = 0;
            for (int i = 0; i < 4; ++i) {
                if (at_end()) { fail(std::string("Truncated ") + what + " VLQ", position_); }
                const auto byte = bytes_[position_++];
                value           = (value << 7) | static_cast<std::uint32_t>(byte & 0x7Fu);
                if ((byte & 0x80u) == 0u) { return value; }
            }
            fail(std::string("Over-long ") + what + " VLQ (> 4 bytes)", position_ - 1);
        }

        [[nodiscard]] std::uint8_t read_byte(const char* message) {
            if (at_end()) { fail(message, position_); }
            return bytes_[position_++];
        }

        [[nodiscard]] ByteSpan read_payload(const char* length_name, const char* payload_name) {
            const auto length = read_vlq(length_name);
            if (length > bytes_.size() - position_) {
                fail(std::string(payload_name) + " exceeds track chunk", position_);
            }
            const auto payload = bytes_.subspan(position_, length);
            position_ += length;
            return payload;
        }

        [[nodiscard]] std::uint8_t read_status() {
            if (at_end()) { fail("Truncated MIDI event after delta", position_); }
            const auto status = bytes_[position_];
            if ((status & 0x80u) != 0u) {
                ++position_;
                // Keep running status across Meta/SysEx for real-world SMF compatibility.
                if (status < 0xF0u) { running_status_ = status; }
                return status;
            }
            if (running_status_ == 0u) {
                fail("Data byte encountered without running status", position_);
            }
            return running_status_;
        }

        [[nodiscard]] ChannelMessage read_channel(std::uint8_t status) {
            const auto& info  = detail::MESSAGE_INFO;
            const auto  index = static_cast<std::size_t>((status - info.front().status) >> 4);
            const auto  width = info[index].data_bytes();
            if (width > bytes_.size() - position_) {
                fail(
                    width == 1u ? "Truncated 1-byte channel message" :
                                  "Truncated 2-byte channel message",
                    event_start_
                );
            }
            const auto first  = bytes_[position_];
            const auto second = width == 1u ? std::uint8_t{0} : bytes_[position_ + 1];
            position_ += width;
            return {
                static_cast<std::uint8_t>(status & 0x0Fu),
                ChannelBody(static_cast<MessageType>(index), first, second),
            };
        }

        [[noreturn]] void fail(const std::string& message, std::size_t track_offset) const {
            throw ParseError(message, file_offset_ + track_offset, track_index_, event_index_);
        }

        ByteSpan     bytes_;
        std::size_t  file_offset_;
        std::size_t  track_index_;
        std::size_t  position_       = 0;
        std::size_t  event_start_    = 0;
        std::size_t  event_index_    = 0;
        std::uint8_t running_status_ = 0;
    };

    MidiTrackReader(std::size_t track_index, ByteSpan raw_bytes, std::size_t file_offset) noexcept :
        track_index_(track_index), raw_bytes_(raw_bytes), file_offset_(file_offset) {}

    std::size_t track_index_ = 0;
    ByteSpan    raw_bytes_   = {};
    std::size_t file_offset_ = 0;
};

/**
 * Non-owning pull reader for a Standard MIDI File.
 *
 * Validates MThd in O(1) with zero heap allocations and models a single-pass input range over
 * `MidiTrackReader` slices. The backing byte buffer must outlive the reader and its iterators.
 */
class MidiFileReader {
public:
    /** Input iterator yielding a `MidiTrackReader` per MTrk chunk, skipping unknown chunks. */
    class Iterator {
    public:
        using difference_type = std::ptrdiff_t;
        using value_type      = MidiTrackReader;

        Iterator() = default;

        [[nodiscard]] MidiTrackReader operator*() const noexcept { return current_; }

        /** Advance to the next MTrk chunk; throws `ParseError` on malformed chunk headers. */
        Iterator& operator++() {
            offset_ = next_offset_;
            ++track_index_;
            advance_to_track();
            return *this;
        }

        void operator++(int) { ++(*this); }

        [[nodiscard]] bool operator==(std::default_sentinel_t) const noexcept { return at_end_; }

    private:
        friend class MidiFileReader;

        Iterator(ByteSpan bytes, std::size_t start_offset) : bytes_(bytes), offset_(start_offset) {
            advance_to_track();
        }

        void advance_to_track() {
            while (offset_ < bytes_.size()) {
                if (bytes_.size() - offset_ < 8u) {
                    throw ParseError("Truncated SMF chunk header", offset_, track_index_, 0);
                }
                const std::uint8_t* const header      = bytes_.data() + offset_;
                const std::uint32_t       chunk_size  = detail::read_be32(header + 4);
                const std::size_t         body_offset = offset_ + 8u;
                if (static_cast<std::size_t>(chunk_size) > bytes_.size() - body_offset) {
                    throw ParseError(
                        "SMF chunk length exceeds input size", offset_ + 4u, track_index_, 0
                    );
                }

                const std::size_t chunk_end = body_offset + static_cast<std::size_t>(chunk_size);
                if (header[0] == 'M' && header[1] == 'T' && header[2] == 'r' && header[3] == 'k') {
                    current_ = MidiTrackReader(
                        track_index_, bytes_.subspan(body_offset, chunk_size), body_offset
                    );
                    next_offset_ = chunk_end;
                    at_end_      = false;
                    return;
                }

                // Unknown chunk: skip by declared length.
                offset_ = chunk_end;
            }
            at_end_ = true;
        }

        ByteSpan        bytes_       = {};
        std::size_t     offset_      = 0;
        std::size_t     next_offset_ = 0;
        std::size_t     track_index_ = 0;
        MidiTrackReader current_     = {};
        bool            at_end_      = true;
    };

    /**
     * Validate the SMF MThd chunk in O(1) without allocating or scanning track chunks.
     *
     * Parameters
     * ----------
     * bytes : ByteSpan
     *     Complete SMF buffer; must outlive the returned reader and any yielded views.
     *
     * Throws
     * ------
     * ParseError
     *     If MThd is truncated, lacks "MThd" magic, has header length < 6 or past EOF, uses an
     *     unsupported format, declares > 1 track in Format 0, or has 0 ticks per quarter note.
     */
    [[nodiscard]] static MidiFileReader from_bytes(ByteSpan bytes) {
        if (bytes.size() < 14u) {
            throw ParseError("SMF input shorter than 14-byte MThd header", 0, 0, 0);
        }
        if (bytes[0] != 'M' || bytes[1] != 'T' || bytes[2] != 'h' || bytes[3] != 'd') {
            throw ParseError("Invalid SMF header magic (expected MThd)", 0, 0, 0);
        }

        const std::uint32_t header_size = detail::read_be32(bytes.data() + 4);
        if (header_size < 6u) {
            throw ParseError("SMF MThd header length is less than 6 bytes", 4, 0, 0);
        }
        if (static_cast<std::size_t>(header_size) > bytes.size() - 8u) {
            throw ParseError("SMF MThd header length exceeds input size", 4, 0, 0);
        }

        const std::uint16_t format       = detail::read_be16(bytes.data() + 8);
        const std::uint16_t track_count  = detail::read_be16(bytes.data() + 10);
        const std::uint16_t raw_division = detail::read_be16(bytes.data() + 12);

        if (!detail::is_valid_format(format)) {
            throw ParseError("Unsupported SMF format: " + std::to_string(format), 8, 0, 0);
        }

        if (format == static_cast<std::uint16_t>(detail::MidiFormat::SingleTrack)
            && track_count > 1u) {
            throw ParseError("SMF Format 0 allows at most 1 track", 10, 0, 0);
        }

        Division division = TpqDivision{960};
        if ((raw_division & 0x8000u) == 0u) {
            if (raw_division == 0u) {
                throw ParseError("SMF MThd ticks_per_quarter must be non-zero", 12, 0, 0);
            }
            division = TpqDivision{raw_division};
        } else {
            division = SmpteDivision{static_cast<std::int8_t>(bytes[12]), bytes[13]};
        }

        const Header      header{format, track_count, division};
        const std::size_t first_chunk = 8u + static_cast<std::size_t>(header_size);
        return MidiFileReader(bytes, header, first_chunk);
    }

    /** Return the parsed MThd header. */
    [[nodiscard]] const Header& header() const noexcept { return header_; }
    /** Return an iterator at the first MTrk chunk (may throw `ParseError` on malformed chunks). */
    [[nodiscard]] Iterator begin() const { return Iterator(bytes_, first_chunk_offset_); }
    /** Return the end sentinel for track iteration. */
    [[nodiscard]] std::default_sentinel_t end() const noexcept { return std::default_sentinel; }

private:
    MidiFileReader(ByteSpan bytes, Header header, std::size_t first_chunk) noexcept :
        bytes_(bytes), header_(header), first_chunk_offset_(first_chunk) {}

    ByteSpan    bytes_              = {};
    Header      header_             = {};
    std::size_t first_chunk_offset_ = 0;
};

/**
 * Scoped, non-copyable, non-movable track writer passed into `MidiFileWriter::write_track`.
 *
 * Validates every argument before appending bytes, so argument-validation errors
 * (`std::invalid_argument`, `std::overflow_error`) leave the track buffer unchanged; a
 * `std::bad_alloc` mid-write can leave partial bytes appended if caught inside the `write_track`
 * callback. Always emits explicit status bytes (no running status).
 */
class MidiTrackWriter {
public:
    MidiTrackWriter(const MidiTrackWriter&)            = delete;
    MidiTrackWriter& operator=(const MidiTrackWriter&) = delete;
    MidiTrackWriter(MidiTrackWriter&&)                 = delete;
    MidiTrackWriter& operator=(MidiTrackWriter&&)      = delete;

    /**
     * Append a channel voice message to the current track.
     *
     * Parameters
     * ----------
     * delta : std::uint64_t
     *     Ticks since the previous event, in [0, 2^28 - 1].
     * msg : ChannelMessage
     *     Channel in [0, 15]. In checked mode, every active data byte must be <= 127.
     *
     * Throws
     * ------
     * std::overflow_error
     *     If `delta >= 2^28`.
     * std::invalid_argument
     *     If `msg.channel > 15` or a checked data byte exceeds 127.
     */
    void write(std::uint64_t delta, ChannelMessage msg) {
        detail::check_vlq(delta, "Event delta");
        if (msg.channel > detail::MAX_CHANNEL) {
            throw std::invalid_argument("MIDI channel must be in [0, 15]");
        }
        const auto& info       = detail::MESSAGE_INFO[static_cast<std::size_t>(msg.body.type_)];
        const bool  has_second = info.data_bytes() == 2;
        if (encoding_ == detail::Encoding::Checked) {
            detail::check_data_byte(msg.body.data0_, info, info.first);
            if (has_second) { detail::check_data_byte(msg.body.data1_, info, info.second); }
        }
        append_vlq(static_cast<std::uint32_t>(delta));
        buf_.push_back(static_cast<std::uint8_t>(info.status | msg.channel));
        buf_.push_back(msg.body.data0_);
        if (has_second) { buf_.push_back(msg.body.data1_); }
    }

    /**
     * Append a Meta event (0xFF); `EndOfTrack` (0x2F) is forbidden (emitted by `write_track`).
     *
     * Throws
     * ------
     * std::overflow_error
     *     If `delta` or `msg.data.size()` >= 2^28.
     * std::invalid_argument
     *     If `msg.type` is `EndOfTrack`, or in checked mode if `SetTempo`, `TimeSignature`,
     *     `KeySignature`, or `SmpteOffset` has an invalid payload.
     */
    void write(std::uint64_t delta, Meta msg) {
        detail::check_vlq(delta, "Event delta");
        if (msg.type == static_cast<std::uint8_t>(MetaType::EndOfTrack)) {
            throw std::invalid_argument(
                "EndOfTrack (0x2F) is emitted automatically by MidiFileWriter::write_track"
            );
        }
        detail::check_vlq(msg.data.size(), "Meta payload length");
        if (encoding_ == detail::Encoding::Checked) {
            switch (static_cast<MetaType>(msg.type)) {
            case MetaType::SetTempo:
                if (msg.tempo_mspq().value_or(0) == 0) {
                    throw std::invalid_argument("Invalid SetTempo Meta payload");
                }
                break;
            case MetaType::TimeSignature:
                if (const auto signature = msg.time_signature();
                    !signature || signature->numerator == 0) {
                    throw std::invalid_argument("Invalid TimeSignature Meta payload");
                }
                break;
            case MetaType::KeySignature:
                if (!msg.key_signature()) {
                    throw std::invalid_argument("Invalid KeySignature Meta payload");
                }
                break;
            case MetaType::SmpteOffset:
                if (msg.data.size() != 5) {
                    throw std::invalid_argument("Invalid SMPTE Offset Meta payload length");
                }
                break;
            default: break;
            }
        }
        append_vlq(static_cast<std::uint32_t>(delta));
        buf_.push_back(0xFFu);
        buf_.push_back(msg.type);
        append_vlq(static_cast<std::uint32_t>(msg.data.size()));
        buf_.insert(buf_.end(), msg.data.begin(), msg.data.end());
    }

    /**
     * Append a SysEx event (`msg.kind` must be 0xF0 or 0xF7).
     *
     * Throws `std::overflow_error` if `delta` or `msg.data.size() >= 2^28`;
     * `std::invalid_argument` if `msg.kind` is invalid.
     */
    void write(std::uint64_t delta, SysEx msg) {
        detail::check_vlq(delta, "Event delta");
        if (msg.kind != 0xF0u && msg.kind != 0xF7u) {
            throw std::invalid_argument("SysEx kind must be 0xF0 or 0xF7");
        }
        detail::check_vlq(msg.data.size(), "SysEx payload length");
        append_vlq(static_cast<std::uint32_t>(delta));
        buf_.push_back(msg.kind);
        append_vlq(static_cast<std::uint32_t>(msg.data.size()));
        buf_.insert(buf_.end(), msg.data.begin(), msg.data.end());
    }

    /** Dispatch `body` to the matching typed `write()` overload. */
    void write(std::uint64_t delta, const EventBody& body) {
        std::visit([&](const auto& payload) { write(delta, payload); }, body);
    }

    /** Append SetTempo (0x51); `mspq` in [1, 16777215] (0 allowed only in raw mode). */
    void write_tempo(std::uint64_t delta, std::uint32_t mspq) {
        if (mspq > detail::MAX_MSPQ) {
            throw std::invalid_argument("SetTempo mspq must be <= 16777215");
        }
        const std::array<std::uint8_t, 3> payload{
            static_cast<std::uint8_t>((mspq >> 16) & 0xFFu),
            static_cast<std::uint8_t>((mspq >> 8) & 0xFFu),
            static_cast<std::uint8_t>(mspq & 0xFFu),
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::SetTempo), ByteSpan{payload}});
    }

    /** Append TimeSignature (0x58); `denominator` must be a power of two in [1, 128]. */
    void write_time_signature(std::uint64_t delta, const TimeSignatureData& time_signature) {
        const std::uint8_t denominator_power
            = detail::encode_time_sig_denominator(time_signature.denominator);
        const std::array<std::uint8_t, 4> payload{
            time_signature.numerator,
            denominator_power,
            time_signature.clocks_per_click,
            time_signature.thirty_seconds_per_beat,
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), ByteSpan{payload}});
    }

    /** Append KeySignature (0x59); `fifths` must be in [-7, 7] in checked mode. */
    void write_key_signature(std::uint64_t delta, const KeySignatureData& key_signature) {
        const std::array<std::uint8_t, 2> payload{
            static_cast<std::uint8_t>(key_signature.fifths),
            static_cast<std::uint8_t>(key_signature.minor ? 1u : 0u),
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::KeySignature), ByteSpan{payload}});
    }

    /** Append a text-payload Meta event (`type` must not be `EndOfTrack`). */
    void write_text(std::uint64_t delta, MetaType type, std::string_view text) {
        const ByteSpan payload = text.empty() ?
                                     ByteSpan{} :
                                     ByteSpan{
                                         reinterpret_cast<const std::uint8_t*>(text.data()),
                                         text.size(),
                                     };
        write(delta, Meta{static_cast<std::uint8_t>(type), payload});
    }

private:
    friend class MidiFileWriter;

    MidiTrackWriter(std::vector<std::uint8_t>& buf, detail::Encoding encoding) noexcept :
        buf_(buf), encoding_(encoding) {}

    void append_vlq(std::uint32_t value) {
        // Pack 7-bit groups LSB-first, setting continuation bit 7 on all bytes before the last.
        std::array<std::uint8_t, 4> encoded{};
        std::size_t                 count = 0;
        encoded[count++]                  = static_cast<std::uint8_t>(value & 0x7Fu);
        value >>= 7;
        while (value != 0u) {
            encoded[count++] = static_cast<std::uint8_t>((value & 0x7Fu) | 0x80u);
            value >>= 7;
        }
        while (count > 0u) { buf_.push_back(encoded[--count]); }
    }

    std::vector<std::uint8_t>& buf_;
    detail::Encoding           encoding_;
};

/**
 * In-memory, non-seeking checked SMF writer.
 *
 * Owns track framing (auto-EndOfTrack, length backfill, atomic rollback on throw) and enforces
 * SMF wire limits before narrowing. Consumed by `finish()` or `write_file()`; subsequent calls
 * on a finalized or moved-from writer throw `std::logic_error`.
 */
class MidiFileWriter {
public:
    /** Construct a checked writer (`format` in {0, 1, 2}); throws on invalid arguments. */
    MidiFileWriter(std::uint32_t format, Division division) :
        MidiFileWriter(format, division, detail::Encoding::Checked) {}

    /** Construct a checked TPQ writer (`ticks_per_quarter` in [1, 32767]); throws if invalid. */
    MidiFileWriter(std::uint32_t format, std::uint32_t ticks_per_quarter) :
        MidiFileWriter(format, [ticks_per_quarter]() -> Division {
            if (ticks_per_quarter == 0u || ticks_per_quarter > detail::MAX_TPQ) {
                throw std::invalid_argument("ticks_per_quarter must be in [1, 32767]");
            }
            return TpqDivision{static_cast<std::uint16_t>(ticks_per_quarter)};
        }()) {}

    MidiFileWriter(const MidiFileWriter&)            = delete;
    MidiFileWriter& operator=(const MidiFileWriter&) = delete;

    /**
     * Move an idle writer, marking `other` as finalized (consumed).
     *
     * Throws `std::invalid_argument` if either writer is currently inside `write_track()`.
     */
    // NOLINTBEGIN(bugprone-exception-escape)
    MidiFileWriter(MidiFileWriter&& other) { *this = std::move(other); }

    MidiFileWriter& operator=(MidiFileWriter&& other) {
        if (writing_track_ || other.writing_track_) {
            throw std::invalid_argument("Cannot move an active MidiFileWriter");
        }
        if (this != &other) {
            buf_         = std::move(other.buf_);
            format_      = other.format_;
            track_count_ = other.track_count_;
            encoding_    = other.encoding_;
            finished_    = std::exchange(other.finished_, true);
        }
        return *this;
    }

    // NOLINTEND(bugprone-exception-escape)

    /**
     * Write one complete MTrk chunk with automatic End-of-Track and length backfill.
     *
     * Parameters
     * ----------
     * fn : Invocable(MidiTrackWriter&)
     *     Callback emitting track events via the scoped `MidiTrackWriter`.
     * eot_delta : std::uint64_t, default 0
     *     Delta ticks before the automatic End-of-Track (0xFF 0x2F 0x00), in [0, 2^28 - 1].
     *
     * Throws
     * ------
     * std::logic_error
     *     If this writer has already been finalized or moved from.
     * std::invalid_argument
     *     On nested `write_track()` calls or writing a second track in Format 0.
     * std::overflow_error
     *     If track count exceeds 65535, `eot_delta >= 2^28`, or chunk length exceeds UINT32_MAX.
     *
     * Notes
     * -----
     * Strong exception guarantee: if `fn` throws or a limit fails, all bytes appended for this
     * track are rolled back and the writer remains usable.
     */
    template<typename Fn>
        requires(std::invocable<Fn&, MidiTrackWriter&>)
    void write_track(Fn&& fn, std::uint64_t eot_delta = 0) {
        if (finished_) { throw std::logic_error("MidiFileWriter has already been finalized"); }
        if (writing_track_) {
            throw std::invalid_argument("Nested MidiFileWriter::write_track call is not allowed");
        }
        if (format_ == static_cast<std::uint16_t>(detail::MidiFormat::SingleTrack)
            && track_count_ >= 1u) {
            throw std::invalid_argument("SMF Format 0 allows at most 1 track");
        }
        if (track_count_ == detail::MAX_TRACKS) {
            throw std::overflow_error("SMF track count exceeds 65535");
        }
        detail::check_vlq(eot_delta, "End-of-Track delta");

        const std::size_t rollback_size = buf_.size();
        struct RollbackGuard {
            std::vector<std::uint8_t>& buf;
            bool&                      active;
            std::size_t                saved_size;
            bool                       committed = false;

            ~RollbackGuard() {
                active = false;
                if (!committed) { buf.resize(saved_size); }
            }
        } guard{buf_, writing_track_, rollback_size};

        writing_track_ = true;

        buf_.push_back('M');
        buf_.push_back('T');
        buf_.push_back('r');
        buf_.push_back('k');
        append_be32(0u);
        const std::size_t payload_start = buf_.size();

        MidiTrackWriter track_writer(buf_, encoding_);
        std::invoke(fn, track_writer);

        // Emit End-of-Track (FF 2F 00) automatically.
        track_writer.append_vlq(static_cast<std::uint32_t>(eot_delta));
        buf_.push_back(0xFFu);
        buf_.push_back(static_cast<std::uint8_t>(MetaType::EndOfTrack));
        buf_.push_back(0x00u);

        const std::size_t chunk_size = buf_.size() - payload_start;
        if (chunk_size > std::numeric_limits<std::uint32_t>::max()) {
            throw std::overflow_error("SMF MTrk chunk length exceeds UINT32_MAX");
        }
        write_be32_at(rollback_size + 4u, static_cast<std::uint32_t>(chunk_size));
        ++track_count_;
        guard.committed = true;
    }

    /**
     * Backfill MThd track count, return the SMF buffer, and consume this writer.
     *
     * Throws `std::logic_error` if already finalized/moved-from, or `std::invalid_argument` if
     * called from inside `write_track()`.
     */
    [[nodiscard]] std::vector<std::uint8_t> finish() {
        if (finished_) { throw std::logic_error("MidiFileWriter has already been finalized"); }
        if (writing_track_) {
            throw std::invalid_argument("Cannot finalize MidiFileWriter inside write_track");
        }
        write_be16_at(10u, track_count_);
        finished_ = true;
        return std::move(buf_);
    }

    /** Finalize, write all bytes to `path` (handling short writes), and consume this writer. */
    void write_file(const std::filesystem::path& path) { detail::write_all_bytes(path, finish()); }

private:
    friend struct MidiFile;

    MidiFileWriter(std::uint32_t format, Division division, detail::Encoding encoding) :
        encoding_(encoding) {
        if (!detail::is_valid_format(format)) {
            throw std::invalid_argument("SMF format must be 0, 1, or 2");
        }
        const std::uint16_t raw_division = detail::encode_division(division, encoding);
        format_                          = static_cast<std::uint16_t>(format);

        buf_.reserve(14);
        buf_.push_back('M');
        buf_.push_back('T');
        buf_.push_back('h');
        buf_.push_back('d');
        append_be32(6u);
        append_be16(format_);
        append_be16(0u);   // backfilled on finish() / write_file()
        append_be16(raw_division);
    }

    void write_be16_at(std::size_t offset, std::uint16_t value) noexcept {
        buf_[offset]      = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        buf_[offset + 1u] = static_cast<std::uint8_t>(value & 0xFFu);
    }

    void write_be32_at(std::size_t offset, std::uint32_t value) noexcept {
        buf_[offset]      = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
        buf_[offset + 1u] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
        buf_[offset + 2u] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
        buf_[offset + 3u] = static_cast<std::uint8_t>(value & 0xFFu);
    }

    void append_be16(std::uint16_t value) {
        const auto offset = buf_.size();
        buf_.resize(offset + 2u);
        write_be16_at(offset, value);
    }

    void append_be32(std::uint32_t value) {
        const auto offset = buf_.size();
        buf_.resize(offset + 4u);
        write_be32_at(offset, value);
    }

    std::vector<std::uint8_t> buf_;
    std::uint16_t             format_ = static_cast<std::uint16_t>(detail::MidiFormat::MultiTrack);
    std::uint16_t             track_count_   = 0;
    detail::Encoding          encoding_      = detail::Encoding::Checked;
    bool                      finished_      = false;
    bool                      writing_track_ = false;
};

/**
 * Arena-backed owning MIDI track storing 24-byte trivial records plus one contiguous payload arena.
 *
 * Indexing and iterating yield `const Event` values whose Meta/SysEx spans borrow from the arena
 * until the track is mutated or destroyed.
 */
class MidiTrack {
public:
    MidiTrack()                                = default;
    MidiTrack(const MidiTrack&)                = default;
    MidiTrack(MidiTrack&&) noexcept            = default;
    MidiTrack& operator=(MidiTrack&&) noexcept = default;

    MidiTrack& operator=(const MidiTrack& other) {
        if (this != &other) { *this = MidiTrack(other); }
        return *this;
    }

    /** Preserved End-of-Track delta ticks. */
    std::uint32_t eot_delta = 0;

    /** Return the number of events. */
    [[nodiscard]] std::size_t size() const noexcept { return records_.size(); }
    /** Return true if the track has no events. */
    [[nodiscard]] bool empty() const noexcept { return records_.empty(); }

    /** Pre-allocate records and payload bytes; throws `std::overflow_error` above `max_size()`. */
    void reserve(std::size_t event_count, std::size_t payload_bytes = 0) {
        if (event_count > records_.max_size() || payload_bytes > bytes_.max_size()) {
            throw std::overflow_error("MidiTrack reserve exceeds storage limits");
        }
        records_.reserve(event_count);
        if (payload_bytes > 0u) { bytes_.reserve(payload_bytes); }
    }

    /** Materialize event `i` (unchecked); spans borrow from this track until mutation. */
    [[nodiscard]] const Event operator[](std::size_t i) const noexcept {
        return materialize(records_[i]);
    }

    /** Materialize event `i`; throws `std::out_of_range` if `i >= size()`. */
    [[nodiscard]] const Event at(std::size_t i) const {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        return materialize(records_[i]);
    }

    /** Forward iterator yielding materialized `const Event` values; invalidated by mutation. */
    class Iterator {
    public:
        using difference_type = std::ptrdiff_t;
        using value_type      = Event;

        Iterator() = default;

        [[nodiscard]] const Event operator*() const noexcept { return (*track_)[index_]; }

        Iterator& operator++() noexcept {
            ++index_;
            return *this;
        }

        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++index_;
            return copy;
        }

        bool operator==(const Iterator&) const noexcept = default;

    private:
        friend class MidiTrack;

        Iterator(const MidiTrack* track, std::size_t index) noexcept :
            track_(track), index_(index) {}

        const MidiTrack* track_ = nullptr;
        std::size_t      index_ = 0;
    };

    /** Return an iterator to the first event. */
    [[nodiscard]] Iterator begin() const noexcept { return Iterator(this, 0u); }
    /** Return the past-the-end iterator. */
    [[nodiscard]] Iterator end() const noexcept { return Iterator(this, records_.size()); }

    /** Append a channel voice event at `tick`. */
    void push(std::uint64_t tick, ChannelMessage msg) { records_.push_back(Record{tick, msg}); }
    /** Append a Meta event at `tick`, copying its payload into the track arena. */
    void push(std::uint64_t tick, Meta msg) { push(Event{tick, msg}); }
    /** Append a SysEx event at `tick`, copying its payload into the track arena. */
    void push(std::uint64_t tick, SysEx msg) { push(Event{tick, msg}); }

    /**
     * Append `event` (self-alias safe if `event` borrows from this track's arena).
     *
     * Throws `std::overflow_error` if the payload arena would exceed UINT32_MAX bytes.
     */
    void push(const Event& event) {
        // Grow records_ first so bad_alloc leaves bytes_ untouched; pop_back rolls back on failure.
        records_.emplace_back();
        try {
            records_.back() = make_record(event);
        } catch (...) {
            records_.pop_back();
            throw;
        }
    }

    /**
     * Replace event `i` in place (self-alias safe against this track's arena).
     *
     * Throws `std::out_of_range` if `i >= size()`, or `std::overflow_error` on arena overflow.
     */
    void replace(std::size_t i, const Event& event) {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        records_[i] = make_record(event);
    }

    /** Remove event `i` (throws `std::out_of_range`; reclaim arena bytes via `compact()`). */
    void erase(std::size_t i) {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        records_.erase(records_.begin() + static_cast<std::ptrdiff_t>(i));
    }

    /** Stable-sort events by non-decreasing `tick` without touching the payload arena. */
    void sort() {
        std::stable_sort(records_.begin(), records_.end(), [](const Record& a, const Record& b) {
            return a.tick < b.tick;
        });
    }

    /** Remove all events, clear the payload arena, and reset `eot_delta` to 0. */
    void clear() noexcept {
        records_.clear();
        bytes_.clear();
        eot_delta = 0u;
    }

    /** Rebuild the payload arena to reclaim space orphaned by `replace()` or `erase()`. */
    void compact() {
        const auto payload_ref = [](auto& body) -> PayloadRef* {
            if (auto* ref = std::get_if<MetaRef>(&body)) { return ref; }
            return std::get_if<SysExRef>(&body);
        };
        std::size_t needed = 0;
        for (Record& record : records_) {
            if (const auto* ref = payload_ref(record.body)) { needed += ref->size; }
        }

        std::vector<std::uint8_t> next_bytes;
        // Live payloads are disjoint. Reserving their total size makes the offset updates
        // non-throwing.
        next_bytes.reserve(needed);
        for (Record& record : records_) {
            if (auto* ref = payload_ref(record.body)) {
                const auto offset = static_cast<std::uint32_t>(next_bytes.size());
                if (ref->size != 0) {
                    const auto* source = bytes_.data() + ref->offset;
                    next_bytes.insert(next_bytes.end(), source, source + ref->size);
                }
                ref->offset = offset;
            }
        }
        bytes_.swap(next_bytes);
    }

    // Every record alternative is trivially copyable and cannot become valueless.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    [[nodiscard]] bool operator==(const MidiTrack& other) const noexcept {
        if (eot_delta != other.eot_delta || records_.size() != other.records_.size()) {
            return false;
        }
        for (std::size_t i = 0; i < records_.size(); ++i) {
            if ((*this)[i] != other[i]) { return false; }
        }
        return true;
    }

private:
    struct PayloadRef {
        std::uint32_t offset;
        std::uint32_t size;
        std::uint8_t  tag;
    };
    struct MetaRef : PayloadRef {};
    struct SysExRef : PayloadRef {};

    struct Record {
        std::uint64_t                                   tick = 0;
        std::variant<ChannelMessage, MetaRef, SysExRef> body = ChannelMessage{};
    };

    static_assert(sizeof(Record) == 24, "MidiTrack::Record must be 24 bytes");
    static_assert(std::is_trivially_copyable_v<Record>, "MidiTrack::Record must be trivial");
    static_assert(
        std::is_trivially_destructible_v<Record>, "MidiTrack::Record must be trivially destructible"
    );

    [[nodiscard]] Record make_record(const Event& event) {
        return std::visit(
            [&](const auto& body) -> Record {
                using Body = std::decay_t<decltype(body)>;
                if constexpr (std::same_as<Body, ChannelMessage>) {
                    return {event.tick, body};
                } else {
                    const auto offset = append_payload(body.data);
                    const auto length = static_cast<std::uint32_t>(body.data.size());
                    if constexpr (std::same_as<Body, Meta>) {
                        return {event.tick, MetaRef{{offset, length, body.type}}};
                    } else {
                        return {event.tick, SysExRef{{offset, length, body.kind}}};
                    }
                }
            },
            event.body
        );
    }

    // NOLINTNEXTLINE(bugprone-exception-escape)
    [[nodiscard]] Event materialize(const Record& record) const noexcept {
        return std::visit(
            [&](const auto& body) -> Event {
                using Body = std::decay_t<decltype(body)>;
                if constexpr (std::same_as<Body, ChannelMessage>) {
                    return {record.tick, body};
                } else {
                    const auto data = body.size == 0 ?
                                          ByteSpan{} :
                                          ByteSpan{bytes_.data() + body.offset, body.size};
                    if constexpr (std::same_as<Body, MetaRef>) {
                        return {record.tick, Meta{body.tag, data}};
                    } else {
                        return {record.tick, SysEx{body.tag, data}};
                    }
                }
            },
            record.body
        );
    }

    [[nodiscard]] std::uint32_t append_payload(ByteSpan data) {
        if (data.empty()) { return static_cast<std::uint32_t>(bytes_.size()); }
        constexpr std::size_t MAX_ARENA = std::numeric_limits<std::uint32_t>::max();
        if (data.size() > MAX_ARENA || bytes_.size() > MAX_ARENA - data.size()
            || data.size() > bytes_.max_size() - bytes_.size()) {
            throw std::overflow_error("MidiTrack payload arena exceeds UINT32_MAX bytes");
        }
        const std::size_t destination_offset = bytes_.size();
        // Use std::less for total pointer ordering to detect spans aliasing bytes_ without UB.
        const bool self_aliased
            = !bytes_.empty() && !std::less<const std::uint8_t*>{}(data.data(), bytes_.data())
              && std::less<const std::uint8_t*>{}(data.data(), bytes_.data() + bytes_.size());
        if (self_aliased) {
            const auto source_offset = static_cast<std::size_t>(data.data() - bytes_.data());
            bytes_.resize(destination_offset + data.size());
            std::memcpy(
                bytes_.data() + destination_offset, bytes_.data() + source_offset, data.size()
            );
        } else {
            bytes_.insert(bytes_.end(), data.begin(), data.end());
        }
        return static_cast<std::uint32_t>(destination_offset);
    }

    std::vector<Record>       records_;
    std::vector<std::uint8_t> bytes_;
};

/**
 * Materialized Standard MIDI File document built over `MidiFileReader` and `MidiFileWriter`.
 *
 * `tracks.size()` is the sole track-count authority on serialization.
 */
struct MidiFile {
    std::uint16_t          format   = static_cast<std::uint16_t>(detail::MidiFormat::MultiTrack);
    Division               division = TpqDivision{960};
    std::vector<MidiTrack> tracks;

    /** Parse SMF bytes into an owning `MidiFile`, preserving > 127 bytes and EOT deltas. */
    [[nodiscard]] static MidiFile from_bytes(ByteSpan bytes) {
        const auto reader = MidiFileReader::from_bytes(bytes);
        MidiFile   file;
        file.format   = reader.header().format;
        file.division = reader.header().division;
        // Cap reservation by input size so a forged MThd track_count cannot cause huge allocations.
        file.tracks.reserve(std::min<std::size_t>(reader.header().track_count, bytes.size() / 8u));

        for (MidiTrackReader track_reader : reader) {
            MidiTrack  track;
            const auto eot  = track_reader.for_each([&](const Event& event) {
                track.push(event);
                return true;
            });
            track.eot_delta = eot.value_or(0u);
            file.tracks.push_back(std::move(track));
        }
        return file;
    }

    /** Read and parse an SMF file; throws `std::filesystem::filesystem_error` or `ParseError`. */
    [[nodiscard]] static MidiFile read_file(const std::filesystem::path& path) {
        const auto bytes = detail::read_all_bytes(path);
        return from_bytes(bytes);
    }

    /**
     * Serialize to checked SMF bytes via `MidiFileWriter`.
     *
     * Rejects unsorted ticks, invalid header/channel/Meta values, and wire overflows.
     */
    [[nodiscard]] std::vector<std::uint8_t> to_bytes() const {
        return encode(detail::Encoding::Checked);
    }

    /** Serialize with `to_bytes()` and write to `path`; throws `filesystem_error` on I/O error. */
    void write_file(const std::filesystem::path& path) const {
        detail::write_all_bytes(path, to_bytes());
    }

    /**
     * Replay raw payloads and EOT deltas with explicit status bytes (no 7-bit/Meta value checks).
     *
     * Still rejects unsorted ticks, invalid format/division/channel/SysEx kind, and wire overflows.
     */
    [[nodiscard]] std::vector<std::uint8_t> to_bytes_raw() const {
        return encode(detail::Encoding::Raw);
    }

    /** Write `to_bytes_raw()` output to `path`; throws `filesystem_error` on I/O error. */
    void write_file_raw(const std::filesystem::path& path) const {
        detail::write_all_bytes(path, to_bytes_raw());
    }

    bool operator==(const MidiFile&) const = default;

private:
    [[nodiscard]] std::vector<std::uint8_t> encode(detail::Encoding encoding) const {
        if (tracks.size() > detail::MAX_TRACKS) {
            throw std::overflow_error("SMF track count exceeds 65535");
        }
        MidiFileWriter writer(format, division, encoding);
        for (const MidiTrack& track : tracks) {
            writer.write_track(
                [&](MidiTrackWriter& output) {
                    std::uint64_t previous_tick = 0;
                    for (const Event event : track) {
                        if (event.tick < previous_tick) {
                            throw std::invalid_argument(
                                "MidiTrack events must be sorted by non-decreasing tick"
                            );
                        }
                        output.write(event.tick - previous_tick, event.body);
                        previous_tick = event.tick;
                    }
                },
                track.eot_delta
            );
        }
        return writer.finish();
    }
};

}   // namespace minimidi
