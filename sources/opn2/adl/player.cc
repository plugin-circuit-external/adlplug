//          Copyright Jean Pierre Cimalando 2018.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "player.h"
#include <opnmidi_midiplay.hpp>
#include <opnmidi_opn2.hpp>
#include <chips/opn_chip_base.h>
#include <stdexcept>

void Player::init(unsigned sample_rate)
{
    OPN2_MIDIPlayer *pl = opn2_init(sample_rate);
    if (!pl)
        throw std::runtime_error("cannot initialize player");
    player_.reset(pl);
}

void Player::panic()
{
    // A drum note which has just started goes on after its end for a moment. It
    // would try to end on a chip which may be gone by then.
    OPNMIDIplay *play = reinterpret_cast<OPNMIDIplay *>(player_->opn2_midiPlayer);
    for (OPNMIDIplay::MIDIchannel &channel : play->m_midiChannels) {
        for (OPNMIDIplay::MIDIchannel::notes_iterator i = channel.activenotes.begin(); !i.is_end(); ++i)
            i->value.ttl = 0;
        channel.extended_note_count = 0;
    }
    opn2_panic(player_.get());
}

void Player::silence()
{
    panic();
    opn2_rt_resetState(player_.get());
    cut_releases();
    for (bool &held : sostenuto_)
        held = false;
    sostenuto_used_ = false;

    // let the envelopes end
    OPNMIDIplay *play = reinterpret_cast<OPNMIDIplay *>(player_->opn2_midiPlayer);
    OPN2 &synth = *play->m_synth;
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip)
        synth.m_chips[chip]->generate32(play->m_outBuf, 512);

    // and start again like new, as OPN2::reset does but without new chips
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip) {
        synth.m_chips[chip]->reset();
        synth.writeReg(chip, 0, 0x27, 0x00);  // channel 3 in normal mode
        synth.writeReg(chip, 0, 0x2b, 0x00);  // no DAC
    }
    synth.commitLFOSetup();
    synth.silenceAll();

    play->TickIterators(3600);  // no voice counts as just released
    for (OPNMIDIplay::MIDIchannel &channel : play->m_midiChannels)
        channel.is_xg_percussion = false;
}

void Player::cut_releases()
{
    OPNMIDIplay *play = reinterpret_cast<OPNMIDIplay *>(player_->opn2_midiPlayer);
    OPN2 &synth = *play->m_synth;

    // Every note sets these registers when it starts
    for (unsigned chip = 0; chip < synth.m_numChips; ++chip) {
        for (unsigned port = 0; port < 2; ++port) {
            for (unsigned op = 0; op < 16; ++op) {
                if (op % 4 == 3)
                    continue;
                synth.writeRegI(chip, port, 0x40 + op, 0x7f);  // level
                synth.writeRegI(chip, port, 0x80 + op, 0xff);  // release
            }
        }
    }
}

void Player::play_midi(const uint8_t *msg, unsigned len)
{
    OPN2_MIDIPlayer *pl = player_.get();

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
            opn2_rt_noteOn(pl, channel, msg[1], msg[2]);
            break;
        }
    case 0b1000:
        if (len < 3) break;
        opn2_rt_noteOff(pl, channel, msg[1]);
        break;
    case 0b1010:
        if (len < 3) break;
        opn2_rt_noteAfterTouch(pl, channel, msg[1], msg[2]);
        break;
    case 0b1101:
        if (len < 2) break;
        opn2_rt_channelAfterTouch(pl, channel, msg[1]);
        break;
    case 0b1011:
        if (len < 3) break;
        if (msg[1] == 66) {
            sostenuto_[channel] = msg[2] >= 64;
            sostenuto_used_ = true;
        }
        else if (msg[1] == 121)
            sostenuto_[channel] = false;
        opn2_rt_controllerChange(pl, channel, msg[1], msg[2]);
        break;
    case 0b1100:
        if (len < 2) break;
        opn2_rt_patchChange(pl, channel, msg[1]);
        break;
    case 0b1110:
        if (len < 3) break;
        opn2_rt_pitchBendML(pl, channel, msg[2], msg[1]);
        break;
    }
}

void Player::end_lost_voices()
{
    // The library takes a voice from a note held by the sostenuto pedal and lets
    // the note start it again with the next vibrato. Nothing ends the voice then.
    OPNMIDIplay *play = reinterpret_cast<OPNMIDIplay *>(player_->opn2_midiPlayer);
    for (unsigned i = 0; i < 16; ++i) {
        const OPNMIDIplay::MIDIchannel &channel = play->m_midiChannels[i];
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

    OPNMIDI_AudioFormat format;
    format.type = OPNMIDI_SampleType_F32;
    format.containerSize = sizeof(float);
    format.sampleOffset = stride * sizeof(float);
    opn2_generateFormat(
        player_.get(), 2 * nframes, (uint8_t *)left, (uint8_t *)right, &format);
}

std::vector<std::string> Player::enumerate_emulators()
{
    std::unique_ptr<OPN2_MIDIPlayer, Player_Deleter> pl(opn2_init(44100));
    if (!pl)
        throw std::runtime_error("cannot initialize player");

    std::vector<std::string> names(32);
    size_t count = 0;
    for (unsigned i = 0, n = (unsigned)names.size(); i < n; ++i) {
        if (opn2_switchEmulator(pl.get(), i) == 0) {
            names[i] = opn2_chipEmulatorName(pl.get());
            count = i + 1;
        }
    }

    names.resize(count);
    return names;
}
