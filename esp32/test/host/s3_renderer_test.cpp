/*
   Host tests for S3 text placement and fitting against the actual .zi glyph ink.
*/

#include "appdisplay/S3Assets.h"
#include "appdisplay/S3Renderer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

extern "C" {
extern const uint8_t _binary_s3_assets_bin_start[] = {0};
extern const uint8_t _binary_s3_assets_bin_end[] = {0};
}

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                   \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                                   \
    }                                                                                 \
  } while (0)

struct Bounds {
  int left = 480, top = 480, right = 0, bottom = 0;
  bool has_pixels = false;
};

std::vector<uint8_t> read_bytes(const char *path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool initialize(appdisplay::s3::S3Renderer &renderer, const std::vector<uint8_t> &data) {
  auto assets = std::make_unique<appdisplay::s3::Package>();
  if (!assets->open(data.data(), data.size()))
    return false;
  const std::string manifest = R"({"screen":{"w":480,"h":480,"visible_w":480,"visible_h":480},"pages":{},"theme_vars":[]})";
  const std::string layout = R"({"pages":{}})";
  return renderer.init(reinterpret_cast<const uint8_t *>(manifest.data()), manifest.size(),
                       reinterpret_cast<const uint8_t *>(layout.data()), layout.size(), std::move(assets));
}

bool initialize_native_model(appdisplay::s3::S3Renderer &renderer,
                             const std::vector<uint8_t> &data) {
  auto assets = std::make_unique<appdisplay::s3::Package>();
  if (!assets->open(data.data(), data.size()))
    return false;
  const std::string manifest =
      R"({"screen":{"w":480,"h":480},"pages":{"test":{"id":7,"background":false}},"theme_vars":[]})";
  const std::string layout =
      R"({"pages":{"test":{"pic":0,"background":false,"objects":[{"n":"label","t":116,"x":8,"y":9,"w":40,"h":20,"pco":65535,"bco":0,"f":0,"txt":"old"}],"touch":[]}}})";
  return renderer.init(reinterpret_cast<const uint8_t *>(manifest.data()), manifest.size(),
                       reinterpret_cast<const uint8_t *>(layout.data()), layout.size(),
                       std::move(assets));
}

Bounds ink_bounds(const appdisplay::s3::S3Renderer &renderer) {
  Bounds bounds;
  const uint16_t *pixels = renderer.framebuffer();
  for (int y = 0; y < renderer.framebuffer_height(); ++y) {
    for (int x = 0; x < renderer.framebuffer_width(); ++x) {
      if (pixels[y * renderer.framebuffer_width() + x] == 0)
        continue;
      bounds.left = std::min(bounds.left, x);
      bounds.top = std::min(bounds.top, y);
      bounds.right = std::max(bounds.right, x + 1);
      bounds.bottom = std::max(bounds.bottom, y + 1);
      bounds.has_pixels = true;
    }
  }
  return bounds;
}

std::string asymmetric_glyph(appdisplay::s3::Font &font) {
  for (uint16_t code = 33; code <= 126; ++code) {
    const appdisplay::s3::Glyph *glyph = font.ensure_glyph(code);
    if (!glyph)
      continue;
    const int bitmap_w = glyph->left + glyph->width + glyph->right;
    int left = bitmap_w, top = font.height, right = 0, bottom = 0;
    for (int y = 0; y < font.height; ++y) {
      for (int x = 0; x < bitmap_w; ++x) {
        if (glyph->pixels[static_cast<size_t>(y) * bitmap_w + x] == 0)
          continue;
        left = std::min(left, x - glyph->left);
        right = std::max(right, x - glyph->left + 1);
        top = std::min(top, y);
        bottom = std::max(bottom, y + 1);
      }
    }
    if (left + right != glyph->width || top + bottom != font.height)
      return std::string(1, static_cast<char>(code));
  }
  return {};
}

}  // namespace

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "components/app_display_s3/src/s3_assets.bin";
  const std::vector<uint8_t> data = read_bytes(path);
  CHECK(!data.empty());

  auto renderer = std::make_unique<appdisplay::s3::S3Renderer>();
  CHECK(initialize(*renderer, data));

  appdisplay::s3::S3Renderer native_model(true);
  CHECK(initialize_native_model(native_model, data));
  CHECK(native_model.framebuffer() == nullptr);
  const auto page = native_model.manifest().pages.find("test");
  CHECK(page != native_model.manifest().pages.end());
  if (page != native_model.manifest().pages.end()) {
    native_model.load_page("test", page->second);
    CHECK(native_model.current_layout() != nullptr);
    CHECK(native_model.set_text("test", "label", "updated"));
    const uint32_t text_revision = native_model.revision();
    native_model.update_object("test_label", "pco", 0x1234);
    CHECK(native_model.revision() == text_revision + 1);
    native_model.set_visible("test_label", false);
    const auto label = native_model.visible_objects().find("test_label");
    CHECK(label != native_model.visible_objects().end());
    if (label != native_model.visible_objects().end()) {
      CHECK(label->second.txt == "updated");
      CHECK(label->second.pco == 0x1234);
      CHECK(!label->second.visible);
    }
  }

  appdisplay::s3::Package fonts;
  CHECK(fonts.open(data.data(), data.size()));
  std::vector<uint8_t> font_data;
  CHECK(fonts.font_data(0, font_data));
  appdisplay::s3::Font font;
  CHECK(appdisplay::s3::Package::parse_font(std::move(font_data), font));

  const std::string sample = asymmetric_glyph(font);
  CHECK(!sample.empty());
  if (!sample.empty()) {
    constexpr int box_x = 60, box_y = 70, box_w = 61, box_h = 31;
    renderer->immediate_xstr(box_x, box_y, box_w, box_h, 0, 65535, 0, 1, 1, 3, sample);
    const Bounds bounds = ink_bounds(*renderer);
    CHECK(bounds.has_pixels);
    CHECK(std::abs(bounds.left + bounds.right - (2 * box_x + box_w)) <= 1);
    CHECK(std::abs(bounds.top + bounds.bottom - (2 * box_y + box_h)) <= 1);
  }

  auto long_renderer = std::make_unique<appdisplay::s3::S3Renderer>();
  CHECK(initialize(*long_renderer, data));
  constexpr int label_x = 100, label_y = 120, label_w = 47, label_h = 24;
  long_renderer->immediate_xstr(label_x, label_y, label_w, label_h, 0, 65535, 0, 1, 1, 3,
                                "WWWWWWWWWWWW");
  const Bounds long_bounds = ink_bounds(*long_renderer);
  CHECK(long_bounds.has_pixels);
  CHECK(long_bounds.left >= label_x && long_bounds.right <= label_x + label_w);
  CHECK(long_bounds.right - long_bounds.left < label_w);

  if (g_failures) {
    std::fprintf(stderr, "s3 renderer: %d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("s3 renderer: ink alignment and long-label fitting passed\n");
  return 0;
}
