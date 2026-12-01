#include <minimidi/minimidi.hpp>

int main() try {
    minimidi::MidiFileWriter writer(1, 960);
    writer.write_track(
        [](minimidi::MidiTrackWriter& w) {
            w.write_tempo(0, 500000);
            w.write_time_signature(0, minimidi::TimeSignatureData{4, 4, 24, 8});
            w.write_key_signature(0, minimidi::KeySignatureData{0, false});
            w.write_text(0, minimidi::MetaType::TrackName, "Audit");
            w.write(0, minimidi::ChannelMessage{0, minimidi::NoteOn{60, 80}});
            w.write(120, minimidi::ChannelMessage{0, minimidi::NoteOn{60, 0}});
        },
        0
    );
    const auto bytes  = writer.finish();
    const auto reader = minimidi::MidiFileReader::from_bytes(bytes);
    for (minimidi::MidiTrackReader trk : reader) {
        const auto eot = trk.for_each([](const minimidi::Event&) { return true; });
        if (!eot.has_value()) { return 1; }
    }
    const auto dom = minimidi::MidiFile::from_bytes(bytes);
    const auto raw = dom.to_bytes_raw();
    return (minimidi::MidiFile::from_bytes(raw) == dom) ? 0 : 1;
} catch (...) { return 1; }
