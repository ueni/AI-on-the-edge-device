# AI-on-the-edge-device for ESPHome

This directory contains a port of AI-on-the-edge-device to [ESPHome](https://esphome.io).
The meter is read with the same algorithms and TFLite models as the original firmware:
alignment with two markers, cutting of the regions of interest (ROIs), digit and analog
models, and the post-processing (previous value, rate checks, extended resolution, …).

Only Home Assistant (ESPHome native API) and a web interface for configuration are
supported. MQTT, InfluxDB, webhooks, GPIO handling, the SD card and the old web UI are not
part of the port. ESPHome provides WiFi, OTA, logging, time and the Home Assistant entities.

## Layout

| Path | Content |
|---|---|
| `components/ai_on_the_edge/` | External ESPHome component |
| `components/ai_on_the_edge/web/index.html` | Configuration web interface, embedded in the firmware |
| `ai-on-the-edge-esp32cam.yaml` | Example configuration for the ESP32-CAM (AI-Thinker) |
| `models/` | TFLite models (copies from `sd-card/config`) |
| `tests/` | Host unit tests (no hardware needed) |
| `../.devcontainer/` | Build environment |

## Building

Use the dev container (VS Code: *Reopen in Container*), or install the ESPHome version that
`.devcontainer/devcontainer.json` pins.

```bash
cd esphome
cp secrets.yaml.example secrets.yaml   # WiFi, API key, OTA password
esphome run ai-on-the-edge-esp32cam.yaml
```

The models are built into the firmware. To use another model, copy it from `sd-card/config`
to `models/` and change `digit_model` / `analog_model`. With an 4 MB flash, one digit and
one analog model fit next to the two OTA partitions.

## YAML configuration

```yaml
ai_on_the_edge:
  id: meter_reader
  camera_id: cam             # esp32_camera, 640x480 recommended
  update_interval: 5min
  digit_model:
    file: models/dig-cont_0900_s3_q.tflite
    type: auto               # auto, digit, digit_hybrid10, digit100
    good_threshold: 0.5      # digit_hybrid10 only: reject digits with a lower fit
  analog_model:
    file: models/ana-cont_1500_s2_q.tflite
    type: auto               # auto, analog, analog100
  tensor_arena_size: 800kB   # in PSRAM, shared by both models
  image_timeout: 20s
  jpeg_quality: 85           # of the aligned image in the web interface
  meters:
    - id: main_meter
      name: main             # name used in the web interface and the actions
  on_value:
    - logger.log: "New reading"
```

PSRAM is required: two 640x480 RGB images plus the tensor arena use about 2.7 MB.

Entities:

```yaml
sensor:
  - platform: ai_on_the_edge
    meter_id: main_meter
    value:   { name: Value }     # corrected meter value
    rate:    { name: Rate }      # change per minute
    change:  { name: Change }    # change since the previous reading
  - platform: ai_on_the_edge
    duration: { name: Processing time }

text_sensor:
  - platform: ai_on_the_edge
    meter_id: main_meter
    raw:   { name: Raw value }   # as read, "N" for unknown digits
    error: { name: Error }       # "no error" or the reason the value was rejected
  - platform: ai_on_the_edge
    status: { name: Status }
```

Actions:

```yaml
- ai_on_the_edge.trigger: meter_reader          # read now (also: component.update)
- ai_on_the_edge.set_previous_value:
    meter: main
    value: 123.456
```

Flash light: use `capture_delay`, `on_capture_start` and `on_capture_end` of
`esp32_camera` (see the example). The component requests its pictures through the web
requester of the camera, so the capture delay applies.

## Web interface

Open `http://<device>/aiote`. The settings are stored in NVS on the device and survive
firmware updates.

1. **Take picture & read** fetches a new image.
2. Set the **rotation** (and *flip image size* for a 90° mounted camera), save, take a new
   picture.
3. Choose **Marker 1** / **Marker 2** and drag a rectangle around two distinctive, high
   contrast features (max. 128×128 px, far apart). They are stored at once and the
   following pictures are aligned so that the markers stay at these positions.
4. Choose **Digit ROI** / **Analog ROI** and draw the regions in reading order: digits from
   left to right, then the pointers from the highest to the lowest. Fine tune in the table.
5. Adjust the **post-processing** settings of the meter and **Save configuration**.

The canvas shows the last reading of every ROI. *Show raw camera image* displays the
picture as delivered by the camera, before rotation and alignment.

### Migrating from the original firmware

Paste the `config.ini` into *Import config.ini*. This imports rotation, alignment settings,
ROIs and post-processing. Then upload `ref0.jpg` and `ref1.jpg` from the SD card (`/config`)
as marker 1 and 2; their positions are filled in from the import. The ROIs keep their
coordinates when the camera resolution stays the same (640×480).

### HTTP endpoints

| Method | Path | |
|---|---|---|
| GET | `/aiote` | Web interface |
| GET | `/aiote/status` | Status, last results, alignment, model info (JSON) |
| GET/POST | `/aiote/config` | Configuration (JSON, see below) |
| GET | `/aiote/image.jpg` | Last image after rotation and alignment |
| GET | `/aiote/raw.jpg` | Last image from the camera |
| GET/POST | `/aiote/marker0`, `/aiote/marker1` | Marker: `uint16 x, y, w, h` (little endian) + RGB data |
| POST | `/aiote/trigger` | Take a reading |
| POST | `/aiote/previous_value` | `{"number": "main", "value": 123.4}` |

If the ESPHome `web_server` uses authentication, it applies to these endpoints as well.

Configuration JSON:

```json
{
  "rotation": 0.0, "flip": false, "antialiasing": false,
  "previous_value_max_age": 720,
  "alignment": {"algorithm": "default", "search_x": 20, "search_y": 20},
  "numbers": [{
    "name": "main",
    "digits":  [{"x": 294, "y": 126, "w": 30, "h": 54}],
    "analogs": [{"x": 432, "y": 230, "w": 92, "h": 92, "ccw": false}],
    "decimal_shift": 0, "analog_to_digit_transition_start": 9.2,
    "continuous_last_digit": false, "change_rate_threshold": 2,
    "use_previous_value": true, "allow_negative_rates": false,
    "use_max_rate": true, "max_rate": 0.05, "max_rate_type": "absolute",
    "extended_resolution": false, "ignore_leading_nan": false,
    "check_digit_increase_consistency": false
  }]
}
```

`algorithm`: `default` (red channel), `high_accuracy` (all channels), `fast` (reuse the last
position while it still matches), `off`. `max_rate_type`: `absolute` or `rate` (per minute).
`previous_value_max_age` is in minutes.

## Differences to the original firmware

* The settings come from the web interface (NVS) instead of `config.ini`, and the models
  from the firmware instead of the SD card.
* Uncovered image areas after rotation are black (as in upstream fix #4169).
* `CheckDigitIncreaseConsistency` is only applied with a valid previous value. The original
  compared against 0 otherwise.
* The error text for negative rates contains the value read (the original left it empty).
* The rate needs a valid clock (e.g. `time: platform: homeassistant`). Without one, the age of
  the previous value cannot be checked at startup.

## Tests

```bash
tests/readout/run_tests.sh   # original post-processing unit tests (code/test) + ESPHome tests
tests/image/run_tests.sh     # alignment with the reference picture (needs Pillow)
```

The readout tests compile `code/test/components/jomjol-flowcontroll/*.cpp` unchanged against a
small shim, so new upstream test cases are checked against the port.
`test_flow_pp_negative.cpp` is not run: it predates `ChangeRateThreshold`, and the same behavior
is tested in `tests/readout/test_esphome_readout.cpp`.
