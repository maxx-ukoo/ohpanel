#pragma once

#include "appdisplay/S3Renderer.h"

#include <lvgl.h>

#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace appdisplay::s3 {

class S3LVGLRenderer {
 public:
  S3LVGLRenderer(S3Renderer &model, lv_obj_t *screen);

  void clear_scene();
  void sync();

  void immediate_fill(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colour);
  void immediate_cir(int16_t x, int16_t y, int16_t r, uint16_t colour);
  void immediate_xpic(int16_t x, int16_t y, int16_t w, int16_t h,
                      int16_t src_x, int16_t src_y, int pic_id);
  void immediate_picq(int16_t x, int16_t y, int16_t w, int16_t h, int pic_id);
  void immediate_xstr(int16_t x, int16_t y, int16_t w, int16_t h, int16_t font,
                      int pco, int bco, int16_t xcen, int16_t ycen, int16_t sta,
                      const std::string &text);

 private:
  struct FontView {
    lv_font_t font{};
    Font *source = nullptr;
    std::vector<uint8_t> bitmap;
  };

  struct Image {
    lv_image_dsc_t descriptor{};
    std::vector<uint8_t> data;
  };

  struct ImmediateOp {
    enum class Kind { Fill, Circle, Picture, Text } kind = Kind::Fill;
    int16_t x = 0, y = 0, w = 0, h = 0;
    int16_t src_x = 0, src_y = 0, radius = 0;
    int16_t font = 0, xcen = 0, ycen = 0, sta = 0;
    int pic_id = -1, pco = 0, bco = 0;
    uint16_t colour = 0;
    std::string text;
  };

  static bool get_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc,
                            uint32_t letter, uint32_t letter_next);
  static const void *get_glyph_bitmap(lv_font_glyph_dsc_t *dsc, lv_draw_buf_t *draw_buf);

  FontView *font(int id);
  Image *image(int id, int src_x, int src_y, int width, int height);
  lv_obj_t *create_label(lv_obj_t *parent, int16_t x, int16_t y, int16_t w, int16_t h,
                         int font_id, uint16_t colour, int16_t xcen, int16_t ycen,
                         const std::string &text, int background_mode = 0,
                         uint16_t background = 0);
  void create_picture(lv_obj_t *parent, int16_t x, int16_t y, int16_t w, int16_t h,
                      int pic_id, int src_x = 0, int src_y = 0);
  void create_object(lv_obj_t *parent, const LayoutObject &object);
  void replay_immediate();
  void create_immediate(const ImmediateOp &op);
  void reset_assets();
  void create_immediate_on_screen(lv_obj_t *scr, const ImmediateOp &op);
  static bool same_object(const LayoutObject &left, const LayoutObject &right);

  S3Renderer &model_;
  lv_obj_t *screen_;
  std::string rendered_page_;
  uint32_t rendered_revision_ = UINT32_MAX;
  std::map<int, std::unique_ptr<FontView>> fonts_;
  std::map<std::string, std::unique_ptr<Image>> images_;
  std::unordered_map<std::string, lv_obj_t *> object_groups_;
  std::unordered_map<std::string, LayoutObject> rendered_objects_;
  std::vector<ImmediateOp> immediate_ops_;
};

}  // namespace appdisplay::s3
