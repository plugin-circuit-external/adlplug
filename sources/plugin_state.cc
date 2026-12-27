//          Copyright Jean Pierre Cimalando 2019.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#include "plugin_state.h"
#include "parameter_block.h"
#include "adl/chip_settings.h"
#include "adl/player.h"
#include <algorithm>

#if defined(ADLPLUG_OPL3)
static constexpr unsigned max_volume_model = ADLMIDI_VolumeModel_9X - 1;
#elif defined(ADLPLUG_OPN2)
static constexpr unsigned max_volume_model = OPNMIDI_VolumeModel_9X - 1;
#endif

Chip_Settings get_player_chip_settings(const Player &pl)
{
    Chip_Settings cs;
    cs.emulator = pl.emulator();
    cs.chip_count = pl.num_chips();
#if defined(ADLPLUG_OPL3)
    cs.fourop_count = pl.num_4ops();
#elif defined(ADLPLUG_OPN2)
    cs.chip_type = pl.chip_type();
#endif
    return cs;
}

Instrument_Global_Parameters get_player_global_parameters(const Player &pl)
{
    Instrument_Global_Parameters gp;
    gp.volume_model = pl.volume_model() - 1;
#if defined(ADLPLUG_OPL3)
    gp.deep_tremolo = pl.deep_tremolo();
    gp.deep_vibrato = pl.deep_vibrato();
#elif defined(ADLPLUG_OPN2)
    gp.lfo_enable = pl.lfo_enabled();
    gp.lfo_frequency = pl.lfo_frequency();
#endif
    return gp;
}

void set_player_chip_settings(Player &pl, const Chip_Settings &cs)
{
    // States can come from a build with other emulators, or be damaged
    const Emulator_Defaults &defaults = get_emulator_defaults();
    const bool available = cs.emulator < (unsigned)defaults.choices.size() &&
        defaults.choices[(int)cs.emulator].isNotEmpty();
    const unsigned chip_count = std::min(std::max(cs.chip_count, 1u), 100u);
    pl.panic();
    pl.set_emulator(available ? cs.emulator : defaults.default_index);
    pl.set_num_chips(chip_count);
#if defined(ADLPLUG_OPL3)
    pl.set_num_4ops(std::min(cs.fourop_count, 6 * chip_count));
#elif defined(ADLPLUG_OPN2)
    pl.set_chip_type(std::min(cs.chip_type, 1u));
#endif
}

void set_player_global_parameters(Player &pl, const Instrument_Global_Parameters &gp)
{
    pl.set_volume_model(std::min(gp.volume_model, max_volume_model) + 1);
#if defined(ADLPLUG_OPL3)
    pl.set_deep_tremolo(gp.deep_tremolo);
    pl.set_deep_vibrato(gp.deep_vibrato);
#elif defined(ADLPLUG_OPN2)
    pl.set_lfo_enabled(gp.lfo_enable);
    pl.set_lfo_frequency(gp.lfo_frequency);
#endif
}
