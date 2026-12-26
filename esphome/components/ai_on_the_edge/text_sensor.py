# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_STATUS, CONF_VERSION, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_AI_ON_THE_EDGE_ID, CONF_METER_ID, AiOnTheEdge, MeterNumber

DEPENDENCIES = ["ai_on_the_edge"]

CONF_RAW = "raw"
CONF_ERROR = "error"

def _require_meter_id(config):
    if any(k in config for k in (CONF_RAW, CONF_ERROR)) and CONF_METER_ID not in config:
        raise cv.Invalid(f"'{CONF_METER_ID}' is required for the meter entities")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_AI_ON_THE_EDGE_ID): cv.use_id(AiOnTheEdge),
            cv.Optional(CONF_METER_ID): cv.use_id(MeterNumber),
            cv.Optional(CONF_RAW): text_sensor.text_sensor_schema(
                icon="mdi:numeric", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            ),
            cv.Optional(CONF_ERROR): text_sensor.text_sensor_schema(
                icon="mdi:alert-circle-outline",
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_STATUS): text_sensor.text_sensor_schema(
                icon="mdi:list-status", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            ),
            # firmware version with the commit, e.g. v1.0.0+abc1234
            cv.Optional(CONF_VERSION): text_sensor.text_sensor_schema(
                icon="mdi:new-box", entity_category=ENTITY_CATEGORY_DIAGNOSTIC
            ),
        }
    ),
    _require_meter_id,
    cv.has_at_least_one_key(CONF_RAW, CONF_ERROR, CONF_STATUS, CONF_VERSION),
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_AI_ON_THE_EDGE_ID])
    if CONF_RAW in config or CONF_ERROR in config:
        meter = await cg.get_variable(config[CONF_METER_ID])
        if CONF_RAW in config:
            sens = await text_sensor.new_text_sensor(config[CONF_RAW])
            cg.add(meter.set_raw_sensor(sens))
        if CONF_ERROR in config:
            sens = await text_sensor.new_text_sensor(config[CONF_ERROR])
            cg.add(meter.set_error_sensor(sens))
    if CONF_STATUS in config:
        sens = await text_sensor.new_text_sensor(config[CONF_STATUS])
        cg.add(hub.set_status_sensor(sens))
    if CONF_VERSION in config:
        sens = await text_sensor.new_text_sensor(config[CONF_VERSION])
        cg.add(hub.set_version_sensor(sens))
