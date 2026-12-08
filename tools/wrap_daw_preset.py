#!/usr/bin/env python3
"""Wrap a Synth1XPresetPrototype state for host discovery experiments."""
import argparse
from pathlib import Path
import plistlib
import struct

# The component ID in Synth1X's VST3 factory. A preset stores FUID's text form.
VST3_CLASS_ID = b"F2AEE70D00DE4F4E4241424153793158"


def vst3_preset(state):
    component = state + struct.pack("<I", 0)  # iPlug2's bypass state
    offset = 48
    return (struct.pack("<4sI32sQ", b"VST3", 1, VST3_CLASS_ID, offset + len(component))
            + component
            + struct.pack("<4sI4sQQ", b"List", 1, b"Comp", offset, len(component)))


def au_preset(name, state):
    # iPlug2 copies the ClassInfo name into a 64-byte buffer.
    name = name.encode("utf-8")[:63].decode("utf-8", errors="ignore")
    return plistlib.dumps({
        "version": 0,
        "type": int.from_bytes(b"aumu", "big"),
        "subtype": int.from_bytes(b"Sy1X", "big"),
        "manufacturer": int.from_bytes(b"BABA", "big"),
        "name": name,
        "data": state,
    })


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    if args.source.suffix != ".s1xpreset":
        parser.error("source must be a .s1xpreset file")
    state = args.source.read_bytes()
    if not state:
        parser.error("source preset is empty")
    if args.destination.suffix == ".vstpreset":
        data = vst3_preset(state)
    elif args.destination.suffix == ".aupreset":
        data = au_preset(args.destination.stem, state)
    else:
        parser.error("destination must end in .vstpreset or .aupreset")
    with args.destination.open("xb") as output:
        output.write(data)


if __name__ == "__main__":
    main()
