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

/// Read-only view over raw Standard MIDI File (SMF) bytes.
using ByteSpan = std::span<const std::uint8_t>;

/// Musical timing division in ticks per quarter note (SMF bit 15 == 0).
struct TpqDivision {
    std::uint16_t ticks_per_quarter;
    bool          operator==(const TpqDivision&) const = default;
};

/// SMPTE timecode division (SMF bit 15 == 1): negative two's-complement FPS (-24, -25, -29, -30)
/// and sub-frame ticks per frame.
struct SmpteDivision {
    std::int8_t  frames_per_second;
    std::uint8_t ticks_per_frame;
    bool         operator==(const SmpteDivision&) const = default;
};

/// SMF MThd timing division sum type.
using Division = std::variant<TpqDivision, SmpteDivision>;

/// Parsed Standard MIDI File MThd header.
struct Header {
    std::uint16_t format                          = 1;   ///< SMF Format 0, 1, or 2.
    std::uint16_t track_count                     = 0;   ///< Declared MTrk count in MThd.
    Division      division                        = TpqDivision{960};
    bool          operator==(const Header&) const = default;
};

/// Well-known SMF Meta event type bytes (status 0xFF).
enum class MetaType : std::uint8_t {
    Text          = 0x01,
    TrackName     = 0x03,
    Lyric         = 0x05,
    Marker        = 0x06,
    EndOfTrack    = 0x2F,
    SetTempo      = 0x51,
    SmpteOffset   = 0x54,
    TimeSignature = 0x58,
    KeySignature  = 0x59
};

/// Decoded payload of a TimeSignature Meta event (0xFF 0x58).
struct TimeSignatureData {
    std::uint8_t numerator                                  = 4;
    std::uint8_t denominator                                = 4;
    std::uint8_t clocks_per_click                           = 24;
    std::uint8_t thirty_seconds_per_beat                    = 8;
    bool         operator==(const TimeSignatureData&) const = default;
};

/// Decoded payload of a KeySignature Meta event (0xFF 0x59).
struct KeySignatureData {
    std::int8_t fifths = 0;   ///< Sharps (>0) or flats (<0), valid range -7..7.
    bool        minor  = false;
    bool        operator==(const KeySignatureData&) const = default;
};

// Fixed-size channel voice payloads (1..2 bytes; preserve raw >127 data bytes verbatim).

struct NoteOff {
    std::uint8_t pitch                            = 0;
    std::uint8_t velocity                         = 0;
    bool         operator==(const NoteOff&) const = default;
};

struct NoteOn {
    std::uint8_t       pitch    = 0;
    std::uint8_t       velocity = 0;
    [[nodiscard]] bool is_note_off() const noexcept { return velocity == 0; }
    bool               operator==(const NoteOn&) const = default;
};

struct PolyPressure {
    std::uint8_t pitch                                 = 0;
    std::uint8_t pressure                              = 0;
    bool         operator==(const PolyPressure&) const = default;
};

struct ControlChange {
    std::uint8_t number                                 = 0;
    std::uint8_t value                                  = 0;
    bool         operator==(const ControlChange&) const = default;
};

struct ProgramChange {
    std::uint8_t program                                = 0;
    bool         operator==(const ProgramChange&) const = default;
};

struct ChannelPressure {
    std::uint8_t pressure                                 = 0;
    bool         operator==(const ChannelPressure&) const = default;
};

/// 14-bit channel pitch bend payload (center 0 == 8192 -> lsb=0, msb=64).
struct PitchBend {
    std::uint8_t lsb = 0;
    std::uint8_t msb = 64;

    /// Symmetric 14-bit decode to [-8192, 8191] (masks high bits so raw >127 bytes never UB).
    [[nodiscard]] std::int16_t value() const noexcept {
        const std::int32_t raw = static_cast<std::int32_t>(lsb & 0x7Fu)
                                 | (static_cast<std::int32_t>(msb & 0x7Fu) << 7);
        return static_cast<std::int16_t>(raw - 8192);
    }

    /// Checked wide encode from [-8192, 8191]; throws std::invalid_argument out of range.
    [[nodiscard]] static PitchBend from_value(std::int32_t value) {
        if (value < -8192 || value > 8191) {
            throw std::invalid_argument("PitchBend value must be in [-8192, 8191]");
        }
        const auto encoded = static_cast<std::uint32_t>(value + 8192);
        return PitchBend{
            static_cast<std::uint8_t>(encoded & 0x7Fu),
            static_cast<std::uint8_t>((encoded >> 7) & 0x7Fu),
        };
    }

    bool operator==(const PitchBend&) const = default;
};

/// Mutually exclusive 7-branch channel voice payload (3 bytes).
using ChannelBody = std::variant<
    NoteOff,
    NoteOn,
    PolyPressure,
    ControlChange,
    ProgramChange,
    ChannelPressure,
    PitchBend>;

/// Composed 4-byte channel voice message shared by streaming readers and owning tracks.
struct ChannelMessage {
    std::uint8_t channel = 0;   ///< Channel index 0..15.
    ChannelBody  body    = NoteOff{};

    /// MIDI 1.0 note-off predicate: NoteOff, or NoteOn with velocity == 0.
    [[nodiscard]] bool is_note_off() const noexcept {
        if (std::holds_alternative<NoteOff>(body)) { return true; }
        if (const auto* on = std::get_if<NoteOn>(&body)) { return on->is_note_off(); }
        return false;
    }

    bool operator==(const ChannelMessage&) const = default;
};

#if !defined(_LIBCPP_VERSION)
static_assert(sizeof(ChannelBody) == 3, "ChannelBody must remain 3 bytes");
static_assert(sizeof(ChannelMessage) == 4, "ChannelMessage must remain 4 bytes");
#else
static_assert(sizeof(ChannelBody) <= 8, "ChannelBody must remain compact on libc++");
static_assert(sizeof(ChannelMessage) <= 12, "ChannelMessage must remain compact on libc++");
#endif
static_assert(std::is_trivially_copyable_v<ChannelMessage>, "ChannelMessage must be trivial");
static_assert(
    std::is_trivially_destructible_v<ChannelMessage>,
    "ChannelMessage must be trivially destructible"
);

/// Zero-copy Meta event view (explicit type byte + raw payload bytes without VLQ framing).
struct Meta {
    std::uint8_t type = 0;
    ByteSpan     data = {};

    /// Decodes a 3-byte SetTempo (0x51) payload to microseconds per quarter note.
    [[nodiscard]] std::optional<std::uint32_t> tempo_mspq() const noexcept {
        if (type != static_cast<std::uint8_t>(MetaType::SetTempo) || data.size() != 3) {
            return std::nullopt;
        }
        return (static_cast<std::uint32_t>(data[0]) << 16)
               | (static_cast<std::uint32_t>(data[1]) << 8) | static_cast<std::uint32_t>(data[2]);
    }

    /// Decodes a 4-byte TimeSignature (0x58) payload; rejects denominator_pow > 7 (> 128).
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

    /// Decodes a 2-byte KeySignature (0x59) payload; rejects fifths outside -7..7 or minor > 1.
    [[nodiscard]] std::optional<KeySignatureData> key_signature() const noexcept {
        if (type != static_cast<std::uint8_t>(MetaType::KeySignature) || data.size() != 2) {
            return std::nullopt;
        }
        const auto fifths = static_cast<std::int8_t>(data[0]);
        if (fifths < -7 || fifths > 7 || data[1] > 1u) { return std::nullopt; }
        return KeySignatureData{fifths, data[1] != 0u};
    }

    /// Reinterprets raw payload bytes as a non-owning string_view (no UTF-8 validation).
    [[nodiscard]] std::string_view text() const noexcept {
        if (data.empty()) { return {}; }
        return std::string_view(reinterpret_cast<const char*>(data.data()), data.size());
    }

    [[nodiscard]] bool operator==(const Meta& other) const noexcept {
        return type == other.type && std::ranges::equal(data, other.data);
    }
};

/// Zero-copy System Exclusive event view (0xF0 normal or 0xF7 escape/continuation packet).
struct SysEx {
    std::uint8_t kind = 0xF0;
    ByteSpan     data = {};

    [[nodiscard]] bool operator==(const SysEx& other) const noexcept {
        return kind == other.kind && std::ranges::equal(data, other.data);
    }
};

/// Mutually exclusive event body yielded by readers and tracks.
using EventBody = std::variant<ChannelMessage, Meta, SysEx>;

/// Single unified MIDI event aggregate (monotonic accumulated u64 tick + EventBody).
struct Event {
    std::uint64_t tick = 0;
    EventBody     body = ChannelMessage{};

    [[nodiscard]] bool operator==(const Event&) const = default;
};

/// Structural SMF parse error carrying file-wide byte offset, track index, and event index.
struct ParseError : std::runtime_error {
    std::size_t byte_offset = 0;
    std::size_t track_index = 0;
    std::size_t event_index = 0;

    ParseError(const std::string& msg, std::size_t off, std::size_t trk, std::size_t ev) :
        std::runtime_error(msg), byte_offset(off), track_index(trk), event_index(ev) {}
};

namespace detail {

inline constexpr std::uint64_t kMaxVlq      = 0x10000000ull;   // 2^28 (exclusive upper bound)
inline constexpr std::uint32_t kMaxTpq      = 32767u;
inline constexpr std::uint32_t kMaxMspq     = 16777215u;   // 0xFFFFFF
inline constexpr std::uint16_t kMaxTracks   = 65535u;
inline constexpr std::uint8_t  kMaxChannel  = 15u;
inline constexpr std::uint8_t  kMaxDataByte = 127u;

[[nodiscard]] inline std::uint16_t read_be16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(p[0]) << 8) | static_cast<std::uint16_t>(p[1])
    );
}

[[nodiscard]] inline std::uint32_t read_be32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16)
           | (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}

inline void append_be16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
}

inline void append_be32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(value & 0xFFu));
}

inline void write_be16_at(std::uint8_t* p, std::uint16_t value) noexcept {
    p[0] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    p[1] = static_cast<std::uint8_t>(value & 0xFFu);
}

inline void write_be32_at(std::uint8_t* p, std::uint32_t value) noexcept {
    p[0] = static_cast<std::uint8_t>((value >> 24) & 0xFFu);
    p[1] = static_cast<std::uint8_t>((value >> 16) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((value >> 8) & 0xFFu);
    p[3] = static_cast<std::uint8_t>(value & 0xFFu);
}

[[nodiscard]] inline std::string format_hex_byte(std::uint8_t byte) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string           out(2, '0');
    out[0] = kHex[(byte >> 4) & 0x0Fu];
    out[1] = kHex[byte & 0x0Fu];
    return out;
}

inline void check_vlq(std::uint64_t value, const char* label) {
    if (value >= kMaxVlq) {
        throw std::overflow_error(std::string(label) + " exceeds 28-bit SMF VLQ ceiling (< 2^28)");
    }
}

inline void append_vlq(std::vector<std::uint8_t>& out, std::uint32_t value) {
    std::array<std::uint8_t, 4> tmp{};
    std::size_t                 count = 0;
    tmp[count++]                      = static_cast<std::uint8_t>(value & 0x7Fu);
    value >>= 7;
    while (value != 0u) {
        tmp[count++] = static_cast<std::uint8_t>((value & 0x7Fu) | 0x80u);
        value >>= 7;
    }
    while (count > 0u) { out.push_back(tmp[--count]); }
}

[[nodiscard]] inline std::uint16_t encode_division_checked(const Division& division) {
    if (const auto* tpq = std::get_if<TpqDivision>(&division)) {
        if (tpq->ticks_per_quarter == 0u || tpq->ticks_per_quarter > kMaxTpq) {
            throw std::invalid_argument("ticks_per_quarter must be in [1, 32767]");
        }
        return tpq->ticks_per_quarter;
    }
    const auto& smpte = std::get<SmpteDivision>(division);
    if (smpte.frames_per_second >= 0) {
        throw std::invalid_argument("SMPTE frames_per_second must be negative (bit 15 set)");
    }
    if (smpte.ticks_per_frame == 0u) {
        throw std::invalid_argument("SMPTE ticks_per_frame must be in [1, 255]");
    }
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(smpte.frames_per_second)) << 8)
        | static_cast<std::uint16_t>(smpte.ticks_per_frame)
    );
}

inline void check_data_byte(std::uint8_t value, const char* field) {
    if (value > kMaxDataByte) {
        throw std::invalid_argument(std::string("MIDI 7-bit data byte out of range: ") + field);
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

inline void append_channel_message(
    std::vector<std::uint8_t>& out, std::uint64_t delta, const ChannelMessage& msg, bool check_data
) {
    check_vlq(delta, "Event delta");
    if (msg.channel > kMaxChannel) {
        throw std::invalid_argument("MIDI channel must be in [0, 15]");
    }

    std::uint8_t status  = 0;
    std::uint8_t d0      = 0;
    std::uint8_t d1      = 0;
    bool         two_arg = true;

    if (const auto* note_off = std::get_if<NoteOff>(&msg.body)) {
        if (check_data) {
            check_data_byte(note_off->pitch, "NoteOff.pitch");
            check_data_byte(note_off->velocity, "NoteOff.velocity");
        }
        status = static_cast<std::uint8_t>(0x80u | msg.channel);
        d0     = note_off->pitch;
        d1     = note_off->velocity;
    } else if (const auto* note_on = std::get_if<NoteOn>(&msg.body)) {
        if (check_data) {
            check_data_byte(note_on->pitch, "NoteOn.pitch");
            check_data_byte(note_on->velocity, "NoteOn.velocity");
        }
        status = static_cast<std::uint8_t>(0x90u | msg.channel);
        d0     = note_on->pitch;
        d1     = note_on->velocity;
    } else if (const auto* poly = std::get_if<PolyPressure>(&msg.body)) {
        if (check_data) {
            check_data_byte(poly->pitch, "PolyPressure.pitch");
            check_data_byte(poly->pressure, "PolyPressure.pressure");
        }
        status = static_cast<std::uint8_t>(0xA0u | msg.channel);
        d0     = poly->pitch;
        d1     = poly->pressure;
    } else if (const auto* cc = std::get_if<ControlChange>(&msg.body)) {
        if (check_data) {
            check_data_byte(cc->number, "ControlChange.number");
            check_data_byte(cc->value, "ControlChange.value");
        }
        status = static_cast<std::uint8_t>(0xB0u | msg.channel);
        d0     = cc->number;
        d1     = cc->value;
    } else if (const auto* pc = std::get_if<ProgramChange>(&msg.body)) {
        if (check_data) { check_data_byte(pc->program, "ProgramChange.program"); }
        status  = static_cast<std::uint8_t>(0xC0u | msg.channel);
        d0      = pc->program;
        two_arg = false;
    } else if (const auto* cp = std::get_if<ChannelPressure>(&msg.body)) {
        if (check_data) { check_data_byte(cp->pressure, "ChannelPressure.pressure"); }
        status  = static_cast<std::uint8_t>(0xD0u | msg.channel);
        d0      = cp->pressure;
        two_arg = false;
    } else {
        const auto& pb = std::get<PitchBend>(msg.body);
        if (check_data) {
            check_data_byte(pb.lsb, "PitchBend.lsb");
            check_data_byte(pb.msb, "PitchBend.msb");
        }
        status = static_cast<std::uint8_t>(0xE0u | msg.channel);
        d0     = pb.lsb;
        d1     = pb.msb;
    }

    append_vlq(out, static_cast<std::uint32_t>(delta));
    out.push_back(status);
    out.push_back(d0);
    if (two_arg) { out.push_back(d1); }
}

inline void append_meta_message(
    std::vector<std::uint8_t>& out, std::uint64_t delta, const Meta& msg, bool reject_eot
) {
    check_vlq(delta, "Event delta");
    if (reject_eot && msg.type == static_cast<std::uint8_t>(MetaType::EndOfTrack)) {
        throw std::invalid_argument(
            "EndOfTrack (0x2F) is emitted automatically by MidiFileWriter::write_track"
        );
    }
    check_vlq(msg.data.size(), "Meta payload length");
    append_vlq(out, static_cast<std::uint32_t>(delta));
    out.push_back(0xFFu);
    out.push_back(msg.type);
    append_vlq(out, static_cast<std::uint32_t>(msg.data.size()));
    out.insert(out.end(), msg.data.begin(), msg.data.end());
}

inline void append_sysex_message(
    std::vector<std::uint8_t>& out, std::uint64_t delta, const SysEx& msg
) {
    check_vlq(delta, "Event delta");
    if (msg.kind != 0xF0u && msg.kind != 0xF7u) {
        throw std::invalid_argument("SysEx kind must be 0xF0 or 0xF7");
    }
    check_vlq(msg.data.size(), "SysEx payload length");
    append_vlq(out, static_cast<std::uint32_t>(delta));
    out.push_back(msg.kind);
    append_vlq(out, static_cast<std::uint32_t>(msg.data.size()));
    out.insert(out.end(), msg.data.begin(), msg.data.end());
}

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
    std::FILE*     fp    = nullptr;
    return (_wfopen_s(&fp, path.c_str(), wmode) == 0) ? fp : nullptr;
#elif defined(_WIN32)
    const wchar_t* wmode = (mode[0] == 'w') ? L"wb" : L"rb";
    return _wfopen(path.c_str(), wmode);
#else
    return std::fopen(path.c_str(), mode);
#endif
}

[[nodiscard]] inline std::uint16_t encode_division_raw(const Division& division) {
    if (const auto* tpq = std::get_if<TpqDivision>(&division)) {
        if (tpq->ticks_per_quarter == 0u || tpq->ticks_per_quarter > kMaxTpq) {
            throw std::invalid_argument("ticks_per_quarter must be in [1, 32767]");
        }
        return tpq->ticks_per_quarter;
    }
    const auto& smpte = std::get<SmpteDivision>(division);
    if (smpte.frames_per_second >= 0) {
        throw std::invalid_argument("SMPTE frames_per_second must be negative (bit 15 set)");
    }
    return static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(static_cast<std::uint8_t>(smpte.frames_per_second)) << 8)
        | static_cast<std::uint16_t>(smpte.ticks_per_frame)
    );
}

[[nodiscard]] inline std::vector<std::uint8_t> read_all_bytes(const std::filesystem::path& path) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec) && !ec) {
        throw std::filesystem::filesystem_error(
            "Cannot read directory as MIDI file",
            path,
            std::make_error_code(std::errc::is_a_directory)
        );
    }

    errno = 0;
    FileGuard guard(open_file_binary(path, "rb"));
    if (guard.fp == nullptr) {
        const int err = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to open MIDI file for reading",
            path,
            std::error_code(err, std::generic_category())
        );
    }

    std::vector<std::uint8_t> out;
    const auto                file_sz = std::filesystem::file_size(path, ec);
    if (!ec && file_sz > 0u && file_sz <= out.max_size()) {
        out.reserve(static_cast<std::size_t>(file_sz));
    }

    std::array<std::uint8_t, 65536> buf{};
    for (;;) {
        errno                   = 0;
        const std::size_t chunk = std::fread(buf.data(), 1, buf.size(), guard.fp);
        if (chunk > 0u) { out.insert(out.end(), buf.data(), buf.data() + chunk); }
        if (chunk < buf.size()) {
            if (std::feof(guard.fp) != 0) { break; }
            if (std::ferror(guard.fp) != 0) {
#ifdef EINTR
                if (errno == EINTR) {
                    std::clearerr(guard.fp);
                    continue;
                }
#endif
                const int err = errno != 0 ? errno : EIO;
                throw std::filesystem::filesystem_error(
                    "Failed to read MIDI file", path, std::error_code(err, std::generic_category())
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
        const int err = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to open MIDI file for writing",
            path,
            std::error_code(err, std::generic_category())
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
        const int err = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to write MIDI file", path, std::error_code(err, std::generic_category())
        );
    }

    errno = 0;
    if (guard.close() != 0) {
        const int err = errno != 0 ? errno : EIO;
        throw std::filesystem::filesystem_error(
            "Failed to flush/close MIDI file", path, std::error_code(err, std::generic_category())
        );
    }
}

}   // namespace detail

/// Lightweight zero-allocation MTrk chunk reader supporting O(1) track skip and streaming decode.
class MidiTrackReader {
public:
    MidiTrackReader() = default;

    [[nodiscard]] std::size_t track_index() const noexcept { return track_index_; }
    [[nodiscard]] ByteSpan    raw_bytes() const noexcept { return raw_bytes_; }

    /// Streams Events in file order without heap allocation on success; stops immediately if fn
    /// returns false. Returns End-of-Track delta on EOT, or std::nullopt on early stop / missing
    /// EOT. Structural errors throw ParseError; exceptions from fn propagate unchanged.
    template<typename Fn>
        requires(
            std::invocable<Fn&, const Event&>
            && std::convertible_to<std::invoke_result_t<Fn&, const Event&>, bool>
        )
    [[nodiscard]] std::optional<std::uint32_t> for_each(Fn&& fn) const {
        const std::uint8_t*       ptr = raw_bytes_.data();
        const std::uint8_t* const end = ptr + raw_bytes_.size();
        const auto file_offset_of     = [this](const std::uint8_t* p) noexcept -> std::size_t {
            return file_offset_ + static_cast<std::size_t>(p - raw_bytes_.data());
        };

        std::uint64_t tick           = 0;
        std::uint8_t  running_status = 0;
        std::size_t   event_index    = 0;

        const auto read_vlq = [&](const char* what) -> std::uint32_t {
            std::uint32_t value = 0;
            for (int i = 0; i < 4; ++i) {
                if (ptr == end) {
                    throw ParseError(
                        std::string("Truncated ") + what + " VLQ",
                        file_offset_of(ptr),
                        track_index_,
                        event_index
                    );
                }
                const std::uint8_t byte = *ptr++;
                value                   = (value << 7) | static_cast<std::uint32_t>(byte & 0x7Fu);
                if ((byte & 0x80u) == 0u) { return value; }
            }
            throw ParseError(
                std::string("Over-long ") + what + " VLQ (> 4 bytes)",
                file_offset_of(ptr - 1),
                track_index_,
                event_index
            );
        };

        while (ptr < end) {
            const std::uint8_t* const ev_start = ptr;
            const std::uint32_t       delta    = read_vlq("delta");
            tick += delta;

            if (ptr == end) {
                throw ParseError(
                    "Truncated MIDI event after delta",
                    file_offset_of(ptr),
                    track_index_,
                    event_index
                );
            }

            std::uint8_t status = *ptr;
            if ((status & 0x80u) != 0u) {
                ++ptr;
                // Keep running status across Meta/SysEx for real-world SMF compatibility.
                if (status < 0xF0u) { running_status = status; }
            } else {
                if (running_status == 0u) {
                    throw ParseError(
                        "Data byte encountered without running status",
                        file_offset_of(ptr),
                        track_index_,
                        event_index
                    );
                }
                status = running_status;
            }

            if (status < 0xF0u) {
                const std::uint8_t kind    = status & 0xF0u;
                const std::uint8_t channel = status & 0x0Fu;
                ChannelBody        body    = NoteOff{};

                if (kind == 0xC0u || kind == 0xD0u) {
                    if (ptr == end) {
                        throw ParseError(
                            "Truncated 1-byte channel message",
                            file_offset_of(ev_start),
                            track_index_,
                            event_index
                        );
                    }
                    const std::uint8_t d0 = *ptr++;
                    if (kind == 0xC0u) {
                        body = ProgramChange{d0};
                    } else {
                        body = ChannelPressure{d0};
                    }
                } else {
                    if (static_cast<std::size_t>(end - ptr) < 2u) {
                        throw ParseError(
                            "Truncated 2-byte channel message",
                            file_offset_of(ev_start),
                            track_index_,
                            event_index
                        );
                    }
                    const std::uint8_t d0 = ptr[0];
                    const std::uint8_t d1 = ptr[1];
                    ptr += 2;

                    switch (kind) {
                    case 0x80u: body = NoteOff{d0, d1}; break;
                    case 0x90u: body = NoteOn{d0, d1}; break;
                    case 0xA0u: body = PolyPressure{d0, d1}; break;
                    case 0xB0u: body = ControlChange{d0, d1}; break;
                    case 0xE0u: body = PitchBend{d0, d1}; break;
                    default: break;
                    }
                }

                const Event ev{tick, ChannelMessage{channel, body}};
                if (!static_cast<bool>(fn(ev))) { return std::nullopt; }
                ++event_index;
                continue;
            }

            if (status == 0xFFu) {
                if (ptr == end) {
                    throw ParseError(
                        "Truncated Meta event type byte",
                        file_offset_of(ptr),
                        track_index_,
                        event_index
                    );
                }
                const std::uint8_t  meta_type = *ptr++;
                const std::uint32_t len       = read_vlq("Meta length");
                if (static_cast<std::size_t>(end - ptr) < len) {
                    throw ParseError(
                        "Meta event payload exceeds track chunk",
                        file_offset_of(ptr),
                        track_index_,
                        event_index
                    );
                }
                const ByteSpan payload{ptr, len};
                ptr += len;

                if (meta_type == static_cast<std::uint8_t>(MetaType::EndOfTrack)) {
                    if (len != 0u) {
                        throw ParseError(
                            "End-of-Track Meta event must have length 0",
                            file_offset_of(ev_start),
                            track_index_,
                            event_index
                        );
                    }
                    return std::optional<std::uint32_t>{delta};
                }

                const Event ev{tick, Meta{meta_type, payload}};
                if (!static_cast<bool>(fn(ev))) { return std::nullopt; }
                ++event_index;
                continue;
            }

            if (status == 0xF0u || status == 0xF7u) {
                const std::uint32_t len = read_vlq("SysEx length");
                if (static_cast<std::size_t>(end - ptr) < len) {
                    throw ParseError(
                        "SysEx payload exceeds track chunk",
                        file_offset_of(ptr),
                        track_index_,
                        event_index
                    );
                }
                const ByteSpan payload{ptr, len};
                ptr += len;

                const Event ev{tick, SysEx{status, payload}};
                if (!static_cast<bool>(fn(ev))) { return std::nullopt; }
                ++event_index;
                continue;
            }

            throw ParseError(
                "Unknown or unsupported status byte: 0x" + detail::format_hex_byte(status),
                file_offset_of(ptr - 1),
                track_index_,
                event_index
            );
        }

        return std::nullopt;
    }

private:
    friend class MidiFileReader;

    MidiTrackReader(std::size_t track_index, ByteSpan raw_bytes, std::size_t file_offset) noexcept :
        track_index_(track_index), raw_bytes_(raw_bytes), file_offset_(file_offset) {}

    std::size_t track_index_ = 0;
    ByteSpan    raw_bytes_   = {};
    std::size_t file_offset_ = 0;
};

/// Pull SMF reader: O(1) header validation with zero heap allocations, directly range-iterable
/// over MidiTrackReader slices.
class MidiFileReader {
public:
    class Iterator {
    public:
        using difference_type = std::ptrdiff_t;
        using value_type      = MidiTrackReader;

        Iterator() = default;

        [[nodiscard]] MidiTrackReader operator*() const noexcept { return current_; }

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
                const std::uint8_t* const hdr       = bytes_.data() + offset_;
                const std::uint32_t       chunk_len = detail::read_be32(hdr + 4);
                const std::size_t         body_off  = offset_ + 8u;
                if (static_cast<std::size_t>(chunk_len) > bytes_.size() - body_off) {
                    throw ParseError(
                        "SMF chunk length exceeds input size", offset_ + 4u, track_index_, 0
                    );
                }

                const std::size_t chunk_end = body_off + static_cast<std::size_t>(chunk_len);
                if (hdr[0] == 'M' && hdr[1] == 'T' && hdr[2] == 'r' && hdr[3] == 'k') {
                    current_ = MidiTrackReader(
                        track_index_, bytes_.subspan(body_off, chunk_len), body_off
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

    /// Validates the SMF MThd chunk in O(1) without heap allocation or scanning tracks.
    [[nodiscard]] static MidiFileReader from_bytes(ByteSpan bytes) {
        if (bytes.size() < 14u) {
            throw ParseError("SMF input shorter than 14-byte MThd header", 0, 0, 0);
        }
        if (bytes[0] != 'M' || bytes[1] != 'T' || bytes[2] != 'h' || bytes[3] != 'd') {
            throw ParseError("Invalid SMF header magic (expected MThd)", 0, 0, 0);
        }

        const std::uint32_t header_len = detail::read_be32(bytes.data() + 4);
        if (header_len < 6u) {
            throw ParseError("SMF MThd header length is less than 6 bytes", 4, 0, 0);
        }
        if (static_cast<std::size_t>(header_len) > bytes.size() - 8u) {
            throw ParseError("SMF MThd header length exceeds input size", 4, 0, 0);
        }

        const std::uint16_t format      = detail::read_be16(bytes.data() + 8);
        const std::uint16_t track_count = detail::read_be16(bytes.data() + 10);
        const std::uint16_t div_raw     = detail::read_be16(bytes.data() + 12);

        if (format > 2u) {
            throw ParseError("Unsupported SMF format: " + std::to_string(format), 8, 0, 0);
        }

        Division division = TpqDivision{960};
        if ((div_raw & 0x8000u) == 0u) {
            if (div_raw == 0u) {
                throw ParseError("SMF MThd ticks_per_quarter must be non-zero", 12, 0, 0);
            }
            division = TpqDivision{div_raw};
        } else {
            division = SmpteDivision{static_cast<std::int8_t>(bytes[12]), bytes[13]};
        }

        const Header      hdr{format, track_count, division};
        const std::size_t first_chunk = 8u + static_cast<std::size_t>(header_len);
        return MidiFileReader(bytes, hdr, first_chunk);
    }

    [[nodiscard]] const Header&           header() const noexcept { return header_; }
    [[nodiscard]] Iterator                begin() const { return Iterator(bytes_, first_chunk_); }
    [[nodiscard]] std::default_sentinel_t end() const noexcept { return std::default_sentinel; }

private:
    MidiFileReader(ByteSpan bytes, Header header, std::size_t first_chunk) noexcept :
        bytes_(bytes), header_(header), first_chunk_(first_chunk) {}

    ByteSpan    bytes_       = {};
    Header      header_      = {};
    std::size_t first_chunk_ = 0;
};

/// Scoped non-copyable track writer passed into MidiFileWriter::write_track.
/// Validates every value and wire width before appending bytes.
class MidiTrackWriter {
public:
    MidiTrackWriter(const MidiTrackWriter&)            = delete;
    MidiTrackWriter& operator=(const MidiTrackWriter&) = delete;
    MidiTrackWriter(MidiTrackWriter&&)                 = delete;
    MidiTrackWriter& operator=(MidiTrackWriter&&)      = delete;

    void write(std::uint64_t delta, ChannelMessage msg) {
        detail::append_channel_message(buf_, delta, msg, true);
    }

    void write(std::uint64_t delta, Meta msg) {
        detail::append_meta_message(buf_, delta, msg, true);
    }

    void write(std::uint64_t delta, SysEx msg) { detail::append_sysex_message(buf_, delta, msg); }

    void write(std::uint64_t delta, const EventBody& body) {
        std::visit([&](const auto& payload) { write(delta, payload); }, body);
    }

    void write_tempo(std::uint64_t delta, std::uint32_t mspq) {
        if (mspq > detail::kMaxMspq) {
            throw std::invalid_argument("SetTempo mspq must be <= 16777215");
        }
        const std::array<std::uint8_t, 3> payload{
            static_cast<std::uint8_t>((mspq >> 16) & 0xFFu),
            static_cast<std::uint8_t>((mspq >> 8) & 0xFFu),
            static_cast<std::uint8_t>(mspq & 0xFFu),
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::SetTempo), ByteSpan{payload}});
    }

    void write_time_signature(std::uint64_t delta, const TimeSignatureData& ts) {
        if (ts.numerator == 0u) {
            throw std::invalid_argument("TimeSignature numerator must be >= 1");
        }
        const std::uint8_t den_pow = detail::encode_time_sig_denominator(ts.denominator);
        const std::array<std::uint8_t, 4> payload{
            ts.numerator,
            den_pow,
            ts.clocks_per_click,
            ts.thirty_seconds_per_beat,
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), ByteSpan{payload}});
    }

    void write_key_signature(std::uint64_t delta, const KeySignatureData& ks) {
        if (ks.fifths < -7 || ks.fifths > 7) {
            throw std::invalid_argument("KeySignature fifths must be in [-7, 7]");
        }
        const std::array<std::uint8_t, 2> payload{
            static_cast<std::uint8_t>(ks.fifths),
            static_cast<std::uint8_t>(ks.minor ? 1u : 0u),
        };
        write(delta, Meta{static_cast<std::uint8_t>(MetaType::KeySignature), ByteSpan{payload}});
    }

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

    explicit MidiTrackWriter(std::vector<std::uint8_t>& buf) noexcept : buf_(buf) {}

    std::vector<std::uint8_t>& buf_;
};

/// In-memory non-seeking checked SMF writer. Owns track lifecycle (auto-EOT, length backfill,
/// atomic rollback on throw) and enforces all SMF wire limits before narrowing.
class MidiFileWriter {
public:
    MidiFileWriter(std::uint32_t format, Division division) {
        if (format > 2u) { throw std::invalid_argument("SMF format must be 0, 1, or 2"); }
        const std::uint16_t div_raw = detail::encode_division_checked(division);
        format_                     = static_cast<std::uint16_t>(format);

        buf_.reserve(14);
        buf_.push_back('M');
        buf_.push_back('T');
        buf_.push_back('h');
        buf_.push_back('d');
        detail::append_be32(buf_, 6u);
        detail::append_be16(buf_, format_);
        detail::append_be16(buf_, 0u);   // backfilled on finish() / write_file()
        detail::append_be16(buf_, div_raw);
    }

    MidiFileWriter(std::uint32_t format, std::uint32_t ticks_per_quarter) :
        MidiFileWriter(format, [ticks_per_quarter]() -> Division {
            if (ticks_per_quarter == 0u || ticks_per_quarter > detail::kMaxTpq) {
                throw std::invalid_argument("ticks_per_quarter must be in [1, 32767]");
            }
            return TpqDivision{static_cast<std::uint16_t>(ticks_per_quarter)};
        }()) {}

    MidiFileWriter(const MidiFileWriter&)            = delete;
    MidiFileWriter& operator=(const MidiFileWriter&) = delete;

    MidiFileWriter(MidiFileWriter&& other) noexcept :
        buf_(std::move(other.buf_)), format_(other.format_), track_count_(other.track_count_),
        finished_(other.finished_), writing_track_(other.writing_track_) {
        other.track_count_   = 0u;
        other.finished_      = true;
        other.writing_track_ = false;
    }

    MidiFileWriter& operator=(MidiFileWriter&& other) noexcept {
        if (this != &other) {
            buf_                 = std::move(other.buf_);
            format_              = other.format_;
            track_count_         = other.track_count_;
            finished_            = other.finished_;
            writing_track_       = other.writing_track_;
            other.track_count_   = 0u;
            other.finished_      = true;
            other.writing_track_ = false;
        }
        return *this;
    }

    /// Writes one complete MTrk chunk: automatically appends EndOfTrack, backfills chunk length,
    /// and rolls back the entire partial track if fn throws or a limit is violated.
    template<typename Fn>
        requires(std::invocable<Fn&, MidiTrackWriter&>)
    void write_track(Fn&& fn, std::uint64_t eot_delta = 0) {
        if (finished_) { throw std::logic_error("MidiFileWriter has already been finalized"); }
        if (writing_track_) {
            throw std::logic_error("Nested MidiFileWriter::write_track call is not allowed");
        }
        if (format_ == 0u && track_count_ >= 1u) {
            throw std::invalid_argument("SMF Format 0 allows at most 1 track");
        }
        if (track_count_ == detail::kMaxTracks) {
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
        detail::append_be32(buf_, 0u);
        const std::size_t payload_start = buf_.size();

        MidiTrackWriter track_writer(buf_);
        fn(track_writer);

        // Emit End-of-Track (FF 2F 00) automatically.
        detail::append_vlq(buf_, static_cast<std::uint32_t>(eot_delta));
        buf_.push_back(0xFFu);
        buf_.push_back(static_cast<std::uint8_t>(MetaType::EndOfTrack));
        buf_.push_back(0x00u);

        const std::size_t chunk_len = buf_.size() - payload_start;
        if (chunk_len > std::numeric_limits<std::uint32_t>::max()) {
            throw std::overflow_error("SMF MTrk chunk length exceeds UINT32_MAX");
        }
        detail::write_be32_at(
            buf_.data() + rollback_size + 4u, static_cast<std::uint32_t>(chunk_len)
        );
        ++track_count_;
        guard.committed = true;
    }

    /// Finalizes the SMF buffer and consumes this writer.
    [[nodiscard]] std::vector<std::uint8_t> finish() {
        ensure_finalizable();
        detail::write_be16_at(buf_.data() + 10u, track_count_);
        finished_ = true;
        return std::move(buf_);
    }

    /// Finalizes, writes all bytes (handling short writes), and consumes this writer.
    void write_file(const std::filesystem::path& path) {
        ensure_finalizable();
        detail::write_be16_at(buf_.data() + 10u, track_count_);
        finished_                        = true;
        std::vector<std::uint8_t> output = std::move(buf_);
        detail::write_all_bytes(path, output);
    }

private:
    void ensure_finalizable() const {
        if (finished_) { throw std::logic_error("MidiFileWriter has already been finalized"); }
        if (writing_track_) {
            throw std::logic_error("Cannot finalize MidiFileWriter inside write_track");
        }
    }

    std::vector<std::uint8_t> buf_;
    std::uint16_t             format_        = 1;
    std::uint16_t             track_count_   = 0;
    bool                      finished_      = false;
    bool                      writing_track_ = false;
};

/// Arena-backed owning MIDI track: stores 24-byte trivially copyable/destructible records plus a
/// single contiguous bytes_ arena for variable-length Meta/SysEx payloads. Indexing and iterating
/// yield `const Event` values whose spans borrow from bytes_ until the track is mutated or
/// destroyed.
class MidiTrack {
public:
    std::uint32_t eot_delta = 0;   ///< Preserved End-of-Track delta ticks.

    [[nodiscard]] std::size_t size() const noexcept { return records_.size(); }
    [[nodiscard]] bool        empty() const noexcept { return records_.empty(); }

    void reserve(std::size_t event_count, std::size_t payload_bytes = 0) {
        records_.reserve(event_count);
        if (payload_bytes > 0u) { bytes_.reserve(payload_bytes); }
    }

    [[nodiscard]] const Event operator[](std::size_t i) const noexcept {
        return materialize(records_[i]);
    }

    [[nodiscard]] const Event at(std::size_t i) const {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        return materialize(records_[i]);
    }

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

    [[nodiscard]] Iterator begin() const noexcept { return Iterator(this, 0u); }
    [[nodiscard]] Iterator end() const noexcept { return Iterator(this, records_.size()); }

    void push(std::uint64_t tick, ChannelMessage msg) { records_.push_back(Record{tick, msg}); }

    void push(std::uint64_t tick, Meta msg) {
        const std::size_t   saved_bytes = bytes_.size();
        const std::uint32_t offset      = append_payload(msg.data);
        try {
            records_.push_back(
                Record{tick, MetaRef{offset, static_cast<std::uint32_t>(msg.data.size()), msg.type}}
            );
        } catch (...) {
            bytes_.resize(saved_bytes);
            throw;
        }
    }

    void push(std::uint64_t tick, SysEx msg) {
        const std::size_t   saved_bytes = bytes_.size();
        const std::uint32_t offset      = append_payload(msg.data);
        try {
            records_.push_back(
                Record{
                    tick, SysExRef{offset, static_cast<std::uint32_t>(msg.data.size()), msg.kind}
                }
            );
        } catch (...) {
            bytes_.resize(saved_bytes);
            throw;
        }
    }

    /// Appends an Event; self-alias safe even when ev borrows from this track's bytes_ arena.
    void push(const Event& ev) {
        std::visit([&](const auto& body) { push(ev.tick, body); }, ev.body);
    }

    void push_tempo(std::uint64_t tick, std::uint32_t mspq) {
        if (mspq > detail::kMaxMspq) {
            throw std::invalid_argument("SetTempo mspq must be <= 16777215");
        }
        const std::array<std::uint8_t, 3> payload{
            static_cast<std::uint8_t>((mspq >> 16) & 0xFFu),
            static_cast<std::uint8_t>((mspq >> 8) & 0xFFu),
            static_cast<std::uint8_t>(mspq & 0xFFu),
        };
        push(tick, Meta{static_cast<std::uint8_t>(MetaType::SetTempo), ByteSpan{payload}});
    }

    void push_time_signature(std::uint64_t tick, const TimeSignatureData& ts) {
        if (ts.numerator == 0u) {
            throw std::invalid_argument("TimeSignature numerator must be >= 1");
        }
        const std::uint8_t den_pow = detail::encode_time_sig_denominator(ts.denominator);
        const std::array<std::uint8_t, 4> payload{
            ts.numerator,
            den_pow,
            ts.clocks_per_click,
            ts.thirty_seconds_per_beat,
        };
        push(tick, Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), ByteSpan{payload}});
    }

    void push_key_signature(std::uint64_t tick, const KeySignatureData& ks) {
        if (ks.fifths < -7 || ks.fifths > 7) {
            throw std::invalid_argument("KeySignature fifths must be in [-7, 7]");
        }
        const std::array<std::uint8_t, 2> payload{
            static_cast<std::uint8_t>(ks.fifths),
            static_cast<std::uint8_t>(ks.minor ? 1u : 0u),
        };
        push(tick, Meta{static_cast<std::uint8_t>(MetaType::KeySignature), ByteSpan{payload}});
    }

    void push_text(std::uint64_t tick, MetaType type, std::string_view text) {
        const ByteSpan payload = text.empty() ?
                                     ByteSpan{} :
                                     ByteSpan{
                                         reinterpret_cast<const std::uint8_t*>(text.data()),
                                         text.size(),
                                     };
        push(tick, Meta{static_cast<std::uint8_t>(type), payload});
    }

    /// Replaces event i in place; self-alias safe even when ev borrows from this track's arena.
    void replace(std::size_t i, const Event& ev) {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        if (const auto* msg = std::get_if<ChannelMessage>(&ev.body)) {
            records_[i] = Record{ev.tick, *msg};
        } else if (const auto* meta = std::get_if<Meta>(&ev.body)) {
            const std::uint32_t offset = append_payload(meta->data);
            records_[i]                = Record{
                ev.tick,
                MetaRef{offset, static_cast<std::uint32_t>(meta->data.size()), meta->type},
            };
        } else {
            const auto&         sysex  = std::get<SysEx>(ev.body);
            const std::uint32_t offset = append_payload(sysex.data);
            records_[i]                = Record{
                ev.tick,
                SysExRef{offset, static_cast<std::uint32_t>(sysex.data.size()), sysex.kind},
            };
        }
    }

    /// Removes record i (reclaim unused arena bytes via compact()).
    void erase(std::size_t i) {
        if (i >= records_.size()) { throw std::out_of_range("MidiTrack index out of range"); }
        records_.erase(records_.begin() + static_cast<std::ptrdiff_t>(i));
    }

    /// Stable sort on 24-byte POD records by tick (never touches bytes_ arena).
    void sort() {
        std::stable_sort(records_.begin(), records_.end(), [](const Record& a, const Record& b) {
            return a.tick < b.tick;
        });
    }

    void clear() noexcept {
        records_.clear();
        bytes_.clear();
        eot_delta = 0u;
    }

    /// Reclaims unused bytes_ arena space left by replace() / erase().
    void compact() {
        std::size_t needed = 0;
        for (const Record& rec : records_) {
            if (const auto* m = std::get_if<MetaRef>(&rec.body)) {
                needed += m->len;
            } else if (const auto* s = std::get_if<SysExRef>(&rec.body)) {
                needed += s->len;
            }
        }

        std::vector<std::uint8_t> next_bytes;
        next_bytes.reserve(needed);
        std::vector<Record> next_records = records_;

        for (Record& rec : next_records) {
            if (auto* m = std::get_if<MetaRef>(&rec.body)) {
                const auto new_offset = static_cast<std::uint32_t>(next_bytes.size());
                if (m->len > 0u) {
                    const auto* src = bytes_.data() + m->offset;
                    next_bytes.insert(next_bytes.end(), src, src + m->len);
                }
                m->offset = new_offset;
            } else if (auto* s = std::get_if<SysExRef>(&rec.body)) {
                const auto new_offset = static_cast<std::uint32_t>(next_bytes.size());
                if (s->len > 0u) {
                    const auto* src = bytes_.data() + s->offset;
                    next_bytes.insert(next_bytes.end(), src, src + s->len);
                }
                s->offset = new_offset;
            }
        }

        records_.swap(next_records);
        bytes_.swap(next_bytes);
    }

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
    struct MetaRef {
        std::uint32_t offset;
        std::uint32_t len;
        std::uint8_t  type;
    };

    struct SysExRef {
        std::uint32_t offset;
        std::uint32_t len;
        std::uint8_t  kind;
    };

    struct Record {
        std::uint64_t                                   tick = 0;
        std::variant<ChannelMessage, MetaRef, SysExRef> body = ChannelMessage{};
    };

    static_assert(sizeof(Record) == 24, "MidiTrack::Record must be 24 bytes");
    static_assert(std::is_trivially_copyable_v<Record>, "MidiTrack::Record must be trivial");
    static_assert(
        std::is_trivially_destructible_v<Record>, "MidiTrack::Record must be trivially destructible"
    );

    [[nodiscard]] Event materialize(const Record& rec) const noexcept {
        if (const auto* msg = std::get_if<ChannelMessage>(&rec.body)) {
            return Event{rec.tick, *msg};
        }
        if (const auto* m = std::get_if<MetaRef>(&rec.body)) {
            const ByteSpan span
                = m->len == 0u ? ByteSpan{} : ByteSpan{bytes_.data() + m->offset, m->len};
            return Event{rec.tick, Meta{m->type, span}};
        }
        const auto&    s    = std::get<SysExRef>(rec.body);
        const ByteSpan span = s.len == 0u ? ByteSpan{} : ByteSpan{bytes_.data() + s.offset, s.len};
        return Event{rec.tick, SysEx{s.kind, span}};
    }

    [[nodiscard]] std::uint32_t append_payload(ByteSpan data) {
        if (data.empty()) { return static_cast<std::uint32_t>(bytes_.size()); }
        constexpr std::size_t kMaxArena = std::numeric_limits<std::uint32_t>::max();
        if (data.size() > kMaxArena || bytes_.size() > kMaxArena - data.size()) {
            throw std::overflow_error("MidiTrack payload arena exceeds UINT32_MAX bytes");
        }
        const std::size_t dst_offset = bytes_.size();
        const bool        self_aliased
            = !bytes_.empty() && !std::less<const std::uint8_t*>{}(data.data(), bytes_.data())
              && std::less<const std::uint8_t*>{}(data.data(), bytes_.data() + bytes_.size());
        if (self_aliased) {
            const auto src_offset = static_cast<std::size_t>(data.data() - bytes_.data());
            bytes_.resize(dst_offset + data.size());
            std::memcpy(bytes_.data() + dst_offset, bytes_.data() + src_offset, data.size());
        } else {
            bytes_.insert(bytes_.end(), data.begin(), data.end());
        }
        return static_cast<std::uint32_t>(dst_offset);
    }

    std::vector<Record>       records_;
    std::vector<std::uint8_t> bytes_;
};

/// Materialized lossless Standard MIDI File document built directly over MidiFileReader and
/// MidiFileWriter. `tracks.size()` is the sole track-count authority.
struct MidiFile {
    std::uint16_t          format   = 1;
    Division               division = TpqDivision{960};
    std::vector<MidiTrack> tracks;

    [[nodiscard]] static MidiFile from_bytes(ByteSpan bytes) {
        const auto reader = MidiFileReader::from_bytes(bytes);
        MidiFile   file;
        file.format   = reader.header().format;
        file.division = reader.header().division;
        file.tracks.reserve(std::min<std::size_t>(reader.header().track_count, bytes.size() / 8u));

        for (MidiTrackReader trk_reader : reader) {
            MidiTrack  track;
            const auto eot  = trk_reader.for_each([&](const Event& ev) {
                track.push(ev);
                return true;
            });
            track.eot_delta = eot.value_or(0u);
            file.tracks.push_back(std::move(track));
        }
        return file;
    }

    [[nodiscard]] static MidiFile read_file(const std::filesystem::path& path) {
        const auto bytes = detail::read_all_bytes(path);
        return from_bytes(bytes);
    }

    void sort() {
        for (MidiTrack& track : tracks) { track.sort(); }
    }

    /// Checked SMF serialization via MidiFileWriter (rejects unsorted ticks and invalid values).
    [[nodiscard]] std::vector<std::uint8_t> to_bytes() const {
        if (tracks.size() > detail::kMaxTracks) {
            throw std::overflow_error("SMF track count exceeds 65535");
        }
        MidiFileWriter writer(format, division);
        for (const MidiTrack& track : tracks) {
            writer.write_track(
                [&](MidiTrackWriter& w) {
                    std::uint64_t prev_tick = 0;
                    for (const Event ev : track) {
                        if (ev.tick < prev_tick) {
                            throw std::invalid_argument(
                                "MidiTrack events must be sorted by non-decreasing tick"
                            );
                        }
                        const std::uint64_t delta = ev.tick - prev_tick;
                        prev_tick                 = ev.tick;
                        w.write(delta, ev.body);
                    }
                },
                track.eot_delta
            );
        }
        return writer.finish();
    }

    void write_file(const std::filesystem::path& path) const {
        const auto bytes = to_bytes();
        detail::write_all_bytes(path, bytes);
    }

    /// Raw payload replay: rejects unsorted ticks and structural framing overflows, while
    /// preserving >127 channel data bytes, unknown Meta/SysEx payloads, exact ticks, and EOT
    /// delta (status bytes are emitted deterministically without running status).
    [[nodiscard]] std::vector<std::uint8_t> to_bytes_raw() const {
        if (format > 2u) { throw std::invalid_argument("SMF format must be 0, 1, or 2"); }
        if (format == 0u && tracks.size() > 1u) {
            throw std::invalid_argument("SMF Format 0 allows at most 1 track");
        }
        if (tracks.size() > detail::kMaxTracks) {
            throw std::overflow_error("SMF track count exceeds 65535");
        }
        const std::uint16_t div_raw = detail::encode_division_raw(division);

        std::vector<std::uint8_t> out;
        out.reserve(14u + tracks.size() * 16u);
        out.push_back('M');
        out.push_back('T');
        out.push_back('h');
        out.push_back('d');
        detail::append_be32(out, 6u);
        detail::append_be16(out, format);
        detail::append_be16(out, static_cast<std::uint16_t>(tracks.size()));
        detail::append_be16(out, div_raw);

        for (const MidiTrack& track : tracks) {
            detail::check_vlq(track.eot_delta, "End-of-Track delta");
            const std::size_t chunk_hdr_pos = out.size();
            out.push_back('M');
            out.push_back('T');
            out.push_back('r');
            out.push_back('k');
            detail::append_be32(out, 0u);
            const std::size_t payload_start = out.size();

            std::uint64_t prev_tick = 0;
            for (const Event ev : track) {
                if (ev.tick < prev_tick) {
                    throw std::invalid_argument(
                        "MidiTrack events must be sorted by non-decreasing tick"
                    );
                }
                const std::uint64_t delta = ev.tick - prev_tick;
                prev_tick                 = ev.tick;

                if (const auto* msg = std::get_if<ChannelMessage>(&ev.body)) {
                    detail::append_channel_message(out, delta, *msg, false);
                } else if (const auto* meta = std::get_if<Meta>(&ev.body)) {
                    detail::append_meta_message(out, delta, *meta, true);
                } else {
                    detail::append_sysex_message(out, delta, std::get<SysEx>(ev.body));
                }
            }

            detail::append_vlq(out, track.eot_delta);
            out.push_back(0xFFu);
            out.push_back(static_cast<std::uint8_t>(MetaType::EndOfTrack));
            out.push_back(0x00u);

            const std::size_t chunk_len = out.size() - payload_start;
            if (chunk_len > std::numeric_limits<std::uint32_t>::max()) {
                throw std::overflow_error("SMF MTrk chunk length exceeds UINT32_MAX");
            }
            detail::write_be32_at(
                out.data() + chunk_hdr_pos + 4u, static_cast<std::uint32_t>(chunk_len)
            );
        }
        return out;
    }

    void write_file_raw(const std::filesystem::path& path) const {
        const auto bytes = to_bytes_raw();
        detail::write_all_bytes(path, bytes);
    }

    bool operator==(const MidiFile&) const = default;
};

}   // namespace minimidi
