#ifndef DISPLAY_LGFX_H_INCLUDED
#define DISPLAY_LGFX_H_INCLUDED

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "config.h"

class LGFX_ST7735 : public lgfx::LGFX_Device {
  lgfx::Panel_ST7735S _panel_instance;
  lgfx::Bus_SPI       _bus_instance;
  lgfx::Light_PWM     _light_instance;

public:
  LGFX_ST7735(void) {
    // Configure SPI Bus
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = TFT_SPI_FREQ;
      cfg.freq_read   = 14000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = TFT_SCL;
      cfg.pin_mosi    = TFT_SDA;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = TFT_DC;

      _bus_instance.config(cfg);
      _panel_instance.setBus(&_bus_instance);
    }

    // Configure ST7735 BlackTab Panel
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs           = TFT_CS;
      cfg.pin_rst          = TFT_RST;
      cfg.pin_busy         = -1;
      cfg.panel_width      = SCREEN_W;
      cfg.panel_height     = SCREEN_H;
      cfg.memory_width     = MEMORY_W;
      cfg.memory_height    = MEMORY_H;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.dummy_read_pixel = 8;
      cfg.invert           = TFT_INVERT;
      cfg.rgb_order        = TFT_RGB_ORDER;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = false;

      _panel_instance.config(cfg);
    }

    // Configure Backlight PWM
    if (TFT_BL >= 0) {
      auto cfg = _light_instance.config();
      cfg.pin_bl      = TFT_BL;
      cfg.invert      = false;
      cfg.freq        = 44100;
      cfg.pwm_channel = 7;

      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);
    }

    setPanel(&_panel_instance);
  }
};

extern LGFX_ST7735 tft;

#endif /* !DISPLAY_LGFX_H_INCLUDED */
