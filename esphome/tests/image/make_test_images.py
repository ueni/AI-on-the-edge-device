# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Create raw RGB test images for test_image.cpp from the reference picture of the original firmware.

Usage: make_test_images.py <data dir: reference.jpg, ref0_org.jpg, ref1_org.jpg> <output dir>
"""

import sys
from pathlib import Path

from PIL import Image

src, out = Path(sys.argv[1]), Path(sys.argv[2])
ref = Image.open(src / "reference.jpg").convert("RGB")


def save(img: Image.Image, name: str) -> None:
    (out / f"{name}.rgb").write_bytes(img.tobytes())
    (out / f"{name}.size").write_text(f"{img.width} {img.height}")


save(ref, "reference")
# ref*_org.jpg are the unprocessed cut-outs of reference.jpg (at 119,273 and 456,138)
save(Image.open(src / "ref0_org.jpg").convert("RGB"), "marker0")
save(Image.open(src / "ref1_org.jpg").convert("RGB"), "marker1")

# The meter moved: shifted by (7, -5) pixels and rotated by 1.5 degrees around the image center.
moved = ref.rotate(1.5, resample=Image.BILINEAR, center=(320, 240), fillcolor=(255, 255, 255))
moved = moved.transform(moved.size, Image.AFFINE, (1, 0, -7, 0, 1, 5), fillcolor=(255, 255, 255))
save(moved, "moved")
