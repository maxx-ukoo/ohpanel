/*
   S3 renderer: 480×480 RGB565 framebuffer for ESP32-S3.
   Parses S3 layout and manifest, updates object state from Nextion command stream,
   renders immediate draws and throttled full-page redraws into the PSRAM framebuffer,
   and synthesises Touch/Point/Event/Value messages for touch hit-testing.

   Design notes (matching the decisions recorded in the migration plan):
   - Layout JSON pages dict keyed by page name; each page has pic, objects, touch, background.
   - Manifest pages dict is name→{id, background, crop, close?}; picture map
     is background→slot→state→picture ID; theme_vars supplies the theme globals.
   - Object types [1,55,98,106,109,112,116]; fields n,t,x,y,w,h plus compact
     type-specific fields (f,pco,bco,sta,xc,yc,txt,pic,wid,hig).
   - .zi font decoder: glyph alpha 0..7, bitmap spans left+width+right columns,
     starts at pen-left, advance by width; UTF-8 decode fallback to '?'.
   - Pictures: deduplicated RGB565+optional A8 blobs zlib-compressed in s3_assets.bin,
     decoded into PSRAM. Picture IDs referenced from layout resolve through the
     manifest's background→slot→state→id map.
   - Framebuffer: 480×480 RGB565, always in PSRAM. Dirty rects restore base background
     plus visible page objects in draw order.
   - Immediate draws (fill/cir/cirs/xpic/picq/xstr) persist until overwritten.
   - Page load resets overlays and synthesises Nextion page-load Event.
   - Touch synthesis: release-only hotspots, press/release pairs, slider Value names
     (tag+"s"/tag+"u" for tags >4 chars, tag itself for 4-char tags), swipes
     (≥100 px; none when still), keypad key/button<k> semantics.
   - Messages queued during Engine::send() are drained after it returns to avoid
     reentrant Engine::on_message.
*/

#pragma once

#include "appdisplay/Engine.h"
#include "appdisplay/S3Assets.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace appdisplay::s3 {

// Object type identifiers (matching the S3 layout type inventory).
enum class ObjectType : uint8_t {
  Slider = 1,      // 1: slider
  ScrollText = 55, // 55: scrolling text field (drawn as a text field)
  Button = 98,     // 98: button with picture
  Progress = 106,  // 106: progress bar
  Hotspot = 109,   // 109: hotspot (release only)
  Picture = 112,   // 112: picture draw
  ValueText = 116  // 116: text field (sta=0/1/2/3)
};

// Page-level layout metadata (background picture and draw order).
struct PageLayout {
  int pic = -1;
  bool background = false;
  std::vector<std::string> order;
};

// A layout object as parsed from the S3 JSON.
struct LayoutObject {
  std::string name;
  std::string component;                 // component name from touch "c" field (for hotspots)
  ObjectType type;
  int16_t x = 0, y = 0, w = 0, h = 0;   // position/size (post-shift)
  uint16_t pco = 0, bco = 0;             // colours (RGB565, full 16-bit range)
  int16_t pic = 0, pic2 = 0;             // picture IDs
  int16_t sta = 0;                       // status/state flag
  int16_t xc = 0, yc = 0;                // centre for arcs/text
  int16_t wid = 0, hig = 0;              // slider dimensions
  std::string txt;                       // text content
  // runtime / dynamic fields sent by Engine
  int16_t val = 0;                       // slider value (0..100)
  int16_t f = 0;                         // font ID for text objects
  uint16_t bco1 = 0;                     // slider accent colour
  bool visible = true;
};

struct DirtyRect {
  int16_t x = 0, y = 0, w = 0, h = 0;
};

// S3 manifest page entry: name→{id, background, crop?, close?}
struct ManifestPage {
  int id = -1;
  bool background = false;   // True → this page has a background picture
  std::vector<int> crop;     // picture IDs to crop from the background (ordered)
  bool close = false;        // whether close cross is present
};

// S3 manifest overall: page IDs, picture maps, theme vars, boxes, screen size
struct Manifest {
  int screen_w = 480, screen_h = 480;
  int visible_w = 480, visible_h = 480;
  std::vector<std::string> theme_vars; // e.g. ['th_tile','th_ttext','th_tdim','th_pill','th_title','th_ton','th_tontext']
  // page name → ManifestPage
  std::unordered_map<std::string, ManifestPage> pages;
  // background picture ID → {slot→{state→picture ID}}
  // e.g. manifest.picture_map["aurora"]["0"]["on"] = 51
  std::unordered_map<std::string, std::unordered_map<int, std::unordered_map<int, int>>> picture_map;
  // boxes: page name → object name → {x,y,w,h} firmware-drawn areas
  std::unordered_map<std::string, std::unordered_map<std::string, std::vector<int>>> boxes;
};

// Base background colour per theme variable (as RGB565).
static constexpr uint16_t BG_DEFAULT = 0x0000;       // black
static constexpr uint16_t TEXT_DEFAULT = 0xFFFF;    // white
static constexpr uint16_t DIM_DEFAULT = 52857;      // light dim (RGB565 = 0xC8C8)

// Forward declarations.
class S3Renderer;

// Touch event synthesis.
struct TouchEvent {
  enum class Type { Press, Release, Move, Swipe };
  Type type = Type::Release;
  int16_t x = 0, y = 0;
  std::string component; // touch area name from layout
  std::string value;     // e.g. "release", "pressed", or slider Value name
};

// Slider value name convention: for tags >4 chars, "tag+s" while moving,
// "tag+u" on release; for 4-char tags, the tag itself.
inline std::string slider_value_name(const std::string &tag, bool moving) {
  if (tag.size() > 4)
    return moving ? tag + "s" : tag + "u";
  return tag; // four-char tag: report the tag itself
}

// ---------------------------------------------------------------------------
// S3 layout and touch model. The framebuffer backend remains available for host
// tests; firmware uses S3LVGLRenderer for screen output.
// ---------------------------------------------------------------------------

class S3Renderer {
 public:
  static constexpr size_t kMaxDirtyRectCount = 16;

  explicit S3Renderer(bool native_backend = false);
  ~S3Renderer() = default;

  // Initialise from the inflated manifest and layout.
  // manifest_json_z and layout_json_z are the zlib-compressed JSON blobs
  // embedded in the firmware by gen_display_assets.py.
  bool init(const uint8_t *manifest_json_z, size_t manifest_z_size,
            const uint8_t *layout_json_z, size_t layout_z_size,
            std::unique_ptr<appdisplay::s3::Package> assets);

  // Call once at start-up: decode manifest, layout, build lookup tables.
  void build();

  // Page management.
  // Load a named page: synthesises the page-load Event so Engine::on_page_loaded runs.
  // layout_page is the page name from the S3 layout JSON.
  // manifest_entry is the matching ManifestPage from the decoded manifest.
  void load_page(const std::string &layout_page, const ManifestPage &manifest_entry);

  // Set an object's text on a page (whether or not it is the current page).
  // Returns true if the text changed.
  bool set_text(const std::string &page, const std::string &name, const std::string &text);

  // Refresh the host framebuffer backend; LVGL firmware consumes model revisions.
  void refresh();

  // Called by the display task after the Engine call returns; drains queued
  // messages that Engine::send() accumulated while link_ was active.
  void drain_queued_messages();

  // Object / state updates from the Nextion command stream.
  // Called per-command from the Engine's command decoder (or from our own
  // immediate-draw path). obj_name is the layout object name.
  void update_object(const std::string &obj_name, const std::string &attr, int value);
  void update_object_attrs(const std::string &obj_name,
                           int pco = -1, int bco = -1, int pic = -1, int pic2 = -1,
                           int sta = -1, int16_t val = -1, int bco1 = -1,
                           const std::string &txt = "", int16_t wid = -1, int16_t hig = -1);

  // Set object visibility
  void set_visible(const std::string &obj_name, bool visible);
  // Set visibility of every object on the current page ("vis 255,1/0").
  void set_all_visible(bool visible);

  // Current page name (layout/manifest page key).
  const std::string &current_page() const { return current_page_; }
  const PageLayout *current_layout() const;
  Font *font_asset(int id);
  bool picture_asset(int id, Picture &out);
  uint32_t revision() const { return revision_; }

  // Immediate draws retained for the host framebuffer backend.
  void immediate_fill(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colour);
  void immediate_cir(int16_t x, int16_t y, int16_t r, uint16_t colour);
  void immediate_cirs(int16_t x, int16_t y, int16_t r, uint16_t colour);
  void immediate_xpic(int16_t x, int16_t y, int16_t w, int16_t h,
                       int16_t src_x, int16_t src_y, int pic_id);
  void immediate_picq(int16_t x, int16_t y, int16_t w, int16_t h, int pic_id);
  void immediate_xstr(int16_t x, int16_t y, int16_t w, int16_t h,
                       int16_t font, int pco, int bco,
                       int16_t xcen, int16_t ycen, int16_t sta,
                       const std::string &text);

  // Object / state updates from the Nextion command stream, synthesised from
  // Engine messages (engine_message), page-load events, touch releases,
  // slider value changes, swipe gestures, and keypad input.
  void handle_engine_message(const nextion::Message &msg);
  void handle_page_loaded(const std::string &name);
  void handle_touch(const TouchEvent &ev);
  void handle_slider_value(const std::string &component, const std::string &value);
  void handle_swipe(const std::string &direction);
  void handle_keypad(const std::string &code);

  // Touch hit-testing: given screen coordinates (x,y), return the touched object
  // (or hotspot) and the event type. Returns false if nothing hit.
  bool hit_test(int16_t x, int16_t y, TouchEvent &out);

  // Synthesise a swipe event from a sequence of touch points.
  // Points are added via touch_down, touch_move, touch_up; finalise with
  // synthesize_swipe(). Returns true if a swipe was detected (≥100px movement).
  bool synthesize_swipe();

  // Accessors. The framebuffer is null when the native LVGL backend is selected.
  const uint16_t *framebuffer() const { return framebuffer_.data(); }
  int16_t framebuffer_width() const { return fw_; }
  int16_t framebuffer_height() const { return fh_; }
  // Returns and clears the pending panel-update regions. Call while holding
  // the display framebuffer lock.
  size_t take_dirty_rects(DirtyRect *rects, size_t capacity);
  const Manifest &manifest() const { return manifest_; }
  const std::unordered_map<std::string, LayoutObject> &objects() const { return objects_; }
  const std::unordered_map<std::string, LayoutObject> &visible_objects() const { return visible_objects_; }

  // Test pattern for hardware verification.
  void fill_test_pattern();

 private:
  // Decode the zlib-compressed manifest JSON.
  bool decode_manifest(const uint8_t *data, size_t size);

  // Decode the zlib-compressed layout JSON.
  bool decode_layout(const uint8_t *data, size_t size);

  // Resolve a picture ID from the manifest's picture_map.
  // layout_picture_id is the picture id from the layout object;
  // returns the resolved picture ID from s3_assets.bin, or -1 if not found.
  int resolve_picture_id(int layout_picture_id) const;

  // Redraw the current page: base background picture (or black), then all
  // visible objects in layout order.
  void redraw_page();
  void redraw_region(const DirtyRect &rect);
  void invalidate_rect(int32_t x, int32_t y, int32_t w, int32_t h);
  void queue_dirty_rect(const DirtyRect &rect);
  static void add_region(DirtyRect *regions, uint8_t &count, bool &full,
                         const DirtyRect &rect);

  // Render a single layout object into the framebuffer at its box location.
  void render_object(const LayoutObject &obj);

  // Draw a decoded picture at (x,y), clipped to clip_w x clip_h and the
  // framebuffer, alpha-blending where the picture has an alpha channel.
  void draw_picture(int pic_id, int16_t x, int16_t y, int16_t clip_w, int16_t clip_h);

  // Draw a cropped region (src_x,src_y,w,h) of a picture at (dst_x,dst_y).
  void draw_picture_crop(int pic_id, int16_t dst_x, int16_t dst_y,
                         int16_t src_x, int16_t src_y, int16_t w, int16_t h);

  // Draw text inside a box with alignment (0 left/top, 1 centre, 2 right/bottom)
  // and clipping. Returns the number of pixels drawn.
  int draw_text_box(Font &font, int16_t box_x, int16_t box_y, int16_t box_w, int16_t box_h,
                    int16_t xcen, int16_t ycen, uint16_t colour, const std::string &text);

  // Parse and cache a .zi font by id.
  Font *ensure_font(int id);

  // Alpha-blend a single RGB565 pixel (alpha 0..7, glyph style).
  void fb_blend_pixel(int16_t x, int16_t y, uint16_t colour, uint8_t alpha);

  // Render .zi text glyphs for a text object.
  // obj has f (font id), txt (text), pco/bco colours, sta status.
  // Returns the total pixel height drawn.
  int16_t render_text_object(const LayoutObject &obj);

  // Draw a progress bar (type 106) - filled portion based on val 0..100.
  void render_progress(const LayoutObject &obj);

  // Draw a button (type 98) - picture + text, selecting pic/pic2/pco/pco2/bco by val.
  void render_button(const LayoutObject &obj);

  // Draw a hotspot (type 109) - invisible touch area; hit-test only.
  void render_hotspot(const LayoutObject &obj);

  // Draw a picture (type 112) - 1:1 at object x,y, clipped to object box.
  void render_picture(const LayoutObject &obj);

  // Framebuffer operations.
  // Set a single RGB565 pixel.
  void fb_set_pixel(int16_t x, int16_t y, uint16_t colour);
  // Fill an RGB565 rectangle (clipped to fb bounds).
  void fb_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t colour);
  // Draw a filled circle (polygon approximation).
  void fb_cir(int16_t x, int16_t y, int16_t r, uint16_t colour);
  // Draw a filled rounded-disc (cirs).
  void fb_cirs(int16_t x, int16_t y, int16_t r, uint16_t colour);

  // PSRAM picture cache look-up/ensure.
  // Ensures picture id is decoded into PSRAM; returns pointer to RGB565 data.
  const uint16_t *ensure_picture(int pic_id, int16_t &out_w, int16_t &out_h);

  // Theme application: set th_* colours from manifest theme_vars and
  // per-background theme data. Called at page load.
  void apply_theme();

  // Visibility defaults from HMI page-load rules (hidden_until_drawn, no_close_on_start, etc.).
  // After page load, objects visible according to these rules.
  void apply_visibility_defaults();

  // Encode a TouchEvent into a Nextion-compatible message (or just track it).
  // The device wrapper will transmit these after Engine::send() returns.
  void emit_touch(const TouchEvent &ev);

  // Framebuffer dimensions.
  int16_t fw_ = 480, fh_ = 480;
  // PSRAM framebuffer (always RGB565, 480×480).
  std::vector<uint16_t> framebuffer_;
  bool native_backend_ = false;
  uint32_t revision_ = 0;
  DirtyRect repaint_regions_[kMaxDirtyRectCount]{};
  uint8_t repaint_count_ = 0;
  bool repaint_full_ = false;
  DirtyRect dirty_regions_[kMaxDirtyRectCount]{};
  uint8_t dirty_count_ = 0;
  bool dirty_full_ = false;
  DirtyRect clip_rect_{};
  bool clip_active_ = false;
  // Manifest (decoded from zlib JSON).
  Manifest manifest_;
  // Layout objects and page metadata (geometry already transformed by gen_s3.py).
  std::unordered_map<std::string, LayoutObject> objects_;
  std::unordered_map<std::string, PageLayout> page_layout_;
  // Which objects are currently visible on the displayed page.
  std::unordered_map<std::string, LayoutObject> visible_objects_;
  // Current page name.
  std::string current_page_;
  // Queued messages drained after Engine::send().
  std::vector<std::string> queued_messages_;
  // Decoded asset provider (S3Assets) for font/picture lookup.
  std::unique_ptr<appdisplay::s3::Package> assets_;
  // Cached decoded pictures: pic_id → {w,h,alpha,rgb,a} (PSRAM-resident).
  // Key is picture ID, value is decoded image info.
  struct CachedPicture {
    int16_t w = 0, h = 0;
    bool alpha = false;
    std::vector<uint16_t> rgb;
    std::vector<uint8_t> a;
  };
  std::unordered_map<int, CachedPicture> picture_cache_;
  size_t picture_cache_bytes_ = 0;
  // Parsed .zi fonts, cached by font id.
  std::unordered_map<int, Font> font_cache_;
  // Theme colours (from manifest theme_vars + per-background data).
  uint16_t th_accent_ = 0, th_text_ = 0, th_dim_ = 0;
  uint16_t th_tile_ = 0, th_ttext_ = 0, th_tdim_ = 0;
  uint16_t th_pill_ = 0, th_title_ = 0, th_ton_ = 0, th_tontext_ = 0;
  // Base background colour (from manifest background picture or default).
  uint16_t bg_colour_ = BG_DEFAULT;
  // Page-load visibility state: hidden_until_drawn objects hidden until vis 255,0
  // is effectively sent (the Engine handles this; we just track it).
  bool hidden_until_drawn_ = false;
  // close cross visibility (from manifest close flag + no_close_on_start).
  bool close_shown_ = true;

  // Recorded immediate draws, replayed after a base redraw so they persist
  // until overwritten (matching the Nextion's immediate commands).
  struct ImmediateOp {
    enum class Kind : uint8_t { Fill, Cir, Cirs, Xpic, Picq, Xstr } kind = Kind::Fill;
    int16_t x = 0, y = 0, w = 0, h = 0;
    int16_t src_x = 0, src_y = 0;
    int16_t r = 0;
    int pic = 0;
    int font = 0;
    int pco = 0, bco = 0;
    int16_t xcen = 0, ycen = 0, sta = 0;
    uint16_t colour = 0;
    std::string text;
  };
  std::vector<ImmediateOp> immediate_ops_;
  void apply_immediate(const ImmediateOp &op);
  void replay_immediate();

  // Set when object state changed and the page needs a redraw.
  bool dirty_ = false;
};

}  // namespace appdisplay::s3
