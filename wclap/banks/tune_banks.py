#!/usr/bin/env python3
"""Writes measured.json: tune_banks.py <measure for ADLplug> <measure for OPNplug>, both built from measure.cpp and the plugin's sources."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import make_banks

# Measured over a tenth of a second, sounds shorter than that seem softer than they are measured
SHORT = {12: 1.5, 13: 4, 28: 4, 45: 1, 113: 2, 115: 6, 121: 2, 123: 1}
QUIET = {42: -39, 44: -41, 46: -36, 49: -34, 51: -36, 52: -34, 53: -36, 55: -35, 57: -34, 59: -36, 54: -37, 69: -40, 70: -42, 71: -35, 72: -35, 80: -38, 81: -37, 82: -40, 83: -38, 84: -37}
result = {}
for name, tool, emulator, offset in (("adlplug", sys.argv[1], 2, 0), ("opnplug", sys.argv[2], 2, -3)):
    measured = {}
    for _ in range(3):
        with tempfile.NamedTemporaryFile() as file:
            Path(file.name).write_bytes(make_banks.make_bank(name == "opnplug", measured))
            lines = subprocess.run([tool, file.name, str(emulator)], check=True, capture_output=True, text=True).stdout.split("\n")
        for key, on, off, loudness in (line.split() for line in lines if line):
            target = -30 + offset + SHORT.get(int(key[1:]), 0) if key[0] == "M" else QUIET.get(int(key[1:]), -33) # the OPN2's drums cannot be louder
            trim = measured.get(key, [0])[0] + float(loudness) - target
            measured[key] = [round(max(0, trim) / .75) * .75, int(on), int(off)]
    result[name] = measured
Path(__file__).with_name("measured.json").write_text("{" + ",\n".join(
    f'"{name}": {{\n' + ",\n".join(f'"{key}": {json.dumps(value)}' for key, value in values.items()) + "}" for name, values in result.items()) + "}\n")
