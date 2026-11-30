#include <minimidi/minimidi.hpp>

int main() {
    minimidi::MidiFile file;
    file.tracks.emplace_back();
    file.tracks[0].push_tempo(0, 500000);
    file.tracks[0].push(0, minimidi::ChannelMessage{0, minimidi::NoteOn{60, 100}});
    file.tracks[0].push(120, minimidi::ChannelMessage{0, minimidi::NoteOn{60, 0}});
    file.tracks[0].eot_delta = 24;

    const auto bytes  = file.to_bytes();
    const auto parsed = minimidi::MidiFile::from_bytes(bytes);
    if (!(parsed == file)) { return 1; }

    const auto reader = minimidi::MidiFileReader::from_bytes(bytes);
    for (minimidi::MidiTrackReader track : reader) {
        const auto eot = track.for_each([](const minimidi::Event&) { return true; });
        if (!eot.has_value() || *eot != 24u) { return 1; }
    }
    return 0;
}
