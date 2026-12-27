/*
 * OPL Bank Editor by Wohlstand, a free tool for music bank editing
 * Copyright (c) 2016-2018 Vitaly Novichkov <admin@wohlnet.ru>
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

#pragma once
#include <stdint.h>
#include <memory>
struct Instrument;

namespace Measurer
{
    struct DurationInfo
    {
        unsigned long    peak_amplitude_time;
        double            peak_amplitude_value;
        double            quarter_amplitude_time;
        double            begin_amplitude;
        double            interval;
        double            keyoff_out_time;
        unsigned long     ms_sound_kon;
        unsigned long     ms_sound_koff;
        bool               nosound;
    };

    class Measurement
    {
    public:
        explicit Measurement(const Instrument &in);
        ~Measurement();

        //! Goes on for some periods of 1/150 second, returns whether it's finished
        bool advance(unsigned periods);
        //! Valid when it's finished
        const DurationInfo &result() const { return m_result; }

    private:
        struct State;
        std::unique_ptr<State> m_state;
        DurationInfo m_result;
    };
};
