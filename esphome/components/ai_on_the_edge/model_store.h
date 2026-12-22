#pragma once

#ifdef USE_ESP32

#include <cstddef>
#include <cstdint>
#include <string>

#include <esp_partition.h>

namespace esphome::ai_on_the_edge {

/// Header of an uploaded model. Built by the web page, which also checks the model and detects its
/// type (little endian, 64 bytes). The model data follows the header.
struct ModelHeader {
  char magic[4];  ///< "AIMD"
  uint16_t version;
  uint8_t slot;  ///< 0: digit model, 1: analog model
  uint8_t type;  ///< ModelType detected by the web page (for display; the firmware detects it again)
  uint32_t size;   ///< model bytes after the header
  uint32_t crc32;  ///< CRC-32 (IEEE 802.3, as zlib) of the model bytes
  uint16_t input_width, input_height, input_channels, outputs;
  char name[40];  ///< file name, 0 terminated
};
static_assert(sizeof(ModelHeader) == 64, "ModelHeader must be 64 bytes");

static constexpr char MODEL_MAGIC[4] = {'A', 'I', 'M', 'D'};
static constexpr uint16_t MODEL_VERSION = 1;

enum class ModelMedium : uint8_t { NONE, FLASH, SD_CARD };

/// Uploaded models in a data partition ("models": one area per slot, a 4 kB header sector followed
/// by the model, which is memory mapped) or on the SD card (/sdcard/aiote/model<slot>.bin, read into
/// PSRAM). A slot is valid only after the whole model has been written and its CRC checked.
class ModelStore {
 public:
  static constexpr int SLOTS = 2;

  /// Use the data partition with this label. False if there is none.
  bool begin_flash(const char *label);
  /// Mount the SD card (SDMMC, 1-bit mode: GPIO 14/15/2; the flash LED on GPIO4 stays usable).
  bool begin_sd_card();

  ModelMedium medium() const { return this->medium_; }
  const char *medium_name() const;
  const std::string &error() const { return this->error_; }
  /// Largest model of a slot in bytes
  size_t capacity(int slot) const;

  /// Stored model of a slot. The data stays valid until the slot is written or erased.
  bool get(int slot, const uint8_t **data, size_t *size, ModelHeader *header);

  /// Streamed upload: begin with the header (checked against the capacity), write the model in pieces,
  /// end checks size and CRC and only then makes the model valid. A failed write leaves the slot empty
  /// (flash) or keeps the previous model (SD card).
  bool write_begin(const ModelHeader &header, std::string *error);
  bool write(const uint8_t *data, size_t len, std::string *error);
  bool write_end(std::string *error);
  void write_abort();
  bool writing() const { return this->write_slot_ >= 0; }
  int write_slot() const { return this->write_slot_; }

  /// Remove the stored model of a slot (the built-in model is used again)
  bool erase(int slot, std::string *error);

 protected:
  struct Slot {
    uint32_t offset{0};  ///< in the partition
    uint32_t size{0};    ///< header sector + model area
    bool loaded{false};  ///< header read / data mapped or read
    bool valid{false};
    ModelHeader header{};
    const uint8_t *data{nullptr};
    esp_partition_mmap_handle_t mmap{0};
    bool mapped{false};
    uint8_t *buffer{nullptr};  ///< SD card: model in PSRAM
  };

  bool load_slot_(int slot);
  void unload_slot_(int slot);
  bool flash_erase_to_(uint32_t end, std::string *error);
  std::string sd_path_(int slot, bool temp) const;

  ModelMedium medium_{ModelMedium::NONE};
  std::string error_;
  const esp_partition_t *partition_{nullptr};
  Slot slots_[SLOTS];

  // upload in progress
  int write_slot_{-1};
  ModelHeader write_header_{};
  uint32_t write_pos_{0};
  uint32_t write_crc_{0};
  uint32_t erased_to_{0};  ///< flash: partition offset up to which the slot is erased
  void *file_{nullptr};    ///< SD card: FILE *
};

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
