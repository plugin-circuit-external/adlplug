//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "adl/player.h"
#include "midi/insnames.h"
#include "utility/midi.h"
#include "utility/simple_fifo.h"
#include "utility/pak.h"
#include "utility/rt_checker.h"
#include "bank_manager.h"
#include "parameter_block.h"
#include "messages.h"
#include "definitions.h"
#include "plugin_processor.h"
#if !defined(ADLPLUG_HEADLESS)
#include "plugin_editor.h"
#endif
#include "worker.h"
#include "resources.h"
#include <cassert>
#include <cmath>

#if defined(ADLPLUG_OPL3)
RESOURCE(Res, opl3_banks_pak);
static const Res::Data &banks_pak = Res::opl3_banks_pak;
#elif defined(ADLPLUG_OPN2)
RESOURCE(Res, opn2_banks_pak);
static const Res::Data &banks_pak = Res::opn2_banks_pak;
#endif

//==============================================================================
AdlplugAudioProcessor::AdlplugAudioProcessor()
    : AudioProcessorEx(BusesProperties().withOutput("Output", AudioChannelSet::stereo(), true))
{
    Parameter_Block *pb = new Parameter_Block;
    parameter_block_.reset(pb);
    pb->setup_parameters(*this);

    for (AudioProcessorParameter *p : getParameters())
        p->addListener(this);

    mq_from_ui_.reset(new Simple_Fifo(32 * 1024));
    mq_to_ui_.reset(new Simple_Fifo(32 * 1024));
    mq_to_worker_.reset(new Simple_Fifo(32 * 1024));
    mq_from_worker_.reset(new Simple_Fifo(32 * 1024));
    worker_.reset(new Worker(*this));

    // There is always a player, also before the first `prepareToPlay` and after
    // `releaseResources`: states are loaded and saved then, and edited in the UI.
    midi_channel_mask_.set();
    create_player(48000.0);
}

AdlplugAudioProcessor::~AdlplugAudioProcessor()
{
}

//==============================================================================
const String AdlplugAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool AdlplugAudioProcessor::acceptsMidi() const
{
    return true;
}

bool AdlplugAudioProcessor::producesMidi() const
{
    return false;
}

bool AdlplugAudioProcessor::isMidiEffect() const
{
    return false;
}

double AdlplugAudioProcessor::getTailLengthSeconds() const
{
    return 0.0;
}

int AdlplugAudioProcessor::getNumPrograms()
{
    return 1; // NB: some hosts don't cope very well if you tell them there are 0
    // programs, so this should be at least 1, even if you're not
    // really implementing programs.
}

int AdlplugAudioProcessor::getCurrentProgram()
{
    return 0;
}

void AdlplugAudioProcessor::setCurrentProgram(int index)
{
}

const String AdlplugAudioProcessor::getProgramName(int index)
{
    return {};
}

void AdlplugAudioProcessor::changeProgramName(int index, const String &new_name)
{
}

//==============================================================================
void AdlplugAudioProcessor::prepareToPlay(double sample_rate, int block_size)
{
    if (sample_rate != player_sample_rate_) {
        MemoryBlock state;
        getStateInformation(state);
        create_player(sample_rate);
        setStateInformation(state.getData(), (int)state.getSize());

        Message_Header hdr{Fx_Message::NotifyReady, sizeof(Messages::Fx::NotifyReady)};
        if (Buffered_Message msg = Messages::write(*mq_to_ui_, hdr))
            Messages::finish_write(*mq_to_ui_, msg);
    }

    for (unsigned i = 0; i < 2; ++i) {
        dc_filter_[i].cutoff(5.0 / sample_rate);
        vu_monitor_[i].release(0.5 * sample_rate);
    }

    const ScopedLock lock(player_lock());
    silence();
    ready_.store(1);
}

void AdlplugAudioProcessor::create_player(double sample_rate)
{
    const ScopedLock lock(player_lock());
    const ScopedLock banks_lock(banks_lock_);

    Pak_File_Reader pak;
    if (!pak.init_with_data((const uint8_t *)banks_pak.data, (unsigned)banks_pak.size))
        assert(false);
    std::string default_wopl = pak.extract(0);
    assert(default_wopl.size() != 0);

    bank_manager_.reset();

    Player *pl = new Player;
    player_.reset(pl);
    pl->init((unsigned)std::lround(sample_rate));
    pl->reserve_banks(bank_reserve_size);
    pl->set_soft_pan_enabled(true);
    player_sample_rate_ = sample_rate;

    Chip_Settings cs;
    cs.emulator = get_emulator_defaults().default_index;
    set_player_chip_settings(*pl, cs);
    mark_for_notification(Cb_ChipSettings);

    for (unsigned i = 0; i < 16; ++i)
        clear_note_activity(i);

    Bank_Manager *bm = new Bank_Manager(
        *this, *pl, default_wopl.data(), default_wopl.size());
    bank_manager_.reset(bm);

    mark_for_notification(Cb_GlobalParameters);
    bm->mark_everything_for_notification();

    for (unsigned p = 0; p < 16; ++p) {
        Selection sel;
        bool percussive = p == 9;
        sel.bank = Bank_Id(0, 0, percussive);
        sel.program = percussive ? 35 : 0;
        selection_[p] = sel;
        mark_for_notification(Cb_Selection1 + p);
    }

    active_part_ = 0;
    mark_for_notification(Cb_ActivePart);

    std::memset(bank_title_, 0, sizeof(bank_title_));
    std::strncpy(bank_title_, pak.name(0).c_str(), bank_title_size_max);
    mark_for_notification(Cb_BankTitle);

    Parameter_Block &pb = *parameter_block_;
    pb.set_chip_settings(get_player_chip_settings(*pl));
    pb.set_global_parameters(get_player_global_parameters(*pl));
    for (unsigned p = 0; p < 16; ++p)
        set_instrument_parameters_notifying_host(p);
}

void AdlplugAudioProcessor::releaseResources()
{
    ready_.store(0);
}

void AdlplugAudioProcessor::reset()
{
    // Called by the audio thread. If the player is being changed, that is left
    // to the next block.
    const ScopedTryLock lock(player_lock());
    if (lock.isLocked())
        silence();
    else
        reset_pending_.store(true);
}

void AdlplugAudioProcessor::silence()
{
    reset_pending_.store(false);
    player_->silence();

    for (unsigned i = 0; i < 16; ++i) {
        clear_note_activity(i);
        midi_channel_sustain_[i] = false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        dc_filter_[i].last_in_ = 0;
        dc_filter_[i].last_out_ = 0;
        vu_monitor_[i].mem_ = 0;
        lv_current_[i] = 0;
    }
}

void AdlplugAudioProcessor::clear_note_activity(unsigned channel)
{
    midi_channel_note_count_[channel] = 0;
    for (std::atomic<uint32_t> &notes : midi_channel_note_active_[channel])
        notes = 0;
}

//==============================================================================
void AdlplugAudioProcessor::post_user_message(User_Message tag, const void *body, unsigned size)
{
    if (!Messages::check_user_message(tag, body, size))
        return;

    const uint8_t *data = (const uint8_t *)body;
    const uint8_t *tag_data = (const uint8_t *)&tag;

    std::vector<uint8_t> message(tag_data, tag_data + sizeof(tag));
    message.insert(message.end(), data, data + size);
    user_backlog_.push_back(std::move(message));
    have_backlog_.store(true);

    if (is_playback_ready())
        move_user_backlog();
    else
        flush_changes_nonrt();
}

void AdlplugAudioProcessor::move_user_backlog()
{
    Simple_Fifo &queue = *mq_from_ui_;

    while (!user_backlog_.empty()) {
        const std::vector<uint8_t> &message = user_backlog_.front();
        User_Message tag;
        std::memcpy(&tag, message.data(), sizeof(tag));
        const unsigned size = (unsigned)(message.size() - sizeof(tag));
        Buffered_Message msg = Messages::write(queue, Message_Header(tag, size));
        if (!msg)
            return;  // full, the rest later
        std::memcpy(msg.data, message.data() + sizeof(tag), size);
        Messages::finish_write(queue, msg);
        user_backlog_.pop_front();
    }

    have_backlog_.store(false);
}

bool AdlplugAudioProcessor::have_pending_changes() const
{
    if (have_backlog_.load() || mq_from_ui_->get_num_ready() > 0 || mq_from_worker_->get_num_ready() > 0)
        return true;
    for (unsigned bit = 0; bit < Cb_Count; ++bit) {
        if (is_parameter_marked_as_changed(bit))
            return true;
    }
    return false;
}

void AdlplugAudioProcessor::flush_changes_nonrt()
{
    const ScopedLock lock(player_lock());
    do {
        move_user_backlog();
        process_changes();
        process_notifications();
    } while (have_backlog_.load());
    worker_->handle_messages();
}

void AdlplugAudioProcessor::run_main_thread()
{
    const uint32_t now = Time::getMillisecondCounter();
    const uint32_t block_count = block_count_.load();
    if (block_count != last_block_count_) {
        last_block_count_ = block_count;
        last_block_time_ = now;
    }

    // While no audio runs, nobody else takes the messages, or tells the editor
    // about the instruments, which goes in several steps
    if (!is_playback_ready() || block_count == 0 || now - last_block_time_ > 200)
        flush_changes_nonrt();
    else if (have_backlog_.load())
        move_user_backlog();

    worker_->run();
}

bool AdlplugAudioProcessor::needs_main_thread() const
{
    return have_backlog_.load() || worker_->has_work();
}

unsigned AdlplugAudioProcessor::num_chips_nonrt() const
{
    Player *pl = player_.get();
    return pl->num_chips();
}

void AdlplugAudioProcessor::set_num_chips_nonrt(unsigned chips)
{
    Player *pl = player_.get();
    pl->set_num_chips(chips);
    reconfigure_chip_nonrt();
}

unsigned AdlplugAudioProcessor::chip_emulator_nonrt() const
{
    Player *pl = player_.get();
    return pl->emulator();
}

void AdlplugAudioProcessor::set_chip_emulator_nonrt(unsigned emu)
{
    Player *pl = player_.get();
    pl->set_emulator(emu);
    reconfigure_chip_nonrt();
}

#if defined(ADLPLUG_OPL3)
unsigned AdlplugAudioProcessor::num_4ops_nonrt() const
{
    Player *pl = player_.get();
    return pl->num_4ops();
}

void AdlplugAudioProcessor::set_num_4ops_nonrt(unsigned count)
{
    Player *pl = player_.get();
    pl->set_num_4ops(count);
}
#endif  // defined(ADLPLUG_OPL3)

#if defined(ADLPLUG_OPN2)
unsigned AdlplugAudioProcessor::chip_type_nonrt() const
{
    Player *pl = player_.get();
    return pl->chip_type();
}

void AdlplugAudioProcessor::set_chip_type_nonrt(unsigned type)
{
    Player *pl = player_.get();
    pl->set_chip_type(type);
}
#endif  // defined(ADLPLUG_OPN2)

void AdlplugAudioProcessor::panic_nonrt()
{
    Player *pl = player_.get();
    pl->panic();
    for (unsigned i = 0; i < 16; ++i)
        clear_note_activity(i);
}

void AdlplugAudioProcessor::reconfigure_chip_nonrt()
{
    // Player *pl = player_.get();
    // TODO any necessary reconfiguration after reset
}

bool AdlplugAudioProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
    return layouts.getMainOutputChannelSet() == AudioChannelSet::stereo();
}

void AdlplugAudioProcessor::process(float *outputs[], unsigned nframes, Midi_Input_Source &midi)
{
#ifdef ADLplug_RT_CHECKER
    rt_checker_init();
#endif

    Player *pl = player_.get();
    float *left = outputs[0];
    float *right = outputs[1];

    if (reset_pending_.load())
        silence();

    process_changes();
    process_notifications();

    const Parameter_Block &pb = *parameter_block_;
    ScopedNoDenormals no_denormals;

    int64_t time_before_generate = Time::getHighResolutionTicks();
    for (unsigned iframe = 0; iframe != nframes;) {
        unsigned segment_nframes = std::min(nframes - iframe, midi_interval_max);
        bool final_segment = iframe + segment_nframes == nframes;

        // handle events from MIDI
        Midi_Input_Message msg;
        while ((msg = midi.peek_next_event()) &&
               (final_segment || msg.time < (int)iframe ||
                (msg.time - (int)iframe) < (int)(midi_interval_max / 2))) {
            handle_midi(msg.data, msg.size);
            midi.get_next_event();
        }

        pl->generate(&left[iframe], &right[iframe], segment_nframes, 1);
        iframe += segment_nframes;
    }
    // what is left of a block without frames
    while (Midi_Input_Message msg = midi.get_next_event())
        handle_midi(msg.data, msg.size);
    int64_t time_after_generate = Time::getHighResolutionTicks();
    ++block_count_;

    if (nframes == 0)
        return;

    Dc_Filter &dclf = dc_filter_[0];
    Dc_Filter &dcrf = dc_filter_[1];
    Vu_Monitor &lvu = vu_monitor_[0];
    Vu_Monitor &rvu = vu_monitor_[1];
    double lv_current[2] {};
    double master_volume = *pb.p_mastervol;
    double output_gain = pl->output_gain() * master_volume;

    for (unsigned i = 0; i < nframes; ++i) {
        double left_sample = left[i] * output_gain;
        double right_sample = right[i] * output_gain;
        // filter out the DC component
        left_sample = dclf.process(left_sample);
        right_sample = dcrf.process(right_sample);
        // up to 100 chips at 10 times the volume: far more than anyone wants to hear
        left[i] = (float)jlimit(-output_limit, output_limit, left_sample);
        right[i] = (float)jlimit(-output_limit, output_limit, right_sample);
        lv_current[0] = lvu.process(left_sample);
        lv_current[1] = rvu.process(right_sample);
    }

    lv_current_[0] = lv_current[0];
    lv_current_[1] = lv_current[1];

    // over more than one block, because the clock may be a coarse one
    cpu_time_spent_ += Time::highResolutionTicksToSeconds(time_after_generate - time_before_generate);
    cpu_time_available_ += nframes / player_sample_rate_;
    if (cpu_time_available_ >= 0.25) {
        cpu_load_ = cpu_time_spent_ / cpu_time_available_;
        cpu_time_spent_ = 0;
        cpu_time_available_ = 0;
    }
}

void AdlplugAudioProcessor::process_changes()
{
    // The main thread is reading the banks: the changes wait for the next block
    const ScopedTryLock lock(banks_lock_);
    if (!lock.isLocked())
        return;

    process_messages();
    process_parameter_changes();
    refresh_stale_parts();
}

void AdlplugAudioProcessor::process_messages()
{
    // handle events from GUI
    Simple_Fifo &mq_from_ui = *mq_from_ui_;
    while (Buffered_Message msg = Messages::read(mq_from_ui)) {
        handle_message(msg);
        Messages::finish_read(mq_from_ui, msg);
    }

    // handle events from worker
    Simple_Fifo &mq_from_worker = *mq_from_worker_;
    while (Buffered_Message msg = Messages::read(mq_from_worker)) {
        handle_message(msg);
        Messages::finish_read(mq_from_worker, msg);
    }

    finish_handling_messages();
}

// Whether an instrument is the one that the parameters describe: they have no
// durations, and not every flag
static bool equal_parameters(const Instrument &parameters, Instrument ins)
{
    ins.version = parameters.version;
#if defined(ADLPLUG_OPL3)
    ins.inst_flags &= ADLMIDI_Ins_4op|ADLMIDI_Ins_Pseudo4op|ADLMIDI_Ins_IsBlank;
#elif defined(ADLPLUG_OPN2)
    ins.inst_flags &= OPNMIDI_Ins_IsBlank;
#endif
    return parameters.equal_instrument_except_delays(ins);
}

static Instrument with_levels_of(Instrument ins, const Instrument &other)
{
    for (unsigned op = 0; op < 4; ++op)
        ins.level(op, other.level(op));
    return ins;
}

void AdlplugAudioProcessor::write_part_changes(unsigned part_number)
{
    if (!unmark_parameter_as_changed(Cb_Instrument1 + part_number))
        return;

    // The program may have been changed through another part since this one took
    // its parameters. What is still as it was then must not get into it.
    Bank_Manager &bm = *bank_manager_;
    const Instrument ins = parameter_block_->part[part_number].instrument();
    const Instrument base = part_base_[part_number];
    const bool edited = !equal_parameters(ins, with_levels_of(base, ins));
    bool moved = false;
    for (unsigned op = 0; op < 4; ++op)
        moved = moved || ins.level(op) != base.level(op);
    if (!edited && !moved)
        return;
    part_base_[part_number] = ins;

    const Selection sel = selection_[part_number];
    Instrument current;
    Instrument next = ins;
    if (bm.find_program(sel.bank, sel.program, current)) {
        if (!edited)
            next = current;
        for (unsigned op = 0; op < 4; ++op)
            next.level(op, (ins.level(op) != base.level(op)) ? ins.level(op) : current.level(op));
        // it keeps its measured durations and whatever has no parameter
        if (equal_parameters(next, current)) {
            mark_parts_as_stale(sel.bank, sel.program);
            return;
        }
    }
    if (bm.load_program(
            sel.bank, sel.program, next,
            Bank_Manager::LP_Notify|Bank_Manager::LP_NeedMeasurement|Bank_Manager::LP_KeepName))
        mark_parts_as_stale(sel.bank, sel.program);
}

void AdlplugAudioProcessor::mark_parts_as_stale(const Bank_Id &bank, unsigned program)
{
    for (unsigned p = 0; p < 16; ++p) {
        const Selection sel = selection_[p];
        if (sel.bank == bank && sel.program == program)
            stale_parts_.set(p);
    }
    last_program_change_ = Time::getMillisecondCounter();
}

void AdlplugAudioProcessor::refresh_stale_parts()
{
    // Not while the program is still changing: some hosts send back what they are
    // told a bit later, which would then be an older level through another part
    if (stale_parts_.none() || Time::getMillisecondCounter() - last_program_change_ < stale_parts_delay_ms)
        return;

    for (unsigned p = 0; p < 16; ++p) {
        if (stale_parts_.test(p))
            set_instrument_parameters_notifying_host(p, true);
    }
}

void AdlplugAudioProcessor::process_parameter_changes()
{
    Player &pl = *player_;
    Parameter_Block &pb = *parameter_block_;

    if (unmark_parameter_as_changed(Cb_ChipSettings)) {
        Chip_Settings cs = pb.chip_settings();
        if (cs != get_player_chip_settings(pl)) {
            Simple_Fifo &queue = *mq_to_worker_;
            Message_Header hdr(Fx_Message::RequestChipSettings, sizeof(Messages::Fx::RequestChipSettings));
            Buffered_Message msg = Messages::write(queue, hdr);
            if (!msg)
                mark_parameter_as_changed(Cb_ChipSettings);  // do later
            else {
                auto &body = *(Messages::Fx::RequestChipSettings *)msg.data;
                body.cs = cs;
                Messages::finish_write(queue, msg);
            }
        }
    }

    for (unsigned p = 0; p < 16; ++p)
        write_part_changes(p);

    if (unmark_parameter_as_changed(Cb_GlobalParameters)) {
        Instrument_Global_Parameters gp = pb.global_parameters();
        if (gp != get_player_global_parameters(pl)) {
            set_player_global_parameters(pl, gp);
            mark_for_notification(Cb_GlobalParameters);
        }
    }
}

void AdlplugAudioProcessor::process_notifications()
{
    Player &pl = *player_;
    Simple_Fifo &queue = *mq_to_ui_;

    if (unmark_for_notification(Cb_ChipSettings)) {
        Message_Header hdr(Fx_Message::NotifyChipSettings, sizeof(Messages::Fx::NotifyChipSettings));
        Buffered_Message msg = Messages::write(queue, hdr);
        if (!msg)
            mark_for_notification(Cb_ChipSettings);  // do later
        else {
            auto &body = *(Messages::Fx::NotifyChipSettings *)msg.data;
            body.cs = get_player_chip_settings(pl);
            Messages::finish_write(queue, msg);
        }
    }

    if (unmark_for_notification(Cb_GlobalParameters)) {
        Message_Header hdr(Fx_Message::NotifyGlobalParameters, sizeof(Messages::Fx::NotifyGlobalParameters));
        Buffered_Message msg = Messages::write(queue, hdr);
        if (!msg)
            mark_for_notification(Cb_GlobalParameters);  // do later
        else {
            auto &body = *(Messages::Fx::NotifyGlobalParameters *)msg.data;
            body.param = get_player_global_parameters(pl);
            Messages::finish_write(queue, msg);
        }
    }

    if (unmark_for_notification(Cb_ActivePart)) {
        Message_Header hdr(Fx_Message::NotifyActivePart, sizeof(Messages::Fx::NotifyActivePart));
        Buffered_Message msg = Messages::write(queue, hdr);
        if (!msg)
            mark_for_notification(Cb_ActivePart);  // do later
        else {
            auto &body = *(Messages::Fx::NotifyActivePart *)msg.data;
            body.part = active_part_;
            Messages::finish_write(queue, msg);
        }
    }

    if (unmark_for_notification(Cb_BankTitle)) {
        Message_Header hdr(Fx_Message::NotifyBankTitle, sizeof(Messages::Fx::NotifyBankTitle));
        Buffered_Message msg = Messages::write(queue, hdr);
        if (!msg)
            mark_for_notification(Cb_BankTitle);  // do later
        else {
            auto &body = *(Messages::Fx::NotifyBankTitle *)msg.data;
            std::memcpy(body.title, bank_title_, bank_title_size_max);
            Messages::finish_write(queue, msg);
        }
    }

    for (unsigned part = 0; part < 16; ++part) {
        if (unmark_for_notification(Cb_Selection1 + part)) {
            Message_Header hdr(Fx_Message::NotifySelection, sizeof(Messages::Fx::NotifySelection));
            Buffered_Message msg = Messages::write(queue, hdr);
            if (!msg)
                mark_for_notification(Cb_Selection1 + part);  // do later
            else {
                auto &body = *(Messages::Fx::NotifySelection *)msg.data;
                body.part = part;
                const Selection sel = selection_[part];
                body.bank = sel.bank;
                body.program = sel.program;
                Messages::finish_write(queue, msg);
            }
        }
    }
}

bool AdlplugAudioProcessor::handle_midi(const uint8_t *data, unsigned len)
{
    Player *pl = player_.get();
    pl->play_midi(data, len);

    unsigned status = (len > 0) ? data[0] : 0;
    unsigned channel = status & 0x0f;

    if ((status & 0xf0) != 0xf0 && !midi_channel_mask_[channel])
        return true;

    switch (status & 0xf0) {
    case 0x90:
        if (len < 3) break;
        if (data[2] > 0) {
            if (!midi_channel_note_active(channel, data[1])) {
                ++midi_channel_note_count_[channel];
                midi_channel_note_active_[channel][data[1] / 32] |= 1u << (data[1] % 32);
            }
            break;
        }
    case 0x80:
        if (len < 3) break;
        if (midi_channel_note_active(channel, data[1])) {
            --midi_channel_note_count_[channel];
            midi_channel_note_active_[channel][data[1] / 32] &= ~(1u << (data[1] % 32));
        }
        break;
    case 0xb0:
        if (len < 3) break;
        switch (data[1]) {
        case 0:
            midi_bank_msb_[channel] = data[2];
            break;
        case 32:
            midi_bank_lsb_[channel] = data[2];
            break;
        case 64:
            midi_channel_sustain_[channel] = data[2] >= 64;
            break;
        case 121:
            midi_channel_sustain_[channel] = false;
            break;
        case 120: {
            clear_note_activity(channel);
            // The player lets the notes ring which a pedal holds: lift the pedals
            const uint8_t status_cc = 0xb0 | channel;
            const uint8_t sustain_off[3] = {status_cc, 64, 0};
            const uint8_t sostenuto_off[3] = {status_cc, 66, 0};
            pl->play_midi(sustain_off, 3);
            pl->play_midi(sostenuto_off, 3);
            pl->play_midi(data, len);
            if (midi_channel_sustain_[channel]) {
                const uint8_t sustain_on[3] = {status_cc, 64, 127};
                pl->play_midi(sustain_on, 3);
            }
            // No note is held any more: also end the releases
            bool any_note = false;
            for (unsigned i = 0; i < 16 && !any_note; ++i)
                any_note = midi_channel_note_count_[i] > 0;
            if (!any_note)
                pl->cut_releases();
            break;
        }
        case 123:
            clear_note_activity(channel);
            break;
        }
        break;
    case 0xc0: {
        if (len < 2) break;
        bool is_drum = channel == 9;
        if (!is_drum) {
            Selection sel;
            sel.program = data[1];
            sel.bank.percussive = false;
            sel.bank.msb = midi_bank_msb_[channel];
            sel.bank.lsb = midi_bank_lsb_[channel];
            selection_[channel] = sel;
        }
        else {
            //--- TODO percussion banks/XG banks?
            // selection_[channel].bank.percussive = true;
            // selection_[channel].bank.msb = 0;
            // selection_[channel].bank.lsb = data[1];
        }
        mark_for_notification(Cb_Selection1 + channel);
        set_instrument_parameters_notifying_host(channel);
        break;
    }
    }

    return true;
}

void AdlplugAudioProcessor::handle_message(const Buffered_Message &msg)
{
    Player &pl = *player_;

    const uint8_t *data = msg.data;
    unsigned tag = msg.header->tag;
    unsigned size = msg.header->size;

    Bank_Manager &bm = *bank_manager_;

    switch (tag) {
    case (unsigned)User_Message::Midi:
        handle_midi(data, size);
        break;
    case (unsigned)User_Message::Panic:
        panic_nonrt();
        break;
    case (unsigned)User_Message::RequestBankSlots:
        bm.mark_slots_for_notification();
        break;
    case (unsigned)User_Message::RequestFullBankState:
        mark_for_notification(Cb_GlobalParameters);
        bm.mark_everything_for_notification();
        break;
    case (unsigned)User_Message::RequestChipSettings:
        mark_for_notification(Cb_ChipSettings);
        break;
    case (unsigned)User_Message::RequestSelections: {
        auto &body = *(const Messages::User::RequestSelections *)data;
        for (unsigned p = 0; p < 16; ++p) {
            if (body.channel_mask.test(p))
                mark_for_notification(Cb_Selection1 + p);
        }
        break;
    }
    case (unsigned)User_Message::RequestActivePart:
        mark_for_notification(Cb_ActivePart);
        break;
    case (unsigned)User_Message::RequestBankTitle:
        mark_for_notification(Cb_BankTitle);
        break;
    case (unsigned)User_Message::ClearBanks: {
        auto &body = *(const Messages::User::ClearBanks *)data;
        bm.clear_banks(body.notify_back);
        break;
    }
    case (unsigned)User_Message::LoadGlobalParameters: {
        auto &body = *(const Messages::User::LoadGlobalParameters *)data;
        if (body.param != get_player_global_parameters(pl)) {
            set_player_global_parameters(pl, body.param);
            if (body.notify_back)
                mark_for_notification(Cb_GlobalParameters);
        }
        break;
    }
    case (unsigned)User_Message::LoadInstrument: {
        auto &body = *(const Messages::User::LoadInstrument *)data;
        unsigned flags =
            (body.need_measurement ? Bank_Manager::LP_NeedMeasurement : 0) |
            (body.notify_back ? Bank_Manager::LP_Notify : 0);
        if (bm.load_program(body.bank, body.program, body.instrument, flags)) {
            mark_parts_as_stale(body.bank, body.program);
            if (stale_parts_.test(body.part))
                set_instrument_parameters_notifying_host(body.part, true);
        }
        break;
    }
    case (unsigned)User_Message::EditPart:
        edit_part(*(const Messages::User::EditPart *)data);
        break;
    case (unsigned)User_Message::CreateInstrument: {
        auto &body = *(const Messages::User::CreateInstrument *)data;
        unsigned flags = Bank_Manager::LP_NoReplaceExisting |
            (body.notify_back ? Bank_Manager::LP_Notify : 0);
        Instrument ins;
        ins.blank(false);
        if (bm.load_program(body.bank, body.program, ins, flags))
            mark_parts_as_stale(body.bank, body.program);
        break;
    }
    case (unsigned)User_Message::DeleteInstrument: {
        auto &body = *(const Messages::User::DeleteInstrument *)data;
        unsigned flags =
            (body.notify_back ? Bank_Manager::LP_Notify : 0);
        bm.delete_program(body.bank, body.program, flags);
        break;
    }
    case (unsigned)User_Message::DeleteBank: {
        auto &body = *(const Messages::User::DeleteBank *)data;
        unsigned flags =
            (body.notify_back ? Bank_Manager::LP_Notify : 0);
        bm.delete_bank(body.bank, flags);
        break;
    }
    case (unsigned)User_Message::RenameBank: {
        auto &body = *(const Messages::User::RenameBank *)data;
        bm.rename_bank(body.bank, body.name, body.notify_back);
        break;
    }
    case (unsigned)User_Message::RenameProgram: {
        auto &body = *(const Messages::User::RenameProgram *)data;
        bm.rename_program(body.bank, body.program, body.name, body.notify_back);
        break;
    }
    case (unsigned)User_Message::SelectProgram: {
        auto &body = *(const Messages::User::SelectProgram *)data;
        Selection sel = selection_[body.part];
        if (sel.bank != body.bank || sel.program != body.program) {
            write_part_changes(body.part);  // they are for the program before
            sel.bank = body.bank;
            sel.program = body.program;
            selection_[body.part] = sel;
            send_program_change_from_selection(body.part);
            set_instrument_parameters_notifying_host(body.part);
        }
        break;
    }
    case (unsigned)User_Message::SetActivePart: {
        auto &body = *(const Messages::User::SetActivePart *)data;
        if (active_part_ == body.part)
            break;
        active_part_ = body.part;
        mark_for_notification(Cb_ActivePart);
        // The instrument may have been changed through another part, or by
        // loading a bank
        set_instrument_parameters_notifying_host(body.part, true);
        break;
    }
    case (unsigned)User_Message::SetBankTitle: {
        auto &body = *(const Messages::User::SetBankTitle *)data;
        memcpy(bank_title_, body.title, bank_title_size_max);
        break;
    }
#if defined(ADLPLUG_OPL3)
    case (unsigned)User_Message::SelectOptimal4Ops: {
        Player &pl = *player_;
        Parameter_Block &pb = *parameter_block_;
        pl.panic();
        pl.set_num_4ops(~0u);
        *pb.p_n4op = pl.num_4ops();
        mark_for_notification(Cb_ChipSettings);
        break;
    }
#endif
    case (unsigned)Worker_Message::MeasurementResult: {
        auto &body = *(const Messages::Worker::MeasurementResult *)data;
        bm.load_measurement(body.bank, body.program, body.instrument, body.ms_sound_kon, body.ms_sound_koff, true);
        break;
    }
    default:
        assert(false);
    }
}

void AdlplugAudioProcessor::finish_handling_messages()
{
    bank_manager_->send_notifications();
    bank_manager_->send_measurement_requests();
}

void AdlplugAudioProcessor::set_instrument_parameters_notifying_host(unsigned part_number, bool keep_changed_levels)
{
    Instrument ins;
    Bank_Manager &bm = *bank_manager_;
    const Selection sel = selection_[part_number];
    Part_Version &version = part_version_[part_number];
    const Selection old_sel = version.selection;
    Parameter_Block &pb = *parameter_block_;

    // An editor knows that the levels change on their own: with only these, its
    // next edit is still one of this instrument
    const bool found = bm.find_program(sel.bank, sel.program, ins);
    const Instrument old_ins = pb.part[part_number].instrument();
    const bool replaced = sel.bank != old_sel.bank || sel.program != old_sel.program ||
        (found && !equal_parameters(old_ins, with_levels_of(ins, old_ins)));

    ++version.writes;
    if (replaced) {
        version.selection = sel;
        ++version.generation;
    }
    if (found) {
        Instrument &base = part_base_[part_number];
        Instrument new_ins = ins;
        for (unsigned op = 0; keep_changed_levels && op < 4; ++op) {
            // what has just been set is not in the program yet
            if (old_ins.level(op) != base.level(op))
                new_ins.level(op, old_ins.level(op));
        }
        pb.part[part_number].set_instrument(new_ins);
        // read again: the parameters limit what a file may have beyond their range
        base = with_levels_of(pb.part[part_number].instrument(), ins);
    }
    ++version.writes;
    stale_parts_.reset(part_number);
}

void AdlplugAudioProcessor::edit_part(const Messages::User::EditPart &body)
{
    Part_Version &version = part_version_[body.part];
    const Selection sel = selection_[body.part];
    Parameter_Block &pb = *parameter_block_;

    ++version.writes;
    if (body.generation == version.generation.load() && body.bank == sel.bank && body.program == sel.program) {
        // The levels are parameters of the host and come as such
        Instrument ins = body.instrument;
        const Instrument current = pb.part[body.part].instrument();
        for (unsigned op = 0; op < 4; ++op)
            ins.level(op, current.level(op));
        pb.part[body.part].set_instrument(ins);
        write_part_changes(body.part);  // the next message may be about the program
    }
    version.edit = body.edit;
    ++version.writes;
}

bool AdlplugAudioProcessor::read_part(unsigned part_number, Part_Snapshot &snapshot) const
{
    const Part_Version &version = part_version_[part_number];
    const uint32_t writes = version.writes.load();
    if (writes & 1)
        return false;

    const Selection sel = version.selection;
    snapshot.bank = sel.bank;
    snapshot.program = sel.program;
    snapshot.generation = version.generation.load();
    snapshot.edit = version.edit.load();
    snapshot.instrument = parameter_block_->part[part_number].instrument();
    return version.writes.load() == writes;
}

void AdlplugAudioProcessor::send_program_change_from_selection(unsigned part)
{
    bool is_drum = part == 9;
    Selection sel = selection_[part];

    if (is_drum != sel.bank.percussive)
        return;

    Player &pl = *player_;
    uint8_t msg[3];
    if (!is_drum) {
        // melodic bank change
        midi_bank_msb_[part] = sel.bank.msb;
        midi_bank_lsb_[part] = sel.bank.lsb;
        msg[0] = 0xb0 | part; msg[1] = 0; msg[2] = sel.bank.msb;
        pl.play_midi(msg, 3);
        msg[0] = 0xb0 | part; msg[1] = 32; msg[2] = sel.bank.lsb;
        pl.play_midi(msg, 3);
        // melodic program change
        msg[0] = 0xc0 | part; msg[1] = sel.program;
        pl.play_midi(msg, 2);
    }
    else {
        // percussion bank change LSB only
        msg[0] = 0xc0 | part; msg[1] = sel.bank.lsb;
        pl.play_midi(msg, 2);
    }
}

void AdlplugAudioProcessor::processBlock(AudioBuffer<float> &buffer,
                                         MidiBuffer &midi_messages)
{
    unsigned nframes = buffer.getNumSamples();
    float *outputs[2] = {buffer.getWritePointer(0), buffer.getWritePointer(1)};

    MidiBuffer::Iterator midi_iterator(midi_messages);
    Midi_Input_Source midi_source(midi_iterator);

    process(outputs, nframes, midi_source);
}

void AdlplugAudioProcessor::processBlockBypassed(AudioBuffer<float> &buffer, MidiBuffer &midi_messages)
{
    // The notes go on, so that none hangs afterwards
    processBlock(buffer, midi_messages);
    AudioProcessor::processBlockBypassed(buffer, midi_messages);
}

//==============================================================================
bool AdlplugAudioProcessor::hasEditor() const
{
#if defined(ADLPLUG_HEADLESS)
    return false;
#else
    return true;
#endif
}

AudioProcessorEditor *AdlplugAudioProcessor::createEditor()
{
#if defined(ADLPLUG_HEADLESS)
    return nullptr;
#else
    return new AdlplugAudioProcessorEditor(*this, *parameter_block_);
#endif
}

//==============================================================================
void AdlplugAudioProcessor::getStateInformation(MemoryBlock &data)
{
    if (have_pending_changes())
        flush_changes_nonrt();
    worker_->handle_messages();

    struct Saved_Instrument {
        Bank_Id bank;
        unsigned program = 0;
        Instrument ins;
    };
    struct Saved_Bank {
        Bank_Id id;
        char name[33] {};
    };

    // Only copied under the lock, the text is made afterwards
    std::vector<Saved_Bank> banks;
    std::vector<Saved_Instrument> instruments;
    Chip_Settings chip_settings;
    Instrument_Global_Parameters global_parameters;
    char bank_title[bank_title_size_max + 1];
    const Parameter_Block &pb = *parameter_block_;
    {
        const ScopedLock banks_lock(banks_lock_);
        Player &pl = *player_;
        const Bank_Manager::Bank_Info *infos = bank_manager_->bank_infos();

        for (unsigned b_i = 0; b_i < bank_reserve_size; ++b_i) {
            const Bank_Manager::Bank_Info &info = infos[b_i];
            if (!info)
                continue;
            Saved_Bank bank;
            bank.id = info.id;
            memcpy(bank.name, info.bank_name, 32);
            banks.push_back(bank);
            for (unsigned p_i = 0; p_i < 128; ++p_i) {
                if (!info.used.test(p_i))
                    continue;
                Saved_Instrument saved;
                saved.bank = info.id;
                saved.program = p_i;
                pl.ensure_get_instrument(info.bank, p_i, saved.ins);
                memcpy(saved.ins.name, info.ins_names + 32 * p_i, 32);
                instruments.push_back(saved);
            }
        }

        chip_settings = get_player_chip_settings(pl);
        global_parameters = get_player_global_parameters(pl);
        memcpy(bank_title, bank_title_, sizeof(bank_title));
    }

    XmlElement root("ADLMIDI-state");

    for (const Saved_Bank &bank : banks) {
        PropertySet bank_set;
        bank_set.setValue("bank", (int)bank.id.to_integer());
        bank_set.setValue("name", String(CharPointer_UTF8(bank.name)));
        std::unique_ptr<XmlElement> elt(bank_set.createXml("bank"));
        root.addChildElement(elt.release());
    }

    for (const Saved_Instrument &saved : instruments) {
        PropertySet ins_set = saved.ins.to_properties();
        ins_set.setValue("bank", (int)saved.bank.to_integer());
        ins_set.setValue("program", (int)saved.program);
        char name[33];
        name[32] = '\0';
        memcpy(name, saved.ins.name, 32);
        ins_set.setValue("name", String(CharPointer_UTF8(name)));
        std::unique_ptr<XmlElement> elt(ins_set.createXml("instrument"));
        root.addChildElement(elt.release());
    }

    for (unsigned p = 0; p < 16; ++p) {
        const Selection sel = selection_[p];
        PropertySet sel_set;
        sel_set.setValue("part", (int)p);
        sel_set.setValue("bank", (int)sel.bank.to_integer());
        sel_set.setValue("program", (int)sel.program);
        std::unique_ptr<XmlElement> elt(sel_set.createXml("selection"));
        root.addChildElement(elt.get());
        elt.release();
    }

    // chip settings
    {
        std::unique_ptr<XmlElement> elt(chip_settings.to_properties().createXml("chip"));
        root.addChildElement(elt.get());
        elt.release();
    }

    // global parameters
    {
        std::unique_ptr<XmlElement> elt(global_parameters.to_properties().createXml("global"));
        root.addChildElement(elt.get());
        elt.release();
    }

    // common parameters
    {
        PropertySet common_set;
        common_set.setValue("bank_title", String(CharPointer_UTF8(bank_title)));
        common_set.setValue("part", (int)active_part_);
        common_set.setValue("master_volume", (double)*pb.p_mastervol);
        std::unique_ptr<XmlElement> elt(common_set.createXml("common"));
        root.addChildElement(elt.get());
        elt.release();
    }

    copyXmlToBinary(root, data);
}

void AdlplugAudioProcessor::setStateInformation(const void *data, int size)
{
    std::unique_ptr<XmlElement> root(
        getXmlFromBinary(data, size));
    if (!root)
        return;

    if (root->getTagName() != "ADLMIDI-state")
        return;

    if (have_pending_changes())
        flush_changes_nonrt();

    const ScopedLock lock(player_lock());
    const ScopedLock banks_lock(banks_lock_);
    Player &pl = *player_;
    Parameter_Block &pb = *parameter_block_;
    Bank_Manager &bm = *bank_manager_;

    bm.clear_banks(false);

    for (XmlElement *elt = root->getFirstChildElement(); elt; elt = elt->getNextElement()) {
        if (elt->getTagName() != "instrument")
            continue;
        PropertySet ins_set;
        ins_set.restoreFromXml(*elt);
        Bank_Id bank = Bank_Id::from_integer(ins_set.getIntValue("bank"));
        unsigned program = ins_set.getIntValue("program");
        if (bank.lsb > 127 || bank.msb > 127 || program > 127)
            continue;
        Instrument ins = Instrument::from_properties(ins_set);
        String name = ins_set.getValue("name");
        const char *name_utf8  = name.toRawUTF8();
        memset(ins.name, 0, 32);
        memcpy(ins.name, name_utf8, strnlen(name_utf8, 32));
        bm.load_program(bank, program, ins, 0);
    }

    for (XmlElement *elt = root->getFirstChildElement(); elt; elt = elt->getNextElement()) {
        if (elt->getTagName() != "bank")
            continue;
        PropertySet bank_set;
        bank_set.restoreFromXml(*elt);
        String name = bank_set.getValue("name");
        Bank_Id bank = Bank_Id::from_integer(bank_set.getIntValue("bank"));
        if (bank.lsb > 127 || bank.msb > 127)
            continue;
        bm.rename_bank(bank, name.toRawUTF8(), false);
    }

    for (XmlElement *elt = root->getFirstChildElement(); elt; elt = elt->getNextElement()) {
        if (elt->getTagName() != "selection")
            continue;
        PropertySet sel_set;
        sel_set.restoreFromXml(*elt);
        unsigned part = sel_set.getIntValue("part");
        Bank_Id bank = Bank_Id::from_integer(sel_set.getIntValue("bank"));
        unsigned program = sel_set.getIntValue("program");
        if (part > 15 || bank.lsb > 127 || bank.msb > 127 || program > 127)
            continue;
        Selection sel;
        sel.bank = bank;
        sel.program = program;
        selection_[part] = sel;
    }

    // chip settings
    if (XmlElement *elt = root->getChildByName("chip")) {
        PropertySet set;
        set.restoreFromXml(*elt);
        set_player_chip_settings(pl, Chip_Settings::from_properties(set));
    }

    // global parameters
    if (XmlElement *elt = root->getChildByName("global")) {
        PropertySet set;
        set.restoreFromXml(*elt);
        set_player_global_parameters(pl, Instrument_Global_Parameters::from_properties(set));
    }

    // common parameters
    PropertySet common_set;
    if (XmlElement *elt = root->getChildByName("common"))
        common_set.restoreFromXml(*elt);
    common_set.getValue("bank_title").copyToUTF8(bank_title_, bank_title_size_max + 1);
    active_part_ = jlimit(0, 15, common_set.getIntValue("part"));

    // notify everything
    mark_for_notification(Cb_ChipSettings);
    mark_for_notification(Cb_GlobalParameters);
    bm.mark_everything_for_notification();
    for (unsigned p = 0; p < 16; ++p)
        mark_for_notification(Cb_Selection1 + p);
    mark_for_notification(Cb_ActivePart);
    mark_for_notification(Cb_BankTitle);

    // send program changes
    for (unsigned p = 0; p < 16; ++p)
        send_program_change_from_selection(p);

    // make the host aware of changed parameters
    pb.set_chip_settings(get_player_chip_settings(pl));
    pb.set_global_parameters(get_player_global_parameters(pl));
    for (unsigned p = 0; p < 16; ++p)
        set_instrument_parameters_notifying_host(p);
    double master_volume = common_set.getDoubleValue("master_volume", 1.0f);
    *pb.p_mastervol = std::isfinite(master_volume) ? jlimit(0.0, 10.0, master_volume) : 1.0;
}

//==============================================================================
void AdlplugAudioProcessor::parameterValueChangedEx(int tag)
{
    if (tag == 'chip')
        mark_parameter_as_changed(Cb_ChipSettings);
    else if (tag == 'glob')
        mark_parameter_as_changed(Cb_GlobalParameters);
    else {
        const uint32_t part_tag = ((uint8_t)'i' << 24) | ((uint8_t)'n' << 16) | ((uint8_t)'s' << 8);
        if (((uint32_t)tag & 0xffffff00) == part_tag) {
            unsigned part = tag & 15;
            mark_parameter_as_changed(Cb_Instrument1 + part);
        }
    }
}

//==============================================================================
// This creates new instances of the plugin..
AudioProcessor *JUCE_CALLTYPE createPluginFilter()
{
    midi_db.init();
    return new AdlplugAudioProcessor();
}
