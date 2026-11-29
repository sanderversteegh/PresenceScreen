#pragma once

#include <stdint.h>

// Initialiseert de ST7701 + RGB panel en geeft de framebuffer (RGB565, 480x480) terug.
uint16_t *lcd_init();

void lcd_backlight(bool on);
