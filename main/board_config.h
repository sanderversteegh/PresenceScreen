#pragma once

// ESP32-4848S040

#define BOARD_FLASH_MB       16
#define BOARD_PSRAM_MB        8

#define PIN_UART_TX          43
#define PIN_UART_RX          44

#define PIN_BACKLIGHT        38

#define PIN_TOUCH_SDA        19
#define PIN_TOUCH_SCL        45

#define PIN_LCD_SPI_CLK      48
#define PIN_LCD_SPI_MOSI     47
#define PIN_LCD_SPI_CS       39

#define PIN_LCD_HSYNC        16
#define PIN_LCD_VSYNC        17
#define PIN_LCD_DE           18
#define PIN_LCD_PCLK         21

// RGB565 datalijnen (volgens vendor demo)
#define PIN_LCD_R0           11
#define PIN_LCD_R1           12
#define PIN_LCD_R2           13
#define PIN_LCD_R3           14
#define PIN_LCD_R4            0
#define PIN_LCD_G0            8
#define PIN_LCD_G1           20
#define PIN_LCD_G2            3
#define PIN_LCD_G3           46
#define PIN_LCD_G4            9
#define PIN_LCD_G5           10
#define PIN_LCD_B0            4
#define PIN_LCD_B1            5
#define PIN_LCD_B2            6
#define PIN_LCD_B3            7
#define PIN_LCD_B4           15

#define LCD_H_RES           480
#define LCD_V_RES           480
#define LCD_PCLK_HZ    12000000