#include "lcd.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"

#include "board_config.h"

static const char *TAG = "LCD";

// ---------------------------------------------------------------------------
// ST7701S configuratie via 3-wire SPI (9 bit: D/C bit + 8 data bits), bit-bang
// ---------------------------------------------------------------------------

static void spi_write9(bool is_data, uint8_t value)
{
    uint16_t word = (is_data ? 0x100 : 0x000) | value;
    for (int bit = 8; bit >= 0; bit--)
    {
        gpio_set_level((gpio_num_t)PIN_LCD_SPI_CLK, 0);
        gpio_set_level((gpio_num_t)PIN_LCD_SPI_MOSI, (word >> bit) & 1);
        esp_rom_delay_us(1);
        gpio_set_level((gpio_num_t)PIN_LCD_SPI_CLK, 1); // ST7701 sampelt op stijgende flank
        esp_rom_delay_us(1);
    }
}

static void lcd_cmd(uint8_t cmd, const uint8_t *data = nullptr, size_t len = 0)
{
    gpio_set_level((gpio_num_t)PIN_LCD_SPI_CS, 0);
    spi_write9(false, cmd);
    for (size_t i = 0; i < len; i++)
        spi_write9(true, data[i]);
    gpio_set_level((gpio_num_t)PIN_LCD_SPI_CS, 1);
    esp_rom_delay_us(2);
}

struct lcd_init_cmd_t
{
    uint8_t cmd;
    uint8_t data[16];
    uint8_t len;
    uint16_t delay_ms;
};

// Init sequence uit de vendor demo (Arduino_GFX st7701_type1_init_operations)
static const lcd_init_cmd_t st7701_init[] = {
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, {0x3B, 0x00}, 2, 0},
    {0xC1, {0x0D, 0x02}, 2, 0},
    {0xC2, {0x31, 0x05}, 2, 0},
    {0xCD, {0x00}, 1, 0},
    {0xB0, {0x00, 0x11, 0x18, 0x0E, 0x11, 0x06, 0x07, 0x08, 0x07, 0x22, 0x04, 0x12, 0x0F, 0xAA, 0x31, 0x18}, 16, 0},
    {0xB1, {0x00, 0x11, 0x19, 0x0E, 0x12, 0x07, 0x08, 0x08, 0x08, 0x22, 0x04, 0x11, 0x11, 0xA9, 0x32, 0x18}, 16, 0},
    // Page 1
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, {0x60}, 1, 0},
    {0xB1, {0x32}, 1, 0},
    {0xB2, {0x07}, 1, 0},
    {0xB3, {0x80}, 1, 0},
    {0xB5, {0x49}, 1, 0},
    {0xB7, {0x85}, 1, 0},
    {0xB8, {0x21}, 1, 0},
    {0xC1, {0x78}, 1, 0},
    {0xC2, {0x78}, 1, 0},
    {0xE0, {0x00, 0x1B, 0x02}, 3, 0},
    {0xE1, {0x08, 0xA0, 0x00, 0x00, 0x07, 0xA0, 0x00, 0x00, 0x00, 0x44, 0x44}, 11, 0},
    {0xE2, {0x11, 0x11, 0x44, 0x44, 0xED, 0xA0, 0x00, 0x00, 0xEC, 0xA0, 0x00, 0x00}, 12, 0},
    {0xE3, {0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE4, {0x44, 0x44}, 2, 0},
    {0xE5, {0x0A, 0xE9, 0xD8, 0xA0, 0x0C, 0xEB, 0xD8, 0xA0, 0x0E, 0xED, 0xD8, 0xA0, 0x10, 0xEF, 0xD8, 0xA0}, 16, 0},
    {0xE6, {0x00, 0x00, 0x11, 0x11}, 4, 0},
    {0xE7, {0x44, 0x44}, 2, 0},
    {0xE8, {0x09, 0xE8, 0xD8, 0xA0, 0x0B, 0xEA, 0xD8, 0xA0, 0x0D, 0xEC, 0xD8, 0xA0, 0x0F, 0xEE, 0xD8, 0xA0}, 16, 0},
    {0xEB, {0x02, 0x00, 0xE4, 0xE4, 0x88, 0x00, 0x40}, 7, 0},
    {0xEC, {0x3C, 0x00}, 2, 0},
    {0xED, {0xAB, 0x89, 0x76, 0x54, 0x02, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x20, 0x45, 0x67, 0x98, 0xBA}, 16, 0},
    // VAP & VAN
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xE5, {0xE4}, 1, 0},
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x3A, {0x60}, 1, 10},   // pixel format
    {0x11, {0}, 0, 120},     // Sleep Out
    {0x29, {0}, 0, 0},       // Display On
    // invertDisplay(false) voor IPS
    {0x20, {0}, 0, 0},
    // Rotatie 0: Y-richting en X-richting / kleurvolgorde
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC7, {0x00}, 1, 0},
    {0xFF, {0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x36, {0x00}, 1, 0},
};

static void st7701_init_panel()
{
    gpio_config_t io = {};
    io.pin_bit_mask = (1ULL << PIN_LCD_SPI_CLK) | (1ULL << PIN_LCD_SPI_MOSI) | (1ULL << PIN_LCD_SPI_CS);
    io.mode = GPIO_MODE_OUTPUT;
    gpio_config(&io);
    gpio_set_level((gpio_num_t)PIN_LCD_SPI_CS, 1);
    gpio_set_level((gpio_num_t)PIN_LCD_SPI_CLK, 0);

    lcd_cmd(0x01); // Software reset
    vTaskDelay(pdMS_TO_TICKS(120));

    for (const auto &c : st7701_init)
    {
        lcd_cmd(c.cmd, c.data, c.len);
        if (c.delay_ms)
            vTaskDelay(pdMS_TO_TICKS(c.delay_ms));
    }
}

// ---------------------------------------------------------------------------
// RGB panel
// ---------------------------------------------------------------------------

static esp_lcd_panel_handle_t rgb_panel_create()
{
    esp_lcd_rgb_panel_config_t cfg = {};
    cfg.clk_src = LCD_CLK_SRC_DEFAULT;
    cfg.timings.pclk_hz = LCD_PCLK_HZ;
    cfg.timings.h_res = LCD_H_RES;
    cfg.timings.v_res = LCD_V_RES;
    cfg.timings.hsync_pulse_width = 8;
    cfg.timings.hsync_back_porch = 50;
    cfg.timings.hsync_front_porch = 10;
    cfg.timings.vsync_pulse_width = 8;
    cfg.timings.vsync_back_porch = 20;
    cfg.timings.vsync_front_porch = 10;
    cfg.data_width = 16; // RGB565
    cfg.num_fbs = 1;
    cfg.bounce_buffer_size_px = LCD_H_RES * 10;
    cfg.dma_burst_size = 64;
    cfg.hsync_gpio_num = (gpio_num_t)PIN_LCD_HSYNC;
    cfg.vsync_gpio_num = (gpio_num_t)PIN_LCD_VSYNC;
    cfg.de_gpio_num = (gpio_num_t)PIN_LCD_DE;
    cfg.pclk_gpio_num = (gpio_num_t)PIN_LCD_PCLK;
    cfg.disp_gpio_num = GPIO_NUM_NC;

    const int data_pins[16] = {
        PIN_LCD_B0, PIN_LCD_B1, PIN_LCD_B2, PIN_LCD_B3, PIN_LCD_B4,
        PIN_LCD_G0, PIN_LCD_G1, PIN_LCD_G2, PIN_LCD_G3, PIN_LCD_G4, PIN_LCD_G5,
        PIN_LCD_R0, PIN_LCD_R1, PIN_LCD_R2, PIN_LCD_R3, PIN_LCD_R4,
    };
    for (int i = 0; i < 16; i++)
        cfg.data_gpio_nums[i] = (gpio_num_t)data_pins[i];

    cfg.flags.fb_in_psram = 1;

    esp_lcd_panel_handle_t panel = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    return panel;
}

uint16_t *lcd_init()
{
    ESP_LOGI(TAG, "ST7701 initialiseren...");
    st7701_init_panel();

    ESP_LOGI(TAG, "RGB panel aanmaken...");
    esp_lcd_panel_handle_t panel = rgb_panel_create();

    uint16_t *fb = nullptr;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void **)&fb));

    gpio_config_t bl = {};
    bl.pin_bit_mask = 1ULL << PIN_BACKLIGHT;
    bl.mode = GPIO_MODE_OUTPUT;
    gpio_config(&bl);
    lcd_backlight(false);

    return fb;
}

void lcd_backlight(bool on)
{
    gpio_set_level((gpio_num_t)PIN_BACKLIGHT, on ? 1 : 0);
}
