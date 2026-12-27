# ADLplug and OPNplug

A WCLAP port of [ADLplug](https://github.com/jpcima/ADLplug) by Jean Pierre Cimalando (BSL-1.0, version 1.0.2, tag `v1.0.2` at d22fec0).
It is not an official build. One source tree, two bundles: `adlplug` has the OPL3 (YMF262), `opnplug` the OPN2 (YM2612).

Build: `scripts/build-port.sh ../adlplug adlplug` (or `opnplug`) in `circuit-forge`. Submodules: `thirdparty/libADLMIDI`,
`thirdparty/libOPNMIDI`, `thirdparty/simpleini`.

## What is different from the original

**The banks.** Most of the original's banks are taken from games and sound drivers, and none of those has a licence. That includes
both default banks. None of them is in the bundles. The plugins open with *Basic FM instruments* instead: 128 melodic
instruments in the order of General MIDI and 61 drums, computed by `wclap/banks/make_banks.py` from plain descriptions (ratio, brightness,
attack, decay), without any existing bank. The times are meant for middle C and get shorter towards higher keys. Measured on both
chips at three keys, most lie within a factor of 1.6 of what was meant (the chips only have coarse steps). So the first sound is not the original's. *Load from collection* also has DMXOPL3 or
DMXOPN2 (MIT). Your own `.wopl`, `.wopn`, `.opli`, `.opni` and `.sbi` files can be loaded and saved as in the original.
`resources/*/banks.pak` and `sources/resources.cc` are still in the tree, but not compiled.

**The cores.** ADLplug has all five: Nuked 1.8 and 1.7.4, DOSBox (default), Opal, Java. OPNplug has Nuked and Gens, and Gens is the default. Missing:

- MAME YM2612, the original's default: its file states no licence and has parts of Genesis Plus GX, which forbids commercial use
- Neko Project II (fmgen): only free distribution
- MAME YM2608: contains the chip's rhythm ROM, and a resampler under GPL-2.0-only

A session of the original with one of these opens with Gens. The program that measures how long instruments sound also uses Gens now.

**The logos** of the emulators are replaced by their names.

## What works

`check-port.sh` passes. Tried by script in the kit's test page in Chromium, looking at the module's state, the sound and pictures:

- the original editor with all controls, 16 parts, the program menu, the emulator menu, number of chips and 4-op channels
- banks and instruments: loading, saving, collection, renaming, adding, deleting; damaged files get a message and change nothing
- on-screen and computer keyboard, key layout, panic, the host's state with every menu and dialog open, everything while audio is stopped

The editor looks like `docs/screen.png` apart from the bank and the logos.

**The sound** is the original's. The unchanged original source, built natively for arm64 with the same bank, and `module.wasm`
differ by less than 1e-6 in 62 renders: all 128 programs, all drums, and a piece with controllers, bends, pedal and
program changes with each core at 44.1, 48, 96 and 192 kHz. Two things have to be equal for that: the original forgets an instrument's
measured duration at every program change and measures it again (this one keeps it, which decides which voice is taken when
all are in use), and Nuked OPN2 needs a moment after it is selected.

## What doesn't

- Nuked with many chips is too slow, as in the original: about 2 % of a core per OPL3 chip and 6 % per OPN2 chip on an Apple M-series
  processor, up to 100 chips can be chosen.
- Files can't be dropped onto the editor. The original has no such thing either.
- Names in scripts which Liberation Sans doesn't have, such as Japanese, are kept but not shown.
- After a reset the Java core's vibrato and tremolo go on where they were, and so does the arpeggio with which the libraries play
  more notes than voices. Everything else is as in a new instance, to the bit.

Not tested: a native host with the page, other browsers beyond the kit's check, long sessions.

## What was changed

`module.wasm` plays, `ui.wasm` holds the editor with a small processor of its own. Both exchange the original's own messages, see
`wclap/sync.h`. In `sources/`:

- **Real time:** the worker thread is gone. The host's main thread changes the emulator and the number of chips and measures
  instruments in small slices (`Worker::run`). The audio thread allocates nothing. A block whose player is locked keeps its MIDI for the next one.
- **`reset`**, and CC 120 and panic also end the releases.
- **Bugs of the original:**
  - a state saved before the plugin was started was empty
  - notes hung when a state was saved or chips were changed while they ended, and bypass threw away note-offs
  - bypass during such a moment crashed
  - the editor's notes reached the player while another thread rebuilt it
  - a drum note that had just ended crashed the player when the number of chips was reduced
  - a note held with the sostenuto pedal whose voice was taken by another could hang
  - numbers from states and messages were used without a check, and names of 32 characters read too far
  - names in UTF-8 were shown wrongly and could be cut within a character
  - when the host moved a level of a part, that part's whole outdated instrument replaced its program, and with it what the user had
    edited through another part or loaded with a bank (all parts but the drums start on the same program). Now only what has changed
    in the part goes into the program. The other parts that play it follow 0.2 s after the last change, not at once: a host that sends
    back late what it is told would otherwise never come to rest
- **Edits of a part** name the program they were made for (`User_Message::EditPart`). The module refuses one that arrives after the part
  plays something else, by MIDI or a state of the host: it would overwrite that program with the sound of the one before.
- **Dialogs** are asynchronous.
- **`ADLPLUG_HEADLESS`:** the module is built without the editor.

## Licences

Own code BSL-1.0, both libraries GPL-3.0-or-later, JUCE AGPL-3.0: the bundles as a whole are under the AGPL-3.0. Every part is listed in
`port.toml`. The fonts are subsets of Liberation 2.00.1, whose licence (OFL-1.1) was missing in the original's tree. Images and title
pictures belong to the original.
