/*
 * OPN2 Bank Editor by Wohlstand, a free tool for music bank editing
 * Copyright (c) 2017-2018 Vitaly Novichkov <admin@wohlnet.ru>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "measurer.h"
#include "../instrument.h"
#include <vector>
#include <cmath>
#include <memory>
#include <cstring>
#include <cstdio>
#include <limits>

#ifndef M_PI
#define M_PI    3.14159265358979323846
#endif

//Measurer is always needs for emulator
#include <chips/gens_opn2.h>

typedef GensOPN2 DefaultOPN2;

template <class T>
class AudioHistory
{
    std::unique_ptr<T[]> m_data;
    size_t m_index = 0;  // points to the next write slot
    size_t m_length = 0;
    size_t m_capacity = 0;

public:
    size_t size() const { return m_length; }
    size_t capacity() const { return m_capacity; }
    const T *data() const { return &m_data[m_index + m_capacity - m_length]; }

    void reset(size_t capacity)
    {
        m_data.reset(new T[2 * capacity]());
        m_index = 0;
        m_length = 0;
        m_capacity = capacity;
    }

    void clear()
    {
        m_length = 0;
    }

    void add(const T &item)
    {
        T *data = m_data.get();
        const size_t capacity = m_capacity;
        size_t index = m_index;
        data[index] = item;
        data[index + capacity] = item;
        m_index = (index + 1 != capacity) ? (index + 1) : 0;
        size_t length = m_length + 1;
        m_length = (length < capacity) ? length : capacity;
    }
};

static void HannWindow(double *w, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        w[i] = 0.5 * (1.0 - std::cos(2 * M_PI * i / (n - 1)));
}

static double MeasureRMS(const double *signal, const double *window, unsigned length)
{
    double mean = 0;
#pragma omp simd reduction(+: mean)
    for(unsigned i = 0; i < length; ++i)
        mean += window[i] * signal[i];
    mean /= length;

    double rms = 0;
#pragma omp simd reduction(+: rms)
    for(unsigned i = 0; i < length; ++i)
    {
        double diff = window[i] * signal[i] - mean;
        rms += diff * diff;
    }
    rms = std::sqrt(rms / (length - 1));

    return rms;
}

static const unsigned g_outputRate = 53267;

struct TinySynth
{
    //! Context of the chip emulator
    OPNChipBase *m_chip;
    //! Count of playing notes
    unsigned m_notesNum;
    //! MIDI note to play
    int m_notenum;
    //! Centy detune
    int8_t  m_fineTune;
    //! Half-tone offset
    int16_t m_noteOffsets[2];

    //! Absolute channel
    uint32_t    m_c;
    //! Port of OPN2 chip
    uint8_t     m_port;
    //! Relative channel
    uint8_t     m_cc;

    void resetChip()
    {
        m_chip->setRate(g_outputRate, 7670454);

        m_chip->writeReg(0, 0x22, 0x00);   //LFO off
        m_chip->writeReg(0, 0x27, 0x0 );   //Channel 3 mode normal

        //Shut up all channels
        m_chip->writeReg(0, 0x28, 0x00 );   //Note Off 0 channel
        m_chip->writeReg(0, 0x28, 0x01 );   //Note Off 1 channel
        m_chip->writeReg(0, 0x28, 0x02 );   //Note Off 2 channel
        m_chip->writeReg(0, 0x28, 0x04 );   //Note Off 3 channel
        m_chip->writeReg(0, 0x28, 0x05 );   //Note Off 4 channel
        m_chip->writeReg(0, 0x28, 0x06 );   //Note Off 5 channel

        //Disable DAC
        m_chip->writeReg(0, 0x2B, 0x0 );   //DAC off
    }

    void setInstrument(const Instrument &in)
    {
        m_notenum = in.percussion_key_number >= 128 ? (in.percussion_key_number - 128) : in.percussion_key_number;
        if(m_notenum == 0)
            m_notenum = 25;
        m_notesNum = 1;
        m_fineTune = 0;
        m_noteOffsets[0] = in.note_offset;
        //m_noteOffsets[1] = in.note_offset2;

        m_c = 0;
        m_port = (m_c <= 2) ? 0 : 1;
        m_cc   = m_c % 3;

        for(uint8_t op = 0; op < 4; op++)
        {
            m_chip->writeReg(m_port, 0x30 + (op * 4) + m_cc, in.operators[op].dtfm_30);
            m_chip->writeReg(m_port, 0x40 + (op * 4) + m_cc, in.operators[op].level_40);
            m_chip->writeReg(m_port, 0x50 + (op * 4) + m_cc, in.operators[op].rsatk_50);
            m_chip->writeReg(m_port, 0x60 + (op * 4) + m_cc, in.operators[op].amdecay1_60);
            m_chip->writeReg(m_port, 0x70 + (op * 4) + m_cc, in.operators[op].decay2_70);
            m_chip->writeReg(m_port, 0x80 + (op * 4) + m_cc, in.operators[op].susrel_80);
            m_chip->writeReg(m_port, 0x90 + (op * 4) + m_cc, in.operators[op].ssgeg_90);
        }
        m_chip->writeReg(m_port, 0xB0 + m_cc, in.fbalg);
        m_chip->writeReg(m_port, 0xB4 + m_cc, 0xC0);//Disable LFO sensitivity for clear measure
    }

    void noteOn()
    {
        double hertz = 321.88557 * std::exp(0.057762265 * (m_notenum + m_noteOffsets[0]));
        uint16_t x2 = 0x0000;
        if(hertz < 0 || hertz > 262143)
        {
            std::fprintf(stderr, "MEASURER WARNING: Why does note %d + note-offset %d produce hertz %g?          \n",
                         m_notenum, m_noteOffsets[0], hertz);
            hertz = 262143;
        }

        while(hertz >= 2047.5)
        {
            hertz /= 2.0;    // Calculate octave
            x2 += 0x800;
        }
        x2 += static_cast<uint32_t>(hertz + 0.5);

        // Keyon the note
        m_chip->writeReg(m_port, 0xA4 + m_cc, (x2>>8) & 0xFF);//Set frequency and octave
        m_chip->writeReg(m_port, 0xA0 + m_cc,  x2 & 0xFF);

        m_chip->writeReg(0, 0x28, 0xF0 + uint8_t((m_c <= 2) ? m_c : m_c + 1));
    }

    void noteOff()
    {
        // Keyoff the note
        uint8_t cc = static_cast<uint8_t>(m_c % 6);
        m_chip->writeReg(0, 0x28, (m_c <= 2) ? cc : cc + 1);
    }

    void generate(int16_t *output, size_t frames)
    {
        m_chip->generate(output, frames);
    }
};

namespace Measurer {

// The measurement can stop after every period and go on later: there is no
// thread for it, and it may take seconds.
struct Measurement::State
{
    enum Phase { Phase_On, Phase_Replay, Phase_Off, Phase_Finished };

    static constexpr unsigned interval             = 150;
    static constexpr unsigned samples_per_interval = g_outputRate / interval;
    static constexpr double   historyLength        = 0.1;  // maximum duration to memorize (seconds)

    /* For capturing */
    static constexpr unsigned max_silent = 6;
    static constexpr unsigned max_on  = 40;
    static constexpr unsigned max_off = 60;

    static constexpr unsigned max_period_on = max_on * interval;
    static constexpr unsigned max_period_off = max_off * interval;

    static constexpr double min_coefficient_on = 0.008;
    static constexpr double min_coefficient_off = 0.1;

    Instrument in;
    DefaultOPN2 chip;
    TinySynth synth;
    AudioHistory<double> audioHistory;
    std::unique_ptr<double[]> window;
    unsigned winsize = 0;

    Phase phase = Phase_On;
    unsigned period = 0;

    /* For Analyze the results */
    double begin_amplitude        = 0;
    double peak_amplitude_value   = 0;
    size_t peak_amplitude_time    = 0;
    size_t quarter_amplitude_time = max_period_on;
    bool   quarter_amplitude_time_found = false;
    size_t keyoff_out_time        = 0;
    bool   keyoff_out_time_found  = false;
    double highest_sofar = 0;
    short sound_min = 0, sound_max = 0;

    explicit State(const Instrument &instrument);
    void generatePeriod(bool findExtremes);
    double measureRms();
    void finishOn(unsigned windows_passed_on);
    void advanceOn();
    void advanceReplay();
    void advanceOff();
};

Measurement::State::State(const Instrument &instrument)
    : in(instrument), chip(OPNChip_OPN2)
{
    audioHistory.reset(std::ceil(historyLength * g_outputRate));
    window.reset(new double[audioHistory.capacity()]);
    synth.m_chip = &chip;
    synth.resetChip();
    synth.setInstrument(in);
    synth.noteOn();
}

void Measurement::State::generatePeriod(bool findExtremes)
{
    const size_t audioBufferLength = 256;
    int16_t audioBuffer[2 * audioBufferLength];

    for(unsigned i = 0; i < samples_per_interval;)
    {
        size_t blocksize = samples_per_interval - i;
        blocksize = (blocksize < audioBufferLength) ? blocksize : audioBufferLength;
        synth.generate(audioBuffer, blocksize);
        for (unsigned j = 0; j < blocksize; ++j)
        {
            int16_t s = audioBuffer[2 * j];
            audioHistory.add(s);
            if(findExtremes && sound_min > s) sound_min = s;
            if(findExtremes && sound_max < s) sound_max = s;
        }
        i += blocksize;
    }
}

double Measurement::State::measureRms()
{
    if(winsize != audioHistory.size())
    {
        winsize = audioHistory.size();
        HannWindow(window.get(), winsize);
    }
    return MeasureRMS(audioHistory.data(), window.get(), winsize);
}

// For up to 40 seconds, measure mean amplitude.
void Measurement::State::advanceOn()
{
    generatePeriod(true);
    double rms = measureRms();

    /* ======== Peak time detection ======== */
    if(period == 0)
    {
        begin_amplitude = rms;
        peak_amplitude_value = rms;
        peak_amplitude_time = 0;
    }
    else if(rms > peak_amplitude_value)
    {
        peak_amplitude_value = rms;
        peak_amplitude_time  = period;
        // In next step, update the quater amplitude time
        quarter_amplitude_time_found = false;
    }
    else if(!quarter_amplitude_time_found && (rms <= peak_amplitude_value * min_coefficient_on))
    {
        quarter_amplitude_time = period;
        quarter_amplitude_time_found = true;
    }
    /* ======== Peak time detection =END==== */
    if(rms > highest_sofar)
        highest_sofar = rms;

    if((period > max_silent * interval) &&
       ( (rms < highest_sofar * min_coefficient_on) || (sound_min >= -1 && sound_max <= 1) )
    )
        finishOn(period);
    else if(++period == max_period_on)
        finishOn(period);
}

void Measurement::State::finishOn(unsigned windows_passed_on)
{
    if(!quarter_amplitude_time_found)
        quarter_amplitude_time = windows_passed_on;

    period = 0;

    if(windows_passed_on >= max_period_on)
    {
        // Just Keyoff the note
        synth.noteOff();
        phase = Phase_Off;
    }
    else
    {
        // Reset the emulator and re-run the "ON" simulation until reaching the peak time
        synth.resetChip();
        synth.setInstrument(in);
        synth.noteOn();

        audioHistory.reset(std::ceil(historyLength * g_outputRate));
        phase = Phase_Replay;
    }
}

void Measurement::State::advanceReplay()
{
    generatePeriod(false);
    if(++period >= peak_amplitude_time)
    {
        synth.noteOff();
        period = 0;
        phase = Phase_Off;
    }
}

// Now, for up to 60 seconds, measure mean amplitude.
void Measurement::State::advanceOff()
{
    generatePeriod(true);
    double rms = measureRms();

    /* ======== Find Key Off time ======== */
    if(!keyoff_out_time_found && (rms <= peak_amplitude_value * min_coefficient_off))
    {
        keyoff_out_time = period;
        keyoff_out_time_found = true;
    }
    /* ======== Find Key Off time ==END=== */
    if(rms < highest_sofar * min_coefficient_off)
        phase = Phase_Finished;
    else if((period > max_silent * interval) && (sound_min >= -1 && sound_max <= 1))
        phase = Phase_Finished;
    else if(++period == max_period_off)
        phase = Phase_Finished;
}

Measurement::Measurement(const Instrument &in)
    : m_state(new State(in)), m_result()
{
}

Measurement::~Measurement()
{
}

bool Measurement::advance(unsigned periods)
{
    State &st = *m_state;

    for(; periods > 0 && st.phase != State::Phase_Finished; --periods)
    {
        switch(st.phase)
        {
        case State::Phase_On:
            st.advanceOn();
            break;
        case State::Phase_Replay:
            st.advanceReplay();
            break;
        default:
            st.advanceOff();
            break;
        }
    }

    if(st.phase != State::Phase_Finished)
        return false;

    DurationInfo &result = m_result;
    result.peak_amplitude_time = st.peak_amplitude_time;
    result.peak_amplitude_value = st.peak_amplitude_value;
    result.begin_amplitude = st.begin_amplitude;
    result.quarter_amplitude_time = (double)st.quarter_amplitude_time;
    result.keyoff_out_time = (double)st.keyoff_out_time;

    result.ms_sound_kon  = (int64_t)(st.quarter_amplitude_time * 1000.0 / State::interval);
    result.ms_sound_koff = (int64_t)(st.keyoff_out_time * 1000.0 / State::interval);
    result.nosound = (st.peak_amplitude_value < 0.5) || ((st.sound_min >= -1) && (st.sound_max <= 1));
    return true;
}

}  // namespace Measurer
