// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef USE_ESP32

#include "model_store.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <miniz.h>  // tinfl in the ROM of the ESP32

#include "esphome/core/defines.h"
#include "esphome/core/log.h"

#ifdef AIOTE_SD_CARD
#include <driver/sdmmc_host.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace esphome::ai_on_the_edge {

static const char *const TAG = "ai_on_the_edge.models";
static constexpr uint32_t SECTOR = 0x1000;
static constexpr size_t SD_MAX_MODEL = 1024 * 1024;
static constexpr size_t MAX_RAW_MODEL = 1536 * 1024;  // decompressed, in PSRAM

static uint32_t millis_() { return (uint32_t) (esp_timer_get_time() / 1000); }
static uint32_t sector_up(uint32_t n) { return (n + SECTOR - 1) & ~(SECTOR - 1); }
static const char *const SD_MOUNT = "/sdcard";

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
  return esp_rom_crc32_le(crc, data, len);  // zlib compatible (start with 0)
}

static bool header_ok(const ModelHeader &h, int slot) {
  if (memcmp(h.magic, MODEL_MAGIC, 4) != 0 || h.slot != slot || h.size < 8)
    return false;
  if (h.version == 1)  // 40 byte name: ends in the last byte of raw_crc32
    return ((const char *) &h)[sizeof(ModelHeader) - 1] == '\0';
  return h.version == 2 && h.name[sizeof(h.name) - 1] == '\0' && h.raw_size <= MAX_RAW_MODEL &&
         (h.raw_size == 0 || h.raw_size >= 8);
}

std::string model_name(const ModelHeader &h) {
  const char *p = h.name;
  const size_t max = h.version == 1 ? 40 : sizeof(h.name);
  return std::string(p, strnlen(p, max));
}

// Raw deflate (as CompressionStream("deflate-raw") of the browser) into out, which takes exactly
// out_size bytes. The decompressor state (11 kB) is not put on the stack.
static bool inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size) {
  auto *d = (tinfl_decompressor *) heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_8BIT);
  if (d == nullptr)
    return false;
  tinfl_init(d);
  size_t in_len = in_size, out_len = out_size;
  const tinfl_status st =
      tinfl_decompress(d, in, &in_len, out, out, &out_len, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  heap_caps_free(d);
  return st == TINFL_STATUS_DONE && out_len == out_size;
}

const char *ModelStore::medium_name() const {
  switch (this->medium_) {
    case ModelMedium::FLASH:
      return "flash";
    case ModelMedium::SD_CARD:
      return "sd_card";
    default:
      return "none";
  }
}

bool ModelStore::begin_flash(const char *label) {
  this->partition_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
  if (this->partition_ == nullptr) {
    this->error_ = std::string("no partition '") + label + "' in the partition table";
    return false;
  }
  this->total_ = this->partition_->size & ~(SECTOR - 1);
  if (this->total_ < 4 * SECTOR) {
    this->error_ = "the models partition is too small";
    this->partition_ = nullptr;
    return false;
  }
  this->medium_ = ModelMedium::FLASH;
  this->slots_[0].offset = 0;
  this->slots_[0].present = this->read_header_(0, 0, &this->slots_[0].header);
  this->locate_analog_();
  ESP_LOGI(TAG, "Model storage: partition '%s', %u kB for both models (digit model up to %u kB, analog model up to %u kB now)",
           label, (unsigned) (this->total_ / 1024), (unsigned) (this->capacity(0) / 1024),
           (unsigned) (this->capacity(1) / 1024));
  return true;
}

bool ModelStore::read_header_(uint32_t offset, int slot, ModelHeader *h) const {
  return offset + SECTOR <= this->total_ && esp_partition_read(this->partition_, offset, h, sizeof(*h)) == ESP_OK &&
         header_ok(*h, slot) && offset + SECTOR + h->size <= this->total_;
}

// The analog model is wherever its header is: at the end (this firmware) or at 320 kB (older ones).
// The last header found wins (moving writes the new one before the old one is erased).
void ModelStore::locate_analog_() {
  Slot &s = this->slots_[1];
  s.present = false;
  s.offset = this->total_;
  const uint32_t from = this->slots_[0].present ? sector_up(this->end_of_(0)) : SECTOR;
  ModelHeader h;
  for (uint32_t at = from; at + 2 * SECTOR <= this->total_; at += SECTOR) {
    if (this->read_header_(at, 1, &h)) {
      s.offset = at;
      s.header = h;
      s.present = true;
    }
  }
}

uint32_t ModelStore::end_of_(int slot) const {
  const Slot &s = this->slots_[slot];
  return s.offset + SECTOR + s.header.size;
}

size_t ModelStore::total() const { return this->medium_ == ModelMedium::FLASH ? this->total_ : 0; }

bool ModelStore::begin_sd_card() {
#ifdef AIOTE_SD_CARD
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 1;  // 1-bit: D1..D3 are not used, GPIO4 (flash LED) stays free
  slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
  esp_vfs_fat_sdmmc_mount_config_t mount{};
  mount.format_if_mount_failed = false;
  mount.max_files = 2;
  mount.allocation_unit_size = 16 * 1024;
  sdmmc_card_t *card = nullptr;
  esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mount, &card);
  if (err != ESP_OK) {
    this->error_ = std::string("SD card not usable: ") + esp_err_to_name(err);
    return false;
  }
  mkdir("/sdcard/aiote", 0775);
  this->medium_ = ModelMedium::SD_CARD;
  ESP_LOGI(TAG, "Model storage: SD card, %llu MB", (unsigned long long) card->csd.capacity * card->csd.sector_size /
                                                       (1024 * 1024));
  return true;
#else
  this->error_ = "SD card support not built in";
  return false;
#endif
}

size_t ModelStore::capacity(int slot) const {
  if (slot < 0 || slot >= SLOTS)
    return 0;
  if (this->medium_ == ModelMedium::FLASH) {
    // digit model: everything up to the analog model, which can be moved to the end;
    // analog model: from the end down to the digit model
    const Slot &other = this->slots_[1 - slot];
    const uint32_t other_area = other.present ? sector_up(SECTOR + other.header.size) : 0;
    return this->total_ > other_area + SECTOR ? this->total_ - other_area - SECTOR : 0;
  }
  if (this->medium_ == ModelMedium::SD_CARD)
    return SD_MAX_MODEL;
  return 0;
}

std::string ModelStore::sd_path_(int slot, bool temp) const {
  char buf[40];
  snprintf(buf, sizeof(buf), "%s/aiote/model%d.%s", SD_MOUNT, slot, temp ? "tmp" : "bin");
  return buf;
}

void ModelStore::unload_slot_(int slot) {
  Slot &s = this->slots_[slot];
  if (s.mapped)
    esp_partition_munmap(s.mmap);
  s.mapped = false;
  heap_caps_free(s.buffer);
  s.buffer = nullptr;
  s.data = nullptr;
  s.valid = false;
  s.loaded = false;
}

bool ModelStore::load_slot_(int slot) {
  Slot &s = this->slots_[slot];
  if (s.loaded)
    return s.valid;
  s.loaded = true;
  s.valid = false;
  if (this->medium_ == ModelMedium::FLASH) {
    s.present = this->read_header_(s.offset, slot, &s.header);
    if (!s.present)
      return false;
    const void *ptr = nullptr;
    esp_err_t err = esp_partition_mmap(this->partition_, s.offset + SECTOR, s.header.size, ESP_PARTITION_MMAP_DATA,
                                       &ptr, &s.mmap);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Mapping model %d failed: %s", slot, esp_err_to_name(err));
      return false;
    }
    s.mapped = true;
    s.data = (const uint8_t *) ptr;
  } else if (this->medium_ == ModelMedium::SD_CARD) {
    FILE *f = fopen(this->sd_path_(slot, false).c_str(), "rb");
    if (f == nullptr)
      return false;
    bool ok = fread(&s.header, sizeof(s.header), 1, f) == 1 && header_ok(s.header, slot) &&
              s.header.size <= SD_MAX_MODEL;
    if (ok) {
      s.buffer = (uint8_t *) heap_caps_aligned_alloc(16, s.header.size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      ok = s.buffer != nullptr && fread(s.buffer, 1, s.header.size, f) == s.header.size;
    }
    fclose(f);
    if (!ok) {
      heap_caps_free(s.buffer);
      s.buffer = nullptr;
      return false;
    }
    s.data = s.buffer;
  } else {
    return false;
  }
  // a model that was changed outside (or damaged) is not used
  if (crc32_update(0, s.data, s.header.size) != s.header.crc32) {
    ESP_LOGE(TAG, "Stored model %d (%s) has a wrong checksum, not used", slot, model_name(s.header).c_str());
    this->unload_slot_(slot);
    s.loaded = true;
    return false;
  }
  if (s.header.version >= 2 && s.header.raw_size != 0) {
    // compressed: into PSRAM, the stored data is not needed any more
    const uint32_t start = millis_();
    auto *raw = (uint8_t *) heap_caps_aligned_alloc(16, s.header.raw_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    const bool ok = raw != nullptr && inflate(s.data, s.header.size, raw, s.header.raw_size) &&
                    crc32_update(0, raw, s.header.raw_size) == s.header.raw_crc32;
    const bool present = s.present;
    this->unload_slot_(slot);
    s.loaded = true;
    s.present = present;
    if (!ok) {
      heap_caps_free(raw);
      ESP_LOGE(TAG, "Stored model %d (%s) cannot be decompressed%s, not used", slot, model_name(s.header).c_str(),
               raw == nullptr ? " (no memory)" : "");
      return false;
    }
    s.buffer = raw;
    s.data = raw;
    ESP_LOGI(TAG, "Model %d decompressed: %u -> %u bytes in %u ms", slot, (unsigned) s.header.size,
             (unsigned) s.header.raw_size, (unsigned) (millis_() - start));
  }
  s.valid = true;
  return true;
}

bool ModelStore::get(int slot, const uint8_t **data, size_t *size, ModelHeader *header) {
  if (slot < 0 || slot >= SLOTS || this->medium_ == ModelMedium::NONE || this->write_slot_ == slot ||
      !this->load_slot_(slot))
    return false;
  const Slot &s = this->slots_[slot];
  if (data != nullptr)
    *data = s.data;
  if (size != nullptr)
    *size = model_size(s.header);
  if (header != nullptr)
    *header = s.header;
  return true;
}

bool ModelStore::flash_erase_to_(uint32_t end, std::string *error) {
  while (this->erased_to_ < end) {
    esp_err_t err = esp_partition_erase_range(this->partition_, this->erased_to_, SECTOR);
    if (err != ESP_OK) {
      *error = std::string("erasing the flash failed: ") + esp_err_to_name(err);
      return false;
    }
    this->erased_to_ += SECTOR;
  }
  return true;
}

// Copies the analog model to the end of the partition (through PSRAM). Without an overlap the new
// copy is complete before the old header is erased; with one the model is lost if the power fails
// in between (it can be uploaded again).
bool ModelStore::move_analog_to_end_(std::string *error) {
  Slot &a = this->slots_[1];
  const ModelHeader h = a.header;
  const uint32_t area = sector_up(SECTOR + h.size), from = a.offset, to = this->total_ - area;
  if (to == from)
    return true;
  auto *buf = (uint8_t *) heap_caps_malloc(h.size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buf == nullptr) {
    *error = "no memory to move the analog model";
    return false;
  }
  bool ok = esp_partition_read(this->partition_, from + SECTOR, buf, h.size) == ESP_OK &&
            crc32_update(0, buf, h.size) == h.crc32;
  if (!ok) {
    heap_caps_free(buf);
    *error = "the analog model cannot be read to move it";
    return false;
  }
  this->unload_slot_(1);
  const bool overlap = to < from + area;
  if (overlap)
    ok = esp_partition_erase_range(this->partition_, from, SECTOR) == ESP_OK;
  ok = ok && esp_partition_erase_range(this->partition_, to, area) == ESP_OK &&
       esp_partition_write(this->partition_, to + SECTOR, buf, h.size) == ESP_OK &&
       esp_partition_write(this->partition_, to, &h, sizeof(h)) == ESP_OK;
  heap_caps_free(buf);
  if (ok && !overlap)
    ok = esp_partition_erase_range(this->partition_, from, SECTOR) == ESP_OK;
  a.offset = to;
  a.present = this->read_header_(to, 1, &a.header);
  a.loaded = false;
  this->moved_ = true;
  if (!ok || !a.present) {
    *error = "moving the analog model failed (upload it again)";
    return false;
  }
  ESP_LOGI(TAG, "Analog model moved from %u kB to %u kB", (unsigned) (from / 1024), (unsigned) (to / 1024));
  return true;
}

bool ModelStore::write_begin(const ModelHeader &header, std::string *error) {
  this->write_abort();
  const int slot = header.slot;
  if (this->medium_ == ModelMedium::NONE) {
    *error = "no model storage: " + this->error_;
    return false;
  }
  if (slot >= SLOTS || !header_ok(header, slot)) {
    *error = "invalid model header";
    return false;
  }
  if (header.size > this->capacity(slot)) {
    char buf[96];
    snprintf(buf, sizeof(buf), "model too large: %u bytes, at most %u bytes fit", (unsigned) header.size,
             (unsigned) this->capacity(slot));
    *error = buf;
    return false;
  }
  if (model_size(header) > MAX_RAW_MODEL) {
    *error = "model too large for the memory";
    return false;
  }
  this->unload_slot_(slot);
  Slot &s = this->slots_[slot];
  if (this->medium_ == ModelMedium::FLASH) {
    const uint32_t area = sector_up(SECTOR + header.size);
    if (slot == 0) {
      // the digit model grows from the start: make room by moving the analog model to the end
      const Slot &analog = this->slots_[1];
      if (analog.present && analog.offset < area && !this->move_analog_to_end_(error))
        return false;
      s.offset = 0;
    } else {
      // the analog model ends at the end of the partition; the previous one is gone from now on
      if (s.present && esp_partition_erase_range(this->partition_, s.offset, SECTOR) != ESP_OK) {
        *error = "erasing the flash failed";
        return false;
      }
      s.present = false;
      s.offset = this->total_ - area;
    }
    // the header sector first: the slot is invalid from now until write_end
    s.present = false;
    this->erased_to_ = s.offset;
    if (!this->flash_erase_to_(s.offset + SECTOR, error))
      return false;
  } else {
    FILE *f = fopen(this->sd_path_(slot, true).c_str(), "wb");
    if (f == nullptr || fwrite(&header, sizeof(header), 1, f) != 1) {
      if (f != nullptr)
        fclose(f);
      *error = "cannot write to the SD card";
      return false;
    }
    this->file_ = f;
  }
  s.loaded = true;  // invalid until write_end
  this->write_header_ = header;
  this->write_slot_ = slot;
  this->write_pos_ = 0;
  this->write_crc_ = 0;
  return true;
}

bool ModelStore::write(const uint8_t *data, size_t len, std::string *error) {
  if (this->write_slot_ < 0) {
    *error = "no upload in progress";
    return false;
  }
  if (this->write_pos_ + len > this->write_header_.size) {
    *error = "more data than announced in the header";
    this->write_abort();
    return false;
  }
  const Slot &s = this->slots_[this->write_slot_];
  bool ok;
  if (this->medium_ == ModelMedium::FLASH) {
    const uint32_t at = s.offset + SECTOR + this->write_pos_;
    ok = this->flash_erase_to_(at + len, error);
    if (ok) {
      esp_err_t err = esp_partition_write(this->partition_, at, data, len);
      ok = err == ESP_OK;
      if (!ok)
        *error = std::string("writing the flash failed: ") + esp_err_to_name(err);
    }
  } else {
    ok = fwrite(data, 1, len, (FILE *) this->file_) == len;
    if (!ok)
      *error = "writing to the SD card failed (full?)";
  }
  if (!ok) {
    this->write_abort();
    return false;
  }
  this->write_crc_ = crc32_update(this->write_crc_, data, len);
  this->write_pos_ += len;
  return true;
}

bool ModelStore::write_end(std::string *error) {
  if (this->write_slot_ < 0) {
    *error = "no upload in progress";
    return false;
  }
  const int slot = this->write_slot_;
  if (this->write_pos_ != this->write_header_.size || this->write_crc_ != this->write_header_.crc32) {
    *error = this->write_pos_ != this->write_header_.size ? "upload incomplete" : "checksum mismatch (transfer error)";
    this->write_abort();
    return false;
  }
  Slot &s = this->slots_[slot];
  if (this->medium_ == ModelMedium::FLASH) {
    // read back before the header makes it valid
    const void *ptr = nullptr;
    esp_partition_mmap_handle_t handle;
    bool ok = esp_partition_mmap(this->partition_, s.offset + SECTOR, this->write_header_.size, ESP_PARTITION_MMAP_DATA,
                                 &ptr, &handle) == ESP_OK;
    if (ok) {
      ok = crc32_update(0, (const uint8_t *) ptr, this->write_header_.size) == this->write_header_.crc32;
      esp_partition_munmap(handle);
    }
    if (!ok || esp_partition_write(this->partition_, s.offset, &this->write_header_, sizeof(ModelHeader)) != ESP_OK) {
      *error = "verifying the written model failed";
      this->write_abort();
      return false;
    }
    s.present = true;
  } else {
    FILE *f = (FILE *) this->file_;
    this->file_ = nullptr;
    bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    const std::string final_path = this->sd_path_(slot, false), temp = this->sd_path_(slot, true);
    remove(final_path.c_str());  // FAT: rename does not replace (only now: until here the old model stays)
    if (!ok || rename(temp.c_str(), final_path.c_str()) != 0) {
      *error = "storing the model on the SD card failed";
      remove(temp.c_str());
      this->write_slot_ = -1;
      s.loaded = false;  // the previous file, if it is still there
      return false;
    }
  }
  this->write_slot_ = -1;
  s.loaded = false;
  if (!this->load_slot_(slot)) {
    // e.g. a compressed model that does not decompress: not kept
    *error = "the stored model cannot be read back (or decompressed)";
    std::string ignored;
    this->erase(slot, &ignored);
    return false;
  }
  ESP_LOGI(TAG, "Model %d stored: %s, %u bytes%s", slot, model_name(s.header).c_str(), (unsigned) s.header.size,
           s.header.version >= 2 && s.header.raw_size != 0 ? " (compressed)" : "");
  return true;
}

void ModelStore::write_abort() {
  if (this->write_slot_ < 0)
    return;
  ESP_LOGW(TAG, "Upload of model %d aborted", this->write_slot_);
  if (this->file_ != nullptr) {
    fclose((FILE *) this->file_);
    this->file_ = nullptr;
    remove(this->sd_path_(this->write_slot_, true).c_str());
  }
  // flash: the header sector is erased, the slot stays invalid.
  // SD card: the previous file is untouched and is read again.
  this->slots_[this->write_slot_].loaded = this->medium_ == ModelMedium::FLASH;
  this->slots_[this->write_slot_].valid = false;
  this->write_slot_ = -1;
}

bool ModelStore::erase(int slot, std::string *error) {
  if (slot < 0 || slot >= SLOTS || this->medium_ == ModelMedium::NONE) {
    *error = "no model storage";
    return false;
  }
  if (this->write_slot_ == slot)
    this->write_abort();
  this->unload_slot_(slot);
  this->slots_[slot].loaded = true;
  if (this->medium_ == ModelMedium::FLASH) {
    Slot &s = this->slots_[slot];
    if (s.present || s.offset + SECTOR <= this->total_) {
      esp_err_t err = esp_partition_erase_range(this->partition_, s.offset, SECTOR);
      if (err != ESP_OK) {
        *error = esp_err_to_name(err);
        return false;
      }
    }
    s.present = false;
  } else {
    remove(this->sd_path_(slot, false).c_str());
  }
  return true;
}

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
