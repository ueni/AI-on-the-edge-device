# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""AI-on-the-edge-device as an ESPHome component.

Reads digital and analog meters with a camera and TFLite models. The models are built into the
firmware and can be replaced in the web interface (stored in the "models" flash partition or on the
SD card). The network (DHCP / static address, fallback address, DNS, NTP) is set there as well. The image related configuration (rotation, alignment markers, regions of interest,
post-processing) is done in the web interface at http://<device>/setup and stored on the device.
"""

import gzip
import json
from pathlib import Path
import struct
import subprocess

from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32, web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.const import CONF_FILE, CONF_ID, CONF_NAME, CONF_TRIGGER_ID, CONF_TYPE, CONF_VALUE
from esphome.core import CORE, HexInt

CODEOWNERS = []
DEPENDENCIES = ["esp32", "psram"]
AUTO_LOAD = ["json", "web_server_base", "camera"]
MULTI_CONF = False

CONF_AI_ON_THE_EDGE_ID = "ai_on_the_edge_id"
CONF_CAMERA_ID = "camera_id"
CONF_DIGIT_MODEL = "digit_model"
CONF_ANALOG_MODEL = "analog_model"
CONF_GOOD_THRESHOLD = "good_threshold"
CONF_TENSOR_ARENA_SIZE = "tensor_arena_size"
CONF_IMAGE_TIMEOUT = "image_timeout"
CONF_JPEG_QUALITY = "jpeg_quality"
CONF_METERS = "meters"
CONF_METER = "meter"
CONF_METER_ID = "meter_id"
CONF_ON_VALUE = "on_value"
CONF_RAW_DATA_ID = "raw_data_id"
CONF_DEFAULT_CONFIG = "default_config"
CONF_DEFAULT_MARKERS = "default_markers"
CONF_FLASH_LIGHT = "flash_light"
CONF_FLASH_BRIGHTNESS = "flash_brightness"
CONF_FLASH_TX_POWER = "flash_tx_power"
CONF_MODEL_STORAGE = "model_storage"
CONF_NETWORK = "network"
CONF_AP_SSID = "ap_ssid"
CONF_HOSTNAME = "hostname"
CONF_WIFI_SETUP_ID = "wifi_setup_id"
CONF_DNS1 = "dns1"
CONF_DNS2 = "dns2"
CONF_NTP_SERVERS = "ntp_servers"
CONF_X = "x"
CONF_Y = "y"

ai_on_the_edge_ns = cg.esphome_ns.namespace("ai_on_the_edge")
AiOnTheEdge = ai_on_the_edge_ns.class_("AiOnTheEdge", cg.PollingComponent)
WifiSetup = ai_on_the_edge_ns.class_("WifiSetup", cg.Component)
MeterNumber = ai_on_the_edge_ns.class_("MeterNumber")
ModelType = ai_on_the_edge_ns.enum("ModelType", is_class=True)
TriggerAction = ai_on_the_edge_ns.class_("TriggerAction", automation.Action)
SetPreviousValueAction = ai_on_the_edge_ns.class_(
    "SetPreviousValueAction", automation.Action
)
ValueTrigger = ai_on_the_edge_ns.class_("ValueTrigger", automation.Trigger.template())

ModelStorage = ai_on_the_edge_ns.enum("ModelStorage", is_class=True)
MODEL_STORAGES = {
    "none": ModelStorage.NONE,
    "flash": ModelStorage.FLASH,
    "sd_card": ModelStorage.SD_CARD,
}

# Defaults of the network settings of the web interface (used until they are changed there). The
# address always comes from DHCP: without an answer the WiFi component opens the access point
# (wifi: ap:) after its ap_timeout.
_REMOVED_NETWORK = (
    "removed: the address always comes from DHCP; without a DHCP server the device opens its access "
    "point (wifi: ap:) after ap_timeout. Own DNS servers: dns1, dns2"
)
NETWORK_SCHEMA = cv.Schema(
    {
        # own DNS servers instead of the ones from DHCP
        cv.Optional(CONF_DNS1): cv.ipv4address,
        cv.Optional(CONF_DNS2): cv.ipv4address,
        # empty: the servers of the sntp time source
        cv.Optional(CONF_NTP_SERVERS, default=[]): cv.All(
            cv.ensure_list(cv.domain), cv.Length(max=3)
        ),
        **{
            cv.Optional(key): cv.invalid(_REMOVED_NETWORK)
            for key in ("mode", "static_ip", "subnet", "gateway", "dhcp_fallback", "dhcp_timeout")
        },
    }
)


def _network_json(conf):
    out = {
        "dns1": str(conf[CONF_DNS1]) if CONF_DNS1 in conf else "",
        "dns2": str(conf[CONF_DNS2]) if CONF_DNS2 in conf else "",
        "dhcp_dns_override": CONF_DNS1 in conf,
        "ntp": list(conf[CONF_NTP_SERVERS]),
    }
    return json.dumps(out, separators=(",", ":"))


def _validate_models(config):
    if config[CONF_MODEL_STORAGE] == "none" and not (
        CONF_DIGIT_MODEL in config or CONF_ANALOG_MODEL in config
    ):
        raise cv.Invalid(
            "Without model_storage at least one of digit_model and analog_model is required"
        )
    return config


MODEL_TYPES = {
    "auto": ModelType.AUTO,
    "analog": ModelType.ANALOG,
    "analog100": ModelType.ANALOG100,
    "digit": ModelType.DIGIT,
    "digit_hybrid10": ModelType.DIGIT_HYBRID10,
    "digit100": ModelType.DIGIT100,
}


def _model_schema(default_threshold):
    return cv.Schema(
        {
            cv.Required(CONF_FILE): cv.file_,
            cv.Optional(CONF_TYPE, default="auto"): cv.enum(MODEL_TYPES, lower=True),
            cv.Optional(CONF_GOOD_THRESHOLD, default=default_threshold): cv.float_range(
                min=0.0, max=1.0
            ),
            cv.GenerateID(CONF_RAW_DATA_ID): cv.declare_id(cg.uint8),
        }
    )


def _byte_size(value):
    """Accept a plain number of bytes or a size like 800kB / 1MB."""
    if isinstance(value, int):
        size = value
    else:
        text = str(value).strip().lower().replace(" ", "")
        factor = 1
        for suffix, mult in (("kib", 1024), ("kb", 1024), ("k", 1024), ("mib", 1 << 20), ("mb", 1 << 20), ("m", 1 << 20), ("b", 1)):
            if text.endswith(suffix):
                text = text[: -len(suffix)]
                factor = mult
                break
        try:
            size = int(float(text) * factor)
        except ValueError as err:
            raise cv.Invalid(f"Invalid size: {value}") from err
    if not 32 * 1024 <= size <= 4 * 1024 * 1024:
        raise cv.Invalid("Size must be between 32kB and 4MB")
    return size


def _validate_unique_meter_names(meters):
    names = [m[CONF_NAME] for m in meters]
    if len(names) != len(set(names)):
        raise cv.Invalid("Meter names must be unique")
    return meters


METER_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(MeterNumber),
        cv.Required(CONF_NAME): cv.All(cv.string_strict, cv.Length(min=1, max=32)),
    }
)

def _json_config(value):
    """JSON text, or the same as YAML mapping (e.g. from !include of a .json file)."""
    if isinstance(value, dict):
        data = value
    else:
        value = cv.string_strict(value)
        try:
            data = json.loads(value)
        except ValueError as err:
            raise cv.Invalid(f"Invalid JSON: {err}") from err
    if not isinstance(data, dict):
        raise cv.Invalid("The configuration must be a JSON object")
    return json.dumps(data, separators=(",", ":"))


MARKER_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_FILE): cv.file_,
        cv.Required(CONF_X): cv.int_range(min=0, max=4095),
        cv.Required(CONF_Y): cv.int_range(min=0, max=4095),
    }
)


def _marker_blob(config):
    """Marker as stored on the device: uint16 x, y, w, h (little endian) + RGB data."""
    from PIL import Image

    path = CORE.relative_config_path(config[CONF_FILE])
    with Image.open(path) as img:
        rgb = img.convert("RGB")
        if rgb.width > 128 or rgb.height > 128:
            raise cv.Invalid(f"{path}: markers can be at most 128x128 pixels")
        header = struct.pack("<4H", config[CONF_X], config[CONF_Y], rgb.width, rgb.height)
        return header + rgb.tobytes()


def _expanded_len(value):
    """Length after {name} (the device name) and {mac} (6 hex digits) are filled in."""
    return len(value.replace("{name}", CORE.name or "").replace("{mac}", "000000").encode())


def _ap_ssid(value):
    value = cv.string_strict(value)
    if not 0 < _expanded_len(value) <= 32:
        raise cv.Invalid("The access point name needs 1 to 32 characters ({mac} counts 6)")
    return value


def _hostname(value):
    value = cv.string_strict(value)
    plain = value.replace("{name}", "").replace("{mac}", "")
    if not all(c.islower() or c.isdigit() or c == "-" for c in plain):
        raise cv.Invalid("The host name may contain a-z, 0-9, '-', {name} and {mac}")
    if not 0 < _expanded_len(value) <= 31:
        raise cv.Invalid("The host name needs 1 to 31 characters ({mac} counts 6)")
    return value


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(AiOnTheEdge),
            # esp32_camera or sim_camera (any camera::Camera, checked by the C++ compiler)
            cv.Required(CONF_CAMERA_ID): cv.use_id(cg.EntityBase),
            # Light switched on while a picture is taken; brightness and wait time are set in the
            # web interface (expert mode). Only with an esp32_camera.
            cv.Optional(CONF_FLASH_LIGHT): cv.use_id(cg.EntityBase),
            cv.Optional(CONF_FLASH_BRIGHTNESS, default="50%"): cv.percentage,
            # WiFi transmit power while the flash light is on: LED and transmit bursts together
            # trip the brownout detector on weak supplies. 0dBm: unchanged.
            cv.Optional(CONF_FLASH_TX_POWER, default="8.5dBm"): cv.All(
                cv.decibel, cv.float_range(min=0, max=20.5)
            ),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(
                web_server_base.WebServerBase
            ),
            cv.Optional(CONF_DIGIT_MODEL): _model_schema(0.5),
            cv.Optional(CONF_ANALOG_MODEL): _model_schema(0.0),
            # Models uploaded in the web interface: "flash" needs a data partition named "models"
            # (see partitions-4mb-models.csv), "sd_card" uses the SD card slot in 1-bit mode.
            cv.Optional(CONF_MODEL_STORAGE, default="flash"): cv.one_of(
                *MODEL_STORAGES, lower=True
            ),
            cv.Optional(CONF_NETWORK, default={}): NETWORK_SCHEMA,
            # Access point for the first setup (WiFi in the web interface) and default host name
            # (changeable in the web interface); {name}: name of the device, {mac}: last 3 bytes
            # of the MAC address
            cv.GenerateID(CONF_WIFI_SETUP_ID): cv.declare_id(WifiSetup),
            cv.Optional(CONF_AP_SSID, default="{name}-{mac}"): _ap_ssid,
            cv.Optional(CONF_HOSTNAME, default="{name}-{mac}"): _hostname,
            cv.Optional(CONF_TENSOR_ARENA_SIZE, default="800kB"): _byte_size,
            cv.Optional(CONF_IMAGE_TIMEOUT, default="20s"): cv.positive_time_period_milliseconds,
            # no effect any more: the web interface draws the aligned picture itself (kept for old configs)
            cv.Optional(CONF_JPEG_QUALITY): cv.int_range(min=10, max=100),
            cv.Required(CONF_METERS): cv.All(
                cv.ensure_list(METER_SCHEMA),
                cv.Length(min=1),
                _validate_unique_meter_names,
            ),
            # Used while the device has no stored configuration (web interface format, JSON)
            cv.Optional(CONF_DEFAULT_CONFIG): _json_config,
            cv.Optional(CONF_DEFAULT_MARKERS): cv.All(
                cv.ensure_list(MARKER_SCHEMA), cv.Length(max=2)
            ),
            cv.Optional(CONF_ON_VALUE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ValueTrigger)}
            ),
        }
    ).extend(cv.polling_component_schema("5min")),
    _validate_models,
)


def _model_data(config):
    path = Path(CORE.relative_config_path(config[CONF_FILE]))
    data = path.read_bytes()
    # TFLite flatbuffer identifier at offset 4
    if len(data) < 8 or data[4:8] != b"TFL3":
        raise cv.Invalid(f"{path} is not a TFLite model")
    return data


async def _add_model(var, config, setter):
    data = _model_data(config)
    arr = cg.progmem_array(config[CONF_RAW_DATA_ID], [HexInt(x) for x in data], align=16)
    cg.add(
        getattr(var, setter)(
            arr,
            len(data),
            config[CONF_TYPE],
            config[CONF_GOOD_THRESHOLD],
            Path(config[CONF_FILE]).name,
        )
    )


def _is_esp32_camera(camera_id, full_config=None):
    conf = (full_config if full_config is not None else CORE.config).get("esp32_camera")
    return conf is not None and str(conf[CONF_ID]) == str(camera_id)


def _validate_flash(config):
    full = fv.full_config.get()
    if CONF_FLASH_LIGHT in config and not _is_esp32_camera(config[CONF_CAMERA_ID], full):
        raise cv.Invalid("flash_light needs an esp32_camera as camera_id")
    wifi_conf = full.get("wifi")
    if wifi_conf is not None and "ap" not in wifi_conf:
        raise cv.Invalid(
            "The WiFi setup in the web interface needs an access point: add 'ap:' to 'wifi:' "
            "(and 'captive_portal:', so that phones open the setup by themselves)"
        )
    return config


FINAL_VALIDATE_SCHEMA = _validate_flash


def _git_hash():
    """Short commit hash of the checkout this component comes from ("-dirty" with local changes)."""
    git = ["git", "-c", "safe.directory=*", "-C", str(Path(__file__).parent)]
    try:
        head = subprocess.run([*git, "rev-parse", "--short=7", "HEAD"], capture_output=True, text=True, timeout=10)
        if head.returncode != 0:
            return ""
        dirty = subprocess.run([*git, "status", "--porcelain", "--untracked-files=no"], capture_output=True, text=True, timeout=10)
        return head.stdout.strip() + ("-dirty" if dirty.stdout.strip() else "")
    except (OSError, subprocess.SubprocessError):
        return ""


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    # version: esphome: project: version, plus the commit (web interface, Home Assistant)
    if git_hash := _git_hash():
        cg.add_define("AIOTE_GIT_HASH", git_hash)

    cam = await cg.get_variable(config[CONF_CAMERA_ID])
    cg.add(var.set_camera(cam))
    if _is_esp32_camera(config[CONF_CAMERA_ID]):
        # camera settings in the web interface, flash and capture delay via the capture callback
        cg.add_define("AIOTE_ESP32_CAMERA")
        cg.add_define("USE_ESP32_CAMERA_CAPTURE")
        # Espressif's optimized JPEG decoder for the camera picture (about twice as fast)
        esp32.add_idf_component(name="espressif/esp_new_jpeg", ref="*")
        cg.add_define("AIOTE_NEW_JPEG")
        cg.add(var.set_esp32_camera(cam))
        # weakest drive on the camera clock pin (its edges disturbed WiFi)
        extclk = CORE.config["esp32_camera"].get("external_clock")
        if extclk is not None:
            cg.add(var.set_camera_xclk_pin(extclk["pin"]))
        if CONF_FLASH_LIGHT in config:
            cg.add_define("AIOTE_FLASH_LIGHT")
            cg.add(var.set_flash_light(await cg.get_variable(config[CONF_FLASH_LIGHT])))
            cg.add(var.set_flash_brightness(config[CONF_FLASH_BRIGHTNESS]))
            cg.add(var.set_flash_tx_power(config[CONF_FLASH_TX_POWER]))
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    cg.add(var.set_web_server(base))

    # Web interface
    # gzip (served with Content-Encoding: gzip), mtime 0 for reproducible builds
    page = gzip.compress(
        (Path(__file__).parent / "web" / "index.html").read_bytes(), 9, mtime=0
    )
    page_id = cv.declare_id(cg.uint8)("ai_on_the_edge_web_page")
    page_arr = cg.progmem_array(page_id, [HexInt(x) for x in page])
    cg.add(var.set_web_page(page_arr, len(page)))

    if CONF_DIGIT_MODEL in config:
        await _add_model(var, config[CONF_DIGIT_MODEL], "set_digit_model")
    if CONF_ANALOG_MODEL in config:
        await _add_model(var, config[CONF_ANALOG_MODEL], "set_analog_model")

    storage = config[CONF_MODEL_STORAGE]
    cg.add(var.set_model_storage(MODEL_STORAGES[storage]))
    if storage == "sd_card":
        cg.add_define("AIOTE_SD_CARD")
        for comp in ("fatfs", "sdmmc", "esp_driver_sdmmc", "wear_levelling"):
            esp32.include_builtin_idf_component(comp)
        # mkdir/rename/unlink on the card (ESPHome builds without them); file names stay 8.3
        esp32.add_idf_sdkconfig_option("CONFIG_VFS_SUPPORT_DIR", True)
    cg.add(var.set_network_defaults(_network_json(config[CONF_NETWORK])))
    # the last log lines at /setup/log (no serial cable needed)
    if "logger" in CORE.config:
        from esphome.components.logger import request_log_listener

        request_log_listener()
        cg.add(var.start_log_buffer(16 * 1024))
    if "wifi" in CORE.config:
        from esphome.components import wifi

        # WiFi network and access point in the web interface; runs before the WiFi component
        setup = cg.new_Pvariable(config[CONF_WIFI_SETUP_ID])
        await cg.register_component(setup, {})
        cg.add(setup.set_parent(var))
        cg.add(setup.set_web_base(base))
        cg.add(setup.set_ap_ssid(config[CONF_AP_SSID]))
        cg.add(setup.set_hostname(config[CONF_HOSTNAME]))
        # the access point opens after ap_timeout without a connection (also without a DHCP answer)
        ap = CORE.config["wifi"].get("ap")
        cg.add(setup.set_ap_timeout_s(ap[wifi.CONF_AP_TIMEOUT].total_seconds if ap else 0))
        cg.add(var.set_wifi_setup(setup))
        # the network list stays available after connecting
        wifi.request_wifi_scan_results()
        wifi.request_wifi_scan_results_lock()
    # lwIP keeps only 1 NTP server by default (the further servers of sntp were dropped)
    esp32.add_idf_sdkconfig_option("CONFIG_LWIP_SNTP_MAX_SERVERS", 3)
    # CPU clock switchable in the web interface (power management with a fixed frequency)
    esp32.add_idf_sdkconfig_option("CONFIG_PM_ENABLE", True)

    cg.add(var.set_tensor_arena_size(config[CONF_TENSOR_ARENA_SIZE]))
    cg.add(var.set_image_timeout(config[CONF_IMAGE_TIMEOUT]))

    if CONF_DEFAULT_CONFIG in config:
        cg.add(var.set_default_config(config[CONF_DEFAULT_CONFIG]))
    for i, marker in enumerate(config.get(CONF_DEFAULT_MARKERS, [])):
        blob = _marker_blob(marker)
        arr_id = cv.declare_id(cg.uint8)(f"ai_on_the_edge_default_marker_{i}")
        arr = cg.progmem_array(arr_id, [HexInt(x) for x in blob])
        cg.add(var.set_default_marker(i, arr, len(blob)))

    for meter in config[CONF_METERS]:
        m = cg.new_Pvariable(meter[CONF_ID], meter[CONF_NAME])
        cg.add(var.add_number(m))

    for conf in config.get(CONF_ON_VALUE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    # JPEG decoder/encoder (img_converters) of esp32-camera, also with a simulated camera
    esp32.add_idf_component(name="espressif/esp32-camera", ref="2.1.7")

    # TensorFlow Lite for Microcontrollers (same versions as micro_wake_word)
    esp32.add_idf_component(name="espressif/esp-tflite-micro", ref="1.4.1")
    esp32.add_idf_component(name="espressif/esp-nn", ref="1.5.0")
    cg.add_build_flag("-DTF_LITE_STATIC_MEMORY")
    cg.add_build_flag("-DTF_LITE_DISABLE_X86_NEON")
    cg.add_build_flag("-DESP_NN")


# ---------------------------------------------------------------------------------------------
# Actions
# ---------------------------------------------------------------------------------------------

TRIGGER_SCHEMA = automation.maybe_simple_id({cv.GenerateID(): cv.use_id(AiOnTheEdge)})


@automation.register_action(
    "ai_on_the_edge.trigger", TriggerAction, TRIGGER_SCHEMA, synchronous=True
)
async def trigger_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


SET_PREVIOUS_VALUE_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.use_id(AiOnTheEdge),
        cv.Required(CONF_METER): cv.templatable(cv.string),
        cv.Required(CONF_VALUE): cv.templatable(cv.float_),
    }
)


@automation.register_action(
    "ai_on_the_edge.set_previous_value",
    SetPreviousValueAction,
    SET_PREVIOUS_VALUE_SCHEMA,
    synchronous=True,
)
async def set_previous_value_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    meter = await cg.templatable(config[CONF_METER], args, cg.std_string)
    cg.add(var.set_number(meter))
    value = await cg.templatable(config[CONF_VALUE], args, cg.double)
    cg.add(var.set_value(value))
    return var
