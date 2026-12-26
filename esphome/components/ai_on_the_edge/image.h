/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 * SPDX-FileCopyrightText: jomjol and the contributors of AI-on-the-edge-device <https://github.com/jomjol/AI-on-the-edge-device>
 *
 * SPDX-License-Identifier: LicenseRef-AI-on-the-edge-Dual-Use
 */

#pragma once

// RGB888 image handling for the AI-on-the-edge pipeline: rotation, alignment by template
// matching, cutting of regions of interest and resizing for the neural network.
// Port of CImageBasis, CRotateImage, CFindTemplate and CAlignAndCutImage of the original firmware.
// No ESPHome dependencies, so it can be unit tested on the host.

#include <cstddef>
#include <cstdint>
#include <utility>

namespace esphome::ai_on_the_edge {

/// An RGB888 image (3 bytes per pixel, R first). Owns its buffer unless created as a view.
/// Largest accepted image width/height (camera images are at most 2592 wide)
static constexpr int MAX_IMAGE_SIZE = 4096;

class RgbImage {
 public:
  RgbImage() = default;
  ~RgbImage() { this->release(); }
  RgbImage(const RgbImage &) = delete;
  RgbImage &operator=(const RgbImage &) = delete;

  /// Allocate (or reuse) a buffer for an image of the given size. Prefers PSRAM.
  bool allocate(int width, int height);
  /// Reference external constant data (e.g. an embedded reference image).
  void set_view(const uint8_t *data, int width, int height);
  void release();

  bool valid() const { return this->data_ != nullptr && this->width_ > 0 && this->height_ > 0; }
  int width() const { return this->width_; }
  int height() const { return this->height_; }
  size_t size() const { return (size_t) this->width_ * this->height_ * 3; }
  uint8_t *data() { return this->owned_ ? this->data_ : nullptr; }
  const uint8_t *data() const { return this->data_; }
  const uint8_t *pixel(int x, int y) const { return this->data_ + 3 * ((size_t) y * this->width_ + x); }
  uint8_t *pixel(int x, int y) { return this->data_ + 3 * ((size_t) y * this->width_ + x); }

  /// Swap the dimensions without touching the data (used by the 90° flip, buffer size stays the same).
  void swap_dimensions() {
    int w = this->width_;
    this->width_ = this->height_;
    this->height_ = w;
  }

  /// Exchange buffers and dimensions (replaces a full-frame copy from a work image).
  void swap(RgbImage &other) {
    std::swap(this->data_, other.data_);
    std::swap(this->capacity_, other.capacity_);
    std::swap(this->width_, other.width_);
    std::swap(this->height_, other.height_);
    std::swap(this->owned_, other.owned_);
  }

  void fill(uint8_t value);
  void copy_from(const RgbImage &other);

  // Drawing helpers for the debug image
  void set_pixel(int x, int y, uint8_t r, uint8_t g, uint8_t b);
  void draw_rect(int x, int y, int dx, int dy, uint8_t r, uint8_t g, uint8_t b, int thickness = 1);
  void draw_line(int x1, int y1, int x2, int y2, uint8_t r, uint8_t g, uint8_t b, int thickness = 1);
  void draw_ellipse(int cx, int cy, int radx, int rady, uint8_t r, uint8_t g, uint8_t b, int thickness = 1);

 protected:
  uint8_t *data_{nullptr};
  size_t capacity_{0};
  int width_{0};
  int height_{0};
  bool owned_{false};
};

/// Read width and height from the SOF marker of a JPEG image.
bool jpeg_dimensions(const uint8_t *data, size_t len, int *width, int *height);

/// Rotate `img` by `angle` degrees around (cx, cy). `tmp` is used as work buffer (allocated as needed).
/// Uncovered areas are filled black. With `flip` the image dimensions are swapped (portrait <-> landscape).
/// Port of CRotateImage::Rotate / RotateAntiAliasing.
void rotate_image(RgbImage &img, RgbImage &tmp, float angle, float cx, float cy, bool antialiasing, bool flip = false);

/// Shift the image content by (dx, dy). Port of CRotateImage::Translate.
void translate_image(RgbImage &img, RgbImage &tmp, int dx, int dy);

enum class AlignmentAlgorithm : uint8_t {
  DEFAULT = 0,    ///< sum of squared differences on the red channel only
  HIGH_ACCURACY,  ///< sum of squared differences on all channels
  FAST,           ///< check the last position first, full search if it changed
  OFF,
};

/// One alignment marker.
struct ReferenceMarker {
  RgbImage image;       ///< the reference image (cut out of the reference picture)
  int target_x{0};      ///< expected position (upper left corner) in the aligned image
  int target_y{0};
  int found_x{0};       ///< position found in the last round
  int found_y{0};
  float score{0};       ///< match quality at the found position (correlation, -1..1)
  // State of the fast algorithm
  int fast_x{-1};
  int fast_y{-1};
  float fast_sad{-1};
};

/// Search `marker` in `img` around its target position. Returns true if the fast algorithm could use
/// the previous position. Port of CFindTemplate::FindTemplate.
bool find_template(const RgbImage &img, ReferenceMarker &marker, int search_x, int search_y, AlignmentAlgorithm algo,
                   float sad_criteria = 0.05f);

struct AlignmentResult {
  int dx{0};
  int dy{0};
  float angle{0};
  bool fast_hit{false};
};

/// Align `img` using two markers: find both, translate and rotate the image so that the markers
/// are at their target positions. Port of CAlignAndCutImage::Align.
AlignmentResult align_image(RgbImage &img, RgbImage &tmp, ReferenceMarker &ref0, ReferenceMarker &ref1, int search_x,
                            int search_y, AlignmentAlgorithm algo, bool antialiasing);

/// The processed picture (rotation and flip, then shift and rotation of the alignment) as a mapping to
/// the decoded camera picture: render_region() computes only the pixels that are needed, with the same
/// formulas as rotate_image() / translate_image() (identical pixels, no 640x480 work image).
struct Geometry {
  int raw_width{0}, raw_height{0};  ///< decoded camera picture
  int width{0}, height{0};          ///< processed picture (swapped with flip)
  bool antialiasing{false};
  bool rotate{false};  ///< rotation / flip
  float m1[2][3]{};
  int dx{0}, dy{0};           ///< alignment: shift
  bool align_rotate{false};   ///< alignment: rotation around the first marker
  float m3[2][3]{};
  /// Rotation (around the centre) and flip; clears the alignment.
  void set(int raw_w, int raw_h, float angle, bool flip, bool aa);
  void set_alignment(int dx, int dy, float angle, float cx, float cy);
};

/// Region (x, y, w, h) of the processed picture into `out` (allocated here): with `aligned` after the
/// alignment, else after the rotation only. Pixels outside the processed picture get `outside`.
/// Returns false without memory.
bool render_region(const RgbImage &raw, const Geometry &g, bool aligned, int x, int y, int w, int h, RgbImage &out,
                   uint8_t outside);

/// align_image() on the mapping: the markers are searched in their search ranges only (rendered into
/// `patch`), the result goes into the alignment of `g`.
AlignmentResult align_markers(const RgbImage &raw, Geometry &g, ReferenceMarker &ref0, ReferenceMarker &ref1,
                              int search_x, int search_y, AlignmentAlgorithm algo, RgbImage &patch);

/// Cut the region (x, y, w, h) of `src` and resample it to the size of `dst` (dst must be allocated).
/// Uses a separable Mitchell filter, like stbir_resize_uint8 in the original firmware.
/// Returns false when the scratch buffer cannot be allocated.
bool cut_and_resize(const RgbImage &src, int x, int y, int w, int h, RgbImage &dst);

}  // namespace esphome::ai_on_the_edge
