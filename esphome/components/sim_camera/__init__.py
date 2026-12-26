# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""Simulated camera for the QEMU emulation: delivers JPEG files built into the firmware.

Each requested picture is the next file of the list, so a sequence of pictures (e.g. a meter
moving on) can be simulated.
"""

from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import CORE, HexInt
from esphome.core.entity_helpers import setup_entity

DEPENDENCIES = ["esp32"]
AUTO_LOAD = ["camera"]

CONF_IMAGES = "images"
CONF_DELAY = "delay"

camera_ns = cg.esphome_ns.namespace("camera")
Camera = camera_ns.class_("Camera", cg.Component, cg.EntityBase)
sim_camera_ns = cg.esphome_ns.namespace("sim_camera")
SimCamera = sim_camera_ns.class_("SimCamera", Camera)


def _jpeg_file(value):
    path = cv.file_(value)
    data = Path(CORE.relative_config_path(path)).read_bytes()
    if data[:2] != b"\xff\xd8":
        raise cv.Invalid(f"{value} is not a JPEG file")
    return path


CONFIG_SCHEMA = cv.ENTITY_BASE_SCHEMA.extend(
    {
        cv.GenerateID(): cv.declare_id(SimCamera),
        cv.Required(CONF_IMAGES): cv.All(cv.ensure_list(_jpeg_file), cv.Length(min=1)),
        cv.Optional(CONF_DELAY, default="200ms"): cv.positive_time_period_milliseconds,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    cg.add_define("USE_CAMERA")
    var = cg.new_Pvariable(config[CONF_ID])
    await setup_entity(var, config, "camera")
    await cg.register_component(var, config)
    cg.add(var.set_delay(config[CONF_DELAY]))
    for i, path in enumerate(config[CONF_IMAGES]):
        data = Path(CORE.relative_config_path(path)).read_bytes()
        arr_id = cv.declare_id(cg.uint8)(f"sim_camera_image_{i}")
        arr = cg.progmem_array(arr_id, [HexInt(x) for x in data])
        cg.add(var.add_image(arr, len(data)))
