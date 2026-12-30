/* S3 display backend for ESP32-S3-4848S040. */
#include "appdisplay/Display.h"
#include "appdisplay/Engine.h"
#include "appdisplay/Format.h"
#include "appdisplay/Icons.h"
#include "appdisplay/Logo.h"
#include "appdisplay/S3Renderer.h"
#include "appdisplay/S3LVGLRenderer.h"
#include "appdisplay/S3Assets.h"
#include "appdisplay/DisplayS3Hardware.h"
#include "appdisplay/S3EngineSink.h"
#include "appdisplay/ButtonGesture.h"
#include "appoh/OpenHab.h"
#include "sound/Sound.h"
#include "nextion/Protocol.h"

#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <cJSON.h>
#include <miniz.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

extern "C" {
extern const unsigned char display_manifest_json_z[], display_layout_json_z[];
extern const uint32_t display_manifest_json_z_size, display_manifest_json_size;
extern const uint32_t display_layout_json_z_size, display_layout_json_size;
extern const unsigned char weather_icons_json_z[];
extern const uint32_t weather_icons_json_z_size, weather_icons_json_size;
}

static std::unique_ptr<appdisplay::s3::S3Renderer> g_renderer;
static std::unique_ptr<appdisplay::s3::S3LVGLRenderer> g_lvgl_renderer;
static std::unique_ptr<appdisplay::s3::Package> g_assets;
static std::unique_ptr<appdisplay::Engine> g_engine;
static std::unique_ptr<appdisplay::s3::S3EngineSink> g_sink;
static QueueHandle_t g_queue = nullptr;
static TaskHandle_t g_display_task_handle = nullptr;
static std::atomic<bool> g_states_lost{false};
static appdisplay::DisplaySettings g_settings;
static appdisplay::PanelStatus g_status;
static appdisplay::Hooks g_hooks;
static std::string g_design_version;
// When a swipe was recognised in the touch section: the delay the user sees
// starts there (drain_sink_events measures it when the page has been drawn).
static int64_t g_swipe_seen_us = 0;

enum class JobKind : uint8_t { Config, Status, State, Start, Button, Relay, Options, Message };
struct Job {
    JobKind kind;
    std::string text;
    appdisplay::PanelStatus status;
    int index = 0;
    bool on = false;
    appdisplay::Gesture gesture = appdisplay::Gesture::Single;
    nextion::Message message;
};

static void post(Job *job) {
    if (!g_queue || xQueueSend(g_queue, &job, 0) != pdPASS) {
        if (job->kind == JobKind::State) {
            g_states_lost = true;
            ESP_LOGW("s3_display", "Dropping state job: %s", job->text.c_str());
        } else {
            ESP_LOGW("s3_display", "Queue full, dropping display job (kind %d)",
                     static_cast<int>(job->kind));
        }
        delete job;
    }
}

static bool inflate_asset(const unsigned char *z, size_t z_size, size_t size, std::string &out) {
    out.assign(size, '\0');
    auto *inflator = static_cast<tinfl_decompressor *>(
        heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_DEFAULT));
    if (!inflator) {
        ESP_LOGE("s3_display", "Failed to allocate inflator");
        out.clear();
        return false;
    }
    size_t in_len = z_size, got = size;
    tinfl_init(inflator);
    const tinfl_status status = tinfl_decompress(
        inflator, z, &in_len, reinterpret_cast<uint8_t *>(out.data()),
        reinterpret_cast<uint8_t *>(out.data()), &got,
        TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_COMPUTE_ADLER32 |
        TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    heap_caps_free(inflator);
    if (status != TINFL_STATUS_DONE || got != size) {
        ESP_LOGE("s3_display", "Inflation failed status=%d got=%zu expected=%zu", status, got, size);
        out.clear();
        return false;
    }
    return true;
}

static void drain_sink_events() {
    if (!g_engine || !g_sink) return;
    for (int guard = 0; guard < 8; ++guard) {
        std::vector<nextion::Message> msgs;
        g_sink->take_pending(msgs);
        if (msgs.empty()) break;
        for (const auto &msg : msgs) {
            ESP_LOGD("s3_sink", "Draining event to engine: %s", msg.text.c_str());
            // How long a page change takes: from the "page <id>" command
            // (S3EngineSink::handle_page) to the pagechange event reaching the
            // engine, and how long drawing the page then takes
            // (Engine::on_page_loaded -> render).
            const bool page_change = msg.text.find("pagechange") != std::string::npos;
            const int64_t started = esp_timer_get_time();
            const long long waited =
                page_change && g_sink->page_sent_us() ? (started - g_sink->page_sent_us()) / 1000 : 0;
            g_engine->on_message(msg);
            if (page_change) {
                const long long built = (esp_timer_get_time() - started) / 1000;
                long long since_swipe = -1;
                if (g_swipe_seen_us) {
                    since_swipe = (esp_timer_get_time() - g_swipe_seen_us) / 1000;
                    g_swipe_seen_us = 0;
                }
                const int queued = g_queue ? static_cast<int>(uxQueueMessagesWaiting(g_queue)) : 0;
                if (waited + built > 300 || (since_swipe >= 0 && since_swipe > 300))
                    ESP_LOGW("s3_display",
                             "slow page change: waited %lld ms, built %lld ms, since swipe %lld ms, %d jobs queued",
                             waited, built, since_swipe, queued);
                else
                    ESP_LOGD("s3_display", "page change: waited %lld ms, built %lld ms, since swipe %lld ms",
                             waited, built, since_swipe);
            }
        }
    }
}

static std::string base_component(const std::string &page, const std::string &full) {
    const std::string prefix = page + "_";
    return full.rfind(prefix, 0) == 0 ? full.substr(prefix.size()) : full;
}

// The Engine consumes a JSON nspanelevent payload. The component field in
// the payload is the component name, not the numeric Nextion component ID.
static void send_touch_event(const std::string &page, const std::string &component,
                             const std::string &value) {
    if (!g_renderer) return;

    cJSON *json = cJSON_CreateObject();
    if (!json) return;
    cJSON_AddStringToObject(json, "page", page.c_str());
    cJSON_AddStringToObject(json, "component", component.c_str());
    cJSON_AddStringToObject(json, "value", value.c_str());
    char *encoded = cJSON_PrintUnformatted(json);
    if (encoded) {
        nextion::Message msg{};
        msg.kind = nextion::Message::Kind::Event;
        msg.name = "nspanelevent";
        msg.page = 0; // Page name is provided in JSON.
        msg.component = 0; // Component name is provided in JSON.
        msg.press = (value == "press");
        msg.text = encoded;
        cJSON_free(encoded);
        post(new Job{JobKind::Message, {}, {}, 0, false,
                     appdisplay::Gesture::Single, std::move(msg)});
        ESP_LOGD("s3_display", "TOUCH_EVENT page=%s component=%s value=%s",
                 page.c_str(), component.c_str(), value.c_str());
    }
    cJSON_Delete(json);
}

static void display_task(void *) {
    g_settings = appdisplay::display_settings(nullptr);
    lv_obj_t *screen = appdisplay::s3::display_screen();
    if (!screen) {
        ESP_LOGE("s3_display", "LVGL display screen is unavailable");
        vTaskDelete(nullptr);
        return;
    }
    g_lvgl_renderer = std::make_unique<appdisplay::s3::S3LVGLRenderer>(*g_renderer, screen);
    g_sink = std::make_unique<appdisplay::s3::S3EngineSink>(
        g_renderer.get(), g_lvgl_renderer.get());

    appdisplay::Callbacks cb;
    cb.state = [](const std::string &item, appoh::ItemState &out) { return appoh::state(item, out); };
    cb.command = [](const std::string &item, const std::string &command) { appoh::send_command(item, command); };
    cb.request = [](const std::string &item, const std::string &command) { appoh::send_request(item, command); };
    cb.secret_command = [](const std::string &item, const std::string &command) { appoh::send_command(item, command, true); };
    cb.update = [](const std::string &item, const std::string &state) { appoh::send_state(item, state); };
    cb.relay = [](int index, bool on) {
        if (g_hooks.relay) g_hooks.relay(index, on);
    };
    cb.restart = [] {
        if (g_hooks.restart) g_hooks.restart();
    };
    cb.sound = [](const std::string &tone, int volume) {
        if (g_hooks.sound) g_hooks.sound(tone, volume);
    };
    cb.options = [](const std::string &item, std::vector<appoh::Option> &out, bool refresh) { return appoh::options(item, out, refresh); };
    cb.expect = [](const std::string &item, const std::string &state) { appoh::expect(item, state); };
    cb.limits = [](const std::string &item, appoh::Limits &out) { return appoh::limits(item, out); };
    cb.members = [](const std::string &group, std::vector<appoh::Member> &out, bool refresh) { return appoh::members(group, out, refresh); };
    cb.metadata = [](const std::string &item, std::map<std::string, appoh::Metadata> &out, bool refresh) { return appoh::metadata(item, out, refresh); };
    cb.remember = [](const std::string &key, int value) {
        if (g_hooks.remember) g_hooks.remember(key, value);
    };
    cb.label = [](const std::string &item, std::string &out, int max_age_s) { return appoh::label(item, out, max_age_s); };
    cb.category = [](const std::string &item, std::string &out) { return appoh::category(item, out); };
    cb.cover = [](const std::string &, int, int, int, appdisplay::Reveal, int, int) {};
    cb.system = [] {
        appdisplay::SystemInfo i = g_hooks.system ? g_hooks.system() : appdisplay::SystemInfo{};
        appdisplay::DeviceInfo d;
        if (appdisplay::display_info(d)) {
            i.display_model = d.model;
            i.display_firmware = d.firmware;
        }
        const appdisplay::DesignCheck c = appdisplay::design_check();
        i.display_outdated = c.known && !c.current();
        i.display_design = c.known ? c.actual : "";
        return i;
    };
    g_engine = std::make_unique<appdisplay::Engine>(*g_sink, std::move(cb));

    std::string manifest_json, weather_json;
    if (!inflate_asset(display_manifest_json_z, display_manifest_json_z_size,
                       display_manifest_json_size, manifest_json) ||
        !inflate_asset(weather_icons_json_z, weather_icons_json_z_size,
                       weather_icons_json_size, weather_json)) {
        ESP_LOGE("s3_display", "Failed to inflate Engine design assets");
    }
    if (!appdisplay::s3::display_framebuffer_lock()) {
        ESP_LOGE("s3_display", "Failed to lock the display for initial rendering");
        vTaskDelete(nullptr);
        return;
    }
    if (!g_engine->load_design(manifest_json.c_str(), weather_json.c_str())) {
        ESP_LOGE("s3_display", "Failed to load design into Engine");
    }
    ESP_LOGD("s3_display", "Engine design loaded (manifest=%zu weather=%zu)",
             manifest_json.size(), weather_json.size());
    g_engine->link_down();
    g_engine->link_up();
    drain_sink_events();
    g_lvgl_renderer->sync();
    appdisplay::s3::display_present();
    appdisplay::s3::display_framebuffer_unlock();

    bool pressed_before = false;
    int16_t down_x = 0, down_y = 0;
    int16_t last_x = 0, last_y = 0;
    int max_motion_x = 0, max_motion_y = 0;
    std::string down_component, down_page;
    constexpr int TAP_TOLERANCE = 25;
    constexpr int SWIPE_THRESHOLD = 100;

    for (;;) {
        Job *job = nullptr;
        xQueueReceive(g_queue, &job, pdMS_TO_TICKS(50));
        const int64_t lock_wait_begin_us = esp_timer_get_time();   // however long the LVGL task is still rendering
        if (!appdisplay::s3::display_framebuffer_lock()) {
            if (job && job->kind == JobKind::State)
                g_states_lost = true;
            delete job;
            continue;
        }
        const int64_t lock_wait_us = esp_timer_get_time() - lock_wait_begin_us;
        if (lock_wait_us > 150000)
            ESP_LOGW("s3_perf", "waited %lld ms for the LVGL lock -- the LVGL task rendering?",
                     lock_wait_us / 1000);
        const int64_t loop_begin_us = esp_timer_get_time();   // where an iteration's time goes
        /* Every job that is waiting, not just the first: a swipe posted behind a
           burst of state updates would otherwise wait a loop turn each, and a
           turn costs tens of milliseconds -- most of the delay between a swipe
           and its page. */
        int jobs_this_turn = 0;
        while (job) {
            ++jobs_this_turn;
            switch (job->kind) {
                case JobKind::Config: g_engine->set_config(job->text); break;
                case JobKind::Status: g_status = std::move(job->status); g_engine->set_status(g_status); break;
                case JobKind::State: g_engine->on_state(job->text); break;
                case JobKind::Start: g_engine->start(); break;
                case JobKind::Button: g_engine->hardware_gesture(job->index, job->gesture); break;
                case JobKind::Relay: g_engine->set_relay(job->index, job->on); break;
                case JobKind::Options: g_engine->on_options(job->text); break;
                case JobKind::Message: g_engine->on_message(job->message); break;
            }
            delete job;
            job = nullptr;
            if (jobs_this_turn < 32)
                xQueueReceive(g_queue, &job, 0);
        }
        const int64_t after_jobs_us = esp_timer_get_time();

        const int64_t now_ms = esp_timer_get_time() / 1000;
        g_engine->clock(now_ms);
        g_engine->tick(time(nullptr));
        g_engine->animate(now_ms);
        g_engine->idle(now_ms);

        if (uxQueueMessagesWaiting(g_queue) == 0 && g_states_lost.exchange(false)) {
            ESP_LOGW("s3_display", "States arrived faster than the display queue; redrawing from the state cache");
            g_engine->redraw_states();
        }
        const int64_t after_engine_us = esp_timer_get_time();

        int16_t touch_x = 0, touch_y = 0;
        bool touch_pressed = false;
        if (appdisplay::s3::display_get_touch(&touch_x, &touch_y, &touch_pressed)) {
            // Driver reports (raw_y, 480-raw_x). Reverse the transform
            // to match the renderer's geometry (verified by hit-test logs).
            const int16_t hit_x = static_cast<int16_t>(480 - touch_y);
            const int16_t hit_y = touch_x;

            if (g_sink && g_sink->sendxy_on()) {
                // sendxy=1 active: report touch transitions as raw Point messages,
                // exactly as a Nextion display does. The confirmation screen relies
                // on these (Engine::confirm_touch) since its buttons are immediate
                // draws, not layout objects hit-testable here.
                if (touch_pressed && !pressed_before) {
                    nextion::Message msg{};
                    msg.kind = nextion::Message::Kind::Point;
                    msg.x = hit_x;
                    msg.y = hit_y;
                    msg.press = true;
                    post(new Job{JobKind::Message, {}, {}, 0, false,
                                 appdisplay::Gesture::Single, std::move(msg)});
                } else if (!touch_pressed && pressed_before) {
                    // Release may report stale/zero coordinates; use the last sample
                    // taken while the finger was pressed.
                    const int16_t release_x = static_cast<int16_t>(480 - last_y);
                    const int16_t release_y = last_x;
                    nextion::Message msg{};
                    msg.kind = nextion::Message::Kind::Point;
                    msg.x = release_x;
                    msg.y = release_y;
                    msg.press = false;
                    post(new Job{JobKind::Message, {}, {}, 0, false,
                                 appdisplay::Gesture::Single, std::move(msg)});
                }
                pressed_before = touch_pressed;
                if (touch_pressed) {
                    last_x = touch_x;
                    last_y = touch_y;
                }
            } else {
                if (touch_pressed && !pressed_before) {
                    pressed_before = true;
                    down_x = last_x = touch_x;
                    down_y = last_y = touch_y;
                    max_motion_x = max_motion_y = 0;
                    down_component.clear();
                    down_page = g_renderer->current_page();

                    appdisplay::s3::TouchEvent ev{};
                    ev.type = appdisplay::s3::TouchEvent::Type::Press;
                    ev.x = hit_x;
                    ev.y = hit_y;
                    if (g_renderer->hit_test(hit_x, hit_y, ev)) {
                        down_component = base_component(down_page, ev.component);
                        g_renderer->handle_touch(ev);
                        ESP_LOGD("s3_display", "TOUCH_DOWN renderer=(%d,%d) component=%s page=%s",
                                 hit_x, hit_y, down_component.c_str(), down_page.c_str());
                    } else {
                        ESP_LOGD("s3_display", "TOUCH_DOWN renderer=(%d,%d) NO HIT page=%s",
                                 hit_x, hit_y, down_page.c_str());
                    }
                } else if (touch_pressed && pressed_before) {
                    last_x = touch_x;
                    last_y = touch_y;
                    max_motion_x = std::max(max_motion_x, std::abs(static_cast<int>(touch_x) - down_x));
                    max_motion_y = std::max(max_motion_y, std::abs(static_cast<int>(touch_y) - down_y));
                } else if (!touch_pressed && pressed_before) {
                    // The coordinates returned on release may be stale/zero.
                    // Use the last sample obtained while the finger was pressed.
                    const int transformed_dx = static_cast<int>(last_x) - down_x;
                    const int transformed_dy = static_cast<int>(last_y) - down_y;
                    const int dx = -transformed_dy;
                    const int dy = transformed_dx;
                    const bool swipe = (std::abs(dx) > SWIPE_THRESHOLD ||
                                        std::abs(dy) > SWIPE_THRESHOLD);
                    const bool tap = (max_motion_x <= TAP_TOLERANCE &&
                                      max_motion_y <= TAP_TOLERANCE);

                    if (g_renderer->current_page() != down_page) {
                        ESP_LOGD("s3_display", "TOUCH_CANCEL page changed from %s to %s",
                                 down_page.c_str(), g_renderer->current_page().c_str());
                    } else if (swipe) {
                        const char *direction = std::abs(dx) > std::abs(dy)
                            ? (dx > 0 ? "right" : "left")
                            : (dy > 0 ? "down" : "up");
                        ESP_LOGD("s3_display", "SWIPE dx=%d dy=%d direction=%s page=%s",
                                 dx, dy, direction, down_page.c_str());
                        g_swipe_seen_us = esp_timer_get_time();   // the delay the user sees starts here
                        send_touch_event(down_page, "swipe", direction);
                    } else if (tap && !down_component.empty()) {
                        const int16_t release_x = static_cast<int16_t>(480 - last_y);
                        const int16_t release_y = last_x;
                        appdisplay::s3::TouchEvent ev{};
                        ev.type = appdisplay::s3::TouchEvent::Type::Release;
                        ev.x = release_x;
                        ev.y = release_y;
                        const bool found = g_renderer->hit_test(release_x, release_y, ev);
                        const std::string up_component = found
                            ? base_component(down_page, ev.component) : std::string{};
                        if (found && up_component == down_component) {
                            ESP_LOGD("s3_display", "BUTTON_CLICK component=%s renderer=(%d,%d)",
                                     down_component.c_str(), release_x, release_y);
                            g_renderer->handle_touch(ev);
                            send_touch_event(down_page, down_component, "release");
                        } else {
                            ESP_LOGD("s3_display", "BUTTON_CANCEL down=%s up=%s",
                                     down_component.c_str(), up_component.c_str());
                        }
                    } else {
                        ESP_LOGD("s3_display", "GESTURE_CANCELLED dx=%d dy=%d component=%s",
                                 dx, dy, down_component.c_str());
                    }
                    pressed_before = false;
                    down_component.clear();
                    down_page.clear();
                }
            }
        }

        const int64_t after_touch_us = esp_timer_get_time();
        drain_sink_events();
        const int64_t after_drain_us = esp_timer_get_time();
        g_lvgl_renderer->sync();
        const int64_t after_sync_us = esp_timer_get_time();
        appdisplay::s3::display_present();
        const int64_t after_present_us = esp_timer_get_time();

        // Over a quarter of a second of work in one turn: say where it went.
        // The LVGL task's own rendering happens after the unlock, in parallel,
        // and is not part of these numbers (the lock wait above hints at it).
        if (after_present_us - loop_begin_us > 250000)
            ESP_LOGW("s3_perf",
                     "slow loop %lld ms: %d jobs (jobs %lld, engine %lld, touch %lld, drain %lld, sync %lld, present %lld)",
                     (after_present_us - loop_begin_us) / 1000,
                     jobs_this_turn,
                     (after_jobs_us - loop_begin_us) / 1000,
                     (after_engine_us - after_jobs_us) / 1000,
                     (after_touch_us - after_engine_us) / 1000,
                     (after_drain_us - after_touch_us) / 1000,
                     (after_sync_us - after_drain_us) / 1000,
                     (after_present_us - after_sync_us) / 1000);
        appdisplay::s3::display_framebuffer_unlock();
    }
}

bool appdisplay::tft_begin(size_t size, int baud, std::string *error) {
    (void)size; (void)baud; (void)error; return false;
}
bool appdisplay::tft_write(const uint8_t *data, size_t len, std::string *error) {
    (void)data; (void)len; (void)error; return false;
}
bool appdisplay::tft_end(std::string *error) { (void)error; return false; }
void appdisplay::tft_abort() {}
void appdisplay::send_raw(const std::string &command) { (void)command; }
void appdisplay::log_commands(bool on) { (void)on; }
bool appdisplay::logging_commands() { return false; }

bool appdisplay::display_info(DeviceInfo &out) {
    out.model = "ESP32-S3-4848S040";
    out.firmware = "S3";
    out.mcu = "ESP32-S3";
    out.serial = "";
    out.flash = 0;
    out.touch = true;
    return true;
}
const char *appdisplay::variant() {
#ifdef OHPANEL_BOARD_S3
    return "s3-4848s040";
#else
    return "eu";
#endif
}
appdisplay::DesignCheck appdisplay::design_check() {
    if (g_design_version.empty())
        return {false, "", ""};
    return {true, g_design_version, g_design_version};
}
void appdisplay::state_changed(const std::string &item) {
    post(new Job{JobKind::State, item, {}});
}
int appdisplay::link_baud() { return 0; }
void appdisplay::config_changed(const std::string &json) {
    post(new Job{JobKind::Config, json, {}});
}

bool appdisplay::begin(const Config &config, Hooks hooks) {
    (void)config;
    g_hooks = std::move(hooks);
    ESP_LOGI("s3_display", "Initializing S3 display backend...");
    if (!icons_begin())
        ESP_LOGE("s3_display", "Failed to load the embedded icon set");
    g_assets = std::make_unique<appdisplay::s3::Package>();
    if (!g_assets->load()) {
        ESP_LOGE("s3_display", "Failed to load s3_assets.bin");
        return false;
    }
    g_renderer = std::make_unique<appdisplay::s3::S3Renderer>(true);
    std::string manifest_json, layout_json;
    if (!inflate_asset(display_manifest_json_z, display_manifest_json_z_size,
                       display_manifest_json_size, manifest_json) ||
        !inflate_asset(display_layout_json_z, display_layout_json_z_size,
                       display_layout_json_size, layout_json)) {
        ESP_LOGE("s3_display", "Failed to inflate manifest or layout");
        return false;
    }
    g_design_version.clear();
    if (cJSON *manifest = cJSON_Parse(manifest_json.c_str())) {
        const cJSON *design = cJSON_GetObjectItem(manifest, "design");
        if (cJSON_IsString(design))
            g_design_version = design->valuestring;
        cJSON_Delete(manifest);
    }
    if (!g_renderer->init(
            reinterpret_cast<const uint8_t *>(manifest_json.data()), manifest_json.size(),
            reinterpret_cast<const uint8_t *>(layout_json.data()), layout_json.size(),
            std::move(g_assets))) {
        ESP_LOGE("s3_display", "Failed to initialize renderer");
        return false;
    }
    if (!appdisplay::s3::display_hardware_init()) {
        ESP_LOGE("s3_display", "Failed to initialize display hardware");
        return false;
    }
    g_queue = xQueueCreate(32, sizeof(Job *));
    if (!g_queue) {
        ESP_LOGE("s3_display", "Failed to create display job queue");
        return false;
    }
    if (xTaskCreate(display_task, "s3_display_work", 24576, nullptr, 4,
                    &g_display_task_handle) != pdPASS) {
        ESP_LOGE("s3_display", "Failed to create display task");
        vQueueDelete(g_queue);
        g_queue = nullptr;
        return false;
    }
    ESP_LOGI("s3_display", "S3 display backend initialized successfully");
    return true;
}
void appdisplay::relay_state(int index, bool on) { (void)index; (void)on; }
appdisplay::GestureWants appdisplay::button_wants(int index) {
    (void)index; return {};
}
void appdisplay::hardware_button(int index, Gesture gesture) { (void)index; (void)gesture; }
void appdisplay::status(const PanelStatus &status) {
    post(new Job{JobKind::Status, {}, status});
}
void appdisplay::start() {
    if (!g_renderer) {
        ESP_LOGE("s3_display", "Renderer not initialized");
        return;
    }
    post(new Job{JobKind::Start, {}, {}});
}
