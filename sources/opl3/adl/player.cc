//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "player.h"
#include <adlmidi_midiplay.hpp>
#include <adlmidi_opl3.hpp>
#include <chips/opl_chip_base.h>
#include <stdexcept>

void Player::init(unsigned sample_rate)
{
    ADL_MIDIPlayer *pl = adl_init(sample_rate);
    if (!pl)
        throw std::runtime_error("cannot initialize player");
    player_.reset(pl);
}

bool Player::set_num_4ops(unsigned count)
{
    ADL_MIDIPlayer *pl = player_.get();
    if (count == ~0u) {
        // set automatic count
        if (adl_setNumFourOpsChn(player_.get(), count) < 0)
            return false;
        // get the fixed count and set it, so it doesn't remain automatic
        count = adl_getNumFourOpsChnObtained(player_.get());
    }
    return adl_setNumFourOpsChn(player_.get(), count) >= 0;
}

void Player::panic()
{
    // A drum note which has just started goes on after its end for a moment. It
    // would try to end on a chip which may be gone by then.
    MIDIplay *play = reinterpret_cast<MIDIplay *>(player_->adl_midiPlayer);
    for (MIDIplay::MIDIchannel &channel : play->m_midiChannels) {
        for (MIDIplay::MIDIchannel::notes_iterator i = channel.activenotes.begin(); !i.is_end(); ++i)
            i->value.ttl = 0;
        channel.extended_note_count = 0;
    }
    adl_panic(player_.get());
}

void Player::silence()
{
    panic();
    adl_rt_resetState(player_.get());
    cut_releases();
    for (bool &held : sostenuto_)
        held = false;
    sostenuto_used_ = false;

    // Let the envelopes end. The other emulators are reset below, but the Java
    // one needs its time, which is 13 ms of a chip.
    MIDIplay *play = reinterpret_cast<MIDIplay *>(player_->adl_midiPlayer);
    OPL3 &synth = *play->m_synth;
    const bool java = emulator() == ADLMIDI_EMU_JAVA;
    const unsigned blocks = java ? 1 + play->m_setup.PCM_RATE / 38400 : 1;
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip)
        for (unsigned i = 0; i < blocks; ++i)
            synth.m_chips[chip]->generate32(play->m_outBuf, 512);

    // and start again like new, as OPL3::reset does but without new chips. The
    // Java emulator has no reset: only its vibrato and tremolo go on.
    static const uint16_t setup[] = {
        0x004, 96, 0x004, 128, 0x105, 0, 0x105, 1, 0x105, 0, 0x001, 32, 0x105, 1};
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip) {
        synth.m_chips[chip]->reset();
        for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); i += 2)
            synth.writeRegI(chip, setup[i], setup[i + 1]);
    }
    synth.updateChannelCategories();
    synth.silenceAll();
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip)  // it writes the last pitches
        for (unsigned channel = 0; channel < 18; ++channel)
            synth.writeRegI(chip, (channel / 9) * 0x100 + 0xb0 + channel % 9, 0);

    play->TickIterators(3600);  // no voice counts as just released
    for (MIDIplay::MIDIchannel &channel : play->m_midiChannels)
        channel.is_xg_percussion = false;
}

void Player::cut_releases()
{
    MIDIplay *play = reinterpret_cast<MIDIplay *>(player_->adl_midiPlayer);
    OPL3 &synth = *play->m_synth;
    static const uint8_t operators[18] =
        {0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13, 16, 17, 18, 19, 20, 21};

    // Every note sets these registers when it starts
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip) {
        for (unsigned side = 0; side < 2; ++side) {
            for (uint8_t op : operators) {
                synth.writeRegI(chip, side * 0x100 + 0x40 + op, 0x3f);  // level
                synth.writeRegI(chip, side * 0x100 + 0x80 + op, 0xff);  // release
            }
        }
    }
}

void Player::play_midi(const uint8_t *msg, unsigned len)
{
    ADL_MIDIPlayer *pl = player_.get();

    if (len <= 0)
        return;

    uint8_t status = msg[0];
    if ((status & 0xf0) == 0xf0)
        return;

    uint8_t channel = status & 0x0f;
    switch (status >> 4) {
    case 0b1001:
        if (len < 3) break;
        if (msg[2] != 0) {
            adl_rt_noteOn(pl, channel, msg[1], msg[2]);
            break;
        }
    case 0b1000:
        if (len < 3) break;
        adl_rt_noteOff(pl, channel, msg[1]);
        break;
    case 0b1010:
        if (len < 3) break;
        adl_rt_noteAfterTouch(pl, channel, msg[1], msg[2]);
        break;
    case 0b1101:
        if (len < 2) break;
        adl_rt_channelAfterTouch(pl, channel, msg[1]);
        break;
    case 0b1011:
        if (len < 3) break;
        if (msg[1] == 66) {
            sostenuto_[channel] = msg[2] >= 64;
            sostenuto_used_ = true;
        }
        else if (msg[1] == 121)
            sostenuto_[channel] = false;
        adl_rt_controllerChange(pl, channel, msg[1], msg[2]);
        break;
    case 0b1100:
        if (len < 2) break;
        adl_rt_patchChange(pl, channel, msg[1]);
        break;
    case 0b1110:
        if (len < 3) break;
        adl_rt_pitchBendML(pl, channel, msg[2], msg[1]);
        break;
    }
}

void Player::end_lost_voices()
{
    // The library takes a voice from a note held by the sostenuto pedal and lets
    // the note start it again with the next vibrato. Nothing ends the voice then.
    MIDIplay *play = reinterpret_cast<MIDIplay *>(player_->adl_midiPlayer);
    for (unsigned i = 0; i < 16; ++i) {
        const MIDIplay::MIDIchannel &channel = play->m_midiChannels[i];
        if (channel.sustain || sostenuto_[i] || !channel.activenotes.empty())
            return;
    }
    for (unsigned c = 0; c < play->m_synth->m_numChannels; ++c)
        play->m_synth->noteOff(c);
    sostenuto_used_ = false;
}

void Player::generate(float *left, float *right, unsigned nframes, unsigned stride)
{
    if (sostenuto_used_)
        end_lost_voices();

    ADLMIDI_AudioFormat format;
    format.type = ADLMIDI_SampleType_F32;
    format.containerSize = sizeof(float);
    format.sampleOffset = stride * sizeof(float);
    adl_generateFormat(
        player_.get(), 2 * nframes, (uint8_t *)left, (uint8_t *)right, &format);
}

std::vector<std::string> Player::enumerate_emulators()
{
    std::unique_ptr<ADL_MIDIPlayer, Player_Deleter> pl(adl_init(44100));
    if (!pl)
        throw std::runtime_error("cannot initialize player");

    std::vector<std::string> names(32);
    size_t count = 0;
    for (unsigned i = 0, n = (unsigned)names.size(); i < n; ++i) {
        if (adl_switchEmulator(pl.get(), i) == 0) {
            names[i] = adl_chipEmulatorName(pl.get());
            count = i + 1;
        }
    }

    names.resize(count);
    return names;
}
