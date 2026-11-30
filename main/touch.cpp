#include "touch.h"

#include "driver/i2c_master.h"
#include "esp_log.h"

#include "board_config.h"

static const char *TAG = "TOUCH";

// Het adres hangt af van de INT-pin tijdens de reset; die is op dit bord niet
// aangesloten, dus beide mogelijke adressen proberen
static const uint16_t GT911_ADDRS[] = {0x5D, 0x14};
static const uint16_t REG_STATUS = 0x814E; // bit 7 = nieuwe meting, bit 0-3 = aantal punten

static i2c_master_dev_handle_t s_dev;
static bool s_pressed;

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
        dev_cfg.scl_speed_hz = 400000;
        if (i2c_master_bus_add_device(bus, &dev_cfg, &s_dev) == ESP_OK)
        {
            ESP_LOGI(TAG, "GT911 gevonden op 0x%02X", addr);
            return true;
        }
    }
    ESP_LOGW(TAG, "GT911 niet gevonden");
    return false;
}

bool touch_pressed()
{
    if (!s_dev)
        return false;

    uint8_t reg[2] = {REG_STATUS >> 8, REG_STATUS & 0xFF};
    uint8_t status = 0;
    if (i2c_master_transmit_receive(s_dev, reg, 2, &status, 1, 50) != ESP_OK)
        return s_pressed;

    if (status & 0x80)
    {
        // Nieuwe meting: onthouden en de status wissen zodat de GT911 verder meet
        s_pressed = (status & 0x0F) > 0;
        uint8_t clear[3] = {reg[0], reg[1], 0};
        i2c_master_transmit(s_dev, clear, 3, 50);
    }
    return s_pressed;
}
