/*
   S3 display hardware driver declarations.
*/

#pragma once

#include "appdisplay/S3Renderer.h"
#include <driver/i2c_master.h>

namespace appdisplay::s3 {

// Initialize display hardware (RGB panel, ST7701S, LVGL, backlight, touch)
bool display_hardware_init();

// Set the S3Renderer instance (called from DisplayS3.cpp begin())
void display_set_renderer(S3Renderer *renderer);

// Serialize renderer writes with LVGL display refreshes.
bool display_framebuffer_lock();
void display_framebuffer_unlock();
void display_present();

// Get touch coordinates
bool display_get_touch(int16_t *x, int16_t *y, bool *pressed);

// Set backlight brightness (0-100)
void display_set_backlight(uint8_t brightness);

// Get the I2C master bus handle (initialized by display_hardware_init)
// Allows sharing the bus with other I2C devices (e.g., BME280)
i2c_master_bus_handle_t display_get_i2c_bus();

}  // namespace appdisplay::s3