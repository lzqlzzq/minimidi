#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include <minimidi/minimidi.hpp>

using namespace minimidi;

namespace {

struct AllocationProbe {
    std::size_t fail_at   = 0;
    std::size_t count     = 0;
    std::size_t min_bytes = 0;
    std::size_t max_bytes = std::numeric_limits<std::size_t>::max();
};

// The global allocation replacement needs thread-local access to the active test probe.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
thread_local AllocationProbe* allocation_probe = nullptr;

struct ScopedAllocationProbe {
    explicit ScopedAllocationProbe(AllocationProbe& probe) { allocation_probe = &probe; }
    ~ScopedAllocationProbe() { allocation_probe = nullptr; }
};

}   // namespace

// NOLINTBEGIN(cppcoreguidelines-owning-memory)
void* operator new(std::size_t size) {
    if (auto* probe = allocation_probe;
        probe && size >= probe->min_bytes && size <= probe->max_bytes) {
        if (++probe->count == probe->fail_at) { throw std::bad_alloc{}; }
    }
    if (void* memory = std::malloc(size == 0 ? 1 : size)) { return memory; }
    throw std::bad_alloc{};
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return ::operator new(size);
    } catch (const std::bad_alloc&) { return nullptr; }
}

// Prevent GCC from inlining std::free into callers of ::operator new while leaving the larger
// ::operator new out-of-line, which triggers a false -Werror=mismatched-new-delete under -O2.
#if defined(__GNUC__) && !defined(__clang__)
#define MINIMIDI_TEST_NOINLINE [[gnu::noinline]]
#else
#define MINIMIDI_TEST_NOINLINE
#endif

MINIMIDI_TEST_NOINLINE void operator delete(void* memory, const std::nothrow_t&) noexcept {
    std::free(memory);
}
MINIMIDI_TEST_NOINLINE void operator delete(void* memory) noexcept { std::free(memory); }
MINIMIDI_TEST_NOINLINE void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
#undef MINIMIDI_TEST_NOINLINE
// NOLINTEND(cppcoreguidelines-owning-memory)

namespace {

template<typename T>
concept CanAssignIndex = requires(T& t, Event ev) { t[0] = ev; };

template<typename T>
concept CanMutateIndexTick = requires(T& t) { t[0].tick = 96; };

template<typename T>
concept CanAssignDeref = requires(T& t, Event ev) { *t.begin() = ev; };

template<typename T>
concept CanMutateDerefTick = requires(T& t) { (*t.begin()).tick = 96; };

}   // namespace

TEST_CASE("MidiTrack const Event return blocks rvalue mutation at compile time", "[dom]") {
    static_assert(!CanAssignIndex<MidiTrack>);
    static_assert(!CanMutateIndexTick<MidiTrack>);
    static_assert(!CanAssignDeref<MidiTrack>);
    static_assert(!CanMutateDerefTick<MidiTrack>);
    static_assert(std::forward_iterator<MidiTrack::Iterator>);
    static_assert(std::is_same_v<decltype(std::declval<const MidiTrack&>()[0]), const Event>);
    static_assert(std::is_same_v<decltype(std::declval<const MidiTrack&>().at(0)), const Event>);
    static_assert(std::is_same_v<decltype(*std::declval<MidiTrack::Iterator>()), const Event>);
    SUCCEED();
}

TEST_CASE("MidiTrack editing, self-alias push/replace, sort, and compact", "[dom]") {
    MidiTrack track;
    CHECK(track.empty());
    CHECK(track.size() == 0);
    CHECK_THROWS_AS((void)track.at(0), std::out_of_range);
    CHECK_THROWS_AS(track.erase(0), std::out_of_range);
    CHECK_THROWS_AS(track.replace(0, Event{}), std::out_of_range);

    track.reserve(4, 16);
    constexpr std::string_view TRACK_NAME = "LongTrackNameForReallocationStressTest_0123456789";
    track.push(
        100,
        Meta{
            0x03,
            ByteSpan{reinterpret_cast<const std::uint8_t*>(TRACK_NAME.data()), TRACK_NAME.size()}
        }
    );
    track.push(50, ChannelMessage{0, NoteOn{60, 100}});
    const std::array<std::uint8_t, 4> sysex_bytes{0x7E, 0x01, 0x02, 0xF7};
    track.push(50, SysEx{0xF0, sysex_bytes});
    const std::array<std::uint8_t, 3> tempo{0x07, 0xa1, 0x20};
    const std::array<std::uint8_t, 4> time_signature{6, 3, 24, 8};
    const std::array<std::uint8_t, 2> key_signature{3, 0};
    track.push(0, Meta{0x51, tempo});
    track.push(0, Meta{0x58, time_signature});
    track.push(0, Meta{0x59, key_signature});
    track.eot_delta = 12;

    REQUIRE(track.size() == 6);

    // Self-aliasing push(track[0]) repeated many times to force bytes_ arena reallocations.
    for (int i = 0; i < 64; ++i) {
        track.push(track[0]);
        track.push(track[2]);
    }
    CHECK(
        std::get<Meta>(track[track.size() - 2].body).text()
        == "LongTrackNameForReallocationStressTest_0123456789"
    );
    CHECK(std::get<SysEx>(track[track.size() - 1].body).data.size() == 4);

    // Replace can borrow a payload from a different record in the same arena.
    const std::size_t last_meta_idx = track.size() - 2;
    track.replace(1, track[last_meta_idx]);
    CHECK(
        std::get<Meta>(track[1].body).text() == "LongTrackNameForReallocationStressTest_0123456789"
    );

    // Erase most records, verify logical equality before and after compact().
    while (track.size() > 6) { track.erase(track.size() - 1); }
    const MidiTrack before_compact = track;
    track.compact();
    CHECK(track == before_compact);

    // Stable sort preserves relative order of equal ticks.
    track.sort();
    CHECK(track[0].tick == 0);
    CHECK(std::get<Meta>(track[0].body).tempo_mspq() == 500000u);
    CHECK(std::get<Meta>(track[1].body).time_signature() == TimeSignatureData{6, 8, 24, 8});
    CHECK(std::get<Meta>(track[2].body).key_signature() == KeySignatureData{3, false});
    CHECK(track[3].tick == 50);
    CHECK(std::holds_alternative<SysEx>(track[3].body));
    CHECK(track[4].tick == 100);
    CHECK(track[5].tick == 100);

    // Iterator traversal matches indexing.
    std::size_t idx = 0;
    for (const Event ev : track) {
        CHECK(ev == track[idx]);
        ++idx;
    }
    CHECK(idx == track.size());

    // Clear resets records and eot_delta.
    track.clear();
    CHECK(track.empty());
    CHECK(track.eot_delta == 0u);
    CHECK(track == MidiTrack{});
}

TEST_CASE("MidiTrack bulk Meta and SysEx pushes preserve geometric growth", "[dom][push-growth]") {
    MidiTrack                         track;
    const std::array<std::uint8_t, 3> tempo_payload{0x07, 0xA1, 0x20};
    const std::array<std::uint8_t, 3> sysex_payload{0x7E, 0x7F, 0xF7};

    constexpr std::size_t COUNT = 10000;
    AllocationProbe       probe;
    {
        const ScopedAllocationProbe observe(probe);
        for (std::size_t i = 0; i < COUNT; ++i) {
            track.push(i * 10u, Meta{static_cast<std::uint8_t>(MetaType::SetTempo), tempo_payload});
            track.push(i * 10u + 5u, SysEx{0xF0, sysex_payload});
        }
    }
    CHECK(probe.count < 100);
    REQUIRE(track.size() == COUNT * 2u);
    CHECK(std::get<Meta>(track[0].body).tempo_mspq() == 500000u);
    CHECK(std::get<Meta>(track[COUNT * 2u - 2u].body).tempo_mspq() == 500000u);
    CHECK(std::get<SysEx>(track[COUNT * 2u - 1u].body).data.size() == 3u);
}

TEST_CASE("MidiFile checked vs raw-payload replay and unsorted tick rejection", "[dom]") {
    // Build a raw SMF containing: >127 data bytes, SequencerSpecificMeta (0x7F) with arbitrary
    // payload, 0xF7 SysEx, and non-zero EOT.
    std::vector<std::uint8_t> raw_smf{
        'M',
        'T',
        'h',
        'd',
        0,
        0,
        0,
        6,
        0,
        1,
        0,
        1,
        0x01,
        0xE0,   // Format 1, 1 track, 480 tpq
        'M',
        'T',
        'r',
        'k',
        0,
        0,
        0,
        27,
        0x00,
        0x90,
        0x85,
        0xFF,   // NoteOn with >127
                // pitch & vel
        0x10,
        0xFF,
        0x7F,
        0x03,
        0xAA,
        0xBB,
        0xCC,   // Sequencer-specific Meta
        0x05,
        0xF7,
        0x02,
        0x11,
        0x22,   // 0xF7 SysEx continuation
        0x20,
        0x80,
        0x85,
        0x00,   // NoteOff with >127 pitch
        0x40,
        0xFF,
        0x2F,
        0x00,   // EOT with delta 0x40
    };
    // Backfill exact MTrk length.
    const auto mtrk_len = static_cast<std::uint32_t>(raw_smf.size() - 22u);
    raw_smf[18]         = static_cast<std::uint8_t>((mtrk_len >> 24) & 0xFFu);
    raw_smf[19]         = static_cast<std::uint8_t>((mtrk_len >> 16) & 0xFFu);
    raw_smf[20]         = static_cast<std::uint8_t>((mtrk_len >> 8) & 0xFFu);
    raw_smf[21]         = static_cast<std::uint8_t>(mtrk_len & 0xFFu);

    const MidiFile parsed = MidiFile::from_bytes(raw_smf);
    REQUIRE(parsed.tracks.size() == 1);
    CHECK(parsed.tracks[0].eot_delta == 0x40u);
    CHECK(parsed.tracks[0].size() == 4);

    // Checked to_bytes() rejects >127 channel data bytes.
    CHECK_THROWS_AS((void)parsed.to_bytes(), std::invalid_argument);

    // Raw replay to_bytes_raw() preserves every event, >127 byte, unvalidated Meta payload, 0xF7,
    // and EOT.
    const auto     replayed_bytes = parsed.to_bytes_raw();
    const MidiFile reparsed       = MidiFile::from_bytes(replayed_bytes);
    CHECK(reparsed == parsed);

    // Unsorted tracks must throw std::invalid_argument in both to_bytes() and to_bytes_raw().
    MidiFile unsorted;
    unsorted.tracks.emplace_back();
    unsorted.tracks[0].push(200, ChannelMessage{0, NoteOn{60, 80}});
    unsorted.tracks[0].push(100, ChannelMessage{0, NoteOff{60, 0}});
    CHECK_THROWS_AS((void)unsorted.to_bytes(), std::invalid_argument);
    CHECK_THROWS_AS((void)unsorted.to_bytes_raw(), std::invalid_argument);

    unsorted.tracks[0].sort();
    const auto sorted_bytes = unsorted.to_bytes();
    CHECK(MidiFile::from_bytes(sorted_bytes) == unsorted);
}

TEST_CASE("MidiFile read_file, write_file, write_file_raw, and real fixtures round-trip", "[dom]") {
    const auto tmp_dir = std::filesystem::temp_directory_path() / "minimidi_v010_dom_test";
    std::filesystem::create_directories(tmp_dir);

    for (const char* name : {"tiny.mid", "mahler.mid"}) {
        const auto     fixture_path = std::filesystem::path(MINIMIDI_TESTDATA_DIR) / name;
        const MidiFile original     = MidiFile::read_file(fixture_path);
        CHECK_FALSE(original.tracks.empty());

        const auto out_checked = tmp_dir / (std::string("checked_") + name);
        original.write_file(out_checked);
        CHECK(MidiFile::read_file(out_checked) == original);

        const auto out_raw = tmp_dir / (std::string("raw_") + name);
        original.write_file_raw(out_raw);
        CHECK(MidiFile::read_file(out_raw) == original);
    }

    // Missing file and directory read/write errors report std::filesystem::filesystem_error.
    CHECK_THROWS_AS(
        (void)MidiFile::read_file(tmp_dir / "does_not_exist.mid"), std::filesystem::filesystem_error
    );
    CHECK_THROWS_AS((void)MidiFile::read_file(tmp_dir), std::filesystem::filesystem_error);

    MidiFile empty_file;
    CHECK_THROWS_AS(empty_file.write_file(tmp_dir), std::filesystem::filesystem_error);
    CHECK_THROWS_AS(empty_file.write_file_raw(tmp_dir), std::filesystem::filesystem_error);

    std::filesystem::remove_all(tmp_dir);
}

TEST_CASE(
    "MidiTrack copy assignment preserves its old arena on allocation failure", "[dom][copy-failure]"
) {
    const std::array<std::uint8_t, 3> old_data{1, 2, 3};
    MidiTrack                         destination;
    destination.eot_delta = 1;
    destination.push(0, Meta{0x7F, old_data});
    const MidiTrack                      original = destination;
    MidiTrack                            source;
    const std::array<std::uint8_t, 4096> new_data{};
    source.eot_delta = 2;
    source.push(1, SysEx{0xF7, new_data});
    source.push(2, SysEx{0xF7, new_data});
    AllocationProbe probe{.fail_at = 1, .min_bytes = new_data.size()};
    bool            failed = false;
    {
        const ScopedAllocationProbe observe(probe);
        try {
            destination = source;
        } catch (const std::bad_alloc&) { failed = true; }
    }
    REQUIRE(failed);
    REQUIRE(destination.size() == original.size());
    CHECK(destination == original);
}

TEST_CASE("Failed MidiTrack push preserves existing payload addresses", "[dom][push-failure]") {
    const std::array<std::uint8_t, 128>  old_data{};
    const std::array<std::uint8_t, 4096> new_data{};
    MidiTrack                            track;
    track.reserve(1);
    track.push(0, Meta{0x7F, old_data});
    const auto address
        = reinterpret_cast<std::uintptr_t>(std::get<Meta>(track[0].body).data.data());
    AllocationProbe probe{.fail_at = 1, .max_bytes = old_data.size() - 1};
    bool            failed = false;
    {
        const ScopedAllocationProbe observe(probe);
        try {
            track.push(1, SysEx{0xF7, new_data});
        } catch (const std::bad_alloc&) { failed = true; }
    }
    REQUIRE(failed);
    REQUIRE(track.size() == 1);
    const auto payload = std::get<Meta>(track[0].body).data;
    CHECK(reinterpret_cast<std::uintptr_t>(payload.data()) == address);
    CHECK(std::ranges::equal(payload, old_data));
}

TEST_CASE(
    "Self-aliased replace preserves data through arena reallocation", "[dom][replace-growth]"
) {
    const std::array<std::uint8_t, 128> original{1, 2, 3, 0xF7};
    MidiTrack                           track;
    track.push(0, SysEx{0xF7, original});
    track.push(1, ChannelMessage{});
    track.compact();
    const auto address
        = reinterpret_cast<std::uintptr_t>(std::get<SysEx>(track[0].body).data.data());
    bool reallocated = false;
    for (int attempt = 0; attempt < 16 && !reallocated; ++attempt) {
        track.replace(1, track[0]);
        const auto payload = std::get<SysEx>(track[1].body).data;
        CHECK(std::ranges::equal(payload, original));
        reallocated = reinterpret_cast<std::uintptr_t>(std::get<SysEx>(track[0].body).data.data())
                      != address;
    }
    CHECK(reallocated);
}

TEST_CASE("MidiTrack reserve rejects impossible capacities", "[dom][reserve-limit]") {
    MidiTrack  track;
    const auto size = std::numeric_limits<std::size_t>::max();
    CHECK_THROWS_AS(track.reserve(size), std::overflow_error);
    CHECK_THROWS_AS(track.reserve(0, size), std::overflow_error);
}
