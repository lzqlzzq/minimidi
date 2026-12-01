#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <minimidi/minimidi.hpp>

using namespace minimidi;

namespace {

std::vector<std::uint8_t> make_header(
    std::uint16_t             format,
    std::uint16_t             tracks,
    std::uint16_t             division,
    std::vector<std::uint8_t> extra_header_bytes = {}
) {
    const auto                len = static_cast<std::uint32_t>(6 + extra_header_bytes.size());
    std::vector<std::uint8_t> out{'M', 'T', 'h', 'd'};
    out.push_back(static_cast<std::uint8_t>((len >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((len >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((len >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(len & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((format >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(format & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((tracks >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(tracks & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((division >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(division & 0xFFu));
    out.insert(out.end(), extra_header_bytes.begin(), extra_header_bytes.end());
    return out;
}

void append_chunk(
    std::vector<std::uint8_t>& out, const char tag[4], const std::vector<std::uint8_t>& body
) {
    out.insert(out.end(), tag, tag + 4);
    const auto len = static_cast<std::uint32_t>(body.size());
    out.push_back(static_cast<std::uint8_t>((len >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((len >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((len >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(len & 0xFFu));
    out.insert(out.end(), body.begin(), body.end());
}

std::vector<std::uint8_t> make_single_track(
    const std::vector<std::uint8_t>& body, std::uint16_t format = 1, std::uint16_t division = 480
) {
    auto bytes = make_header(format, 1, division);
    append_chunk(bytes, "MTrk", body);
    return bytes;
}

std::vector<std::uint8_t> read_fixture(const char* name) {
    const std::filesystem::path path = std::filesystem::path(MINIMIDI_TESTDATA_DIR) / name;
    std::ifstream               in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::vector<std::uint8_t>(
        std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()
    );
}

}   // namespace

TEST_CASE("MidiFileReader parses MThd in O(1), extra bytes, SMPTE, and Format 2", "[reader]") {
    SECTION("Extra header bytes and unknown chunks skipped") {
        auto bytes = make_header(2, 1, 960, {0xDE, 0xAD, 0xBE, 0xEF});
        append_chunk(bytes, "JUNK", {0x01, 0x02, 0x03});
        append_chunk(bytes, "MTrk", {0x00, 0x90, 0x3C, 0x40, 0x60, 0xFF, 0x2F, 0x00});
        append_chunk(bytes, "TAIL", {0xAA});

        const auto reader = MidiFileReader::from_bytes(bytes);
        CHECK(reader.header().format == 2);
        CHECK(reader.header().track_count == 1);
        CHECK(reader.header().division == Division{TpqDivision{960}});

        std::size_t track_seen = 0;
        for (MidiTrackReader track : reader) {
            std::size_t count = 0;
            const auto  eot   = track.for_each([&](const Event& ev) {
                ++count;
                CHECK(ev.tick == 0);
                CHECK(std::get<ChannelMessage>(ev.body) == ChannelMessage{0, NoteOn{60, 64}});
                return true;
            });
            CHECK(count == 1);
            REQUIRE(eot.has_value());
            CHECK(*eot == 0x60u);
            ++track_seen;
        }
        CHECK(track_seen == 1);
    }

    SECTION("SMPTE division decoding") {
        // -24 fps (0xE8), 40 ticks/frame (0x28)
        const auto bytes  = make_header(1, 0, 0xE828u);
        const auto reader = MidiFileReader::from_bytes(bytes);
        CHECK(reader.header().division == Division{SmpteDivision{-24, 40}});
    }

    SECTION("Header errors") {
        const std::vector<std::uint8_t> too_short{0x4D, 0x54, 0x68, 0x64};
        CHECK_THROWS_AS(MidiFileReader::from_bytes(too_short), ParseError);

        auto bad_magic = make_header(1, 0, 480);
        bad_magic[0]   = 'X';
        CHECK_THROWS_AS(MidiFileReader::from_bytes(bad_magic), ParseError);

        // Format 3 is invalid.
        const auto bad_fmt = make_header(3, 0, 480);
        CHECK_THROWS_AS(MidiFileReader::from_bytes(bad_fmt), ParseError);

        // TPQ == 0 is invalid.
        const auto zero_tpq = make_header(1, 0, 0);
        CHECK_THROWS_AS(MidiFileReader::from_bytes(zero_tpq), ParseError);

        // Header length < 6.
        std::vector<std::uint8_t> short_hdr{'M', 'T', 'h', 'd', 0, 0, 0, 5, 0, 1, 0, 0, 0x01, 0xE0};
        CHECK_THROWS_AS(MidiFileReader::from_bytes(short_hdr), ParseError);

        // Header length past input.
        std::vector<std::uint8_t> huge_hdr{
            'M', 'T', 'h', 'd', 0, 0, 0, 100, 0, 1, 0, 0, 0x01, 0xE0
        };
        CHECK_THROWS_AS(MidiFileReader::from_bytes(huge_hdr), ParseError);
    }
}

TEST_CASE("MidiTrackReader streaming semantics, running status, SysEx, and raw bytes", "[reader]") {
    SECTION("Running status across Meta and SysEx + zero-copy span lifetime") {
        const auto bytes = make_single_track({
            0x00, 0x92, 0x3C, 0x40,               // NoteOn ch 2
            0x10, 0xFF, 0x03, 0x02, 'H',  'i',    // TrackName "Hi"
            0x00, 0xF0, 0x03, 0x7E, 0x7F, 0xF7,   // SysEx 0xF0
            0x00, 0xF7, 0x02, 0x01, 0x02,         // SysEx 0xF7 continuation
            0x20, 0x3E, 0x50,                     // Running status -> NoteOn ch 2!
            0x00, 0xFF, 0x2F, 0x00,               // EOT with delta 0
            0xFF, 0xFF, 0xFF,                     // Trailing bytes after EOT ignored
        });

        const auto          reader = MidiFileReader::from_bytes(bytes);
        std::vector<Event>  seen;
        const std::uint8_t* meta_ptr  = nullptr;
        const std::uint8_t* sysex_ptr = nullptr;

        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const Event& ev) {
                if (const auto* m = std::get_if<Meta>(&ev.body)) { meta_ptr = m->data.data(); }
                if (const auto* s = std::get_if<SysEx>(&ev.body); s && s->kind == 0xF0u) {
                    sysex_ptr = s->data.data();
                }
                seen.push_back(ev);
                return true;
            });
            REQUIRE(eot.has_value());
            CHECK(*eot == 0u);
        }

        REQUIRE(seen.size() == 5);
        CHECK(seen[0].tick == 0);
        CHECK(std::get<ChannelMessage>(seen[0].body) == ChannelMessage{2, NoteOn{60, 64}});

        CHECK(seen[1].tick == 0x10);
        CHECK(std::get<Meta>(seen[1].body).text() == "Hi");
        // Zero-copy check: pointer lies inside input buffer.
        CHECK(meta_ptr >= bytes.data());
        CHECK(meta_ptr < bytes.data() + bytes.size());

        CHECK(std::get<SysEx>(seen[2].body).kind == 0xF0u);
        CHECK(std::get<SysEx>(seen[2].body).data.size() == 3);
        CHECK(sysex_ptr >= bytes.data());
        CHECK(sysex_ptr < bytes.data() + bytes.size());

        CHECK(std::get<SysEx>(seen[3].body).kind == 0xF7u);
        CHECK(std::get<SysEx>(seen[3].body).data.size() == 2);

        CHECK(seen[4].tick == 0x30);
        CHECK(std::get<ChannelMessage>(seen[4].body) == ChannelMessage{2, NoteOn{62, 80}});
    }

    SECTION("Zero-length SysEx and Meta VLQ edge cases") {
        const auto  bytes  = make_single_track({
            0x00,
            0xF0,
            0x00,
            0x00,
            0xFF,
            0x01,
            0x00,
            0x00,
            0x90,
            0x3C,
            0x40,
            0x00,
            0xFF,
            0x2F,
            0x00,
        });
        const auto  reader = MidiFileReader::from_bytes(bytes);
        std::size_t count  = 0;
        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const Event&) {
                ++count;
                return true;
            });
            REQUIRE(eot.has_value());
            CHECK(*eot == 0u);
        }
        CHECK(count == 3);
    }

    SECTION("Data bytes > 127 preserved verbatim in channel messages") {
        const auto         bytes  = make_single_track({
            0x00,
            0x90,
            0x80,
            0xFF,   // NoteOn pitch=128, vel=255
            0x00,
            0xC1,
            0xAA,   // ProgramChange program=0xAA
            0x00,
            0xFF,
            0x2F,
            0x00,
        });
        const auto         reader = MidiFileReader::from_bytes(bytes);
        std::vector<Event> events;
        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const Event& ev) {
                events.push_back(ev);
                return true;
            });
            REQUIRE(eot.has_value());
        }
        REQUIRE(events.size() == 2);
        CHECK(std::get<ChannelMessage>(events[0].body) == ChannelMessage{0, NoteOn{0x80, 0xFF}});
        CHECK(std::get<ChannelMessage>(events[1].body) == ChannelMessage{1, ProgramChange{0xAA}});
    }

    SECTION(
        "Stateful visitor early stop returns std::nullopt and missing EOT returns std::nullopt"
    ) {
        const auto bytes  = make_single_track({
            0x00,
            0x90,
            60,
            80,
            0x10,
            0x80,
            60,
            0,
            0x20,
            0x90,
            62,
            80,
            0x00,
            0xFF,
            0x2F,
            0x00,
        });
        const auto reader = MidiFileReader::from_bytes(bytes);
        struct StopAfterTwo {
            int seen = 0;
            int operator()(const Event&) {
                return ++seen < 2;
            }   // mutable, int convertible to bool
        };
        StopAfterTwo visitor;
        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each(visitor);
            CHECK_FALSE(eot.has_value());
        }
        CHECK(visitor.seen == 2);

        // Track without EOT returns std::nullopt.
        const auto no_eot_bytes = make_single_track({0x00, 0x90, 60, 80});
        const auto no_eot       = MidiFileReader::from_bytes(no_eot_bytes);
        for (MidiTrackReader track : no_eot) {
            const auto eot = track.for_each([](const Event&) { return true; });
            CHECK_FALSE(eot.has_value());
        }
    }

    SECTION("Callback exceptions propagate unchanged") {
        struct CustomStop {};
        const auto bytes  = make_single_track({0x00, 0x90, 60, 80, 0x00, 0xFF, 0x2F, 0x00});
        const auto reader = MidiFileReader::from_bytes(bytes);
        for (MidiTrackReader track : reader) {
            CHECK_THROWS_AS(
                (void)track.for_each([](const Event&) -> bool { throw CustomStop{}; }), CustomStop
            );
        }
    }

    SECTION("Accumulates u64 ticks beyond INT32_MAX without overflow") {
        std::vector<std::uint8_t> body;
        for (int i = 0; i < 9; ++i) {
            body.insert(body.end(), {0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0x01, 0x00});
        }
        body.insert(body.end(), {0x00, 0xFF, 0x2F, 0x00});
        const auto    bytes  = make_single_track(body);
        const auto    reader = MidiFileReader::from_bytes(bytes);
        std::uint64_t last   = 0;
        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const Event& ev) {
                last = ev.tick;
                return true;
            });
            REQUIRE(eot.has_value());
        }
        CHECK(last == 9ull * 0x0FFFFFFFull);
    }
}

TEST_CASE("MidiFileReader rejects malformed SMF inputs with accurate ParseError", "[reader]") {
    SECTION("Over-long VLQ (> 4 bytes)") {
        const auto bytes  = make_single_track({0x81, 0x81, 0x81, 0x81, 0x00, 0xFF, 0x2F, 0x00});
        const auto reader = MidiFileReader::from_bytes(bytes);
        for (MidiTrackReader track : reader) {
            try {
                (void)track.for_each([](const Event&) { return true; });
                FAIL("Expected ParseError");
            } catch (const ParseError& err) {
                CHECK(err.track_index == 0);
                CHECK(err.event_index == 0);
                CHECK(err.byte_offset == 14 + 8 + 3);
            }
        }
    }

    SECTION("Data byte without running status") {
        const auto bytes  = make_single_track({0x00, 0x3C, 0x40, 0x00, 0xFF, 0x2F, 0x00});
        const auto reader = MidiFileReader::from_bytes(bytes);
        for (MidiTrackReader track : reader) {
            try {
                (void)track.for_each([](const Event&) { return true; });
                FAIL("Expected ParseError");
            } catch (const ParseError& err) {
                CHECK(err.track_index == 0);
                CHECK(err.event_index == 0);
                CHECK(err.byte_offset == 14 + 8 + 1);
            }
        }
    }

    SECTION("Unknown status byte 0xF4 includes hex code") {
        const auto bytes  = make_single_track({0x00, 0xF4, 0x00, 0xFF, 0x2F, 0x00});
        const auto reader = MidiFileReader::from_bytes(bytes);
        for (MidiTrackReader track : reader) {
            try {
                (void)track.for_each([](const Event&) { return true; });
                FAIL("Expected ParseError");
            } catch (const ParseError& err) {
                CHECK(std::string(err.what()).find("0xf4") != std::string::npos);
                CHECK(err.byte_offset == 14 + 8 + 1);
            }
        }
    }

    SECTION("Truncated chunk header and chunk length past EOF") {
        auto trunc_hdr = make_header(1, 1, 480);
        trunc_hdr.insert(trunc_hdr.end(), {'M', 'T', 'r'});
        const auto reader1 = MidiFileReader::from_bytes(trunc_hdr);
        CHECK_THROWS_AS(
            [&] {
                for (MidiTrackReader t : reader1) { (void)t; }
            }(),
            ParseError
        );

        auto trunc_body = make_header(1, 1, 480);
        trunc_body.insert(trunc_body.end(), {'M', 'T', 'r', 'k', 0, 0, 0, 50, 0x00, 0xFF});
        const auto reader2 = MidiFileReader::from_bytes(trunc_body);
        CHECK_THROWS_AS(
            [&] {
                for (MidiTrackReader t : reader2) { (void)t; }
            }(),
            ParseError
        );
    }

    SECTION("Truncated channel, meta, and sysex payloads") {
        for (const std::vector<std::uint8_t>& bad_body : std::vector<std::vector<std::uint8_t>>{
                 {0x00},                               // EOF after delta
                 {0x00, 0x90, 0x3C},                   // truncated 2-byte channel msg
                 {0x00, 0xC0},                         // truncated 1-byte channel msg
                 {0x00, 0xFF},                         // truncated meta type
                 {0x00, 0xFF, 0x03, 0x05, 'A', 'B'},   // meta payload overflow
                 {0x00, 0xFF, 0x2F, 0x01, 0x00},       // EOT length != 0
                 {0x00, 0xF0, 0x04, 0x01, 0x02},       // sysex payload overflow
             }) {
            const auto bytes  = make_single_track(bad_body);
            const auto reader = MidiFileReader::from_bytes(bytes);
            for (MidiTrackReader track : reader) {
                CHECK_THROWS_AS(
                    (void)track.for_each([](const Event&) { return true; }), ParseError
                );
            }
        }
    }
}

TEST_CASE("MidiTrackReader reports exact errors on a later track and event", "[reader]") {
    const struct {
        std::vector<std::uint8_t> bytes;
        const char*               message;
        std::size_t               byte_offset;
    } cases[] = {
        {{0x80}, "Truncated delta VLQ", 43},
        {{0x81, 0x81, 0x81, 0x81}, "Over-long delta VLQ (> 4 bytes)", 45},
        {{0, 0xFF, 0x03, 0x80}, "Truncated Meta length VLQ", 46},
        {{0, 0xF0, 0x80}, "Truncated SysEx length VLQ", 45},
        {{0, 0xFF, 0x2F, 1}, "Meta event payload exceeds track chunk", 46},
        {{0, 0xF7, 2, 1}, "SysEx payload exceeds track chunk", 45},
        {{0}, "Truncated MIDI event after delta", 43},
        {{0, 0x3C}, "Data byte encountered without running status", 43},
        {{0, 0xC0}, "Truncated 1-byte channel message", 42},
        {{0x81, 0, 0x90, 0x3C}, "Truncated 2-byte channel message", 42},
        {{0, 0xFF}, "Truncated Meta event type byte", 44},
        {{0, 0xFF, 0x2F, 1, 0}, "End-of-Track Meta event must have length 0", 42},
        {{0x81, 0, 0xF4}, "Unknown or unsupported status byte: 0xf4", 44},
    };
    for (const auto& [bad_event, message, byte_offset] : cases) {
        CAPTURE(message);
        auto bytes = make_header(1, 2, 480);
        append_chunk(bytes, "MTrk", {0, 0xFF, 0x2F, 0});
        std::vector<std::uint8_t> body{0, 0xFF, 0x01, 0, 0, 0xFF, 0x03, 0};
        body.insert(body.end(), bad_event.begin(), bad_event.end());
        append_chunk(bytes, "MTrk", body);

        auto track = MidiFileReader::from_bytes(bytes).begin();
        ++track;
        try {
            (void)(*track).for_each([](const Event&) { return true; });
            FAIL("Expected ParseError");
        } catch (const ParseError& err) {
            CHECK(std::string(err.what()) == message);
            CHECK(err.byte_offset == byte_offset);
            CHECK(err.track_index == 1);
            CHECK(err.event_index == 2);
        }
    }
}

TEST_CASE("MidiFileReader parses real MIDI fixtures", "[reader]") {
    for (const char* name : {"tiny.mid", "mahler.mid"}) {
        const auto  bytes     = read_fixture(name);
        const auto  reader    = MidiFileReader::from_bytes(bytes);
        std::size_t tracks    = 0;
        std::size_t event_cnt = 0;
        for (MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const Event&) {
                ++event_cnt;
                return true;
            });
            CHECK(eot.has_value());
            ++tracks;
        }
        CHECK(tracks > 0);
        CHECK(event_cnt > 0);
    }
}

TEST_CASE("Format 0 rejects a two-track declaration", "[reader][format-zero]") {
    auto bytes = make_header(0, 2, 480);
    append_chunk(bytes, "MTrk", {0, 0xFF, 0x2F, 0});
    append_chunk(bytes, "MTrk", {0, 0xFF, 0x2F, 0});
    CHECK_THROWS_AS((void)MidiFileReader::from_bytes(bytes), ParseError);
}

TEST_CASE("Track visitor accepts a pointer to an Event member", "[reader][invoke]") {
    const auto bytes = make_single_track({1, 0x90, 60, 80, 3, 0xFF, 0x2F, 0});
    const auto track = *MidiFileReader::from_bytes(bytes).begin();
    CHECK(track.for_each(&Event::tick) == 3u);
}
