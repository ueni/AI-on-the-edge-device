#!/usr/bin/env python3
"""Image of the "models" partition with the default models, for the first flash over USB.

The models are not built into the firmware (it would not fit with -O2 any more); they live in
the "models" partition, where the web interface also stores uploaded ones. This writes that
partition in the layout of model_store.cpp: the digit slot at 0, the analog slot in the last
192 kB, each with a 64-byte header (header sector of 4 kB) followed by the model.

    tools/models_image.py OUT.bin DIGIT.tflite ANALOG.tflite [--size 0x80000]

Flash it at the offset of the partition (partitions-4mb-models.csv: 0x380000), or merge it into
the factory image:  esptool merge-bin -o full.bin 0x0 firmware.factory.bin 0x380000 OUT.bin
"""

import argparse
import struct
import sys
import zlib
from pathlib import Path

SECTOR = 0x1000
ANALOG_SLOT_SIZE = 0x30000
MAGIC = b"AIMD"
VERSION = 1
# as ModelType in the firmware / MODEL_TYPES in the web page
TYPES = {2: 1, 10: 4, 11: 3}


def inspect(data: bytes):
    """Input size, outputs and type of a TFLite model (as inspectModel() of the web page)."""
    if len(data) < 16 or data[4:8] != b"TFL3":
        raise ValueError("not a TensorFlow Lite model")

    def u32(o):
        return struct.unpack_from("<I", data, o)[0]

    def table(o):
        vt = o - struct.unpack_from("<i", data, o)[0]
        return o, vt, struct.unpack_from("<H", data, vt)[0]

    def field(tb, i):
        t, vt, vs = tb
        f = 4 + 2 * i
        return struct.unpack_from("<H", data, vt + f)[0] if f < vs else 0

    def ref(tb, i):
        f = field(tb, i)
        return tb[0] + f + u32(tb[0] + f) if f else 0

    def vec(o):
        return (u32(o), o + 4) if o else (0, 0)

    def tables(o):
        n, at = vec(o)
        return [table(at + 4 * k + u32(at + 4 * k)) for k in range(n)]

    def ints(o):
        n, at = vec(o)
        return [struct.unpack_from("<i", data, at + 4 * k)[0] for k in range(n)]

    model = table(u32(0))
    sg = tables(ref(model, 2))[0]
    tensors = tables(ref(sg, 0))
    in_shape = ints(ref(tensors[ints(ref(sg, 1))[0]], 0))
    out_shape = ints(ref(tensors[ints(ref(sg, 2))[0]], 0))
    _, height, width, channels = in_shape
    outputs = out_shape[1] if len(out_shape) > 1 else 0
    mtype = TYPES.get(outputs) or (2 if width == 32 and height == 32 else 5 if outputs == 100 else 0)
    if channels != 3 or not mtype:
        raise ValueError(f"not a digit or dial model ({channels} channels, {outputs} outputs)")
    return width, height, channels, outputs, mtype


def header(slot: int, name: str, data: bytes) -> bytes:
    width, height, channels, outputs, mtype = inspect(data)
    if (mtype <= 2) != (slot == 1):
        raise ValueError(f"{name}: wrong slot (a {'dial' if mtype <= 2 else 'digit'} model)")
    hdr = MAGIC + struct.pack("<HBBII4H", VERSION, slot, mtype, len(data), zlib.crc32(data) & 0xFFFFFFFF,
                              width, height, channels, outputs)
    hdr += name.encode()[:39].ljust(40, b"\0")
    assert len(hdr) == 64
    return hdr


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("digit")
    ap.add_argument("analog")
    ap.add_argument("--size", default="0x80000", help="partition size (default 0x80000)")
    a = ap.parse_args()
    total = int(a.size, 0) & ~(SECTOR - 1)
    analog_size = min(ANALOG_SLOT_SIZE, (total // 2) & ~(SECTOR - 1))
    slots = [(0, total - analog_size), (total - analog_size, analog_size)]
    image = bytearray(b"\xff" * total)  # erased flash
    for slot, path in enumerate((a.digit, a.analog)):
        data = Path(path).read_bytes()
        offset, size = slots[slot]
        if SECTOR + len(data) > size:
            sys.exit(f"{path}: {len(data)} bytes, the slot holds {size - SECTOR}")
        image[offset:offset + 64] = header(slot, Path(path).name, data)
        image[offset + SECTOR:offset + SECTOR + len(data)] = data
        print(f"slot {slot}: {Path(path).name} ({len(data)} bytes)")
    Path(a.out).write_bytes(image)


if __name__ == "__main__":
    main()
