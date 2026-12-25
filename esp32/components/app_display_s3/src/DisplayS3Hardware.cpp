/*
   S3 display hardware driver: ESP32-S3-4848S040 ST7701S RGB panel + GT911 touch.
   Uses LVGL for RGB panel refresh, 9-bit bit-banged SPI for ST7701S init
   (same sequence as the working Yoradio_lvgl reference), and I2C for touch.
*/

#include "appdisplay/DisplayS3Hardware.h"
#include "board.h"
#include "st7701_type9_ops.h"

#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <driver/i2c_master.h>
#include <driver/gpio.h>
#include <driver/ledc.h>
#include <esp_lvgl_port.h>
#include <esp_cache.h>
#include <esp_err.h>
#include <esp_log.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

#include <cstring>

namespace appdisplay::s3 {

static const char *const TAG = "s3_display";

static constexpr uint16_t kWidth = 480;
static constexpr uint16_t kHeight = 480;
static constexpr size_t kFramebufferBytes = static_cast<size_t>(kWidth) * kHeight * sizeof(uint16_t);

// LCD panel handles
static esp_lcd_panel_handle_t s_rgb_panel_handle = nullptr;
static uint16_t *s_panel_fbs[2] = {};
static SemaphoreHandle_t s_framebuffer_mutex = nullptr;
static i2c_master_bus_handle_t s_i2c_bus_handle = nullptr;
static i2c_master_dev_handle_t s_touch_dev_handle = nullptr;
static lv_display_t *s_lvgl_display = nullptr;
static lv_obj_t *s_scene_image = nullptr;
static lv_image_dsc_t s_scene_image_desc = {};

// Touch polling task
static TaskHandle_t s_touch_task_handle = nullptr;

// Renderer framebuffer displayed by LVGL.
static S3Renderer *volatile s_renderer = nullptr;

// Touch state
static bool s_touch_initialized = false;
static int16_t s_touch_x = 0, s_touch_y = 0;
static bool s_touch_pressed = false;
static portMUX_TYPE s_touch_mux = portMUX_INITIALIZER_UNLOCKED;

// GT911 register definitions (matching TAMC_GT911.h)
#define GT911_CONFIG_START          0x8047
#define GT911_CONFIG_VERSION        0x8047
#define GT911_X_OUTPUT_MAX_LOW      0x8048
#define GT911_X_OUTPUT_MAX_HIGH     0x8049
#define GT911_Y_OUTPUT_MAX_LOW      0x804A
#define GT911_Y_OUTPUT_MAX_HIGH     0x804B
#define GT911_TOUCH_NUMBER          0x804C
#define GT911_CONFIG_CHKSUM         0x80FF
#define GT911_CONFIG_FRESH          0x8100
#define GT911_CONFIG_SIZE           (0xFF - 0x46)  // 185 bytes: 0x8047..0x80FF
#define GT911_PRODUCT_ID            0x8140
#define GT911_POINT_INFO            0x814E
#define GT911_POINT_1               0x814F

// TAMC rotation codes
#define ROTATION_LEFT      0
#define ROTATION_INVERTED  1
#define ROTATION_RIGHT     2
#define ROTATION_NORMAL    3

// ---------------------------------------------------------------------------
// ST7701S 9-bit software SPI init (board pins CS=39, SCK=48, SDA=47)
// ---------------------------------------------------------------------------

static inline void spiMosiHigh() { gpio_set_level(board::PIN_LCD_SPI_MOSI, 1); }
static inline void spiMosiLow() { gpio_set_level(board::PIN_LCD_SPI_MOSI, 0); }
static inline void spiSckHigh() { gpio_set_level(board::PIN_LCD_SPI_CLK, 1); }
static inline void spiSckLow() { gpio_set_level(board::PIN_LCD_SPI_CLK, 0); }
static inline void csLow() { gpio_set_level(board::PIN_LCD_SPI_CS, 0); }
static inline void csHigh() { gpio_set_level(board::PIN_LCD_SPI_CS, 1); }

static void write9BitCommand(uint8_t c) {
    // D/C bit = 0 (command)
    spiMosiLow();
    spiSckHigh();
    spiSckLow();
    uint8_t bit = 0x80;
    while (bit) {
        if (c & bit) {
            spiMosiHigh();
        } else {
            spiMosiLow();
        }
        spiSckHigh();
        bit >>= 1;
        spiSckLow();
    }
}

static void write9BitData(uint8_t d) {
    // D/C bit = 1 (data)
    spiMosiHigh();
    spiSckHigh();
    spiSckLow();
    uint8_t bit = 0x80;
    while (bit) {
        if (d & bit) {
            spiMosiHigh();
        } else {
            spiMosiLow();
        }
        spiSckHigh();
        bit >>= 1;
        spiSckLow();
    }
}

static bool init_control_bus_pins() {
    gpio_config_t io_conf = {};
    io_conf.pin_bit_mask = (1ULL << board::PIN_LCD_SPI_CS) |
                           (1ULL << board::PIN_LCD_SPI_CLK) |
                           (1ULL << board::PIN_LCD_SPI_MOSI);
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.intr_type = GPIO_INTR_DISABLE;
    if (gpio_config(&io_conf) != ESP_OK) {
        return false;
    }
    csHigh();
    spiSckLow();
    spiMosiLow();
    return true;
}

// Mirror Arduino_DataBus::batchOperation for the Type9 opcode subset used here.
static bool replay_type9_ops() {
    static_assert(kType9GfxEncodedBytes == 271u, "Type9 encoded size must stay 271");
    static_assert(kType9GfxHighLevelOps == 55u, "Type9 high-level op count must stay 55");

    const uint8_t *operations = kType9GfxEncoded;
    const size_t len = kType9GfxEncodedBytes;
    for (size_t i = 0; i < len; ++i) {
        uint8_t l = 0;
        switch (operations[i]) {
            case kBeginWrite:
                csLow();
                break;
            case kWriteC8D16:
                l++;
                /* fall through */
            case kWriteC8D8:
                l++;
                /* fall through */
            case kWriteCommand8:
                write9BitCommand(operations[++i]);
                break;
            case kWriteBytes:
                l = operations[++i];
                break;
            case kEndWrite:
                csHigh();
                break;
            case kDelay:
                vTaskDelay(pdMS_TO_TICKS(operations[++i]));
                break;
            default:
                ESP_LOGE(TAG, "Unknown Type9 opcode at %u: %u",
                         static_cast<unsigned>(i), static_cast<unsigned>(operations[i]));
                return false;
        }
        while (l--) {
            write9BitData(operations[++i]);
        }
    }
    return true;
}

static bool soft_reset_panel() {
    csLow();
    write9BitCommand(0x01);
    csHigh();
    vTaskDelay(pdMS_TO_TICKS(120));
    return true;
}

// ---------------------------------------------------------------------------
// RGB panel
// ---------------------------------------------------------------------------

static bool fill_rgb565(uint16_t color) {
    const size_t pixels = static_cast<size_t>(kWidth) * kHeight;
    for (uint16_t *framebuffer : s_panel_fbs) {
        if (!framebuffer) {
            return false;
        }
        for (size_t i = 0; i < pixels; ++i) {
            framebuffer[i] = color;
        }
        const esp_err_t err = esp_cache_msync(
            framebuffer, kFramebufferBytes,
            ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Initial framebuffer cache writeback failed: %s", esp_err_to_name(err));
            return false;
        }
    }
    return true;
}

static bool init_rgb_panel() {
    ESP_LOGI(TAG, "Initializing RGB panel...");

    esp_lcd_rgb_panel_config_t rgb_config = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = 10000000UL,
            .h_res = kWidth,
            .v_res = kHeight,
            .hsync_pulse_width = 8,
            .hsync_back_porch = 50,
            .hsync_front_porch = 10,
            .vsync_pulse_width = 8,
            .vsync_back_porch = 20,
            .vsync_front_porch = 10,
            .flags = {
                .hsync_idle_low = 0,
                .vsync_idle_low = 0,
                .de_idle_high = 0,
                .pclk_active_neg = 0,
                .pclk_idle_high = 0,
            },
        },
        .data_width = 16,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .out_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2,
        .bounce_buffer_size_px = 0,
        .dma_burst_size = 64,
        .hsync_gpio_num = board::PIN_LCD_HSYNC,
        .vsync_gpio_num = board::PIN_LCD_VSYNC,
        .de_gpio_num = board::PIN_LCD_DE,
        .pclk_gpio_num = board::PIN_LCD_PCLK,
        .disp_gpio_num = GPIO_NUM_NC,
        // Little-endian / useBigEndian=false pin map: B0..B4, G0..G5, R0..R4.
        .data_gpio_nums = {
            board::PIN_LCD_B0, board::PIN_LCD_B1, board::PIN_LCD_B2,
            board::PIN_LCD_B3, board::PIN_LCD_B4,
            board::PIN_LCD_G0, board::PIN_LCD_G1, board::PIN_LCD_G2,
            board::PIN_LCD_G3, board::PIN_LCD_G4, board::PIN_LCD_G5,
            board::PIN_LCD_R0, board::PIN_LCD_R1, board::PIN_LCD_R2,
            board::PIN_LCD_R3, board::PIN_LCD_R4,
        },
        .flags = {
            .disp_active_low = 1,
            .refresh_on_demand = 0,
            .fb_in_psram = 1,
            .double_fb = 0,
            .no_fb = 0,
            .bb_invalidate_cache = 0,
        },
    };

    esp_err_t ret = esp_lcd_new_rgb_panel(&rgb_config, &s_rgb_panel_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create RGB panel: %s", esp_err_to_name(ret));
        return false;
    }

    ret = esp_lcd_panel_reset(s_rgb_panel_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to reset RGB panel: %s", esp_err_to_name(ret));
        return false;
    }
    ret = esp_lcd_panel_init(s_rgb_panel_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to init RGB panel: %s", esp_err_to_name(ret));
        return false;
    }

    void *frame_buffers[2] = {};
    ret = esp_lcd_rgb_panel_get_frame_buffer(
        s_rgb_panel_handle, 2, &frame_buffers[0], &frame_buffers[1]);
    if (ret != ESP_OK || !frame_buffers[0] || !frame_buffers[1]) {
        ESP_LOGE(TAG, "Failed to get RGB panel framebuffer: %s", esp_err_to_name(ret));
        return false;
    }
    s_panel_fbs[0] = static_cast<uint16_t *>(frame_buffers[0]);
    s_panel_fbs[1] = static_cast<uint16_t *>(frame_buffers[1]);
    if (!esp_ptr_external_ram(s_panel_fbs[0]) || !esp_ptr_external_ram(s_panel_fbs[1])) {
        ESP_LOGW(TAG, "RGB panel framebuffer is NOT in PSRAM");
    }
    ESP_LOGI(TAG, "RGB panel initialized successfully, FB=%p bytes=%u",
             static_cast<void *>(s_panel_fbs[0]), static_cast<unsigned>(kFramebufferBytes));
    return true;
}

static bool init_lvgl_display() {
    if (!s_renderer ||
        s_renderer->framebuffer_width() != kWidth ||
        s_renderer->framebuffer_height() != kHeight ||
        !s_renderer->framebuffer()) {
        ESP_LOGE(TAG, "Renderer framebuffer must be %ux%u RGB565",
                 static_cast<unsigned>(kWidth), static_cast<unsigned>(kHeight));
        return false;
    }

    const lvgl_port_cfg_t lvgl_config = ESP_LVGL_PORT_INIT_CONFIG();
    esp_err_t ret = lvgl_port_init(&lvgl_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize LVGL port: %s", esp_err_to_name(ret));
        return false;
    }

    const lvgl_port_display_cfg_t display_config = {
        .panel_handle = s_rgb_panel_handle,
        .buffer_size = static_cast<uint32_t>(kWidth) * kHeight,
        .double_buffer = false,
        .hres = kWidth,
        .vres = kHeight,
        .monochrome = false,
        .rotation = {},
        .rounder_cb = nullptr,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = false,
            .buff_spiram = false,
            .sw_rotate = false,
            .swap_bytes = false,
            .full_refresh = false,
            .direct_mode = true,
        },
    };
    const lvgl_port_display_rgb_cfg_t rgb_config = {
        .flags = {
            .bb_mode = false,
            .avoid_tearing = true,
        },
    };
    s_lvgl_display = lvgl_port_add_disp_rgb(&display_config, &rgb_config);
    if (!s_lvgl_display) {
        ESP_LOGE(TAG, "Failed to add RGB panel to LVGL");
        return false;
    }

    s_scene_image_desc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_scene_image_desc.header.cf = LV_COLOR_FORMAT_RGB565;
    s_scene_image_desc.header.w = kWidth;
    s_scene_image_desc.header.h = kHeight;
    s_scene_image_desc.header.stride = kWidth * sizeof(uint16_t);
    s_scene_image_desc.data_size = kFramebufferBytes;
    s_scene_image_desc.data = reinterpret_cast<const uint8_t *>(s_renderer->framebuffer());

    if (!lvgl_port_lock(0)) {
        ESP_LOGE(TAG, "Failed to lock LVGL while creating the S3 scene image");
        return false;
    }
    lv_obj_t *screen = lv_display_get_screen_active(s_lvgl_display);
    s_scene_image = lv_image_create(screen);
    if (!s_scene_image) {
        lvgl_port_unlock();
        ESP_LOGE(TAG, "Failed to create the S3 scene image");
        return false;
    }
    lv_image_set_src(s_scene_image, &s_scene_image_desc);
    lv_obj_set_pos(s_scene_image, 0, 0);
    lv_obj_set_size(s_scene_image, kWidth, kHeight);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_set_style_border_width(screen, 0, 0);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lvgl_port_unlock();

    return true;
}

// Initialize the ST7701S panel and RGB interface (reference bring-up order).
static bool init_st7701_panel() {
    ESP_LOGI(TAG, "Initializing ST7701S (9-bit SWSPI Type9 sequence)...");
    if (!init_control_bus_pins()) {
        ESP_LOGE(TAG, "ST7701S control bus pin init failed");
        return false;
    }
    if (!soft_reset_panel()) {
        ESP_LOGE(TAG, "ST7701S soft reset failed");
        return false;
    }
    if (!replay_type9_ops()) {
        ESP_LOGE(TAG, "ST7701S Type9 replay failed");
        return false;
    }
    ESP_LOGI(TAG, "ST7701S Type9 sequence sent");

    if (!init_rgb_panel()) {
        return false;
    }
    if (!fill_rgb565(0x0000)) {
        ESP_LOGE(TAG, "Initial framebuffer clear failed");
        return false;
    }
    ESP_LOGI(TAG, "ST7701S panel ready (framebuffer cleared to black)");
    return true;
}

// Initialize backlight
static bool init_backlight() {
    ESP_LOGI(TAG, "Initializing backlight...");

    // Configure backlight GPIO
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << board::PIN_LCD_BACKLIGHT),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);

    // Set up LEDC for PWM control
    ledc_timer_config_t timer_conf = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer_conf);

    ledc_channel_config_t channel_conf = {
        .gpio_num = board::PIN_LCD_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = LEDC_TIMER_0,
        .duty = 1023,  // Full brightness (10-bit: 0-1023)
        .hpoint = 0,
    };
    ledc_channel_config(&channel_conf);

    ESP_LOGI(TAG, "Backlight initialized");
    return true;
}

// Calculate GT911 config checksum (sum of bytes, then 2's complement)
static uint8_t calculate_gt911_checksum(const uint8_t *config, size_t size) {
    uint8_t checksum = 0;
    for (size_t i = 0; i < size; ++i) {
        checksum += config[i];
    }
    return (~checksum + 1) & 0xFF;  // 2's complement
}

// Initialize GT911 touch via I2C (new ESP-IDF v5 API) - matching Yoradio_lvgl approach
static bool init_touch() {
    ESP_LOGI(TAG, "Initializing GT911 touch...");

    // I2C master bus configuration
    i2c_master_bus_config_t i2c_bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = board::PIN_TOUCH_SDA,
        .scl_io_num = board::PIN_TOUCH_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };
    esp_err_t ret = i2c_new_master_bus(&i2c_bus_config, &s_i2c_bus_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create I2C master bus: %s", esp_err_to_name(ret));
        return false;
    }

    // GT911 device configuration
    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = 0x5D,  // GT911 default address (7-bit)
        .scl_speed_hz = 400000,
    };
    ret = i2c_master_bus_add_device(s_i2c_bus_handle, &dev_config, &s_touch_dev_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to add GT911 device at 0x5D: %s", esp_err_to_name(ret));
        // Try alternate address 0x14
        dev_config.device_address = 0x14;
        ret = i2c_master_bus_add_device(s_i2c_bus_handle, &dev_config, &s_touch_dev_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "Failed to add GT911 device at 0x14: %s", esp_err_to_name(ret));
            return false;
        }
        ESP_LOGI(TAG, "GT911 found at alternate address 0x14");
    }

    // Read product ID and firmware version to verify communication
    uint8_t pid_addr[2] = {0x81, 0x40};  // Product ID register
    uint8_t pid_data[4] = {0};
    ret = i2c_master_transmit(s_touch_dev_handle, pid_addr, 2, pdMS_TO_TICKS(50));
    if (ret == ESP_OK) {
        ret = i2c_master_receive(s_touch_dev_handle, pid_data, 4, pdMS_TO_TICKS(50));
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "GT911 Product ID: %c%c%c%c", pid_data[0], pid_data[1], pid_data[2], pid_data[3]);
        }
    }
    uint8_t fw_addr[2] = {0x81, 0x44};  // Firmware version register
    uint8_t fw_data[2] = {0};
    ret = i2c_master_transmit(s_touch_dev_handle, fw_addr, 2, pdMS_TO_TICKS(50));
    if (ret == ESP_OK) {
        ret = i2c_master_receive(s_touch_dev_handle, fw_data, 2, pdMS_TO_TICKS(50));
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "GT911 Firmware version: 0x%02X%02X", fw_data[0], fw_data[1]);
        }
    }

    // GT911 initialization - matching Yoradio_lvgl approach:
    // 1. Read existing config (185 bytes from 0x8047 to 0x80FF)
    // 2. Modify only resolution bytes (0x8048-0x804B)
    // 3. Write checksum (0x80FF) and config_fresh (0x8100) separately
    ESP_LOGI(TAG, "Reading existing GT911 config...");

    uint8_t config[GT911_CONFIG_SIZE];  // 185 bytes
    uint8_t read_addr[2] = {0x80, 0x47};
    ret = i2c_master_transmit(s_touch_dev_handle, read_addr, 2, pdMS_TO_TICKS(100));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set config read address: %s", esp_err_to_name(ret));
        return false;
    }
    ret = i2c_master_receive(s_touch_dev_handle, config, GT911_CONFIG_SIZE, pdMS_TO_TICKS(100));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read GT911 config: %s", esp_err_to_name(ret));
        return false;
    }

    // Log original resolution
    uint16_t orig_x = config[GT911_X_OUTPUT_MAX_LOW - GT911_CONFIG_START] |
                      (config[GT911_X_OUTPUT_MAX_HIGH - GT911_CONFIG_START] << 8);
    uint16_t orig_y = config[GT911_Y_OUTPUT_MAX_LOW - GT911_CONFIG_START] |
                      (config[GT911_Y_OUTPUT_MAX_HIGH - GT911_CONFIG_START] << 8);
    ESP_LOGI(TAG, "GT911 original config: x_res=%u, y_res=%u, touch_num=%u, version=%u",
             orig_x, orig_y, config[GT911_TOUCH_NUMBER - GT911_CONFIG_START],
             config[GT911_CONFIG_VERSION - GT911_CONFIG_START]);

    // Set resolution to 480x480 (matching panel)
    config[GT911_X_OUTPUT_MAX_LOW - GT911_CONFIG_START] = 0xE0;   // 480 low byte
    config[GT911_X_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = 0x01;  // 480 high byte
    config[GT911_Y_OUTPUT_MAX_LOW - GT911_CONFIG_START] = 0xE0;   // 480 low byte
    config[GT911_Y_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = 0x01;  // 480 high byte
    config[GT911_TOUCH_NUMBER - GT911_CONFIG_START] = 5;          // 5 touch points

    // Calculate and write checksum (at 0x80FF)
    uint8_t checksum = calculate_gt911_checksum(config, GT911_CONFIG_SIZE);
    uint8_t chksum_write[3] = {0x80, 0xFF, checksum};
    ret = i2c_master_transmit(s_touch_dev_handle, chksum_write, 3, pdMS_TO_TICKS(100));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write GT911 checksum: %s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGI(TAG, "GT911 checksum written: 0x%02X", checksum);

    // Write config_fresh (at 0x8100) to apply new config
    uint8_t fresh_write[3] = {0x81, 0x00, 0x01};
    ret = i2c_master_transmit(s_touch_dev_handle, fresh_write, 3, pdMS_TO_TICKS(100));
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write GT911 config_fresh: %s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGI(TAG, "GT911 config_fresh written");

    // Wait for config to apply
    vTaskDelay(pdMS_TO_TICKS(100));

    // Verify config by reading back
    ret = i2c_master_transmit(s_touch_dev_handle, read_addr, 2, pdMS_TO_TICKS(50));
    if (ret == ESP_OK) {
        ret = i2c_master_receive(s_touch_dev_handle, config, 6, pdMS_TO_TICKS(50));  // Read version + x_res + y_res + touch_num
        if (ret == ESP_OK) {
            uint16_t verify_x = config[1] | (config[2] << 8);
            uint16_t verify_y = config[3] | (config[4] << 8);
            ESP_LOGI(TAG, "GT911 config verify: version=%u, x_res=%u, y_res=%u, touch_num=%u",
                     config[0], verify_x, verify_y, config[5]);
        }
    }

    s_touch_initialized = true;
    ESP_LOGI(TAG, "GT911 touch initialized successfully");
    return true;
}

// Read GT911 touch data - matching Yoradio approach (7 bytes per point from 0x814F)
static void read_touch() {
    if (!s_touch_initialized) return;

    // Read point info register (0x814E) to get touch count
    uint8_t point_info_addr[2] = {0x81, 0x4E};
    uint8_t point_info = 0;
    esp_err_t ret = i2c_master_transmit(s_touch_dev_handle, point_info_addr, 2, pdMS_TO_TICKS(50));
    if (ret != ESP_OK) {
        return;
    }
    ret = i2c_master_receive(s_touch_dev_handle, &point_info, 1, pdMS_TO_TICKS(50));
    if (ret != ESP_OK) {
        return;
    }

    uint8_t touch_count = point_info & 0x0F;
    bool was_pressed;
    portENTER_CRITICAL(&s_touch_mux);
    was_pressed = s_touch_pressed;
    s_touch_pressed = (touch_count > 0);
    portEXIT_CRITICAL(&s_touch_mux);

    if (s_touch_pressed && touch_count > 0) {
        // Read first touch point (7 bytes from 0x814F)
        // Format: track_id, x_low, x_high, y_low, y_high, size_low, size_high
        uint8_t point_addr[2] = {0x81, 0x4F};
        uint8_t point_data[7] = {0};
        ret = i2c_master_transmit(s_touch_dev_handle, point_addr, 2, pdMS_TO_TICKS(50));
        if (ret == ESP_OK) {
            ret = i2c_master_receive(s_touch_dev_handle, point_data, 7, pdMS_TO_TICKS(50));
        }
        if (ret != ESP_OK) {
            return;
        }

        // Extract coordinates (little-endian: low byte first)
        uint16_t raw_x = point_data[1] | (point_data[2] << 8);
        uint16_t raw_y = point_data[3] | (point_data[4] << 8);

        ESP_LOGD(TAG, "TOUCH: raw_x=%u raw_y=%u (touch_count=%u)", raw_x, raw_y, touch_count);

        // GT911 raw: X=vertical (0=bottom), Y=horizontal (0=left)
        // Screen: X=horizontal (0=left), Y=vertical (0=top)
        // Correct mapping: screen_x = raw_y, screen_y = 480 - raw_x
        // This matches Yoradio's touch_geometry for 4848S040
        uint16_t rotated_x = raw_y;
        uint16_t rotated_y = kHeight - raw_x;

        // Clamp to screen bounds
        if (rotated_x >= kWidth) rotated_x = kWidth - 1;
        if (rotated_y >= kHeight) rotated_y = kHeight - 1;

        portENTER_CRITICAL(&s_touch_mux);
        s_touch_x = rotated_x;
        s_touch_y = rotated_y;
        portEXIT_CRITICAL(&s_touch_mux);

        ESP_LOGD(TAG, "TOUCH: transformed x=%d y=%d", s_touch_x, s_touch_y);
    } else if (was_pressed) {
        ESP_LOGD(TAG, "TOUCH: released");
    }

    // Clear the buffer by writing 0 to point info register
    if (s_touch_pressed) {
        uint8_t clear_buf[3] = {0x81, 0x4E, 0x00};
        i2c_master_transmit(s_touch_dev_handle, clear_buf, 3, pdMS_TO_TICKS(50));
    }
}

// Touch remains polled by the board driver; LVGL owns RGB panel refresh.
static void touch_task(void *arg) {
    (void)arg;
    ESP_LOGI(TAG, "Touch task started");

    while (true) {
        read_touch();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// Public API to initialize the display hardware
bool display_hardware_init() {
    ESP_LOGI(TAG, "Initializing S3 display hardware...");

    // Initialize ST7701S + RGB panel first (matching the working reference order),
    // then enable the backlight once the framebuffer is black and ready.
    if (!init_st7701_panel()) {
        return false;
    }

    s_framebuffer_mutex = xSemaphoreCreateMutex();
    if (!s_framebuffer_mutex) {
        ESP_LOGE(TAG, "Failed to create framebuffer mutex");
        return false;
    }

    if (!init_lvgl_display()) {
        return false;
    }

    if (!init_backlight()) {
        return false;
    }

    // Initialize touch
    if (!init_touch()) {
        // Touch is optional, continue without it
        ESP_LOGW(TAG, "Touch initialization failed, continuing without touch");
    }

    // Create the touch polling task
    BaseType_t ret = xTaskCreatePinnedToCore(
        touch_task,
        "s3_touch",
        8192,
        nullptr,
        4,
        &s_touch_task_handle,
        1
    );
    if (ret != pdPASS) {
        ESP_LOGE(TAG, "Failed to create touch task");
        return false;
    }

    ESP_LOGI(TAG, "S3 display hardware initialized successfully");
    return true;
}

// Set the S3Renderer instance (called from DisplayS3.cpp begin())
void display_set_renderer(S3Renderer *renderer) {
    s_renderer = renderer;
}

bool display_framebuffer_lock() {
    if (!lvgl_port_lock(0)) {
        ESP_LOGE(TAG, "Failed to lock LVGL for renderer access");
        return false;
    }
    if (!s_framebuffer_mutex ||
        xSemaphoreTake(s_framebuffer_mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "Failed to lock the renderer framebuffer");
        lvgl_port_unlock();
        return false;
    }
    return true;
}

void display_framebuffer_unlock() {
    if (s_framebuffer_mutex)
        xSemaphoreGive(s_framebuffer_mutex);
    lvgl_port_unlock();
}

void display_present() {
    if (!s_renderer || !s_scene_image)
        return;

    DirtyRect rects[S3Renderer::kMaxDirtyRectCount];
    const size_t count = s_renderer->take_dirty_rects(rects, S3Renderer::kMaxDirtyRectCount);
    for (size_t i = 0; i < count; ++i) {
        const lv_area_t area = {
            .x1 = rects[i].x,
            .y1 = rects[i].y,
            .x2 = static_cast<lv_coord_t>(rects[i].x + rects[i].w - 1),
            .y2 = static_cast<lv_coord_t>(rects[i].y + rects[i].h - 1),
        };
        lv_obj_invalidate_area(s_scene_image, &area);
    }
    if (count > 0) {
        const esp_err_t err = lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, nullptr);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to wake LVGL display task: %s", esp_err_to_name(err));
        }
    }
}

// Get touch coordinates
bool display_get_touch(int16_t *x, int16_t *y, bool *pressed) {
    portENTER_CRITICAL(&s_touch_mux);
    *x = s_touch_x;
    *y = s_touch_y;
    *pressed = s_touch_pressed;
    portEXIT_CRITICAL(&s_touch_mux);
    return s_touch_initialized;
}

// Set backlight brightness (0-100)
void display_set_backlight(uint8_t brightness) {
    if (brightness > 100) brightness = 100;
    uint32_t duty = (brightness * 1023) / 100;
    ESP_LOGI(TAG, "backlight brightness=%u duty=%u", brightness, static_cast<unsigned>(duty));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

// Get the I2C master bus handle (initialized by display_hardware_init)
i2c_master_bus_handle_t display_get_i2c_bus() {
    return s_i2c_bus_handle;
}

}  // namespace appdisplay::s3