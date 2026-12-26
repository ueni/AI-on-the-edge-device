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

from . import CONF_AI_ON_THE_EDGE_ID, CONF_METER_ID, AiOnTheEdge, MeterNumber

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
                state_class=STATE_CLASS_TOTAL_INCREASING,
                icon="mdi:counter",
            ),
            cv.Optional(CONF_RATE): sensor.sensor_schema(
                state_class=STATE_CLASS_MEASUREMENT,
                icon="mdi:speedometer",
                accuracy_decimals=4,
            ),
            cv.Optional(CONF_CHANGE): sensor.sensor_schema(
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
