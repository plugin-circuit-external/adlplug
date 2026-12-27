//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once
#include "plugin_state.h"
#include "messages.h"
#include "dsp/dc_filter.h"
#include "dsp/vu_monitor.h"
#include "adl/instrument.h"
#include "adl/chip_settings.h"
#include "utility/processor_ex.h"
#include "JuceHeader.h"
#include <folly/AtomicBitSet.h>
#include <atomic>
#include <bitset>
#include <cmath>
#include <deque>
#include <memory>
#include <vector>
enum class User_Message;
class Player;
class Bank_Manager;
class Simple_Fifo;
class Midi_Input_Source;
class Worker;
struct Parameter_Block;
struct Buffered_Message;
struct Instrument;

//==============================================================================
/**
 */
class AdlplugAudioProcessor : public AudioProcessorEx,
                              public AudioProcessorParameter::Listener {
public:
    //==========================================================================
    AdlplugAudioProcessor();
    ~AdlplugAudioProcessor();

    //==========================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;

    bool is_playback_ready() const
        { return ready_.load(); }

    // The player is used by the audio thread inside of `processBlock`, for which
    // the plugin wrapper takes the callback lock. Everyone else has to take it.
    const CriticalSection &player_lock() const
        { return getCallbackLock(); }

    // Main thread: hands over a message of the editor, without waiting
    void post_user_message(User_Message tag, const void *body, unsigned size);
    // Main thread: does the work which the audio thread leaves to it
    void run_main_thread();
    // Any thread: whether `run_main_thread` has something to do
    bool needs_main_thread() const;

    unsigned num_chips_nonrt() const;
    void set_num_chips_nonrt(unsigned chips);
    unsigned chip_emulator_nonrt() const;
    void set_chip_emulator_nonrt(unsigned emu);
#if defined(ADLPLUG_OPL3)
    unsigned num_4ops_nonrt() const;
    void set_num_4ops_nonrt(unsigned count);
#endif
#if defined(ADLPLUG_OPN2)
    unsigned chip_type_nonrt() const;
    void set_chip_type_nonrt(unsigned type);
#endif
    void panic_nonrt();
    void reconfigure_chip_nonrt();

    bool isBusesLayoutSupported(const BusesLayout &layouts) const override;

    void processBlock(AudioBuffer<float> &, MidiBuffer &) override;
    void processBlockBypassed(AudioBuffer<float> &, MidiBuffer &) override;

    void process(float *outputs[], unsigned nframes, Midi_Input_Source &midi);

private:
    void create_player(double sample_rate);
    void process_changes();
    void process_messages();
    void process_parameter_changes();
    void write_part_changes(unsigned part_number);
    void mark_parts_as_stale(const Bank_Id &bank, unsigned program);
    void refresh_stale_parts();
    bool have_pending_changes() const;
    void move_user_backlog();
    void flush_changes_nonrt();
    void silence();
    void clear_note_activity(unsigned channel);
    void process_notifications();

public:
    bool handle_midi(const uint8_t *data, unsigned len);
    void handle_message(const Buffered_Message &msg);
    void finish_handling_messages();
    void edit_part(const Messages::User::EditPart &body);

    void set_instrument_parameters_notifying_host(unsigned part_number, bool keep_changed_levels = false);

    // What a part plays, for an editor in another process. The generation
    // changes when something else than an edit of this editor replaces it.
    struct Part_Snapshot {
        Bank_Id bank {0, 0, false};
        uint8_t program = 0;
        uint32_t generation = 0;
        uint32_t edit = 0;  // the last one that was handled
        Instrument instrument;
    };
    // Main thread. False if the audio thread is just changing it
    bool read_part(unsigned part_number, Part_Snapshot &snapshot) const;

    void send_program_change_from_selection(unsigned part);

    //==========================================================================
    AudioProcessorEditor *createEditor() override;
    bool hasEditor() const override;

    const std::shared_ptr<Simple_Fifo> &message_queue_for_ui() const
        { return mq_from_ui_; }
    const std::shared_ptr<Simple_Fifo> &message_queue_to_ui() const
        { return mq_to_ui_; }

    Simple_Fifo &message_queue_for_worker() const { return *mq_from_worker_; }
    Simple_Fifo &message_queue_to_worker() const { return *mq_to_worker_; }

    Parameter_Block &parameter_block() const { return *parameter_block_; }

    void mark_for_notification(unsigned changebit)
        { to_notify_.set(changebit); }
    bool unmark_for_notification(unsigned changebit)
        { return to_notify_.reset(changebit); }

private:
    void mark_parameter_as_changed(unsigned changebit)
        { pr_changed_.set(changebit); }
    bool unmark_parameter_as_changed(unsigned changebit)
        { return pr_changed_.reset(changebit); }
    bool is_parameter_marked_as_changed(unsigned changebit) const
        { return pr_changed_.test(changebit); }

public:
    Worker *worker() const
        { return worker_.get(); }

    double vu_level(unsigned channel) const
        { return (channel < 2) ? lv_current_[channel].load() : 0; }

    double cpu_load() const
        { return cpu_load_; }

    unsigned midi_channel_note_count(unsigned channel) const
        { return (channel < 16) ? midi_channel_note_count_[channel].load() : 0; }
    bool midi_channel_note_active(unsigned channel, unsigned note) const
        { return (channel < 16) ? ((midi_channel_note_active_[channel][(note & 127) / 32] >> (note % 32)) & 1) : false; }

    //==========================================================================
    const String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==========================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const String getProgramName(int index) override;
    void changeProgramName(int index, const String &newName) override;

    //==========================================================================
    void getStateInformation(MemoryBlock &destData) override;
    void setStateInformation(const void *data, int sizeInBytes) override;

protected:
    //==========================================================================
    void parameterValueChanged(int index, float value) override {}
    void parameterGestureChanged(int index, bool is_starting) override {}
    void parameterValueChangedEx(int tag) override;

private:
    std::unique_ptr<Player> player_;

    std::unique_ptr<Bank_Manager> bank_manager_;

    std::atomic<int> ready_ {0};

    std::shared_ptr<Simple_Fifo> mq_from_ui_;
    std::shared_ptr<Simple_Fifo> mq_to_ui_;

    std::unique_ptr<Simple_Fifo> mq_from_worker_;
    std::unique_ptr<Simple_Fifo> mq_to_worker_;

    Dc_Filter dc_filter_[2];
    Vu_Monitor vu_monitor_[2];
    std::atomic<double> lv_current_[2] {};
    std::atomic<double> cpu_load_ {0};
    double cpu_time_spent_ = 0;
    double cpu_time_available_ = 0;

    folly::AtomicBitSet<Cb_Count> pr_changed_;
    folly::AtomicBitSet<Cb_Count> to_notify_;

    std::unique_ptr<Parameter_Block> parameter_block_;

    struct Selection {
        Bank_Id bank {0, 0, false};
        uint8_t program = 0;
    };
    // The audio thread changes it on MIDI, the main thread saves it
    class Atomic_Selection {
    public:
        operator Selection() const
            {
                uint32_t value = value_.load();
                Selection sel;
                sel.bank = Bank_Id::from_integer(value >> 7);
                sel.program = value & 127;
                return sel;
            }
        void operator=(const Selection &sel)
            { value_.store((sel.bank.to_integer() << 7) | (sel.program & 127)); }
    private:
        std::atomic<uint32_t> value_ {0};
    };
    Atomic_Selection selection_[16];

    // Written by whoever holds the banks, or by the audio thread on MIDI
    struct Part_Version {
        std::atomic<uint32_t> writes {0};  // odd while the part is changed
        std::atomic<uint32_t> generation {1};
        std::atomic<uint32_t> edit {0};
        Atomic_Selection selection;  // of the instrument in the parameters
    };
    Part_Version part_version_[16];

    // Under the player's lock: what the parameters of a part were when they were
    // last equal to its program or written to it, and the parts whose program
    // has changed since
    Instrument part_base_[16];
    std::bitset<16> stale_parts_;
    uint32_t last_program_change_ = 0;
    static constexpr uint32_t stale_parts_delay_ms = 200;

    std::bitset<16> midi_channel_mask_;
    std::atomic<unsigned> midi_channel_note_count_[16] {};
    std::atomic<uint32_t> midi_channel_note_active_[16][4] {};
    unsigned midi_bank_msb_[16] = {};
    unsigned midi_bank_lsb_[16] = {};
    bool midi_channel_sustain_[16] = {};

    unsigned active_part_ = 0;

    // Hosts may take 100 and more for a fault
    const double output_limit = std::nextafter(100.0f, 0.0f);

    static constexpr unsigned bank_title_size_max = 64;
    char bank_title_[bank_title_size_max + 1] {};

    // Protects the banks, their names, the title and the global parameters while
    // they are changed, or read outside of the audio thread. The audio thread
    // never waits: what it wants to change can stay in the queue. This way
    // saving the state does not interrupt the sound.
    CriticalSection banks_lock_;

    std::unique_ptr<Worker> worker_;

    double player_sample_rate_ = 0;
    std::atomic<bool> reset_pending_ {false};
    std::atomic<bool> have_backlog_ {false};
    std::deque<std::vector<uint8_t>> user_backlog_;

    std::atomic<uint32_t> block_count_ {0};
    uint32_t last_block_count_ = 0;
    uint32_t last_block_time_ = 0;

    //==========================================================================
    friend struct Editor_Connection;  // WebCLAP: the editor in a module of its own

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AdlplugAudioProcessor)
};
