#include <minimidi/minimidi.hpp>

int main() {
    static_assert(sizeof(minimidi::ChannelBody) == 3);
    static_assert(sizeof(minimidi::ChannelMessage) == 4);
    static_assert(std::is_trivially_copyable_v<minimidi::ChannelMessage>);

    const minimidi::ChannelMessage note_on{0, minimidi::NoteOn{60, 0}};
    return note_on.is_note_off() ? 0 : 1;
}
