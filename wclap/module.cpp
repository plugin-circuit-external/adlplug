// ADLplug and OPNplug as module.wasm: the original's processor without its editor, wrapped by circuit-forge's plugin.cpp.
// Page is the module's end of sync.h.

#include <wclap_juce/plugin.h>

#include <clap/plugin-features.h>

#include "parameter_block.h"
#include "plugin_processor.h"
#include "sync.h"

#include <wclap_juce/file_sync.h>

namespace
{
using namespace adlplug_sync;

struct Page final : wclap_juce::PageExtension
{
    void opened() override
    {
        justOpened = true;
        files.forget();
        sendingFiles = true;
    }

    void receive (juce::AudioProcessor& processor, uint8_t type, const void* payload, size_t size) override
    {
        auto& plugin = static_cast<AdlplugAudioProcessor&> (processor);
        open (plugin);

        switch (type)
        {
            case kUserMessage: receiveMessage (plugin, static_cast<const uint8_t*> (payload), size); break;
            case kEditPart: receivePart (plugin, payload, size); break;
            case kFile: files.receive (payload, size); break;

            case kPoll:
                if (sender)
                {
                    plugin.run_main_thread();
                    update (processor, sender);
                }
                break;

            default: break;
        }
    }

    void update (juce::AudioProcessor& processor, const Sender& send) override
    {
        if (! sender)
            sender = send;
        auto& plugin = static_cast<AdlplugAudioProcessor&> (processor);
        open (plugin);

        if (sendingFiles && files.sendChanges ([&] (const std::vector<uint8_t>& frame) { send (kFile, frame.data(), frame.size()); }, 1 << 20))
        {
            sendingFiles = false;
            send (kFilesDone, nullptr, 0);
        }

        auto& queue = *plugin.message_queue_to_ui();
        while (auto message = Messages::read (queue))
        {
            sendMessage (send, kFxMessage, message.header->tag, message.data, message.header->size);
            Messages::finish_read (queue, message);
        }

        for (unsigned part = 0; part < 16; ++part)
        {
            PartFrame frame { edits[part], part, plugin.parameter_block().part[part].instrument() };
            if (known[part] && equalExceptLevels (frame.instrument, shown[part]))
                continue;
            shown[part] = frame.instrument;
            known[part] = true;
            send (kPart, &frame, sizeof (frame));
        }

        Status now;
        for (unsigned channel = 0; channel < 2; ++channel)
            now.level[channel] = (float) plugin.vu_level (channel);
        now.load = (float) plugin.cpu_load();
        for (unsigned channel = 0; channel < 16; ++channel)
            for (unsigned note = 0; note < 128; ++note)
                if (plugin.midi_channel_note_active (channel, note))
                    now.notes[channel][note / 32] |= 1u << (note % 32);
        if (! hasSentStatus || std::memcmp (&now, &status, sizeof (now)) != 0)
        {
            send (kStatus, &now, sizeof (now));
            status = now;
            hasSentStatus = true;
        }
    }

    void runMainThread (juce::AudioProcessor& processor) override { static_cast<AdlplugAudioProcessor&> (processor).run_main_thread(); }

    bool needsMainThread (juce::AudioProcessor& processor) const noexcept override
    {
        return static_cast<AdlplugAudioProcessor&> (processor).needs_main_thread();
    }

private:
    /** A new page knows nothing, and asks for everything after its hello. */
    void open (AdlplugAudioProcessor& plugin)
    {
        if (! std::exchange (justOpened, false))
            return;

        auto& queue = *plugin.message_queue_to_ui();
        while (const auto message = Messages::read (queue))
            Messages::finish_read (queue, message);

        for (unsigned part = 0; part < 16; ++part)
        {
            known[part] = false;
            edits[part] = 0;
        }
        hasSentStatus = false;

        // Notes that the page before it held when it went away
        for (unsigned channel = 0; channel < 16; ++channel)
            for (unsigned note = 0; note < 128; ++note)
                if ((held[channel][note / 32] >> (note % 32)) & 1u)
                {
                    const uint8_t off[] { (uint8_t) (0x80 | channel), (uint8_t) note, 0 };
                    plugin.post_user_message (User_Message::Midi, off, sizeof (off));
                }
        std::memset (held, 0, sizeof (held));
    }

    void receiveMessage (AdlplugAudioProcessor& plugin, const uint8_t* payload, size_t size)
    {
        uint32_t number = 0;
        if (size < sizeof (number))
            return;
        std::memcpy (&number, payload, sizeof (number));
        const auto tag = (User_Message) number;
        const auto* body = payload + sizeof (number);
        size -= sizeof (number);
        if (! Messages::check_user_message (tag, body, (unsigned) size))
            return;

        plugin.post_user_message (tag, body, (unsigned) size);

        switch (tag)
        {
            case User_Message::Midi:
                if (size == 3 && ((body[0] & 0xf0) == 0x90 || (body[0] & 0xf0) == 0x80))
                {
                    const auto bit = 1u << (body[1] % 32);
                    auto& notes = held[body[0] & 15][(body[1] & 127) / 32];
                    notes = (body[0] & 0xf0) == 0x90 && body[2] > 0 ? notes | bit : notes & ~bit;
                }
                break;

            case User_Message::Panic: std::memset (held, 0, sizeof (held)); break;

            case User_Message::RequestBankSlots:
            case User_Message::RequestFullBankState:
            case User_Message::RequestChipSettings:
            case User_Message::RequestSelections:
            case User_Message::RequestActivePart:
            case User_Message::RequestBankTitle: break;

            default: pageEditedState = true; break;
        }
    }

    void receivePart (AdlplugAudioProcessor& plugin, const void* payload, size_t size)
    {
        PartFrame frame;
        if (size != sizeof (frame))
            return;
        std::memcpy (&frame, payload, sizeof (frame));
        if (frame.part >= 16)
            return;

        auto& part = plugin.parameter_block().part[frame.part];
        part.set_instrument (withLevelsOf (frame.instrument, part.instrument()));
        edits[frame.part] = frame.edits;
        known[frame.part] = false; // answered in any case: the page waits for the number of its last change
        pageEditedState = true;
    }

    wclap_juce::FileSync files { juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile (JucePlugin_Manufacturer) };
    Sender sender; // the same as long as the plugin lives
    bool justOpened = false, sendingFiles = false, hasSentStatus = false;
    bool known[16] {};
    uint32_t edits[16] {};
    Instrument shown[16];
    Status status;
    uint32_t held[16][4] {};
};
} // namespace

std::unique_ptr<wclap_juce::PageExtension> wclap_juce::createPageExtension()
{
    return std::make_unique<Page>();
}

const wclap_juce::PluginInfo& wclap_juce::getPluginInfo()
{
    static const char* const features[] { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, nullptr };
    static const PluginInfo info { ADLPLUG_ID, JucePlugin_Name, JucePlugin_Manufacturer, "https://github.com/jpcima/ADLplug",
                                   JucePlugin_VersionString, ADLPLUG_DESCRIPTION, features };
    return info;
}
