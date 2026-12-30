/*
   S3 Engine Sink implementation: translates Engine's Nextion commands to S3Renderer calls.
*/

#include "appdisplay/S3EngineSink.h"

#include "appdisplay/S3Renderer.h"
#include "appdisplay/DisplayS3Hardware.h"
#include "nextion/Protocol.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace appdisplay::s3 {

S3EngineSink::S3EngineSink(S3Renderer *renderer, S3LVGLRenderer *lvgl_renderer)
    : renderer_(renderer), lvgl_renderer_(lvgl_renderer) {}

void S3EngineSink::take_pending(std::vector<nextion::Message> &out) {
  out.swap(pending_);
}

void S3EngineSink::send(const std::string &command) {
  if (command.empty())
    return;
  execute_command(command);
}

void S3EngineSink::execute_command(const std::string &command) {
  // Simple command parser for Nextion protocol commands
  // Commands are of the form: "cmd arg1,arg2,arg3" or "obj.attr=value"

  if (command.rfind("page ", 0) == 0) {
    // page <id>
    int page_id = std::atoi(command.c_str() + 5);
    handle_page(page_id);
    return;
  }

  if (command.rfind("dim=", 0) == 0) {
    int level = std::atoi(command.c_str() + 4);
    handle_dim(level);
    return;
  }

  if (command == "ref_stop") {
    handle_ref_stop();
    return;
  }

  if (command == "ref_star") {
    handle_ref_star();
    return;
  }

  if (command.rfind("fill ", 0) == 0) {
    // fill x,y,w,h,colour
    const char *p = command.c_str() + 5;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int w = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int h = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int colour = std::atoi(p);
    handle_fill(x, y, w, h, colour);
    return;
  }

  if (command.rfind("cir ", 0) == 0) {
    // cir x,y,r,colour
    const char *p = command.c_str() + 4;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int r = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int colour = std::atoi(p);
    handle_cir(x, y, r, colour);
    return;
  }

  if (command.rfind("cirs ", 0) == 0) {
    // cirs x,y,r,colour
    const char *p = command.c_str() + 5;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int r = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int colour = std::atoi(p);
    handle_cirs(x, y, r, colour);
    return;
  }

  if (command.rfind("xpic ", 0) == 0) {
    // xpic x,y,w,h,src_x,src_y,pic_id
    const char *p = command.c_str() + 5;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int w = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int h = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int src_x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int src_y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int pic_id = std::atoi(p);
    handle_xpic(x, y, w, h, src_x, src_y, pic_id);
    return;
  }

  if (command.rfind("picq ", 0) == 0) {
    // picq x,y,w,h,pic_id
    const char *p = command.c_str() + 5;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int w = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int h = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int pic_id = std::atoi(p);
    handle_picq(x, y, w, h, pic_id);
    return;
  }

  if (command.rfind("xstr ", 0) == 0) {
    // xstr x,y,w,h,font,pco,bco,xcen,ycen,sta,"text"
    const char *p = command.c_str() + 5;
    int x = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int y = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int w = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int h = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int font = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int pco = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int bco = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int xcen = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int ycen = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int sta = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    // Parse quoted text
    std::string text;
    if (*p == '"') {
      p++;
      while (*p && *p != '"') {
        if (*p == '\\' && *(p + 1)) {
          p++;
          text += *p++;
        } else {
          text += *p++;
        }
      }
      if (*p == '"') p++;
    }
    handle_xstr(x, y, w, h, font, pco, bco, xcen, ycen, sta, text);
    return;
  }

  if (command.rfind("th_", 0) == 0) {
    // th_accent=..., th_text=..., etc.
    const char *eq = std::strchr(command.c_str(), '=');
    if (eq) {
      std::string var = command.substr(0, eq - command.c_str());
      int value = std::atoi(eq + 1);
      handle_th_vars(var, value);
    }
    return;
  }

  if (command.rfind("bg_pic=", 0) == 0) {
    int pic_id = std::atoi(command.c_str() + 7);
    handle_bg_pic(pic_id);
    return;
  }

  if (command.rfind("bg_close=", 0) == 0) {
    int pic_id = std::atoi(command.c_str() + 9);
    handle_bg_close(pic_id);
    return;
  }

  if (command.rfind("no_close=", 0) == 0) {
    bool on = std::atoi(command.c_str() + 9) != 0;
    handle_no_close(on);
    return;
  }

  if (command.rfind("busy_tm.en=", 0) == 0) {
    bool on = std::atoi(command.c_str() + 11) != 0;
    handle_busy_tm_en(on);
    return;
  }

  if (command.rfind("sendxy=", 0) == 0) {
    bool on = std::atoi(command.c_str() + 7) != 0;
    handle_sendxy(on);
    return;
  }

  if (command.rfind("tsw ", 0) == 0) {
    // tsw page,mode
    const char *p = command.c_str() + 4;
    int page = std::atoi(p);
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    int mode = std::atoi(p);
    handle_tsw(page, mode);
    return;
  }

  if (command.rfind("code.txt=", 0) == 0) {
    // code.txt="text"
    const char *p = command.c_str() + 9;
    std::string text;
    if (*p == '"') {
      p++;
      while (*p && *p != '"') {
        if (*p == '\\' && *(p + 1)) {
          p++;
          text += *p++;
        } else {
          text += *p++;
        }
      }
    }
    handle_code_txt(text);
    return;
  }

  if (command.rfind("typed.txt=", 0) == 0) {
    const char *p = command.c_str() + 10;
    std::string text;
    if (*p == '"') {
      p++;
      while (*p && *p != '"') {
        if (*p == '\\' && *(p + 1)) {
          p++;
          text += *p++;
        } else {
          text += *p++;
        }
      }
    }
    handle_typed_txt(text);
    return;
  }

  if (command.rfind("vis typed,", 0) == 0) {
    bool visible = std::atoi(command.c_str() + 10) != 0;
    handle_vis_typed(visible);
    return;
  }

  if (command.rfind("vis message,", 0) == 0) {
    bool visible = std::atoi(command.c_str() + 12) != 0;
    handle_vis_message(visible);
    return;
  }

  if (command.rfind("ref ", 0) == 0) {
    int page_id = std::atoi(command.c_str() + 4);
    handle_ref(page_id);
    return;
  }

  // Check for obj.attr=value format
  const char *dot = std::strchr(command.c_str(), '.');
  const char *eq = std::strchr(command.c_str(), '=');
  if (dot && eq && dot < eq) {
    std::string obj = command.substr(0, dot - command.c_str());
    std::string attr = command.substr(dot - command.c_str() + 1, eq - dot - 1);
    std::string value = command.substr(eq - command.c_str() + 1);

    // Remove quotes if present
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
      value = value.substr(1, value.size() - 2);
      // Unescape
      std::string unescaped;
      for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
          unescaped += value[++i];
        } else {
          unescaped += value[i];
        }
      }
      value = unescaped;
      handle_txt(obj, value);
    } else {
      int ivalue = std::atoi(value.c_str());
      handle_num(obj, attr.c_str(), ivalue);
    }
    return;
  }

  if (command.rfind("vis ", 0) == 0) {
    // vis obj,0/1
    const char *p = command.c_str() + 4;
    const char *comma = std::strchr(p, ',');
    if (comma) {
      std::string obj(p, comma - p);
      bool visible = std::atoi(comma + 1) != 0;
      handle_vis(obj, visible);
    }
    return;
  }

  // Unknown command - log it
  ESP_LOGD("s3_sink", "Unhandled command: %s", command.c_str());
}

void S3EngineSink::handle_txt(const std::string &obj, const std::string &text) {
  if (!renderer_)
    return;
  const std::string &page = renderer_->current_page();
  if (page.empty())
    return;
  renderer_->set_text(page, obj, text);
}

void S3EngineSink::handle_num(const std::string &obj, const char *attr, int value) {
  if (!renderer_)
    return;
  const std::string &page = renderer_->current_page();
  if (page.empty())
    return;
  renderer_->update_object(page + "_" + obj, attr, value);
}

void S3EngineSink::handle_vis(const std::string &obj, bool visible) {
  if (!renderer_)
    return;
  if (obj == "255") {
    renderer_->set_all_visible(visible);
    return;
  }
  const std::string &page = renderer_->current_page();
  if (page.empty())
    return;
  renderer_->set_visible(page + "_" + obj, visible);
}

void S3EngineSink::handle_page(int page_id) {
  // The Engine sends page <id> to switch pages.
  if (!renderer_)
    return;

  const auto &manifest = renderer_->manifest();
  for (const auto &[name, page] : manifest.pages) {
    if (page.id == page_id) {
      ESP_LOGI("s3_sink", "Page id %d -> %s", page_id, name.c_str());
      /* The LVGL renderer's font cache holds Font* that point into the
         renderer's font_cache_, which load_page() clears right below: the
         renderer's own caches must go first, or they would dangle. */
      if (lvgl_renderer_)
        lvgl_renderer_->clear_scene();
      renderer_->load_page(name, page);
      // A real Nextion reports the loaded page (component "currentpage");
      // Engine::on_page_loaded() then draws the page's dynamic content.
      nextion::Message msg;
      msg.kind = nextion::Message::Kind::Event;
      msg.name = "nspanelevent";
      msg.text = "{\"page\": \"" + name + "\", \"component\": \"currentpage\", \"value\": \"pagechange\"}";
      pending_.push_back(std::move(msg));
      page_sent_us_ = esp_timer_get_time();   // how long the change takes (drain_sink_events)
      return;
    }
  }
  ESP_LOGW("s3_sink", "Page id %d not found in manifest", page_id);
}

void S3EngineSink::handle_dim(int level) {
  // Brightness control - forward to hardware
  ESP_LOGI("s3_sink", "dim=%d", level);
  if (!renderer_)
    return;
  // The display hardware handles brightness
  appdisplay::s3::display_set_backlight(static_cast<uint8_t>(level));
}

void S3EngineSink::handle_ref_stop() {
  // Pause refreshing - for S3, we don't have a direct equivalent
  // but we could track this state
}

void S3EngineSink::handle_ref_star() {
  // Resume refreshing
}

void S3EngineSink::handle_fill(int x, int y, int w, int h, int colour) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_fill(x, y, w, h, static_cast<uint16_t>(colour));
}

void S3EngineSink::handle_cir(int x, int y, int r, int colour) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_cir(x, y, r, static_cast<uint16_t>(colour));
}

void S3EngineSink::handle_cirs(int x, int y, int r, int colour) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_cir(x, y, r, static_cast<uint16_t>(colour));
}

void S3EngineSink::handle_xpic(int x, int y, int w, int h, int src_x, int src_y, int pic_id) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_xpic(x, y, w, h, src_x, src_y, pic_id);
}

void S3EngineSink::handle_picq(int x, int y, int w, int h, int pic_id) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_picq(x, y, w, h, pic_id);
}

void S3EngineSink::handle_xstr(int x, int y, int w, int h, int font, int pco, int bco,
                               int xcen, int ycen, int sta, const std::string &text) {
  if (!lvgl_renderer_)
    return;
  lvgl_renderer_->immediate_xstr(x, y, w, h, font, pco, bco, xcen, ycen, sta, text);
}

void S3EngineSink::handle_th_vars(const std::string &var, int value) {
  // Theme variables - Engine sends these, we apply them to renderer
  if (!renderer_)
    return;

  // The renderer's apply_theme() sets defaults; these commands override
  // For now, we just track them. The renderer would need to apply them.
  ESP_LOGD("s3_sink", "Theme var %s = %d", var.c_str(), value);
}

void S3EngineSink::handle_bg_pic(int pic_id) {
  // Background picture change - would require page reload
  ESP_LOGD("s3_sink", "Background picture change to %d", pic_id);
}

void S3EngineSink::handle_bg_close(int pic_id) {
  ESP_LOGD("s3_sink", "Background close picture %d", pic_id);
}

void S3EngineSink::handle_no_close(bool on) {
  ESP_LOGD("s3_sink", "No close: %d", on);
}

void S3EngineSink::handle_busy_tm_en(bool on) {
  ESP_LOGD("s3_sink", "Busy indicator: %d", on);
}

void S3EngineSink::handle_sendxy(bool on) {
  ESP_LOGD("s3_sink", "Sendxy: %d", on);
  sendxy_on_ = on;
}

void S3EngineSink::handle_tsw(int page, int mode) {
  ESP_LOGD("s3_sink", "TSW page=%d mode=%d", page, mode);
}

void S3EngineSink::handle_code_txt(const std::string &text) {
  ESP_LOGD("s3_sink", "Code text: %s", text.c_str());
}

void S3EngineSink::handle_typed_txt(const std::string &text) {
  ESP_LOGD("s3_sink", "Typed text: %s", text.c_str());
}

void S3EngineSink::handle_vis_typed(bool visible) {
  ESP_LOGD("s3_sink", "Vis typed: %d", visible);
}

void S3EngineSink::handle_vis_message(bool visible) {
  ESP_LOGD("s3_sink", "Vis message: %d", visible);
}

void S3EngineSink::handle_ref(int page_id) {
  ESP_LOGD("s3_sink", "Ref page %d", page_id);
}

}  // namespace appdisplay::s3