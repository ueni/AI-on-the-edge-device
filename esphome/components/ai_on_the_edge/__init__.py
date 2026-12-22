"""AI-on-the-edge-device as an ESPHome component.

Reads digital and analog meters with a camera and TFLite models. The models are built into the
firmware, the image related configuration (rotation, alignment markers, regions of interest,
post-processing) is done in the web interface at http://<device>/aiote and stored on the device.
"""

from pathlib import Path

from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32, esp32_camera, web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.const import CONF_FILE, CONF_ID, CONF_NAME, CONF_TRIGGER_ID, CONF_TYPE, CONF_VALUE
from esphome.core import CORE, HexInt

CODEOWNERS = []
DEPENDENCIES = ["esp32", "esp32_camera", "psram"]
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

ai_on_the_edge_ns = cg.esphome_ns.namespace("ai_on_the_edge")
AiOnTheEdge = ai_on_the_edge_ns.class_("AiOnTheEdge", cg.PollingComponent)
MeterNumber = ai_on_the_edge_ns.class_("MeterNumber")
ModelType = ai_on_the_edge_ns.enum("ModelType", is_class=True)
TriggerAction = ai_on_the_edge_ns.class_("TriggerAction", automation.Action)
SetPreviousValueAction = ai_on_the_edge_ns.class_(
    "SetPreviousValueAction", automation.Action
)
ValueTrigger = ai_on_the_edge_ns.class_("ValueTrigger", automation.Trigger.template())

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

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(AiOnTheEdge),
            cv.GenerateID(CONF_CAMERA_ID): cv.use_id(esp32_camera.ESP32Camera),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(
                web_server_base.WebServerBase
            ),
            cv.Optional(CONF_DIGIT_MODEL): _model_schema(0.5),
            cv.Optional(CONF_ANALOG_MODEL): _model_schema(0.0),
            cv.Optional(CONF_TENSOR_ARENA_SIZE, default="800kB"): _byte_size,
            cv.Optional(CONF_IMAGE_TIMEOUT, default="20s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_JPEG_QUALITY, default=85): cv.int_range(min=10, max=100),
            cv.Required(CONF_METERS): cv.All(
                cv.ensure_list(METER_SCHEMA),
                cv.Length(min=1),
                _validate_unique_meter_names,
            ),
            cv.Optional(CONF_ON_VALUE): automation.validate_automation(
                {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(ValueTrigger)}
            ),
        }
    ).extend(cv.polling_component_schema("5min")),
    cv.has_at_least_one_key(CONF_DIGIT_MODEL, CONF_ANALOG_MODEL),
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
            arr, len(data), config[CONF_TYPE], config[CONF_GOOD_THRESHOLD]
        )
    )


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cam = await cg.get_variable(config[CONF_CAMERA_ID])
    cg.add(var.set_camera(cam))
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    cg.add(var.set_web_server(base))

    # Web interface
    page = (Path(__file__).parent / "web" / "index.html").read_bytes()
    page_id = cv.declare_id(cg.uint8)("ai_on_the_edge_web_page")
    page_arr = cg.progmem_array(page_id, [HexInt(x) for x in page])
    cg.add(var.set_web_page(page_arr, len(page)))

    if CONF_DIGIT_MODEL in config:
        await _add_model(var, config[CONF_DIGIT_MODEL], "set_digit_model")
    if CONF_ANALOG_MODEL in config:
        await _add_model(var, config[CONF_ANALOG_MODEL], "set_analog_model")

    cg.add(var.set_tensor_arena_size(config[CONF_TENSOR_ARENA_SIZE]))
    cg.add(var.set_image_timeout(config[CONF_IMAGE_TIMEOUT]))
    cg.add(var.set_jpeg_quality(config[CONF_JPEG_QUALITY]))

    for meter in config[CONF_METERS]:
        m = cg.new_Pvariable(meter[CONF_ID], meter[CONF_NAME])
        cg.add(var.add_number(m))

    for conf in config.get(CONF_ON_VALUE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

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
