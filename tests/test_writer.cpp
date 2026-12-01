#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <minimidi/minimidi.hpp>

using namespace minimidi;

TEST_CASE("MidiFileWriter scoped track writing and streaming round-trip", "[writer]") {
    MidiFileWriter writer(1, 960);

    writer.write_track(
        [](MidiTrackWriter& w) {
            w.write_tempo(0, 500000);
            w.write_time_signature(0, TimeSignatureData{3, 4, 24, 8});
            w.write_key_signature(0, KeySignatureData{-2, true});
            w.write_text(0, MetaType::TrackName, "Meta");
        },
        24
    );

    writer.write_track(
        [](MidiTrackWriter& w) {
            w.write(0, ChannelMessage{0, ProgramChange{1}});
            w.write(0, ChannelMessage{0, ControlChange{.controller = 64, .value = 127}});
            w.write(120, ChannelMessage{0, NoteOn{60, 100}});
            w.write(240, ChannelMessage{0, PitchBend::from_value(2048)});
            w.write(120, ChannelMessage{0, PolyphonicAfterTouch{60, 42}});
            w.write(0, ChannelMessage{0, ChannelAfterTouch{55}});
            w.write(0, ChannelMessage{0, NoteOff{60, 0}});
            const std::array<std::uint8_t, 3> sx{0x7E, 0x7F, 0xF7};
            w.write(10, SysEx{0xF0, sx});
            w.write(5, EventBody{SysEx{0xF7, sx}});
        },
        48
    );

    const auto bytes  = writer.finish();
    const auto reader = MidiFileReader::from_bytes(bytes);

    CHECK(reader.header() == Header{1, 2, TpqDivision{960}});

    std::vector<std::uint32_t> eots;
    std::size_t                total_events = 0;
    for (MidiTrackReader track : reader) {
        std::vector<Event> events;
        const auto         eot = track.for_each([&](const Event& ev) {
            events.push_back(ev);
            return true;
        });
        REQUIRE(eot.has_value());
        eots.push_back(*eot);
        total_events += events.size();

        if (eots.size() == 1) {
            REQUIRE(events.size() == 4);
            CHECK(std::get<Meta>(events[0].body).tempo_mspq() == 500000u);
            CHECK(
                std::get<Meta>(events[1].body).time_signature() == TimeSignatureData{3, 4, 24, 8}
            );
            CHECK(std::get<Meta>(events[2].body).key_signature() == KeySignatureData{-2, true});
            CHECK(std::get<Meta>(events[3].body).text() == "Meta");
        } else {
            REQUIRE(events.size() == 9);
            CHECK(events[2].tick == 120);
            CHECK(std::get<ChannelMessage>(events[2].body) == ChannelMessage{0, NoteOn{60, 100}});
            CHECK(events[3].tick == 360);
            CHECK(
                std::get<ChannelMessage>(events[3].body).body.get_if<PitchBend>().value().value()
                == 2048
            );
            CHECK(std::get<SysEx>(events[7].body).kind == 0xF0u);
            CHECK(std::get<SysEx>(events[8].body).kind == 0xF7u);
        }
    }
    CHECK(eots == std::vector<std::uint32_t>{24, 48});
    CHECK(total_events == 13);
}

TEST_CASE(
    "MidiFileWriter validates wide inputs, limits, rollback, and consumed state", "[writer]"
) {
    SECTION("Constructor validation before narrowing") {
        CHECK_THROWS_AS(MidiFileWriter(3, 480u), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(0x10000u, 480u), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(1, 0u), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(1, 32768u), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(1, 0x10001u), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(1, Division{SmpteDivision{24, 40}}), std::invalid_argument);
        CHECK_THROWS_AS(MidiFileWriter(1, Division{SmpteDivision{-24, 0}}), std::invalid_argument);
    }

    SECTION("Format 0 allows at most 1 track") {
        MidiFileWriter writer(0, 480);
        writer.write_track([](MidiTrackWriter&) {});
        CHECK_THROWS_AS(writer.write_track([](MidiTrackWriter&) {}), std::invalid_argument);
        const auto bytes  = writer.finish();
        const auto reader = MidiFileReader::from_bytes(bytes);
        CHECK(reader.header().track_count == 1);
    }

    SECTION("Atomic rollback on throw preserves prior tracks") {
        MidiFileWriter writer(1, 480);
        writer.write_track([](MidiTrackWriter& w) {
            w.write(0, ChannelMessage{0, NoteOn{60, 80}});
        });

        // Data byte > 127 fails and rolls back partial track.
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0, ChannelMessage{0, NoteOn{64, 80}});
                w.write(10, ChannelMessage{0, NoteOn{128, 80}});
            }),
            std::invalid_argument
        );

        // User exception rolls back partial track.
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0, ChannelMessage{0, NoteOn{67, 80}});
                throw std::runtime_error("abort track");
            }),
            std::runtime_error
        );

        // Valid track after rollbacks succeeds cleanly.
        writer.write_track([](MidiTrackWriter& w) {
            w.write(0, ChannelMessage{1, NoteOn{72, 90}});
        });

        const auto bytes  = writer.finish();
        const auto reader = MidiFileReader::from_bytes(bytes);
        CHECK(reader.header().track_count == 2);
        std::size_t count = 0;
        for (MidiTrackReader t : reader) {
            const auto eot = t.for_each([](const Event&) { return true; });
            REQUIRE(eot.has_value());
            ++count;
        }
        CHECK(count == 2);
    }

    SECTION("Field and VLQ limit checks") {
        MidiFileWriter writer(1, 480);

        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0x10000000ull, ChannelMessage{0, NoteOn{60, 80}});
            }),
            std::overflow_error
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter&) {}, 0x10000000ull), std::overflow_error
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0, ChannelMessage{16, NoteOn{60, 80}});
            }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) { w.write_tempo(0, 16777216u); }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write_time_signature(0, TimeSignatureData{4, 3, 24, 8});
            }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write_time_signature(0, TimeSignatureData{0, 4, 24, 8});
            }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write_key_signature(0, KeySignatureData{8, false});
            }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) { w.write(0, SysEx{0xF1, {}}); }),
            std::invalid_argument
        );
        CHECK_THROWS_AS(
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0, Meta{static_cast<std::uint8_t>(MetaType::EndOfTrack), {}});
            }),
            std::invalid_argument
        );
    }

    SECTION("Consumed and moved-from writer rejects further calls with std::logic_error") {
        static_assert(!std::is_copy_constructible_v<MidiFileWriter>);
        static_assert(!std::is_copy_assignable_v<MidiFileWriter>);
        static_assert(std::is_move_constructible_v<MidiFileWriter>);
        static_assert(std::is_move_assignable_v<MidiFileWriter>);

        MidiFileWriter writer(1, 480);
        const auto     bytes = writer.finish();
        CHECK(bytes.size() == 14);
        CHECK_THROWS_AS(writer.write_track([](MidiTrackWriter&) {}), std::logic_error);
        CHECK_THROWS_AS((void)writer.finish(), std::logic_error);
        CHECK_THROWS_AS(writer.write_file("/tmp/should_not_be_created.mid"), std::logic_error);

        MidiFileWriter src(1, 480);
        src.write_track([](MidiTrackWriter& w) { w.write(0, ChannelMessage{0, NoteOn{60, 80}}); });
        MidiFileWriter dst = std::move(src);
        CHECK_THROWS_AS(src.write_track([](MidiTrackWriter&) {}), std::logic_error);
        CHECK_THROWS_AS((void)src.finish(), std::logic_error);
        CHECK_THROWS_AS(src.write_file("/tmp/should_not_be_created.mid"), std::logic_error);

        dst.write_track([](MidiTrackWriter& w) { w.write(0, ChannelMessage{1, NoteOn{64, 90}}); });
        MidiFileWriter assigned(1, 480);
        assigned = std::move(dst);
        CHECK_THROWS_AS((void)dst.finish(), std::logic_error);

        const auto moved_bytes  = assigned.finish();
        const auto moved_reader = MidiFileReader::from_bytes(moved_bytes);
        CHECK(moved_reader.header().track_count == 2);
    }

    SECTION("write_file succeeds and consumes writer, and reports filesystem_error on bad path") {
        const auto tmp_dir = std::filesystem::temp_directory_path() / "minimidi_v010_writer_test";
        std::filesystem::create_directories(tmp_dir);
        const auto out_path = tmp_dir / "out.mid";

        {
            MidiFileWriter writer(1, Division{SmpteDivision{-25, 40}});
            writer.write_track([](MidiTrackWriter& w) {
                w.write(0, ChannelMessage{0, NoteOn{60, 64}});
            });
            writer.write_file(out_path);
            CHECK_THROWS_AS(writer.write_track([](MidiTrackWriter&) {}), std::logic_error);
            CHECK_THROWS_AS((void)writer.finish(), std::logic_error);
        }

        std::ifstream             in(out_path, std::ios::binary);
        std::vector<std::uint8_t> read_back(
            (std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()
        );
        in.close();
        const auto reader = MidiFileReader::from_bytes(read_back);
        CHECK(reader.header().division == Division{SmpteDivision{-25, 40}});
        CHECK(reader.header().track_count == 1);

        // Writing to a directory fails with filesystem_error (never ios_base::failure).
        MidiFileWriter bad_writer(1, 480);
        CHECK_THROWS_AS(bad_writer.write_file(tmp_dir), std::filesystem::filesystem_error);

        std::filesystem::remove_all(tmp_dir);
    }
}

TEST_CASE("Active writer rejects moves in either direction", "[writer][active-move]") {
    MidiFileWriter active(1, 480);
    MidiFileWriter idle(1, 960);
    active.write_track([&](MidiTrackWriter& track) {
        REQUIRE_THROWS_AS(MidiFileWriter(std::move(active)), std::invalid_argument);
        REQUIRE_THROWS_AS(idle = std::move(active), std::invalid_argument);
        REQUIRE_THROWS_AS(active = std::move(idle), std::invalid_argument);
        track.write(0, ChannelMessage{0, NoteOn{60, 80}});
    });
    const auto active_bytes = active.finish();
    const auto idle_bytes   = idle.finish();
    CHECK(MidiFileReader::from_bytes(active_bytes).header() == Header{1, 1, TpqDivision{480}});
    CHECK(MidiFileReader::from_bytes(idle_bytes).header() == Header{1, 0, TpqDivision{960}});
}

TEST_CASE("Active writer rejects re-entry with invalid_argument", "[writer][reentry]") {
    MidiFileWriter writer(1, 480);
    writer.write_track([&](MidiTrackWriter&) {
        CHECK_THROWS_AS(writer.write_track([](MidiTrackWriter&) {}), std::invalid_argument);
        CHECK_THROWS_AS((void)writer.finish(), std::invalid_argument);
    });
    const auto bytes = writer.finish();
    CHECK(MidiFileReader::from_bytes(bytes).header().track_count == 1);
}

TEST_CASE("Checked export rejects invalid SMPTE frame codes", "[writer][smpte-code]") {
    const Division division = SmpteDivision{-1, 40};
    CHECK_THROWS_AS(MidiFileWriter(1, division), std::invalid_argument);
    const MidiFile file{1, division, {}};
    const auto     raw = file.to_bytes_raw();
    CHECK(MidiFileReader::from_bytes(raw).header().division == division);
}

TEST_CASE("Checked export validates fixed Meta payloads", "[writer][fixed-meta]") {
    const std::array<std::uint8_t, 3> zero_tempo{};
    const std::array<std::uint8_t, 4> invalid_time_signature{0, 2, 24, 8};
    const std::array<std::uint8_t, 2> invalid_key_signature{8, 0};
    for (const Meta meta :
         {Meta{0x51, {}},
          Meta{0x51, zero_tempo},
          Meta{0x58, invalid_time_signature},
          Meta{0x59, invalid_key_signature},
          Meta{0x54, {}}}) {
        MidiFileWriter writer(1, 480);
        CHECK_THROWS_AS(
            writer.write_track([&](MidiTrackWriter& track) { track.write(0, meta); }),
            std::invalid_argument
        );
        MidiFile file;
        file.tracks.emplace_back().push(0, meta);
        CHECK_THROWS_AS((void)file.to_bytes(), std::invalid_argument);
        CHECK(MidiFile::from_bytes(file.to_bytes_raw()) == file);
    }
}
