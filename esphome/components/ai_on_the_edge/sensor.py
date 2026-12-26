# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_DURATION,
    CONF_VALUE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_SECOND,
)

from esphome.core import CORE
from esphome.core.entity_helpers import (
    register_device_class,
    register_icon,
    register_unit_of_measurement,
)

from . import CONF_AI_ON_THE_EDGE_ID, CONF_METER_ID, AiOnTheEdge, MeterNumber, ai_on_the_edge_ns

MeterSensor = ai_on_the_edge_ns.class_("MeterSensor", sensor.Sensor)

# Meter types to choose from in the web interface (Device > Home Assistant): key, device class,
# unit, unit of the rate (per minute), icon. The web interface has a label per key; append only
# (the choice is stored as the position).
METER_TYPES = [
    ("water_m3", "water", "m³", "m³/min", "mdi:water"),
    ("water_l", "water", "L", "L/min", "mdi:water"),
    ("gas_m3", "gas", "m³", "m³/min", "mdi:fire"),
    ("electricity_kwh", "energy", "kWh", "kWh/min", "mdi:flash"),
    ("heat_kwh", "energy", "kWh", "kWh/min", "mdi:radiator"),
    ("heat_mwh", "energy", "MWh", "MWh/min", "mdi:radiator"),
    ("other", "", "", "", "mdi:counter"),
]
_KEY_TYPES_DONE = "ai_on_the_edge_meter_types"


def _register_meter_types(hub):
    if CORE.data.get(_KEY_TYPES_DONE):
        return
    CORE.data[_KEY_TYPES_DONE] = True
    # the fields MeterSensor writes exist only with these
    cg.add_define("USE_ENTITY_DEVICE_CLASS")
    cg.add_define("USE_ENTITY_UNIT_OF_MEASUREMENT")
    cg.add_define("USE_ENTITY_ICON")
    for key, device_class, unit, rate_unit, icon in METER_TYPES:
        cg.add(
            hub.add_meter_type(
                key,
                register_device_class(device_class),
                register_unit_of_measurement(unit),
                register_unit_of_measurement(rate_unit),
                register_icon(icon),
            )
        )

DEPENDENCIES = ["ai_on_the_edge"]

CONF_RATE = "rate"
CONF_CHANGE = "change"

def _require_meter_id(config):
    if any(k in config for k in (CONF_VALUE, CONF_RATE, CONF_CHANGE)) and CONF_METER_ID not in config:
        raise cv.Invalid(f"'{CONF_METER_ID}' is required for the meter entities")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_AI_ON_THE_EDGE_ID): cv.use_id(AiOnTheEdge),
            cv.Optional(CONF_METER_ID): cv.use_id(MeterNumber),
            cv.Optional(CONF_VALUE): sensor.sensor_schema(
                MeterSensor,
                state_class=STATE_CLASS_TOTAL_INCREASING,
                icon="mdi:counter",
            ),
            cv.Optional(CONF_RATE): sensor.sensor_schema(
                MeterSensor,
                state_class=STATE_CLASS_MEASUREMENT,
                icon="mdi:speedometer",
                accuracy_decimals=4,
            ),
            cv.Optional(CONF_CHANGE): sensor.sensor_schema(
                MeterSensor,
                state_class=STATE_CLASS_MEASUREMENT,
                icon="mdi:delta",
                accuracy_decimals=4,
            ),
            cv.Optional(CONF_DURATION): sensor.sensor_schema(
                unit_of_measurement=UNIT_SECOND,
                accuracy_decimals=1,
                state_class=STATE_CLASS_MEASUREMENT,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
                icon="mdi:timer-outline",
            ),
        }
    ),
    _require_meter_id,
    cv.has_at_least_one_key(CONF_VALUE, CONF_RATE, CONF_CHANGE, CONF_DURATION),
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_AI_ON_THE_EDGE_ID])
    meter_keys = (CONF_VALUE, CONF_RATE, CONF_CHANGE)
    if any(k in config for k in meter_keys):
        meter = await cg.get_variable(config[CONF_METER_ID])
        _register_meter_types(hub)
        for key, setter in (
            (CONF_VALUE, "set_value_sensor"),
            (CONF_RATE, "set_rate_sensor"),
            (CONF_CHANGE, "set_change_sensor"),
        ):
            if key in config:
                sens = await sensor.new_sensor(config[key])
                cg.add(getattr(meter, setter)(sens))
    if CONF_DURATION in config:
        sens = await sensor.new_sensor(config[CONF_DURATION])
        cg.add(hub.set_duration_sensor(sens))
