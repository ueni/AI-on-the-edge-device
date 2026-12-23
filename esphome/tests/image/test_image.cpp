// Host test of the image pipeline: alignment of a shifted and rotated picture with the
// alignment markers of the original firmware (data/, from sd-card/config of the original).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "image.h"

using namespace esphome::ai_on_the_edge;

static int failures = 0;
#define CHECK(cond, ...)                         \
  do {                                           \
    if (!(cond)) {                               \
      failures++;                                \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                       \
      printf("\n");                              \
    }                                            \
  } while (0)

static bool load(const std::string &dir, const std::string &name, RgbImage &img) {
  int w = 0, h = 0;
  std::ifstream size(dir + "/" + name + ".size");
  size >> w >> h;
  std::ifstream f(dir + "/" + name + ".rgb", std::ios::binary);
  if (!f || w <= 0 || !img.allocate(w, h))
    return false;
  f.read((char *) img.data(), img.size());
  return (size_t) f.gcount() == img.size();
}

// Mean absolute difference of a region between two images
static double region_diff(const RgbImage &a, const RgbImage &b, int x, int y, int w, int h) {
  double sum = 0;
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      for (int c = 0; c < 3; c++)
        sum += std::abs((int) a.pixel(xx, yy)[c] - (int) b.pixel(xx, yy)[c]);
  return sum / (w * h * 3);
}

int main(int argc, char **argv) {
  std::string dir = argv[1];
  RgbImage reference, moved, tmp;
  ReferenceMarker m0, m1;
  CHECK(load(dir, "reference", reference), "load reference");
  CHECK(load(dir, "moved", moved), "load moved");
  CHECK(load(dir, "marker0", m0.image), "load marker0");
  CHECK(load(dir, "marker1", m1.image), "load marker1");
  if (failures)
    return 1;
  // positions of ref0_org.jpg / ref1_org.jpg in reference.jpg
  m0.target_x = 119;
  m0.target_y = 273;
  m1.target_x = 456;
  m1.target_y = 138;

  // the markers are found at their position in the reference picture
  for (auto algo : {AlignmentAlgorithm::DEFAULT, AlignmentAlgorithm::HIGH_ACCURACY}) {
    find_template(reference, m0, 20, 20, algo);
    find_template(reference, m1, 20, 20, algo);
    CHECK(std::abs(m0.found_x - 119) <= 1 && std::abs(m0.found_y - 273) <= 1, "marker0 found at %d,%d", m0.found_x,
          m0.found_y);
    CHECK(std::abs(m1.found_x - 456) <= 1 && std::abs(m1.found_y - 138) <= 1, "marker1 found at %d,%d", m1.found_x,
          m1.found_y);
  }

  // a darker picture with less contrast (other exposure, night) than the one the markers were cut
  // from: the markers are still found at their position (the pixel difference of the original
  // firmware chose the brightest place at the edge of the search range instead)
  for (auto scale : {0.35f, 1.6f}) {
    RgbImage dark;
    dark.copy_from(reference);
    for (size_t i = 0; i < dark.size(); i++)
      dark.data()[i] = (uint8_t) std::min(255.0f, 12.0f + dark.data()[i] * scale);
    for (auto algo : {AlignmentAlgorithm::DEFAULT, AlignmentAlgorithm::HIGH_ACCURACY}) {
      ReferenceMarker d0, d1;
      d0.image.copy_from(m0.image);
      d1.image.copy_from(m1.image);
      d0.target_x = 119, d0.target_y = 273, d1.target_x = 456, d1.target_y = 138;
      find_template(dark, d0, 20, 20, algo);
      find_template(dark, d1, 20, 20, algo);
      CHECK(std::abs(d0.found_x - 119) <= 1 && std::abs(d0.found_y - 273) <= 1,
            "brightness x%.2f: marker0 found at %d,%d", scale, d0.found_x, d0.found_y);
      CHECK(std::abs(d1.found_x - 456) <= 1 && std::abs(d1.found_y - 138) <= 1,
            "brightness x%.2f: marker1 found at %d,%d", scale, d1.found_x, d1.found_y);
    }
  }

  // digit ROI of config.ini (main.dig2 343 126 30 54) before alignment differs ...
  double before = region_diff(reference, moved, 343, 126, 30, 54);
  double ana_before = region_diff(reference, moved, 432, 230, 92, 92);
  AlignmentResult res = align_image(moved, tmp, m0, m1, 20, 20, AlignmentAlgorithm::DEFAULT, false);
  printf("alignment: dx %d dy %d angle %.2f\n", res.dx, res.dy, res.angle);
  double after = region_diff(reference, moved, 343, 126, 30, 54);
  printf("digit ROI mean difference: before %.1f, after %.1f\n", before, after);
  // the picture was rotated by 1.5 degrees (PIL, counter clockwise): the correction has the same size
  CHECK(std::fabs(std::fabs(res.angle) - 1.5f) < 0.3f, "angle %.2f, expected about 1.5", res.angle);
  CHECK(after < before / 2, "alignment did not improve the ROI (%.1f -> %.1f)", before, after);
  CHECK(after < 12, "ROI still differs after alignment (%.1f)", after);
  // analog ROI (main.ana1 432 230 92 92)
  double ana = region_diff(reference, moved, 432, 230, 92, 92);
  printf("analog ROI mean difference: before %.1f, after %.1f\n", ana_before, ana);
  CHECK(ana < ana_before / 2, "analog ROI not improved by the alignment (%.1f -> %.1f)", ana_before, ana);

  // fast algorithm: the second round reuses the position
  RgbImage again;
  again.copy_from(reference);
  ReferenceMarker f0, f1;
  f0.image.copy_from(m0.image);
  f1.image.copy_from(m1.image);
  f0.target_x = 119, f0.target_y = 273, f1.target_x = 456, f1.target_y = 138;
  align_image(again, tmp, f0, f1, 20, 20, AlignmentAlgorithm::FAST, false);
  again.copy_from(reference);
  AlignmentResult fast = align_image(again, tmp, f0, f1, 20, 20, AlignmentAlgorithm::FAST, false);
  CHECK(fast.fast_hit, "fast alignment did not reuse the previous position");

  // resize: a uniform region stays uniform, sizes are as requested
  RgbImage roi;
  roi.allocate(20, 32);
  cut_and_resize(reference, 0, 0, 30, 54, roi);
  RgbImage white;
  white.allocate(100, 100);
  white.fill(200);
  cut_and_resize(white, 4, 4, 92, 92, roi);
  bool uniform = true;
  for (size_t i = 0; i < roi.size(); i++)
    uniform &= roi.data()[i] == 200;
  CHECK(uniform, "resize of a uniform region is not uniform");

  // JPEG header parsing
  std::ifstream jf(dir + "/../reference.jpg", std::ios::binary);
  std::vector<uint8_t> jpg((std::istreambuf_iterator<char>(jf)), {});
  int w = 0, h = 0;
  CHECK(jpeg_dimensions(jpg.data(), jpg.size(), &w, &h) && w == 640 && h == 480, "jpeg size %dx%d", w, h);

  printf("%s\n", failures ? "FAILED" : "all image tests passed");
  return failures ? 1 : 0;
}
