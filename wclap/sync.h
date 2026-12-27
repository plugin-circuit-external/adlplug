/*
    What the editor (ui.wasm) and the processor (module.wasm) exchange beside parameters and notes.

    The original's editor and processor already talk through queues of messages (sources/messages.h). Their contents travel as they
    are: both halves are built from the same source for the same kind of machine. The module checks what arrives
    (Messages::check_user_message). Beside the queues the editor reads the instrument parameters of a part, which are not known to
    the host (it changes them with User_Message::EditPart), and reads the meters and the active notes from the processor.
*/

#pragma once

#include "adl/instrument.h"
#include "messages.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include <wclap_juce/protocol.h>

namespace adlplug_sync
{
enum : uint8_t
{
    kUserMessage = juce::webclap::protocol::firstPluginType, // to the module: u32 tag, the message
    kPoll,       // to the module: nothing, only that it answers. Without sound nobody else makes it do so
    kFxMessage,  // to the page: u32 tag, the message
    kPart,       // to the page: PartFrame, a part's instrument parameters have changed
    kStatus,     // to the page: Status
    kFile,       // both: a file of the user, see file_sync.h
    kFilesDone,  // to the page: that was all
};

struct PartFrame
{
    uint32_t edits = 0;      // the number of the editor's last change to this part that is in here
    uint32_t generation = 0; // changes when the module replaces the instrument: by MIDI, a state, a loaded bank
    uint32_t part = 0;
    Bank_Id bank;            // the program that this instrument is
    uint8_t program = 0;
    Instrument instrument;
};

struct Status
{
    float level[2] {};
    float load = 0.0f;
    uint32_t notes[16][4] {};
};

/** The levels are parameters of the host and travel as such: here they would undo its automation. */
inline Instrument withLevelsOf (Instrument instrument, const Instrument& other) noexcept
{
    for (unsigned op = 0; op < 4; ++op)
        instrument.level (op, other.level (op));
    return instrument;
}

inline bool equalExceptLevels (const Instrument& a, const Instrument& b) noexcept
{
    return withLevelsOf (a, b).equal_instrument (b);
}

template <typename Sender>
void sendMessage (const Sender& send, uint8_t type, uint32_t tag, const void* body, size_t size)
{
    std::vector<uint8_t> frame (sizeof (tag) + size);
    std::memcpy (frame.data(), &tag, sizeof (tag));
    if (size > 0)
        std::memcpy (frame.data() + sizeof (tag), body, size);
    send (type, frame.data(), frame.size());
}
} // namespace adlplug_sync
