#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <type_traits>

#include <minimidi/minimidi.hpp>

using namespace minimidi;

namespace {

struct NoteOnLookalike {
    static constexpr MessageType TYPE = MessageType::NoteOn;
    std::uint8_t                 pitch;
    std::uint8_t                 velocity;
};

template<typename T>
concept CanGetChannelPayload = requires(ChannelBody body) { body.get_if<T>(); };

static_assert(!std::is_constructible_v<ChannelBody, NoteOnLookalike>);
static_assert(!CanGetChannelPayload<NoteOnLookalike>);
static_assert(NoteOn::TYPE == MessageType::NoteOn);
static_assert(ChannelMessage{0, NoteOn{60, 100}}.body.get_if<NoteOn>() == NoteOn{60, 100});
static_assert(ControlChange{.controller = 64, .value = 127} == ControlChange{64, 127});
static_assert(PitchBend{}.msb == 64);
static_assert(PitchBend{} == PitchBend{0, 64});

static_assert(static_cast<std::uint8_t>(MetaType::SequenceNumber) == 0x00);
static_assert(static_cast<std::uint8_t>(MetaType::CopyrightNotice) == 0x02);
static_assert(static_cast<std::uint8_t>(MetaType::InstrumentName) == 0x04);
static_assert(static_cast<std::uint8_t>(MetaType::CuePoint) == 0x07);
static_assert(static_cast<std::uint8_t>(MetaType::MidiChannelPrefix) == 0x20);
static_assert(static_cast<std::uint8_t>(MetaType::SequencerSpecificMeta) == 0x7F);

}   // namespace

TEST_CASE("ChannelMessage note-off predicate", "[wire]") {
    CHECK(NoteOn{60, 0}.is_note_off());
    CHECK_FALSE(NoteOn{60, 1}.is_note_off());
    CHECK_FALSE(NoteOn{60, 127}.is_note_off());

    CHECK(ChannelMessage{0, NoteOff{60, 64}}.is_note_off());
    CHECK(ChannelMessage{9, NoteOn{36, 0}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, NoteOn{60, 80}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, ControlChange{64, 0}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, ProgramChange{1}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, PolyphonicAfterTouch{60, 0}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, ChannelAfterTouch{0}}.is_note_off());
    CHECK_FALSE(ChannelMessage{0, PitchBend{}}.is_note_off());
}

TEST_CASE("PitchBend symmetric encode and decode", "[wire]") {
    CHECK(PitchBend{}.value() == 0);
    CHECK(PitchBend::from_value(0) == PitchBend{0, 64});
    CHECK(PitchBend::from_value(-8192) == PitchBend{0, 0});
    CHECK(PitchBend::from_value(8191) == PitchBend{127, 127});

    for (std::int32_t v : {-8192, -4096, -1, 0, 1, 4096, 8191}) {
        const auto pb = PitchBend::from_value(v);
        CHECK(pb.lsb <= 127);
        CHECK(pb.msb <= 127);
        CHECK(pb.value() == v);
    }

    // Wide int32_t inputs must be checked before narrowing.
    CHECK_THROWS_AS(PitchBend::from_value(-8193), std::invalid_argument);
    CHECK_THROWS_AS(PitchBend::from_value(8192), std::invalid_argument);
    CHECK_THROWS_AS(PitchBend::from_value(65536), std::invalid_argument);
    CHECK_THROWS_AS(PitchBend::from_value(-65536), std::invalid_argument);

    // Raw >127 wire bytes preserved on struct without UB in value().
    const PitchBend raw{0xFF, 0xFF};
    CHECK(raw.lsb == 0xFF);
    CHECK(raw.msb == 0xFF);
    CHECK(raw.value() == 8191);
}

TEST_CASE("Meta decoders validate types, lengths, and domain bounds", "[wire]") {
    SECTION("SetTempo") {
        const std::array<std::uint8_t, 3> bytes{0x07, 0xA1, 0x20};   // 500000
        const Meta meta{static_cast<std::uint8_t>(MetaType::SetTempo), bytes};
        REQUIRE(meta.tempo_mspq().has_value());
        CHECK(*meta.tempo_mspq() == 500000u);

        const std::array<std::uint8_t, 2> short_bytes{0x07, 0xA1};
        CHECK_FALSE(
            Meta{static_cast<std::uint8_t>(MetaType::SetTempo), short_bytes}
                .tempo_mspq()
                .has_value()
        );
        CHECK_FALSE(
            Meta{static_cast<std::uint8_t>(MetaType::Text), bytes}.tempo_mspq().has_value()
        );
    }

    SECTION("TimeSignature") {
        const std::array<std::uint8_t, 4> ts_bytes{6, 3, 24, 8};   // 6/8
        const Meta meta{static_cast<std::uint8_t>(MetaType::TimeSignature), ts_bytes};
        REQUIRE(meta.time_signature().has_value());
        CHECK(*meta.time_signature() == TimeSignatureData{6, 8, 24, 8});

        // denominator_pow == 7 -> 128 (valid); denominator_pow == 8 -> 256 (overflows u8, nullopt).
        const std::array<std::uint8_t, 4> max_den{4, 7, 24, 8};
        REQUIRE(
            Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), max_den}
                .time_signature()
                .has_value()
        );
        CHECK(
            Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), max_den}
                .time_signature()
                ->denominator
            == 128
        );

        const std::array<std::uint8_t, 4> bad_den{4, 8, 24, 8};
        CHECK_FALSE(
            Meta{static_cast<std::uint8_t>(MetaType::TimeSignature), bad_den}
                .time_signature()
                .has_value()
        );
    }

    SECTION("KeySignature") {
        const std::array<std::uint8_t, 2> d_minor{static_cast<std::uint8_t>(-1), 1};
        const Meta meta{static_cast<std::uint8_t>(MetaType::KeySignature), d_minor};
        REQUIRE(meta.key_signature().has_value());
        CHECK(*meta.key_signature() == KeySignatureData{-1, true});

        const std::array<std::uint8_t, 2> bad_fifths{8, 0};
        CHECK_FALSE(
            Meta{static_cast<std::uint8_t>(MetaType::KeySignature), bad_fifths}
                .key_signature()
                .has_value()
        );

        const std::array<std::uint8_t, 2> bad_minor{0, 2};
        CHECK_FALSE(
            Meta{static_cast<std::uint8_t>(MetaType::KeySignature), bad_minor}
                .key_signature()
                .has_value()
        );
    }

    SECTION("Text") {
        const std::array<std::uint8_t, 5> hello{'P', 'i', 'a', 'n', 'o'};
        const Meta meta{static_cast<std::uint8_t>(MetaType::TrackName), hello};
        CHECK(meta.text() == "Piano");
        CHECK(Meta{static_cast<std::uint8_t>(MetaType::TrackName), {}}.text().empty());
    }
}

TEST_CASE("ChannelBody retains each typed payload", "[wire]") {
    const auto check = []<typename Payload>(Payload payload) {
        static_assert(std::is_aggregate_v<Payload>);
        static_assert(std::is_trivially_copyable_v<Payload>);
        static_assert(std::is_trivially_destructible_v<Payload>);
        static_assert(
            sizeof(Payload)
            == detail::MESSAGE_INFO[static_cast<std::size_t>(Payload::TYPE)].data_bytes()
        );
        const ChannelMessage message{9, payload};
        CHECK(message.body.get_if<Payload>() == payload);
        if constexpr (!std::same_as<Payload, NoteOn>) {
            CHECK_FALSE(message.body.get_if<NoteOn>());
        }
    };
    check(NoteOff{60, 127});
    check(NoteOn{60, 0xFF});
    check(PolyphonicAfterTouch{40, 80});
    check(ControlChange{.controller = 64, .value = 0x80});
    check(ProgramChange{0xFF});
    check(ChannelAfterTouch{81});
    check(PitchBend{3, 64});
}
