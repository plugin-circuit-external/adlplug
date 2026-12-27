// Plays every instrument of a bank and prints how long it sounds (as the plugin measures it) and how loud it is: see tune_banks.py.

#include "adl/measurer.h"
#include "adl/player.h"
#include "adl/wopx_file.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

int main (int argc, char** argv)
{
    if (argc != 3)
        return 1;

    std::ifstream file (argv[1], std::ios::binary);
    std::vector<char> data ((std::istreambuf_iterator<char> (file)), {});
    const WOPx::BankFile_Ptr bank (WOPx::LoadBankFromMem (data.data(), data.size(), nullptr));
    if (! bank)
        return 1;

    constexpr double rate = 48000.0;
    constexpr int window = 4800, block = 128, held = 48000, length = 2 * held;

    for (int drum = 0; drum < 2; ++drum)
        for (int number = 0; number < 128; ++number)
        {
            const auto instrument = Instrument::from_wopl ((drum ? bank->banks_percussive[0] : bank->banks_melodic[0]).ins[number]);
            if (instrument.blank())
                continue;

            Measurer::Measurement measurement (instrument);
            while (! measurement.advance (1000)) {}

            Player player;
            player.init ((unsigned) rate);
            player.set_emulator ((unsigned) std::atoi (argv[2]));
            player.set_num_chips (2);
            if (! player.load_bank_data (data.data(), data.size()))
                return 1;

            const auto channel = (uint8_t) (drum ? 9 : 0), key = (uint8_t) (drum ? number : 60);
            const uint8_t program[] { (uint8_t) (0xc0 | channel), (uint8_t) number }, on[] { (uint8_t) (0x90 | channel), key, 100 }, off[] { (uint8_t) (0x80 | channel), key, 0 };
            if (! drum)
                player.play_midi (program, 2);
            player.play_midi (on, 3);

            std::vector<float> left (length), right (length);
            for (int i = 0; i < length; i += block)
            {
                if (i == held)
                    player.play_midi (off, 3);
                player.generate (&left[i], &right[i], block, 1);
            }

            // The loudest tenth of a second, with less below 150 Hz and more above 2 kHz, roughly as one hears it
            const double pole = 1.0 / (1.0 + 2.0 * M_PI * 150.0 / rate), smooth = 1.0 - std::exp (-2.0 * M_PI * 2000.0 / rate);
            std::vector<double> weighted (length);
            double before = 0.0, high = 0.0, low = 0.0, energy = 0.0, loudest = 1.0e-14;
            for (int i = 0; i < length; ++i)
            {
                const double x = left[i] * Player::output_gain();
                high = pole * (high + x - before);
                before = x;
                low += smooth * (high - low);
                weighted[i] = high + 0.6 * (high - low);
                energy += weighted[i] * weighted[i] - (i >= window ? weighted[i - window] * weighted[i - window] : 0.0);
                loudest = std::max (loudest, energy / window);
            }

            std::printf ("%c%d %lu %lu %.2f\n", "MP"[drum], number, (unsigned long) measurement.result().ms_sound_kon,
                         (unsigned long) measurement.result().ms_sound_koff, 10.0 * std::log10 (loudest));
        }
    return 0;
}
