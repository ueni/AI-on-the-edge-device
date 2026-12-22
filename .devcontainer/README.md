# Dev container

Build environment for the ESPHome port (`esphome/`). It contains Python, a pinned ESPHome
version and a host C++ compiler for the unit tests. The ESP-IDF toolchain is downloaded by
ESPHome on the first build and kept in a Docker volume.

Open the repository in VS Code and choose **Reopen in Container** (or use `devcontainer up`).

```bash
cd esphome
cp secrets.yaml.example secrets.yaml      # fill in WiFi etc.
esphome compile ai-on-the-edge-esp32cam.yaml
./tests/readout/run_tests.sh              # host unit tests
esphome dashboard .                       # dashboard on port 6052
```

Flashing: the first flash is easiest from the host (ESPHome web flasher, or
`esphome run` with the serial port passed to the container via `runArgs`). Later updates go over the air:
`esphome run ai-on-the-edge-esp32cam.yaml --device <ip>`.
