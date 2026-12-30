/*
   S3 Engine Sink: translates Engine's Nextion commands to S3Renderer calls.
   This bridges the command-driven Engine to the framebuffer renderer.
*/

#pragma once

#include "appdisplay/Engine.h"
#include "appdisplay/S3Renderer.h"
#include "appdisplay/S3LVGLRenderer.h"
#include "nextion/Protocol.h"

#include <cstdint>
#include <string>
#include <vector>

namespace appdisplay::s3 {

class S3EngineSink : public appdisplay::Sink {
 public:
  S3EngineSink(S3Renderer *renderer, S3LVGLRenderer *lvgl_renderer);
  ~S3EngineSink() override = default;

  void send(const std::string &command) override;

  // Messages the sink has to feed back into Engine::on_message() after the
  // current Engine call returns (e.g. the page-loaded event for Engine's page).
  void take_pending(std::vector<nextion::Message> &out);

  // Whether sendxy=1 is active (confirmation screen reports raw touch points)
  bool sendxy_on() const { return sendxy_on_; }

  // When the last "page <id>" command was handled (handle_page): the display
  // task measures the page change with it (drain_sink_events).
  int64_t page_sent_us() const { return page_sent_us_; }

 private:
  S3Renderer *renderer_;
  S3LVGLRenderer *lvgl_renderer_;
  std::vector<nextion::Message> pending_;
  bool sendxy_on_ = false;  // sendxy=1 active: report raw touch points (confirmation screen)
  int64_t page_sent_us_ = 0;

  // Parse and execute a single Nextion command
  void execute_command(const std::string &command);

  // Command handlers
  void handle_txt(const std::string &obj, const std::string &text);
  void handle_num(const std::string &obj, const char *attr, int value);
  void handle_vis(const std::string &obj, bool visible);
  void handle_page(int page_id);
  void handle_dim(int level);
  void handle_ref_stop();
  void handle_ref_star();
  void handle_fill(int x, int y, int w, int h, int colour);
  void handle_cir(int x, int y, int r, int colour);
  void handle_cirs(int x, int y, int r, int colour);
  void handle_xpic(int x, int y, int w, int h, int src_x, int src_y, int pic_id);
  void handle_picq(int x, int y, int w, int h, int pic_id);
  void handle_xstr(int x, int y, int w, int h, int font, int pco, int bco,
                   int xcen, int ycen, int sta, const std::string &text);
  void handle_th_vars(const std::string &var, int value);
  void handle_bg_pic(int pic_id);
  void handle_bg_close(int pic_id);
  void handle_no_close(bool on);
  void handle_busy_tm_en(bool on);
  void handle_sendxy(bool on);
  void handle_tsw(int page, int mode);
  void handle_code_txt(const std::string &text);
  void handle_typed_txt(const std::string &text);
  void handle_vis_typed(bool visible);
  void handle_vis_message(bool visible);
  void handle_ref(int page_id);
};

}  // namespace appdisplay::s3