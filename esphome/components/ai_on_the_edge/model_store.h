/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#ifdef USE_ESP32

#include <cstddef>
#include <cstdint>
#include <string>

#include <esp_partition.h>

namespace esphome::ai_on_the_edge {

/// Header of an uploaded model. Built by the web page, which also checks the model and detects its
/// type (little endian, 64 bytes). The stored model data follows the header.
/// Version 2 adds compression: the web page compresses the model (raw deflate), raw_size is the size
/// of the model itself (0: stored uncompressed). In version 1 the name had 40 bytes (the last 8 are
/// raw_size and raw_crc32 now): see model_name().
struct ModelHeader {
  char magic[4];  ///< "AIMD"
  uint16_t version;
  uint8_t slot;  ///< 0: digit model, 1: analog model
  uint8_t type;  ///< ModelType detected by the web page (for display; the firmware detects it again)
  uint32_t size;   ///< stored bytes after the header (compressed size with compression)
  uint32_t crc32;  ///< CRC-32 (IEEE 802.3, as zlib) of the stored bytes
  uint16_t input_width, input_height, input_channels, outputs;
  char name[32];       ///< file name, 0 terminated
  uint32_t raw_size;   ///< version 2: size of the model after decompression, 0: not compressed
  uint32_t raw_crc32;  ///< version 2: CRC-32 of the decompressed model
};
static_assert(sizeof(ModelHeader) == 64, "ModelHeader must be 64 bytes");

static constexpr char MODEL_MAGIC[4] = {'A', 'I', 'M', 'D'};
static constexpr uint16_t MODEL_VERSION = 2;  ///< version 1 (uncompressed, 40 byte name) is still read

/// File name of the model (version 1: up to 39 characters, version 2: up to 31)
std::string model_name(const ModelHeader &h);
/// Size of the model itself (after decompression)
inline uint32_t model_size(const ModelHeader &h) { return h.version >= 2 && h.raw_size != 0 ? h.raw_size : h.size; }

enum class ModelMedium : uint8_t { NONE, FLASH, SD_CARD };

/// Uploaded models in a data partition ("models") or on the SD card (/sdcard/aiote/model<slot>.bin).
/// In the partition each model is a 4 kB header sector followed by the stored data: the digit model at
/// the start, the analog model at the end (found by its header; older firmware put it at 320 kB), so
/// that each can use what the other leaves free. A digit model that needs the space moves the analog
/// model to the end first. Uncompressed models in flash are memory mapped; compressed ones (and all on
/// the SD card) are read into PSRAM. A slot is valid only after the whole model has been written and
/// its CRC checked.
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
  /// Largest stored (compressed) model of a slot in bytes, with the other slot as it is
  size_t capacity(int slot) const;
  /// Bytes the partition holds for both models (0: SD card / none)
  size_t total() const;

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

  /// True once after the analog model was moved (its data must be taken again with get())
  bool take_moved() {
    const bool m = this->moved_;
    this->moved_ = false;
    return m;
  }

 protected:
  struct Slot {
    uint32_t offset{0};  ///< in the partition
    bool loaded{false};  ///< header read / data mapped or read
    bool valid{false};
    bool present{false};  ///< flash: a header is stored at offset (the area is in use)
    ModelHeader header{};
    const uint8_t *data{nullptr};
    esp_partition_mmap_handle_t mmap{0};
    bool mapped{false};
    uint8_t *buffer{nullptr};  ///< model in PSRAM (SD card, or decompressed)
  };

  bool load_slot_(int slot);
  void unload_slot_(int slot);
  bool read_header_(uint32_t offset, int slot, ModelHeader *h) const;
  void locate_analog_();
  uint32_t end_of_(int slot) const;  ///< partition offset after the stored model of a valid slot
  bool move_analog_to_end_(std::string *error);
  bool flash_erase_to_(uint32_t end, std::string *error);
  std::string sd_path_(int slot, bool temp) const;

  ModelMedium medium_{ModelMedium::NONE};
  std::string error_;
  const esp_partition_t *partition_{nullptr};
  uint32_t total_{0};  ///< usable bytes of the partition (whole sectors)
  bool moved_{false};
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
