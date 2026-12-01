#include "touch.h"

#include "driver/i2c_master.h"
#include "esp_log.h"

#include "board_config.h"

static const char *TAG = "TOUCH";

// Het adres hangt af van de INT-pin tijdens de reset; die is op dit bord niet
// aangesloten, dus beide mogelijke adressen proberen
static const uint16_t GT911_ADDRS[] = {0x5D, 0x14};
static const uint16_t REG_STATUS = 0x814E; // bit 7 = nieuwe meting, bit 0-3 = aantal punten
static const uint16_t REG_POINT1 = 0x8150; // x (2 bytes), y (2 bytes) van het eerste punt

static i2c_master_dev_handle_t s_dev;
static bool s_pressed;
static int s_x, s_y;
static bool s_logged_error;

bool touch_init()
{
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = I2C_NUM_0;
    bus_cfg.sda_io_num = (gpio_num_t)PIN_TOUCH_SDA;
    bus_cfg.scl_io_num = (gpio_num_t)PIN_TOUCH_SCL;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true;

    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK)
    {
        ESP_LOGE(TAG, "I2C-bus starten mislukt");
        return false;
    }

    for (uint16_t addr : GT911_ADDRS)
    {
        if (i2c_master_probe(bus, addr, 50) != ESP_OK)
            continue;
        i2c_device_config_t dev_cfg = {};
        dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        dev_cfg.device_address = addr;
        dev_cfg.scl_speed_hz = 100000; // alleen interne pull-ups: 400 kHz is te snel
        if (i2c_master_bus_add_device(bus, &dev_cfg, &s_dev) == ESP_OK)
        {
            ESP_LOGI(TAG, "GT911 gevonden op 0x%02X", addr);
            return true;
        }
    }
    ESP_LOGW(TAG, "GT911 niet gevonden");
    return false;
}

bool touch_read(int *x, int *y)
{
    if (!s_dev)
        return false;

    uint8_t reg[2] = {REG_STATUS >> 8, REG_STATUS & 0xFF};
    uint8_t status = 0;
    esp_err_t err = i2c_master_transmit_receive(s_dev, reg, 2, &status, 1, 50);
    if (err != ESP_OK)
    {
        if (!s_logged_error)
            ESP_LOGW(TAG, "Lezen mislukt: %s", esp_err_to_name(err));
        s_logged_error = true;
    }
    else if (status & 0x80)
    {
        // Nieuwe meting: positie van het eerste punt lezen en de status wissen
        int points = status & 0x0F;
        if (points > 0)
        {
            uint8_t p_reg[2] = {REG_POINT1 >> 8, REG_POINT1 & 0xFF};
            uint8_t p[4];
            if (i2c_master_transmit_receive(s_dev, p_reg, 2, p, 4, 50) == ESP_OK)
            {
                s_x = p[0] | (p[1] << 8);
                s_y = p[2] | (p[3] << 8);
                if (s_x >= LCD_H_RES)
                    s_x = LCD_H_RES - 1;
                if (s_y >= LCD_V_RES)
                    s_y = LCD_V_RES - 1;
            }
        }
        if ((points > 0) != s_pressed)
            ESP_LOGI(TAG, "%s (%d, %d)", points > 0 ? "Aangeraakt" : "Losgelaten", s_x, s_y);
        s_pressed = points > 0;
        uint8_t clear[3] = {reg[0], reg[1], 0};
        i2c_master_transmit(s_dev, clear, 3, 50);
    }
    if (x)
        *x = s_x;
    if (y)
        *y = s_y;
    return s_pressed;
}
