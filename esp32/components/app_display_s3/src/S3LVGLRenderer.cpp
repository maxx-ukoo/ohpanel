#include "appdisplay/S3LVGLRenderer.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

namespace appdisplay::s3 {
namespace {

lv_color_t to_lv_color(uint16_t rgb565) {
  const uint8_t r = static_cast<uint8_t>(((rgb565 >> 11) & 0x1F) * 255 / 31);
  const uint8_t g = static_cast<uint8_t>(((rgb565 >> 5) & 0x3F) * 255 / 63);
  const uint8_t b = static_cast<uint8_t>((rgb565 & 0x1F) * 255 / 31);
  return lv_color_make(r, g, b);
}

void style_box(lv_obj_t *obj, uint16_t color, bool visible) {
  lv_obj_remove_style_all(obj);
  lv_obj_set_style_bg_color(obj, to_lv_color(color), 0);
  lv_obj_set_style_bg_opa(obj, visible ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
}

}  // namespace

S3LVGLRenderer::S3LVGLRenderer(S3Renderer &model, lv_obj_t *screen)
    : model_(model), screen_(screen) {}

void S3LVGLRenderer::reset_assets() {
  images_.clear();
  fonts_.clear();
}

void S3LVGLRenderer::clear_scene() {
  if (screen_)
    lv_obj_clean(screen_);
  reset_assets();
  rendered_page_.clear();
  object_groups_.clear();
  rendered_objects_.clear();
  immediate_ops_.clear();
  rendered_revision_ = UINT32_MAX;
}

S3LVGLRenderer::FontView *S3LVGLRenderer::font(int id) {
  auto it = fonts_.find(id);
  if (it != fonts_.end())
    return it->second.get();

  Font *source = model_.font_asset(id);
  if (!source || source->height <= 0)
    return nullptr;

  auto view = std::make_unique<FontView>();
  view->source = source;
  view->font.get_glyph_dsc = get_glyph_dsc;
  view->font.get_glyph_bitmap = get_glyph_bitmap;
  view->font.line_height = source->height;
  view->font.base_line = 0;
  view->font.kerning = LV_FONT_KERNING_NONE;
  view->font.user_data = view.get();
  FontView *result = view.get();
  fonts_.emplace(id, std::move(view));
  return result;
}

bool S3LVGLRenderer::get_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc,
                                    uint32_t letter, uint32_t letter_next) {
  (void)letter_next;
  auto *view = static_cast<FontView *>(font->user_data);
  if (!view || !view->source || letter > UINT16_MAX)
    return false;

  uint16_t code = static_cast<uint16_t>(letter);
  const Glyph *glyph = view->source->ensure_glyph(code);
  if (!glyph && code != '?') {
    code = '?';
    glyph = view->source->ensure_glyph(code);
  }
  if (!glyph)
    return false;

  *dsc = {};
  dsc->resolved_font = font;
  dsc->adv_w = glyph->width;
  dsc->box_w = static_cast<uint16_t>(glyph->left + glyph->width + glyph->right);
  dsc->box_h = static_cast<uint16_t>(view->source->height);
  dsc->ofs_x = -static_cast<int16_t>(glyph->left);
  dsc->ofs_y = 0;
  dsc->format = LV_FONT_GLYPH_FORMAT_A8;
  dsc->is_placeholder = false;
  dsc->gid.index = code;
  return true;
}

const void *S3LVGLRenderer::get_glyph_bitmap(lv_font_glyph_dsc_t *dsc,
                                              lv_draw_buf_t *draw_buf) {
  if (!draw_buf || !draw_buf->data)
    return nullptr;
  if (!dsc->resolved_font)
    return nullptr;
  auto *view = static_cast<FontView *>(dsc->resolved_font->user_data);
  if (!view || !view->source)
    return nullptr;
  const Glyph *glyph = view->source->ensure_glyph(static_cast<uint16_t>(dsc->gid.index));
  if (!glyph)
    return nullptr;

  const size_t width = static_cast<size_t>(dsc->box_w);
  const size_t height = static_cast<size_t>(dsc->box_h);
  const size_t stride = draw_buf->header.stride;
  const size_t bitmap_size = width * height;
  const size_t draw_buf_size = stride * height;
  if (stride < width || draw_buf->header.h < height ||
      draw_buf->data_size < draw_buf_size || glyph->pixels.size() < bitmap_size)
    return nullptr;

  std::fill(draw_buf->data, draw_buf->data + draw_buf_size, 0);
  for (size_t y = 0; y < height; ++y) {
    uint8_t *row = draw_buf->data + y * stride;
    const uint8_t *source = glyph->pixels.data() + y * width;
    std::transform(source, source + width, row,
                   [](uint8_t alpha) { return static_cast<uint8_t>(alpha * 255 / 7); });
  }
  // LVGL's software renderer casts this callback result back to lv_draw_buf_t*.
  return draw_buf;
}

S3LVGLRenderer::Image *S3LVGLRenderer::image(int id, int src_x, int src_y,
                                             int width, int height) {
  const std::string key = std::to_string(id) + ":" + std::to_string(src_x) + ":" +
                          std::to_string(src_y) + ":" + std::to_string(width) + ":" +
                          std::to_string(height);
  auto it = images_.find(key);
  if (it != images_.end())
    return it->second.get();

  Picture picture;
  if (id < 0 || !model_.picture_asset(id, picture) || picture.w <= 0 || picture.h <= 0)
    return nullptr;

  src_x = std::max(0, src_x);
  src_y = std::max(0, src_y);
  if (src_x >= picture.w || src_y >= picture.h)
    return nullptr;
  width = width > 0 ? std::min(width, picture.w - src_x) : picture.w - src_x;
  height = height > 0 ? std::min(height, picture.h - src_y) : picture.h - src_y;
  if (width <= 0 || height <= 0)
    return nullptr;

  auto result = std::make_unique<Image>();
  const size_t pixels = static_cast<size_t>(width) * height;
  const size_t rgb_bytes = pixels * sizeof(uint16_t);
  result->data.resize(rgb_bytes + (picture.alpha ? pixels : 0));
  auto *rgb = reinterpret_cast<uint16_t *>(result->data.data());
  for (int y = 0; y < height; ++y) {
    const size_t src = static_cast<size_t>(src_y + y) * picture.w + src_x;
    std::memcpy(rgb + static_cast<size_t>(y) * width,
                picture.rgb.data() + src, static_cast<size_t>(width) * sizeof(uint16_t));
    if (picture.alpha) {
      std::memcpy(result->data.data() + rgb_bytes + static_cast<size_t>(y) * width,
                  picture.a.data() + src, static_cast<size_t>(width));
    }
  }

  result->descriptor.header.magic = LV_IMAGE_HEADER_MAGIC;
  result->descriptor.header.cf = picture.alpha ? LV_COLOR_FORMAT_RGB565A8 : LV_COLOR_FORMAT_RGB565;
  result->descriptor.header.w = static_cast<uint16_t>(width);
  result->descriptor.header.h = static_cast<uint16_t>(height);
  result->descriptor.header.stride = static_cast<uint16_t>(width * sizeof(uint16_t));
  result->descriptor.data_size = static_cast<uint32_t>(result->data.size());
  result->descriptor.data = result->data.data();
  Image *stored = result.get();
  images_.emplace(key, std::move(result));
  return stored;
}

lv_obj_t *S3LVGLRenderer::create_label(lv_obj_t *parent, int16_t x, int16_t y,
                                        int16_t w, int16_t h, int font_id,
                                        uint16_t colour, int16_t xcen, int16_t ycen,
                                        const std::string &text, int background_mode,
                                        uint16_t background) {
  if (background_mode == 1) {
    lv_obj_t *box = lv_obj_create(parent);
    style_box(box, background, true);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
  }
  lv_obj_t *label = lv_label_create(parent);
  style_box(label, background, false);
  FontView *font_view = font(font_id);
  if (font_view)
    lv_obj_set_style_text_font(label, &font_view->font, 0);
  lv_obj_set_style_text_color(label, to_lv_color(colour), 0);
  lv_obj_set_style_text_align(label, xcen == 1 ? LV_TEXT_ALIGN_CENTER :
                                     xcen == 2 ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_label_set_text(label, text.c_str());
  const int line_height = font_view ? static_cast<int>(font_view->font.line_height) : 0;
  const int vertical_offset = ycen == 1 ? std::max(0, (h - line_height) / 2) :
                              ycen == 2 ? std::max(0, h - line_height) : 0;
  lv_obj_set_pos(label, x, static_cast<lv_coord_t>(y + vertical_offset));
  lv_obj_set_size(label, w, h);
  return label;
}

void S3LVGLRenderer::create_picture(lv_obj_t *parent, int16_t x, int16_t y,
                                     int16_t w, int16_t h, int pic_id,
                                     int src_x, int src_y) {
  Image *source = image(pic_id, src_x, src_y, w, h);
  if (!source)
    return;
  lv_obj_t *img = lv_image_create(parent);
  lv_image_set_src(img, &source->descriptor);
  lv_obj_set_pos(img, x, y);
  lv_obj_set_size(img, source->descriptor.header.w, source->descriptor.header.h);
}

void S3LVGLRenderer::create_object(lv_obj_t *parent, const LayoutObject &obj) {
  if (!obj.visible || obj.w <= 0 || obj.h <= 0)
    return;

  switch (obj.type) {
    case ObjectType::ValueText:
    case ObjectType::ScrollText:
      create_label(parent, obj.x, obj.y, obj.w, obj.h, obj.f, obj.pco,
                   obj.xc, obj.yc, obj.txt, obj.sta, obj.bco);
      break;

    case ObjectType::Picture:
      create_picture(parent, obj.x, obj.y, obj.w, obj.h, obj.pic);
      break;

    case ObjectType::Button: {
      const int picture_id = obj.val != 0 && obj.pic2 >= 0 ? obj.pic2 : obj.pic;
      if (obj.sta == 1 && picture_id < 0) {
        lv_obj_t *box = lv_obj_create(parent);
        style_box(box, obj.bco, true);
        lv_obj_set_pos(box, obj.x, obj.y);
        lv_obj_set_size(box, obj.w, obj.h);
      }
      create_picture(parent, obj.x, obj.y, obj.w, obj.h, picture_id);
      if (!obj.txt.empty())
        create_label(parent, obj.x, obj.y, obj.w, obj.h, obj.f, obj.pco,
                     obj.xc, obj.yc, obj.txt);
      break;
    }

    case ObjectType::Progress:
    case ObjectType::Slider: {
      lv_obj_t *bar = obj.type == ObjectType::Slider
          ? lv_slider_create(parent) : lv_bar_create(parent);
      const uint16_t track_colour = obj.bco ? obj.bco : 52857;
      const uint16_t indicator_colour = obj.bco1 ? obj.bco1 : 30927;
      lv_obj_remove_style_all(bar);
      lv_obj_set_style_bg_color(bar, to_lv_color(track_colour), LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_bg_color(bar, to_lv_color(indicator_colour), LV_PART_INDICATOR);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
      if (obj.type == ObjectType::Slider) {
        lv_obj_set_style_bg_color(bar, to_lv_color(indicator_colour), LV_PART_KNOB);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_KNOB);
      }
      lv_obj_set_style_radius(bar, 0, LV_PART_MAIN);
      lv_obj_set_style_radius(bar, 0, LV_PART_INDICATOR);
      lv_bar_set_range(bar, 0, 100);
      lv_bar_set_value(bar, std::clamp<int>(obj.val, 0, 100), LV_ANIM_OFF);
      lv_obj_set_pos(bar, obj.x, obj.y);
      lv_obj_set_size(bar, obj.w, obj.h);
      break;
    }

    case ObjectType::Hotspot:
      break;
  }
}

void S3LVGLRenderer::create_immediate(const ImmediateOp &op) {
  switch (op.kind) {
    case ImmediateOp::Kind::Fill: {
      lv_obj_t *box = lv_obj_create(screen_);
      style_box(box, op.colour, true);
      lv_obj_set_pos(box, op.x, op.y);
      lv_obj_set_size(box, op.w, op.h);
      break;
    }
    case ImmediateOp::Kind::Circle: {
      lv_obj_t *circle = lv_obj_create(screen_);
      style_box(circle, op.colour, true);
      lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_pos(circle, op.x - op.radius, op.y - op.radius);
      lv_obj_set_size(circle, op.radius * 2 + 1, op.radius * 2 + 1);
      break;
    }
    case ImmediateOp::Kind::Picture:
      create_picture(screen_, op.x, op.y, op.w, op.h, op.pic_id, op.src_x, op.src_y);
      break;
    case ImmediateOp::Kind::Text:
      if (op.sta == 0)
        create_picture(screen_, op.x, op.y, op.w, op.h, op.bco, op.x, op.y);
      create_label(screen_, op.x, op.y, op.w, op.h, op.font,
                   static_cast<uint16_t>(op.pco), op.xcen, op.ycen, op.text,
                   op.sta, static_cast<uint16_t>(op.bco));
      break;
  }
}

void S3LVGLRenderer::replay_immediate() {
  for (const ImmediateOp &op : immediate_ops_)
    create_immediate(op);
}

bool S3LVGLRenderer::same_object(const LayoutObject &left, const LayoutObject &right) {
  return left.name == right.name && left.component == right.component &&
         left.type == right.type && left.x == right.x && left.y == right.y &&
         left.w == right.w && left.h == right.h && left.pco == right.pco &&
         left.bco == right.bco && left.pic == right.pic && left.pic2 == right.pic2 &&
         left.sta == right.sta && left.xc == right.xc && left.yc == right.yc &&
         left.wid == right.wid && left.hig == right.hig && left.txt == right.txt &&
         left.val == right.val && left.f == right.f && left.bco1 == right.bco1 &&
         left.visible == right.visible;
}

void S3LVGLRenderer::sync() {
  if (!screen_ || rendered_revision_ == model_.revision())
    return;

  const bool page_changed = rendered_page_ != model_.current_page();

  const PageLayout *layout = model_.current_layout();
  if (!layout) {
    // No layout, nothing to render
    rendered_page_ = model_.current_page();
    rendered_revision_ = model_.revision();
    return;
  }

  if (page_changed) {
    // Create new screen for atomic transition
    lv_obj_t *new_screen = lv_obj_create(nullptr);
    lv_obj_remove_style_all(new_screen);
    lv_obj_set_style_bg_opa(new_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(new_screen, lv_color_black(), 0);
    lv_obj_set_size(new_screen, 480, 480);
    lv_obj_remove_flag(new_screen, LV_OBJ_FLAG_SCROLLABLE);

    // Create background picture for new page
    if (layout->background)
      create_picture(new_screen, 0, 0, 480, 480, layout->pic);

    // Render objects for new page on the new screen
    const auto &objects = model_.visible_objects();
    for (const std::string &key : layout->order) {
      const auto it = objects.find(key);
      if (it == objects.end() || it->second.type == ObjectType::Hotspot)
        continue;

      lv_obj_t *container = lv_obj_create(new_screen);
      lv_obj_remove_style_all(container);
      lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
      lv_obj_set_pos(container, 0, 0);
      lv_obj_set_size(container, 480, 480);
      lv_obj_remove_flag(container, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_remove_flag(container, LV_OBJ_FLAG_CLICKABLE);

      create_object(container, it->second);
      // Track for next comparison
      rendered_objects_[key] = it->second;
    }

    // Replay immediate ops on new screen
    for (const ImmediateOp &op : immediate_ops_)
      create_immediate_on_screen(new_screen, op);

    // Atomic screen load - LVGL switches in one step; we hold the LVGL lock,
    // so no refresh can run mid-build and show a half-built page.
    lv_obj_t *old_screen = screen_;
    lv_scr_load(new_screen);
    if (old_screen)
      lv_obj_delete(old_screen);   // lv_scr_load does not delete it: no leak
    screen_ = new_screen;
    rendered_page_ = model_.current_page();
    // The per-object containers were children of the old (deleted) screen.
    object_groups_.clear();
  } else {
    // Same page - update existing objects in place
    const auto &objects = model_.visible_objects();
    for (const std::string &key : layout->order) {
      const auto it = objects.find(key);
      if (it == objects.end() || it->second.type == ObjectType::Hotspot)
        continue;

      auto group = object_groups_.find(key);
      if (group == object_groups_.end()) {
        lv_obj_t *container = lv_obj_create(screen_);
        lv_obj_remove_style_all(container);
        lv_obj_set_style_bg_opa(container, LV_OPA_TRANSP, 0);
        lv_obj_set_pos(container, 0, 0);
        lv_obj_set_size(container, 480, 480);
        lv_obj_remove_flag(container, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_remove_flag(container, LV_OBJ_FLAG_CLICKABLE);
        group = object_groups_.emplace(key, container).first;
      }

      auto previous = rendered_objects_.find(key);
      if (previous == rendered_objects_.end() ||
          !same_object(previous->second, it->second)) {
        lv_obj_clean(group->second);
        create_object(group->second, it->second);
        rendered_objects_[key] = it->second;
      }
    }
  }

  rendered_revision_ = model_.revision();
}

void S3LVGLRenderer::create_immediate_on_screen(lv_obj_t *scr, const ImmediateOp &op) {
  switch (op.kind) {
    case ImmediateOp::Kind::Fill: {
      lv_obj_t *box = lv_obj_create(scr);
      style_box(box, op.colour, true);
      lv_obj_set_pos(box, op.x, op.y);
      lv_obj_set_size(box, op.w, op.h);
      break;
    }
    case ImmediateOp::Kind::Circle: {
      lv_obj_t *circle = lv_obj_create(scr);
      style_box(circle, op.colour, true);
      lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_pos(circle, op.x - op.radius, op.y - op.radius);
      lv_obj_set_size(circle, op.radius * 2 + 1, op.radius * 2 + 1);
      break;
    }
    case ImmediateOp::Kind::Picture:
      create_picture(scr, op.x, op.y, op.w, op.h, op.pic_id, op.src_x, op.src_y);
      break;
    case ImmediateOp::Kind::Text:
      if (op.sta == 0)
        create_picture(scr, op.x, op.y, op.w, op.h, op.bco, op.x, op.y);
      create_label(scr, op.x, op.y, op.w, op.h, op.font,
                   static_cast<uint16_t>(op.pco), op.xcen, op.ycen, op.text,
                   op.sta, static_cast<uint16_t>(op.bco));
      break;
  }
}

void S3LVGLRenderer::immediate_fill(int16_t x, int16_t y, int16_t w, int16_t h,
                                     uint16_t colour) {
  ImmediateOp op;
  op.kind = ImmediateOp::Kind::Fill;
  op.x = x; op.y = y; op.w = w; op.h = h; op.colour = colour;
  immediate_ops_.push_back(op);
  create_immediate(immediate_ops_.back());
}

void S3LVGLRenderer::immediate_cir(int16_t x, int16_t y, int16_t r,
                                    uint16_t colour) {
  ImmediateOp op;
  op.kind = ImmediateOp::Kind::Circle;
  op.x = x; op.y = y; op.radius = r; op.colour = colour;
  immediate_ops_.push_back(op);
  create_immediate(immediate_ops_.back());
}

void S3LVGLRenderer::immediate_xpic(int16_t x, int16_t y, int16_t w, int16_t h,
                                     int16_t src_x, int16_t src_y, int pic_id) {
  ImmediateOp op;
  op.kind = ImmediateOp::Kind::Picture;
  op.x = x; op.y = y; op.w = w; op.h = h;
  op.src_x = src_x; op.src_y = src_y; op.pic_id = pic_id;
  immediate_ops_.push_back(op);
  create_immediate(immediate_ops_.back());
}

void S3LVGLRenderer::immediate_picq(int16_t x, int16_t y, int16_t w, int16_t h,
                                     int pic_id) {
  immediate_xpic(x, y, w, h, x, y, pic_id);
}

void S3LVGLRenderer::immediate_xstr(int16_t x, int16_t y, int16_t w, int16_t h,
                                     int16_t font_id, int pco, int bco,
                                     int16_t xcen, int16_t ycen, int16_t sta,
                                     const std::string &text) {
  ImmediateOp op;
  op.kind = ImmediateOp::Kind::Text;
  op.x = x; op.y = y; op.w = w; op.h = h;
  op.font = font_id; op.pco = pco; op.bco = bco;
  op.xcen = xcen; op.ycen = ycen; op.sta = sta; op.text = text;
  immediate_ops_.push_back(std::move(op));
  create_immediate(immediate_ops_.back());
}

}  // namespace appdisplay::s3
