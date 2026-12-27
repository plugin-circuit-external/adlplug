// The processor that the editor sees in ui.wasm: the original's class and parameters without its player. What the editor posts goes to
// the module, what the module says ends up where the editor looks for it (sync.h, editor_processor.h).

#include "editor_processor.h"

#include "adl/player.h"
#include "bank_manager.h"
#include "midi/insnames.h"
#include "parameter_block.h"
#include "plugin_editor.h"
#include "utility/simple_fifo.h"
#include "worker.h"

using namespace adlplug_sync;

static Editor_Connection* connection = nullptr;

//==============================================================================
Editor_Connection::Editor_Connection (Sender s) : send (std::move (s))
{
    jassert (connection == nullptr);
    connection = this;
    midi_db.init();
    processor = std::make_unique<AdlplugAudioProcessor>();
    for (unsigned part = 0; part < 16; ++part)
        known[part].instrument = processor->parameter_block().part[part].instrument();
}

Editor_Connection::~Editor_Connection()
{
    processor.reset();
    connection = nullptr;
}

void Editor_Connection::receive (uint8_t type, const uint8_t* payload, size_t size)
{
    const juce::ScopedValueSetter<bool> isApplying (applying, true);

    switch (type)
    {
        case kFxMessage:
            incoming.emplace_back (payload, payload + size);
            lastMessage = juce::Time::getMillisecondCounter();
            break;
        case kPart: receivePart (payload, size); break;

        case kStatus:
        {
            Status status;
            if (size != sizeof (status))
                break;
            std::memcpy (&status, payload, sizeof (status));
            for (unsigned channel = 0; channel < 2; ++channel)
                processor->lv_current_[channel] = status.level[channel];
            processor->cpu_load_ = status.load;
            for (unsigned channel = 0; channel < 16; ++channel)
            {
                unsigned count = 0;
                for (unsigned i = 0; i < 4; ++i)
                {
                    processor->midi_channel_note_active_[channel][i] = status.notes[channel][i];
                    count += (unsigned) juce::countNumberOfBits (status.notes[channel][i]);
                }
                processor->midi_channel_note_count_[channel] = count;
            }
            break;
        }

        default: break;
    }
}

void Editor_Connection::receivePart (const uint8_t* payload, size_t size)
{
    PartFrame frame;
    if (size != sizeof (frame))
        return;
    std::memcpy (&frame, payload, sizeof (frame));
    if (frame.part >= 16)
        return;

    // Another program or bank: what the user has changed here belonged to the one before
    auto& now = known[frame.part];
    const auto isReplaced = frame.generation != now.generation;
    if (! isReplaced && (frame.edits != now.edits || changed[frame.part]))
        return; // older than what the user has changed here

    auto& part = processor->parameter_block().part[frame.part];
    part.set_instrument (withLevelsOf (frame.instrument, part.instrument()));
    changed[frame.part] = false;
    const auto edits = now.generation == 0 ? frame.edits : now.edits; // a new page goes on counting
    now = frame;
    now.edits = edits;
    now.instrument = part.instrument();
}

void Editor_Connection::partChanged (unsigned part)
{
    if (! applying)
        changed[part] = true;
}

void Editor_Connection::tick (uint32_t milliseconds)
{
    for (unsigned part = 0; part < 16; ++part)
    {
        if (! std::exchange (changed[part], false))
            continue;

        lastEdit = milliseconds;
        const auto instrument = processor->parameter_block().part[part].instrument();
        if (equalExceptLevels (instrument, known[part].instrument))
            continue; // a level: that is a parameter of the host

        known[part].instrument = instrument;
        Messages::User::EditPart edit;
        edit.part = part;
        edit.bank = known[part].bank;
        edit.program = known[part].program;
        edit.generation = known[part].generation;
        edit.edit = ++known[part].edits;
        edit.instrument = instrument;
        post (User_Message::EditPart, &edit, sizeof (edit));
    }

    if (milliseconds - lastMessage < 1000 && milliseconds - lastPoll >= 50)
    {
        lastPoll = milliseconds;
        send (kPoll, nullptr, 0);
    }

    // While the user turns a knob, the instrument that comes back is always a bit older and would turn it back
    const auto holdsInstruments = lastEdit != 0 && milliseconds - lastEdit < 300;
    auto& queue = *processor->message_queue_to_ui();
    for (auto message = incoming.begin(); message != incoming.end();)
    {
        uint32_t tag = 0;
        if (message->size() < sizeof (tag))
        {
            message = incoming.erase (message);
            continue;
        }
        std::memcpy (&tag, message->data(), sizeof (tag));
        if (holdsInstruments && tag == (uint32_t) Fx_Message::NotifyInstrument)
        {
            ++message;
            continue;
        }

        const auto size = message->size() - sizeof (tag);
        auto buffered = Messages::write (queue, Message_Header ((Fx_Message) tag, (unsigned) size));
        if (! buffered)
            break; // the editor takes them every 10 ms
        std::memcpy (buffered.data, message->data() + sizeof (tag), size);
        Messages::finish_write (queue, buffered);
        message = incoming.erase (message);
    }
}

void Editor_Connection::post (User_Message tag, const void* body, unsigned size)
{
    sendMessage (send, kUserMessage, (uint32_t) tag, body, size);
    lastMessage = juce::Time::getMillisecondCounter();
}

//==============================================================================
AdlplugAudioProcessor::AdlplugAudioProcessor()
    : AudioProcessorEx (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      mq_from_ui_ (new Simple_Fifo (1024)),
      mq_to_ui_ (new Simple_Fifo (32 * 1024)),
      parameter_block_ (new Parameter_Block)
{
    parameter_block_->setup_parameters (*this);
}

AdlplugAudioProcessor::~AdlplugAudioProcessor() = default;

void AdlplugAudioProcessor::post_user_message (User_Message tag, const void* body, unsigned size)
{
    if (connection != nullptr)
        connection->post (tag, body, size);
}

void AdlplugAudioProcessor::parameterValueChangedEx (int tag)
{
    if (const auto number = (uint32_t) tag; connection != nullptr && (number >> 8) == (((uint32_t) 'i' << 16) | ((uint32_t) 'n' << 8) | 's'))
        connection->partChanged (number & 15);
}

bool AdlplugAudioProcessor::hasEditor() const { return true; }
juce::AudioProcessorEditor* AdlplugAudioProcessor::createEditor() { return new AdlplugAudioProcessorEditor (*this, *parameter_block_); }

// The module has the state, and tells the editor about it in messages
void AdlplugAudioProcessor::getStateInformation (juce::MemoryBlock&) {}
void AdlplugAudioProcessor::setStateInformation (const void*, int) {}

void AdlplugAudioProcessor::prepareToPlay (double, int) {}
void AdlplugAudioProcessor::releaseResources() {}
void AdlplugAudioProcessor::reset() {}
void AdlplugAudioProcessor::processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) {}
void AdlplugAudioProcessor::processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) {}
bool AdlplugAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const { return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }
const juce::String AdlplugAudioProcessor::getName() const { return JucePlugin_Name; }
bool AdlplugAudioProcessor::acceptsMidi() const { return true; }
bool AdlplugAudioProcessor::producesMidi() const { return false; }
bool AdlplugAudioProcessor::isMidiEffect() const { return false; }
double AdlplugAudioProcessor::getTailLengthSeconds() const { return 0.0; }
int AdlplugAudioProcessor::getNumPrograms() { return 1; }
int AdlplugAudioProcessor::getCurrentProgram() { return 0; }
void AdlplugAudioProcessor::setCurrentProgram (int) {}
const juce::String AdlplugAudioProcessor::getProgramName (int) { return {}; }
void AdlplugAudioProcessor::changeProgramName (int, const juce::String&) {}
