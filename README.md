# ESPounce - Classic Nokia Bounce on ESP32-S3

A native **J2ME MIDlet emulator** running the authentic Nokia Bounce (`Bounce.jar`) on an **ESP32-S3 N16R8** with an **ST7735 SPI Display** and **Rotary Encoder**.

---

## 🎮 Hardware & Wiring

Matching the proven wiring from `esp32s3_mjpeg_player` and `ESPLama`:

### 1. ST7735 SPI Display (128x160 BlackTab)
| ST7735 Pin | ESP32-S3 GPIO | Description |
|---|---|---|
| **CS** | GPIO 4 | Chip Select |
| **RST / RES** | GPIO 5 | Hardware Reset |
| **A0 / DC** | GPIO 6 | Data / Command |
| **SDA / MOSI**| GPIO 7 | SPI Master Out Slave In |
| **SCL / SCK** | GPIO 15 | SPI Clock (40 MHz DMA) |
| **BL / LED** | GPIO 16 | Backlight PWM |

*Screen layout*: 128x128 Nokia Bounce window centered with authentic 16px retro top and bottom borders.

### 2. Rotary Encoder (5 Adjacent Pins)
| Encoder Pin | ESP32-S3 GPIO | Function |
|---|---|---|
| **GND** | GPIO 3 | Driven `LOW` automatically |
| **VCC** | GPIO 46 | Driven `HIGH` (3.3V) automatically |
| **SW (Button)**| GPIO 9 | Click: **Key 5 / Fire / Jump** |
| **DT (Data)** | GPIO 10 | Quadrature B |
| **CLK (Clock)**| GPIO 11 | Quadrature A (Interrupt) |

---

## 🕹️ Control Mapping

| Action | Control | Function |
|---|---|---|
| **Move Left** | Rotate Counter-Clockwise (Left) | Key 4 / D-Pad Left |
| **Move Right** | Rotate Clockwise (Right) | Key 6 / D-Pad Right |
| **Jump / Fire** | Short Click (SW Button) | Key 5 / Fire / Jump |
| **Menu Up** | Hold Click + Rotate CCW | Up Arrow in Menus |
| **Menu Down** | Hold Click + Rotate CW | Down Arrow in Menus |
| **Pause / Menu**| Long Press Click (>600ms) | Key -7 / Soft Right / Pause |

---

## ⚡ How to Flash

From the project root:
```bash
cd /home/mc/ESPounce
pio run -t upload
```

To monitor logs:
```bash
pio device monitor -b 115200
```
