#ifndef CONFIG_H_INCLUDED
#define CONFIG_H_INCLUDED

#include <Arduino.h>

/*===================================================================*/
/*  Waveshare ESP32-S3-Zero / DevKitC-1 N16R8 Hardware Pinout         */
/*  Matching proven wiring from esp32s3_mjpeg_player & ESPLama       */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* 1. ST7735 SPI Display (128x160 BlackTab)                          */
/*-------------------------------------------------------------------*/
#define TFT_CS            4   // CS         (GPIO 4)
#define TFT_RST           5   // RST / RES  (GPIO 5)
#define TFT_DC            6   // A0 / DC    (GPIO 6)
#define TFT_SDA           7   // SDA / MOSI (GPIO 7)
#define TFT_SCL          15   // SCLK / SCK (GPIO 15)
#define TFT_BL           16   // Backlight  (GPIO 16)

#define TFT_SPI_FREQ     40000000 // 40 MHz SPI write speed with DMA
#define SCREEN_W         128
#define SCREEN_H         160
#define MEMORY_W         132
#define MEMORY_H         162

// Landscape 160x128 orientation (matching esplama & mjpeg player)
#define TFT_ROTATION     1    // 1 = 160x128 Landscape
#define TFT_INVERT       false
#define TFT_RGB_ORDER    true

// Game window geometry (128x128 Nokia Bounce centered on 160x128 screen)
#define GAME_W           128
#define GAME_H           128
#define GAME_OFFSET_X    16   // 16px left border, 128px game, 16px right border
#define GAME_OFFSET_Y    0    // 128px fits full height!

/*-------------------------------------------------------------------*/
/* 2. MAX98357A I2S Audio Amplifier Pinout                           */
/*-------------------------------------------------------------------*/
#define I2S_BCLK         18   // Bit Clock                  (GPIO 18)
#define I2S_LRC          17   // Word Select / Left-Right   (GPIO 17)
#define I2S_DIN           8   // Serial Audio Data In       (GPIO 8)
#define I2S_SAMPLE_RATE  16000

/*-------------------------------------------------------------------*/
/* 3. Rotary Encoder Pinout (Plugs into 5 adjacent pins: 3, 46, 9, 10, 11)*/
/*    Controls: Rotate Left = Left, Rotate Right = Right, Click = 5/Fire */
/*-------------------------------------------------------------------*/
#define PIN_ENC_GND       3   // Rotary GND driven LOW        (GPIO 3)
#define PIN_ENC_VCC      46   // Rotary VCC driven HIGH 3.3V  (GPIO 46)
#define PIN_ENC_SW        9   // Rotary Push-Button Switch    (GPIO 9)
#define PIN_ENC_DT       10   // Rotary Data (DT / B)         (GPIO 10)
#define PIN_ENC_CLK      11   // Rotary Clock (CLK / A)       (GPIO 11)

#endif /* !CONFIG_H_INCLUDED */
