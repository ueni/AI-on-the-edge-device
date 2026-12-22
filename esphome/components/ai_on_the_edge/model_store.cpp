#ifdef USE_ESP32

#include "model_store.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_rom_crc.h>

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
static constexpr uint32_t ANALOG_SLOT_SIZE = 0x30000;  // 192 kB: the analog models are up to 184 kB
static constexpr size_t SD_MAX_MODEL = 1024 * 1024;
static const char *const SD_MOUNT = "/sdcard";

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
  return esp_rom_crc32_le(crc, data, len);  // zlib compatible (start with 0)
}

static bool header_ok(const ModelHeader &h, int slot) {
  return memcmp(h.magic, MODEL_MAGIC, 4) == 0 && h.version == MODEL_VERSION && h.slot == slot && h.size >= 8 &&
         h.name[sizeof(h.name) - 1] == '\0';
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
  const uint32_t total = this->partition_->size & ~(SECTOR - 1);
  const uint32_t analog = std::min<uint32_t>(ANALOG_SLOT_SIZE, (total / 2) & ~(SECTOR - 1));
  if (analog < 2 * SECTOR) {
    this->error_ = "the models partition is too small";
    this->partition_ = nullptr;
    return false;
  }
  this->slots_[0].offset = 0;
  this->slots_[0].size = total - analog;
  this->slots_[1].offset = total - analog;
  this->slots_[1].size = analog;
  this->medium_ = ModelMedium::FLASH;
  ESP_LOGI(TAG, "Model storage: partition '%s', %u kB (digit model up to %u kB, analog model up to %u kB)", label,
           (unsigned) (total / 1024), (unsigned) (this->capacity(0) / 1024), (unsigned) (this->capacity(1) / 1024));
  return true;
}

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
  if (this->medium_ == ModelMedium::FLASH)
    return this->slots_[slot].size - SECTOR;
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
    if (esp_partition_read(this->partition_, s.offset, &s.header, sizeof(s.header)) != ESP_OK ||
        !header_ok(s.header, slot) || s.header.size > this->capacity(slot))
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
    ESP_LOGE(TAG, "Stored model %d (%s) has a wrong checksum, not used", slot, s.header.name);
    this->unload_slot_(slot);
    s.loaded = true;
    return false;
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
    *size = s.header.size;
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
  this->unload_slot_(slot);
  Slot &s = this->slots_[slot];
  if (this->medium_ == ModelMedium::FLASH) {
    // the header sector first: the slot is invalid from now until write_end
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
    *error = "the stored model cannot be read back";
    return false;
  }
  ESP_LOGI(TAG, "Model %d stored: %s, %u bytes", slot, s.header.name, (unsigned) s.header.size);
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
    esp_err_t err = esp_partition_erase_range(this->partition_, this->slots_[slot].offset, SECTOR);
    if (err != ESP_OK) {
      *error = esp_err_to_name(err);
      return false;
    }
  } else {
    remove(this->sd_path_(slot, false).c_str());
  }
  return true;
}

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
