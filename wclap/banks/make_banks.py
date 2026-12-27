#!/usr/bin/env python3
"""The default banks of the WebCLAPs, and the .pak files with all the banks that they contain.

    make_banks.py <adlplug|opnplug> <banks.pak> [bank file]

The original's default banks come from games and drivers and have no licence, so these instruments were designed for this port.
Each is one or two stacks of a modulator and a carrier, described in physical units (S below). They are converted to the
registers of the OPL3 (one or two voices of 2 operators) and of the OPN2 (algorithm 4 or 7). measured.json has what the
plugin's own measurement says about each: how long it sounds, and by how much to correct its level so that all are about
equally loud. tune_banks.py writes it, with measure.cpp.
"""
import gzip
import json
import math
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OFF = 99  # dB: silent


def S(c=1, m=1, i=1.0, a=.004, d=4, s=OFF, r=.25, ma=.002, md=None, ms=OFF, mr=None, fb=0, l=0, cent=0, vib=0, trem=0, ks=1, vel=1, am=0):
    """c, m: multiples of the note's frequency. i: modulation index in radians (am=1: level of m in dB below the loudest instead).
    a: attack, d: decay by 60 dB, r: release by 60 dB, all in seconds, for middle C or the key of the drum. s: level in dB below the peak at which a held note stays, OFF: it
    fades away. ma, md, ms, mr: the same for the modulator. fb: feedback of the modulator, 0 to 7. l: dB below the loudest. ks: envelopes
    get shorter towards higher notes, by half every two octaves on the OPL3 and every four on the OPN2. vel: 1 if the modulator should be softer on high notes, too."""
    md = d if md is None else md
    mr = r if mr is None else mr
    return dict(c=c, m=m, i=i, a=a, d=d, s=s, r=r, ma=ma, md=md, ms=ms, mr=mr, fb=fb, l=l, cent=cent, vib=vib, trem=trem, ks=ks, vel=vel, am=am)


def P(*stacks, note=0):
    """note: offset in semitones, for percussion the key that sounds"""
    return dict(stacks=stacks, note=note)


def both(cent, **k):
    """The same twice, against each other by some cents: a chorus"""
    return S(l=0, **k), S(l=1, cent=cent, **k)


H = dict(s=0, ms=0)  # held like an organ


def organ(bars, **k):
    a, b = bars[:2], bars[2:]
    stacks = [S(c=a[0], m=a[1], i=2, am=1, s=0, ms=0, r=.05, **k)]
    if b:
        stacks.append(S(c=b[0], m=b[1], i=5, l=4, am=1, s=0, ms=0, r=.05, **k))
    return P(*stacks)


def strings(a, i, cent=8, r=.4, **k):
    return P(*both(cent, m=1, i=i, a=a, d=3, s=2, r=r, ma=a * .6, md=3, ms=3, fb=5, **k))


def brass(i, a=.04, fb=4, cent=0, r=.12, **k):
    x = dict(m=1, i=i, a=a, d=1.5, s=4, r=r, ma=a * 1.8, md=2, ms=4, fb=fb, **k)
    return P(*both(cent, **x)) if cent else P(S(**x))


def reed(m, i, fb=2, a=.03, **k):
    return P(S(m=m, i=i, a=a, d=1, s=3, r=.1, ma=a, md=2, ms=2, fb=fb, vib=1, **k))


def flute(i=.35, fb=6, a=.05, m=1, **k):
    return P(S(m=m, i=i, a=a, d=1, s=2, r=.12, ma=.01, md=.4, ms=8, fb=fb, vib=1, **k), S(m=5, i=.6, a=.004, d=.12, r=.05, l=22, fb=7, md=.2))


def pluck(m, i, d, md, fb=0, r=.2, **k):
    return P(S(m=m, i=i, d=d, md=md, r=r, fb=fb, **k))


def short(m, i, d, md, fb=0, r=.2, **k):
    """A pluck so short that it needs two voices to be as loud as the others"""
    x = dict(m=m, i=i, d=d, md=md, r=r, fb=fb, **k)
    return P(S(**x), S(cent=2, **x))


def bell(c, m, i, d, md=None, **k):
    return P(S(c=c, m=m, i=i, d=d, r=d * .6, md=md or d * .6, ks=1, **k), S(c=1, m=.5, i=.2, d=d * 1.3, r=d * .6, l=7))


def lead(m, i, fb=0, cent=6, a=.004, **k):
    return P(*both(cent, m=m, i=i, a=a, d=1, s=1, r=.12, md=2, ms=2, fb=fb, vib=1, **k))


def pad(m, i, a=.35, cent=10, fb=2, c=1, ma=None, ms=4, md=4, r=.9, **k):
    return P(*both(cent, c=c, m=m, i=i, a=a, d=4, s=2, r=r, ma=ma or a * 1.5, md=md, ms=ms, fb=fb, **k))


MELODIC = [
    # pianos
    P(S(m=1, i=1.7, d=7, md=2.5, fb=2), S(m=7, i=.35, d=3, md=.5, l=9, cent=3)),
    P(S(m=1, i=2.4, d=7, md=3, fb=3), S(m=7, i=.6, d=3, md=.6, l=8, cent=3)),
    P(S(m=1, i=1.5, d=5, md=2, fb=3), S(m=10, i=.9, d=3, md=.4, l=8, cent=4)),
    P(S(m=1, i=1.6, d=6, md=2.5, fb=3), S(m=3, i=.8, d=5, md=1, l=2, cent=14)),
    P(S(m=1, i=.7, d=7, md=4), S(c=1, m=12, i=.7, d=2, md=.5, l=9)),
    P(S(m=1, i=.6, d=8, md=5), S(c=1, m=12, i=1.1, d=5, md=.7, l=5, cent=5)),
    P(S(m=3, i=2.6, d=3, md=1.6, fb=4, r=.06), S(c=2, m=5, i=1.5, d=2, md=.8, l=8, r=.06)),
    P(S(m=3, i=3.2, d=2, md=.7, fb=5, r=.07)),
    # bells and mallets
    bell(4, 7, .8, 2.5, .4),
    bell(6, 5, .5, 1.6, .2),
    bell(4, 12, .7, 3, .8),
    P(S(c=4, m=1, i=.4, d=4, md=1, trem=1, r=1), S(c=1, m=4, i=.3, d=5, md=.3, trem=1, r=1, l=4)),
    short(4, 1.0, .5, .1),
    short(3, 1.8, .22, .06),
    P(S(c=1, m=3, i=1.6, d=6, md=3, r=2), S(c=2, m=5, i=1.8, d=5, md=2.5, r=2, l=4, cent=6)),
    pluck(3, 1.6, 1.6, .5, fb=3),
    # organs
    organ([1, 2, 3, .5]),
    P(S(c=1, m=2, i=1, am=1, s=0, ms=0, r=.05), S(c=3, m=6, i=1.5, d=.3, s=OFF, r=.05, l=5, fb=2)),
    P(S(m=1, i=1.8, s=0, ms=0, r=.05, fb=4, trem=1), S(c=.5, m=2, i=1.6, s=0, ms=0, r=.05, l=3)),
    P(S(c=1, m=2, i=2, am=1, s=0, ms=0, a=.05, ma=.05, r=.35), S(c=4, m=8, i=6, l=6, am=1, s=0, ms=0, a=.05, ma=.05, r=.35)),
    P(S(m=2, i=1.5, s=0, ms=0, a=.06, r=.1, fb=3, vib=0), S(m=4, i=.7, s=0, ms=0, a=.06, r=.1, l=8, cent=4)),
    P(*both(16, m=2, i=2.0, a=.04, s=0, ms=0, ma=.03, r=.08, fb=4)),
    P(S(m=2, i=1.7, a=.04, s=1, ms=1, r=.08, fb=4, vib=1)),
    P(*both(22, m=1, i=2.2, a=.03, s=0, ms=0, r=.08, fb=3)),
    # guitars
    pluck(3, 1.3, 3, .5, fb=2),
    P(S(m=3, i=1.9, d=4, md=1.2, fb=3), S(m=5, i=.8, d=2, md=.4, l=8, cent=4)),
    pluck(1, 1.2, 4, 1.5, fb=1),
    pluck(3, 1.1, 4, 1.4, fb=4),
    short(3, 1.8, .25, .15, fb=4, r=.08),
    P(*both(5, m=1, i=3.2, d=6, s=8, md=6, ms=6, fb=5, r=.12)),
    P(*both(8, m=2, i=4.5, d=8, s=4, md=8, ms=4, fb=6, r=.12)),
    P(S(c=2, m=1, i=.8, d=8, s=10, md=6, ms=10, fb=2), S(c=3, m=1, i=.5, d=6, l=5)),
    # basses
    pluck(1, 1.4, 2.5, .5, fb=2, r=.1),
    pluck(1, 1.9, 3, .8, fb=3, r=.1),
    pluck(1, 2.6, 2.5, .6, fb=4, r=.1),
    pluck(1, 1.3, 4, 2.5, fb=4, r=.12),
    P(S(m=1, i=3.6, d=2, md=.35, fb=4, r=.08), S(m=3, i=2, d=.6, md=.1, l=6, r=.08)),
    P(S(m=2, i=3.6, d=2, md=.4, fb=4, r=.08), S(m=3, i=2.2, d=.8, md=.15, l=4, r=.08)),
    P(S(m=1, i=3.0, d=4, s=6, md=.6, ms=12, fb=5, r=.08)),
    P(S(m=.5, i=2.4, d=4, s=5, md=1, ms=8, fb=4, r=.08), S(c=2, m=1, i=1.6, d=2, md=.5, l=8, r=.08)),
    # strings
    P(S(m=1, i=1.9, a=.07, d=2, s=2, r=.15, ma=.05, md=2, ms=2, fb=5, vib=1), S(c=3, m=1, i=.8, a=.09, d=2, s=2, r=.15, l=14, vib=1)),
    P(S(m=1, i=1.7, a=.08, d=2, s=2, r=.15, ma=.06, md=2, ms=2, fb=4, vib=1), S(c=2, m=1, i=.8, a=.09, d=2, s=2, r=.15, l=12, vib=1)),
    P(S(m=1, i=2.0, a=.08, d=2, s=2, r=.18, ma=.05, md=2, ms=3, fb=4, vib=1), S(c=2, m=1, i=1, a=.1, d=2, s=2, r=.18, l=9, vib=1)),
    P(S(m=1, i=2.2, a=.09, d=2, s=2, r=.2, ma=.05, md=2, ms=3, fb=5), S(c=2, m=1, i=1, a=.1, d=2, s=2, r=.2, l=10)),
    strings(.12, 1.6, trem=1),
    P(S(m=1, i=1.6, d=.5, md=.3, fb=4, r=.15), S(m=2, i=1.0, d=.4, md=.2, l=3, r=.15, cent=7)),
    pluck(2, 1.1, 2.5, .3, fb=0, r=.8),
    P(S(c=1, m=2, i=.9, d=1.6, md=.3, fb=4, r=.8), S(c=2, m=1, i=.8, d=.6, md=.1, l=5, r=.4)),
    # ensembles
    strings(.14, 1.7),
    strings(.3, 1.4, r=.7),
    strings(.12, 1.9, cent=12, r=.5),
    strings(.35, 1.5, cent=14, r=.9),
    P(*both(9, m=1, i=.75, a=.14, d=2, s=1, r=.35, ma=.1, md=2, ms=2, fb=2, vib=1)),
    P(S(m=1, i=.6, a=.08, d=2, s=1, r=.25, ms=2, vib=1), S(c=2, m=1, i=.6, a=.06, d=2, s=2, r=.25, ms=2, l=10, vib=1)),
    P(*both(10, m=2, i=.8, a=.08, d=2, s=1, r=.3, ma=.05, ms=2, fb=1, vib=1)),
    P(S(m=1, i=3.4, d=1.2, md=.7, fb=5, r=.5), S(c=.5, m=1, i=2.6, d=1.4, md=.6, l=1, r=.5), ),
    # brass
    brass(2.3, vib=0),
    brass(1.8, a=.05),
    brass(1.7, a=.06, fb=3),
    brass(2.2, a=.03, fb=6),
    brass(1.4, a=.08, fb=2, cent=5),
    brass(2.4, cent=9),
    brass(2.7, cent=11, a=.03, r=.2),
    brass(1.9, cent=9, a=.08, r=.3),
    # reeds
    reed(1, 1.6, fb=4),
    reed(1, 1.8, fb=4),
    reed(1, 2.0, fb=5),
    reed(1, 2.3, fb=5),
    reed(3, 1.3, fb=3),
    reed(2, 1.5, fb=3),
    reed(1, 1.7, fb=3),
    reed(2, 1.3, fb=0),
    # pipes
    flute(.4, fb=5, a=.03, c=1),
    flute(.35),
    flute(.45, a=.04, m=2),
    flute(.6, fb=6, a=.06),
    P(S(m=1, i=.5, a=.05, d=1, s=3, r=.15, ms=3, fb=7), S(c=3, m=8, i=4, a=.03, d=.5, s=20, r=.1, l=20, fb=7)),
    P(S(m=2, i=.6, a=.05, d=1, s=2, r=.15, ms=4, fb=6, vib=1), S(c=2, m=9, i=4, a=.02, d=.3, s=22, r=.1, l=20, fb=7)),
    P(S(m=1, i=.12, a=.05, d=1, s=1, r=.12, ms=0, vib=1)),
    P(S(m=1, i=.35, a=.05, d=1, s=1, r=.15, ms=1, fb=2, vib=1), S(c=2, m=1, i=.3, a=.05, s=2, r=.15, l=18)),
    # leads
    lead(2, 2.1),
    lead(1, 2.3, fb=5),
    P(S(m=2, i=.5, a=.03, d=1, s=1, r=.12, ms=2, vib=1), S(c=2, m=1, i=.4, a=.02, d=1, s=2, r=.1, l=9, vib=1)),
    lead(3, 1.6, fb=3, a=.02),
    lead(1, 3.4, fb=6),
    lead(1, 1.5, fb=3, a=.05),
    P(S(m=1, i=2.2, d=1, s=1, r=.12, ms=2, fb=5), S(c=3, m=1, i=1.2, d=1, s=1, r=.12, ms=2, l=4, fb=3)),
    P(S(m=1, i=3.0, d=2, s=3, r=.12, ms=3, fb=5), S(c=.5, m=1, i=2.0, d=2, s=2, r=.12, ms=3, l=1)),
    # pads
    P(*both(8, m=2, i=1.5, a=.03, d=5, s=6, r=1, md=3, ms=12), ),
    pad(1, 1.0),
    pad(1, 1.9, a=.06, fb=5, r=.5),
    pad(1, .8, a=.25, vib=1),
    pad(3, .9, a=.3, trem=1),
    pad(5, 1.1, a=.15, ms=10, md=3),
    pad(2, .8, a=.6, c=1, trem=1),
    pad(1, 2.6, a=.5, fb=5, ma=2.5, ms=0, md=6),
    # effects
    P(S(c=4, m=3, i=1.8, a=.004, d=1.4, md=.7, fb=2, r=1), S(c=3, m=5, i=1.2, a=.05, d=2, md=1, l=4, r=1)),
    pad(1, 2.0, a=.8, cent=20, ma=.8, md=3, ms=12),
    P(S(c=2, m=5, i=1.1, d=2.5, md=.8, r=1), S(c=3, m=7, i=.8, d=2, md=.6, l=5, r=1, cent=7)),
    P(S(m=3, i=1.4, d=5, s=12, md=1.2, r=1, trem=1), S(m=1, i=.6, a=.3, d=4, s=4, ms=4, r=1, l=5, cent=12)),
    P(S(m=4, i=1.5, d=4, s=8, md=1.5, ms=10, r=1), S(c=2, m=3, i=1.0, a=.1, d=4, s=6, ms=6, r=1, l=4, cent=10)),
    pad(4, 2.2, a=.5, cent=24, fb=5, md=3, ms=6),
    P(S(m=2, i=1.8, a=.02, d=1.5, md=.8, r=1.4, trem=1), S(c=2, m=1, i=1.2, a=.15, d=2.5, md=1.2, r=1.4, l=4, cent=14)),
    P(S(m=3, i=2.0, a=.1, d=4, s=6, md=3, ms=4, r=.8, fb=4, vib=1), S(c=3, m=4, i=1.0, a=.2, d=4, s=6, ms=6, r=.8, l=6)),
    # plucked and blown around the world
    pluck(3, 2.4, 2.5, 1.2, fb=5, r=.3),
    pluck(4, 2.2, .8, .3, fb=3, r=.15),
    pluck(3, 2.0, 1, .3, fb=4, r=.15),
    pluck(5, 1.6, 1.8, .4, fb=2, r=.4),
    P(S(c=1, m=5, i=.9, d=.9, md=.12, r=.3)),
    P(S(m=3, i=2.2, a=.05, d=2, s=1, r=.12, ms=1, fb=3), S(c=.5, m=1, i=2.2, a=.05, d=2, s=1, r=.12, ms=1, l=5, fb=0)),
    P(S(m=1, i=2.2, a=.05, d=2, s=2, r=.12, ma=.03, ms=2, fb=6, vib=1)),
    reed(2, 2.4, fb=4, a=.02),
    # tuned percussion
    bell(6, 9, .8, 1.2, .3),
    short(9, 2.0, .35, .12, fb=2),
    P(S(c=1, m=4, i=1.4, d=1.6, md=.4, r=.6), S(c=2, m=5, i=1.0, d=1, md=.3, r=.5, l=4, cent=8)),
    short(5, 1.5, .12, .03, fb=4),
    P(S(c=.5, m=1, i=1.8, d=.7, md=.12, fb=3, r=.4)),
    P(S(c=.5, m=.5, i=1.8, d=1, md=.25, r=.5)),
    P(S(c=.5, m=1, i=2.8, d=.8, md=.3, fb=5, r=.4)),
    P(S(c=5, m=8, i=6, a=1.2, d=2, r=.08, ma=.4, md=9, fb=7)),
    # noises
    P(S(c=3, m=9, i=4, d=.12, md=.08, fb=7, r=.06, l=4)),
    P(S(c=2, m=7, i=5, a=.08, d=.35, md=2, fb=7, r=.15, l=5)),
    P(S(c=.5, m=12, i=12, a=.9, d=3, s=5, r=1.2, ms=0, fb=7, trem=1, l=4), note=-12),
    P(S(c=8, m=1, i=1.5, a=.01, d=.25, md=.4, fb=2, r=.1, vib=1), S(c=9, m=2, i=1, a=.03, d=.3, md=.3, l=3, r=.1, vib=1)),
    P(S(c=4, m=12, i=.6, d=1, s=0, ms=0, r=.05, trem=1), S(c=5, m=9, i=.5, d=1, s=0, ms=0, r=.05, l=2, trem=1)),
    P(S(c=.5, m=3, i=11, a=.08, d=3, s=0, ms=0, r=.6, fb=7, trem=1), note=-12),
    P(S(c=5, m=12, i=14, a=.5, d=3, s=2, r=1.2, ms=0, fb=7, trem=1, l=5)),
    P(S(c=.5, m=5, i=14, d=1.6, md=2.5, fb=7, r=1), S(c=.5, m=1, i=3, d=1.2, md=.3, r=.8, l=1), note=-12),
]
assert len(MELODIC) == 128


def noise(c, m, i, d, note, l=0, **k):
    return S(c=c, m=m, i=i, d=d, md=k.pop("md", d * 2), fb=7, r=k.pop("r", d), l=l, ks=0, **k), note


def drum(*stacks, note):
    return P(*stacks, note=note)


def skin(note, d, i=1.6, noisy=16):
    """A tom: a tone whose brightness goes at once, with a little noise at the start"""
    return drum(S(c=1, m=1, i=i, d=d, md=.09, r=d, ks=0), S(c=3, m=7, i=5, d=.09, md=.2, fb=7, r=.09, l=noisy, ks=0), note=note)


def metal(note, d, i=7, c=5, m=8, **k):
    s, n = noise(c, m, i, d, note, **k)
    return drum(s, S(c=7, m=12, i=3, d=d * .7, md=d, r=d * .7, l=5, ks=0), note=n)


def click(c, m, i, d, note, md=.03, **k):
    return drum(S(c=c, m=m, i=i, d=d, md=md, r=d, ks=0, **k), note=note)


def agogo(note):
    return drum(S(c=2, m=3, i=1.3, d=.35, md=.2, r=.35, ks=0), S(c=3, m=5, i=.9, d=.3, md=.15, r=.3, l=5, ks=0), note=note)


DRUMS = {
    27: click(4, 1, 2.5, .15, 84, md=.1), 28: drum(*noise(2, 5, 4, .08, 60)[:1], note=60), 29: drum(*noise(3, 7, 4, .12, 66)[:1], note=66),
    30: drum(*noise(4, 7, 4, .12, 70)[:1], note=70), 31: click(5, 3, 1.5, .04, 74), 32: click(3, 7, 1.2, .03, 84), 33: click(3, 1, 1.2, .06, 84),
    34: bell(4, 7, .8, .8) | {"note": 84},
    35: drum(S(c=1, m=1, i=2.2, d=.42, md=.05, r=.42, ks=0), S(c=1, m=.5, i=5, d=.3, md=.03, r=.3, ks=0), note=31),
    36: drum(S(c=1, m=1, i=3.2, d=.36, md=.06, r=.36, ks=0), S(c=1, m=3, i=5, d=.28, md=.03, r=.28, fb=4, ks=0), note=34),
    37: click(3, 5, 2.0, .06, 72),
    38: drum(S(c=3, m=8, i=7, d=.24, md=.6, fb=7, r=.24, ks=0), S(c=1, m=1, i=1.6, d=.16, md=.05, r=.16, l=2, ks=0), note=55),
    39: drum(S(c=4, m=9, i=6, a=.012, d=.2, md=.5, fb=7, r=.2, ks=0), S(c=3, m=7, i=5, d=.05, md=.05, fb=7, r=.05, l=4, ks=0), note=65),
    40: drum(S(c=4, m=8, i=8, d=.2, md=.6, fb=7, r=.2, ks=0), S(c=1, m=1, i=2.2, d=.14, md=.06, r=.14, l=3, ks=0), note=58),
    41: skin(40, .5), 42: metal(82, .07, l=3), 43: skin(43, .48), 44: metal(80, .06, l=6), 45: skin(47, .45), 46: metal(82, .5, l=3),
    47: skin(50, .42), 48: skin(54, .4), 49: metal(76, 1.8, i=8, c=4, m=9), 50: skin(58, .37),
    51: drum(S(c=5, m=7, i=1.6, d=2.6, md=1.6, r=1.4, ks=0), S(c=7, m=12, i=5, d=1.3, md=1.6, fb=0, r=.7, l=8, ks=0), note=79),
    52: metal(72, 1.4, i=9, c=3, m=10), 53: drum(S(c=4, m=7, i=1.0, d=1.2, md=.7, r=1.2, ks=0), S(c=3, m=5, i=.7, d=1, md=.4, r=1, l=5, ks=0), note=82),
    54: metal(86, .16, i=5, c=6, m=9), 55: metal(80, .9, i=8), 56: drum(S(c=2, m=3, i=1.5, d=.25, md=.12, r=.25, ks=0), note=72),
    57: metal(74, 1.6, i=8, c=4, m=9), 58: drum(S(c=2, m=12, i=5, a=.004, d=.8, md=1, fb=6, r=.8, trem=1, ks=0), note=60),
    59: drum(S(c=5, m=7, i=1.4, d=1.2, md=.8, r=1.2, ks=0), S(c=7, m=12, i=4, d=.6, md=1, r=.6, l=9, ks=0), note=81),
    60: skin(72, .16, i=1.3), 61: skin(66, .2, i=1.3), 62: skin(70, .07, i=2), 63: skin(68, .24, i=1.6), 64: skin(62, .3, i=1.6),
    65: click(1, 3, 1.9, .22, 74, md=.08), 66: click(1, 3, 1.9, .25, 68, md=.08), 67: agogo(79), 68: agogo(74),
    69: drum(*noise(6, 9, 5, .07, 80, l=2, a=.015)[:1], note=80), 70: drum(*noise(7, 12, 5, .05, 82, l=2, a=.006)[:1], note=82),
    71: drum(S(c=4, m=1, i=.6, a=.01, d=.5, s=1, r=.05, ms=0, fb=3, vib=1, ks=0), note=74), 72: drum(S(c=4, m=1, i=.6, a=.01, d=.5, s=1, r=.06, ms=0, fb=3, vib=1, ks=0), note=72),
    73: drum(*noise(5, 8, 4, .06, 72, a=.004)[:1], note=72), 74: drum(*noise(5, 8, 4, .25, 72, a=.05)[:1], note=72),
    75: click(3, 5, .9, .08, 79), 76: click(1, 3, 1.4, .07, 81), 77: click(1, 3, 1.4, .09, 75),
    78: click(1, 2, 1.5, .1, 72, md=.1, a=.012), 79: click(1, 2, 1.5, .24, 67, md=.2, a=.012),
    80: drum(S(c=6, m=9, i=.7, d=.12, md=.1, r=.12, ks=0), note=84), 81: drum(S(c=6, m=9, i=.7, d=1.8, md=1.2, r=1.8, ks=0), note=84),
    82: drum(*noise(7, 10, 5, .09, 80, a=.01)[:1], note=80), 83: metal(88, .45, i=4, c=5, m=9), 84: bell(5, 8, .9, 1.4) | {"note": 86},
    85: click(3, 7, 1.2, .05, 77), 86: skin(38, .3, i=1.8), 87: skin(36, .8, i=1.8),
}

# ---------------------------------------------------------------------------------------------------------------------------------
clamp = lambda x, low, high: max(low, min(high, int(round(x))))


def index_level(i):
    """Attenuation in dB of a modulator whose full level turns the phase by 8 pi"""
    return OFF if i <= 0 else 20 * math.log10(8 * math.pi / i)


def opl_key_scale(key, ks):
    """What the chip adds to the rate, in quarters of a step, for the block and number that the library chooses for a key"""
    number, block = 440 * 2 ** ((key - 69) / 12) * 2 ** 20 / 49716, 0
    while number >= 1023.5:
        number, block = number / 2, block + 1
    code = 2 * block + (number >= 512)
    return code if ks else code >> 2


def opl_envelope(a, d, s, r, ks, key):
    """A decay of 96 dB takes 39.3 s at rate 1 and half as long at each next one, an attack 2.8 s. The key scale comes on top of it:
    where even the slowest rate is too fast because of it, do without. Returns the rates and the key scaling"""
    seconds = [d * 1.6, r * 1.6]
    rate = lambda full, wanted: 1 + math.log2(full / wanted) - opl_key_scale(key, ks) / 4
    if ks and min(rate(39.3, x) for x in seconds) < .5:
        return opl_envelope(a, d, s, r, 0, key)
    attack = 15 if a <= .002 else clamp(rate(2.83, a), 1, 14)
    decay, release = (clamp(rate(39.3, x), 1, 15) for x in seconds)
    return attack, decay, 15 if s >= 45 else clamp(s / 3, 0, 14), release, ks


def opl_operator(mult, level, a, d, s, r, x, softer, key):
    attack, decay, sustain, release, ks = opl_envelope(a, d, s, r, x["ks"], key)
    number = 0 if mult == .5 else mult
    return struct.pack("5B", x["trem"] << 7 | x["vib"] << 6 | 1 << 5 | ks << 4 | number,
                       (2 if softer else 0) << 6 | clamp(level / .75, 0, 63), attack << 4 | decay, sustain << 4 | release, 0)


def opl_instrument(p, measured, drum):
    x = p["stacks"]
    trim, on, off = measured
    key = p["note"] if drum else 60 + p["note"]
    voices = []
    for st in x:
        level = st["l"] + trim
        modulator = st["i"] + level if st["am"] else index_level(st["i"])
        voices.append(opl_operator(st["c"], level, st["a"], st["d"], st["s"], st["r"], st, False, key)
                      + opl_operator(st["m"], modulator, st["ma"], st["md"], st["ms"], st["mr"], st, st["vel"] and not st["am"] and st["ks"], key))
    two = len(x) == 2
    if not two:
        voices.append(bytes(10))
    fb = [st["fb"] << 1 | st["am"] for st in x] + [0]
    # one or two voices, the second one a "pseudo 4-operator": no 4-operator channels are needed
    return bytes(32) + struct.pack(">hhbbBBBB", 0 if drum else p["note"], 0 if drum else p["note"], 0, clamp(x[1]["cent"] / 1.5625, -127, 127) if two else 0,
                                   p["note"] if drum else 0, 3 if two else 0, fb[0], fb[1]) + voices[0] + voices[1] + struct.pack(">HH", on, off)


def opn_key_scale(key, ks):
    """What the chip adds to the rate, in quarters of a doubling"""
    number, block = 2 ** (key / 12) * 321.88557, 0
    while number >= 1023.75:
        number, block = number / 2, block + 1
    return (block << 2 | (number >= 896)) >> (3 - ks)


def opn_operator(mult, level, a, d, s, r, x, detune, key):
    # 96 dB take 50 ms at the rate 48 of 0 to 63 (measured on Gens), and twice as long 4 below. An attack takes about an eighth of it.
    # The release has steps of a factor of two only: rather a bit too long than too short
    rate = lambda seconds60: clamp((48 - 4 * math.log2(seconds60 * 1.6 / .05) - opn_key_scale(key, x["ks"])) / 2, 1, 31)
    attack = 31 if a <= .002 else rate(a * 8 / 1.6)
    sustain = 15 if s >= 45 else clamp(s / 3, 0, 14)
    release = clamp((48 - 4 * math.log2(r * 1.6 / .05) - opn_key_scale(key, x["ks"]) - 2.7) / 4, 1, 15)
    number = 0 if mult == .5 else mult
    fades = s >= 45
    return bytes([detune << 4 | number, clamp(level / .75, 0, 127), x["ks"] << 6 | attack, x["trem"] << 7 | rate(d),
                  rate(d) if fades else 0, sustain << 4 | release, 0])


def opn_instrument(p, measured, drum):
    x = list(p["stacks"])
    trim, on, off = measured
    key = p["note"] if drum else 60 + p["note"]
    alone = len(x) == 1
    noisy = x[0]["fb"] >= 6
    if alone:
        x.append(dict(x[0]))  # twice the same, a bit apart
    elif x[1]["fb"] >= 6 and x[0]["fb"] < 4:
        x.reverse()  # only the first modulator has feedback
    am = any(st["am"] for st in x)
    ops = []
    for n, st in enumerate(x):
        level = st["l"] + trim + (3 if alone and not noisy else 0)
        if alone and noisy and n == 1:
            level = OFF  # without feedback it would be a tone
        modulator = level + st["i"] if am else index_level(st["i"])
        detune = (1 if n == 0 else 5) if alone or st["cent"] or x[0]["cent"] else 0
        ops.append((opn_operator(st["m"], modulator, st["ma"], st["md"], st["ms"], st["mr"], st, 0, key),
                    opn_operator(st["c"], level, st["a"], st["d"], st["s"], st["r"], st, detune, key)))
    lfo = (2 if any(st["trem"] for st in x) else 0) << 4 | (2 if any(st["vib"] for st in x) else 0)
    algorithm = 7 if am else 4
    fb = x[0]["fb"]
    # registers go 1, 3, 2, 4, and 1 modulates 2, 3 modulates 4
    return bytes(32) + struct.pack(">hBBB", 0 if drum else p["note"], p["note"] if drum else 0, fb << 3 | algorithm, lfo) + \
        ops[0][0] + ops[1][0] + ops[0][1] + ops[1][1] + struct.pack(">HH", max(on, 1), off)


def make_bank(opn, measured):
    instrument = opn_instrument if opn else opl_instrument
    empty = bytes(69) if opn else bytes(39) + b"\4" + bytes(26)
    get = lambda key: measured.get(key, [0, 1000, 300])
    names = [b"Basic instruments", b"Basic drums"]
    body = b"".join(name.ljust(32, b"\0") + bytes(2) for name in names)
    body += b"".join(instrument(p, get(f"M{n}"), False) for n, p in enumerate(MELODIC))
    body += b"".join(instrument(DRUMS[n], get(f"P{n}"), True) if n in DRUMS else empty for n in range(128))
    if opn:
        return b"WOPN2-B2NK\0" + struct.pack("<H", 2) + struct.pack(">HHB", 1, 1, 8 | 3) + body
    return b"WOPL3-BANK\0" + struct.pack("<H", 3) + struct.pack(">HHBB", 1, 1, 0, 0) + body


def make_pak(files):
    head, offset = b"", 0
    for name, data in files:
        head += struct.pack(">II", len(data), offset) + name.encode() + b"\0"
        offset += len(data)
    return head + bytes(4) + gzip.compress(b"".join(data for _, data in files), 9, mtime=0)


if __name__ == "__main__":
    opn = sys.argv[1] == "opnplug"
    measured = HERE / "measured.json"
    measured = json.loads(measured.read_text())[sys.argv[1]] if measured.exists() else {}
    bank = make_bank(opn, measured)
    other = ("DMXOPN2 bank by Papiezak and Sneakernets", "DMXOPN2.wopn") if opn else ("DMXOPL3 bank by Sneakernets", "DMXOPL3.wopl")
    Path(sys.argv[2]).write_bytes(make_pak([("Basic FM instruments", bank), (other[0], (HERE / other[1]).read_bytes())]))
    if len(sys.argv) > 3:
        Path(sys.argv[3]).write_bytes(bank)
