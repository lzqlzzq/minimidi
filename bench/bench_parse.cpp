#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include <minimidi/minimidi.hpp>

namespace {

std::vector<std::uint8_t> load_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { throw std::runtime_error("Failed to open benchmark MIDI: " + path.string()); }
    return std::vector<std::uint8_t>(
        (std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()
    );
}

template<typename Fn>
double measure_ms(int warmup, int iters, Fn&& fn) {
    for (int i = 0; i < warmup; ++i) { fn(); }
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < iters; ++i) { fn(); }
    const auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(iters);
}

}   // namespace

int main(int argc, char** argv) {
    const std::filesystem::path midi_path = (argc > 1) ?
                                                std::filesystem::path(argv[1]) :
                                                std::filesystem::path(MINIMIDI_BENCH_DEFAULT_MIDI);
    const auto                  bytes     = load_bytes(midi_path);
    const double                mb        = static_cast<double>(bytes.size()) / (1024.0 * 1024.0);

    std::size_t   event_count = 0;
    std::uint64_t sink        = 0;

    const double stream_ms = measure_ms(3, 30, [&] {
        std::size_t   count  = 0;
        std::uint64_t acc    = 0;
        const auto    reader = minimidi::MidiFileReader::from_bytes(bytes);
        for (minimidi::MidiTrackReader track : reader) {
            const auto eot = track.for_each([&](const minimidi::Event& ev) {
                ++count;
                acc += ev.tick;
                return true;
            });
            acc += eot.value_or(0u);
        }
        event_count = count;
        sink ^= acc;
    });

    const double dom_ms = measure_ms(3, 30, [&] {
        const auto file = minimidi::MidiFile::from_bytes(bytes);
        sink ^= static_cast<std::uint64_t>(file.tracks.size());
        for (const auto& track : file.tracks) { sink ^= static_cast<std::uint64_t>(track.size()); }
    });

    const auto   dom      = minimidi::MidiFile::from_bytes(bytes);
    const double write_ms = measure_ms(3, 20, [&] {
        const auto out = dom.to_bytes();
        sink ^= static_cast<std::uint64_t>(out.size());
    });

    const double mevs = static_cast<double>(event_count) / 1.0e6;
    std::printf(
        "File: %s (%.2f KiB, %zu events)\n",
        midi_path.filename().string().c_str(),
        static_cast<double>(bytes.size()) / 1024.0,
        event_count
    );
    std::printf(
        "  streaming MidiFileReader : %7.3f ms (%7.1f MiB/s, %6.2f Mev/s)\n",
        stream_ms,
        mb / (stream_ms / 1000.0),
        mevs / (stream_ms / 1000.0)
    );
    std::printf(
        "  materialized MidiFile    : %7.3f ms (%7.1f MiB/s, %6.2f Mev/s)\n",
        dom_ms,
        mb / (dom_ms / 1000.0),
        mevs / (dom_ms / 1000.0)
    );
    std::printf(
        "  checked MidiFile::to_bytes: %6.3f ms (%7.1f MiB/s)\n", write_ms, mb / (write_ms / 1000.0)
    );
    return (sink == 0xFFFFFFFFFFFFFFFFull) ? 1 : 0;
}
