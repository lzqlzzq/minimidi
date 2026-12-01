#include <minimidi/minimidi.hpp>

int main() {
    minimidi::MidiFileWriter writer(1, 960);
    writer.write_track([](minimidi::MidiTrackWriter&) {});
    const auto bytes = writer.finish();
    return minimidi::MidiFileReader::from_bytes(bytes).header().track_count == 1 ? 0 : 1;
}
