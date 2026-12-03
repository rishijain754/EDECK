# ESP32-S3-DevKitC-1 Wiring & GPIO Pinout

This document defines the hardware wiring and GPIO allocation for the **Stream Deck Pro WiFi** controller built on the **ESP32-S3-DevKitC-1** (with Octal PSRAM / N16R8 compatibility).

## Pin Allocation Rules & Reserved Pins

All selected GPIOs strictly avoid reserved, strapping, USB, and Octal PSRAM pins on the ESP32-S3-DevKitC-1:

| Pin / Range | Function | Status |
|---|---|---|
| `GPIO0`, `GPIO3`, `GPIO45`, `GPIO46` | Boot / Strapping pins | **Avoided** |
| `GPIO19`, `GPIO20` | Native USB-OTG (`D-` / `D+`) | **Avoided** |
| `GPIO26` – `GPIO32` | Internal SPI Flash | **Avoided** |
| `GPIO33` – `GPIO37` | Octal PSRAM (specifically `GPIO35`–`GPIO37`) | **Avoided** |
| `GPIO43`, `GPIO44` | UART0 TX / RX (USB-UART bridge) | **Avoided** |
| `GPIO48` (or `GPIO38`) | Onboard RGB LED | **Avoided** |

## Wiring Diagram

```mermaid
flowchart LR
    subgraph ESP32["ESP32-S3-DevKitC-1"]
        direction TB
        PWR["3.3V & GND"]
        I2C0["I2C Wire0: GPIO8 (SDA), GPIO9 (SCL)"]
        I2C1["I2C Wire1: GPIO10 (SDA), GPIO11 (SCL)"]
        PCNT0["PCNT Unit 0: GPIO4 (CLK), GPIO5 (DT), GPIO6 (SW)"]
        PCNT1["PCNT Unit 1: GPIO7 (CLK), GPIO15 (DT), GPIO16 (SW)"]
        SW["Switches: GPIO17 (SW1), GPIO18 (SW2)"]
    end

    OLED1["OLED 1: SSD1306 128x64 (0x3C)"]
    OLED2["OLED 2: SSD1306 128x64 (0x3C)"]
    ENC1["Encoder 1: EC11 + Pushbutton"]
    ENC2["Encoder 2: EC11 + Pushbutton"]
    BTN1["Momentary Switch 1 (Slot 1 / SW1+SW2 Mode Select)"]
    BTN2["Momentary Switch 2 (Slot 2 / SW1+SW2 Mode Select)"]

    PWR -->|"3.3V / GND"| OLED1
    PWR -->|"3.3V / GND"| OLED2
    PWR -->|"3.3V (optional pull-up) / GND"| ENC1
    PWR -->|"3.3V (optional pull-up) / GND"| ENC2
    PWR -->|"GND"| BTN1
    PWR -->|"GND"| BTN2

    I2C0 <-->|"GPIO8 SDA / GPIO9 SCL"| OLED1
    I2C1 <-->|"GPIO10 SDA / GPIO11 SCL"| OLED2
    ENC1 -->|"GPIO4 CLK / GPIO5 DT / GPIO6 SW"| PCNT0
    ENC2 -->|"GPIO7 CLK / GPIO15 DT / GPIO16 SW"| PCNT1
    BTN1 -->|"GPIO17 (Active-Low)"| SW
    BTN2 -->|"GPIO18 (Active-Low)"| SW
```

## Complete GPIO Table

| Peripheral | Signal | ESP32-S3 GPIO | Hardware / Bus | Electrical Notes |
|---|---|---|---|---|
| **OLED 1** (SSD1306 128x64) | `SDA` | `GPIO8` | I2C `Wire` (`0x3C`) | 400 kHz I2C; 4.7 kΩ pull-up to 3.3V if module lacks one |
| **OLED 1** (SSD1306 128x64) | `SCL` | `GPIO9` | I2C `Wire` (`0x3C`) | 400 kHz I2C; 4.7 kΩ pull-up to 3.3V if module lacks one |
| **OLED 2** (SSD1306 128x64) | `SDA` | `GPIO10` | I2C `Wire1` (`0x3C`) | Separate I2C bus allows identical `0x3C` address |
| **OLED 2** (SSD1306 128x64) | `SCL` | `GPIO11` | I2C `Wire1` (`0x3C`) | Separate I2C bus allows identical `0x3C` address |
| **Encoder 1** (Channel 1) | `CLK` (A) | `GPIO4` | PCNT Unit 0 | Hardware quadrature pulse counter; 10 kΩ pull-up recommended on bare EC11 |
| **Encoder 1** (Channel 1) | `DT` (B) | `GPIO5` | PCNT Unit 0 | Hardware quadrature pulse counter; 10 kΩ pull-up recommended on bare EC11 |
| **Encoder 1** (Channel 1) | `SW` | `GPIO6` | `INPUT_PULLUP` | Active-low (connect other side to `GND`); mute toggle |
| **Encoder 2** (Channel 2) | `CLK` (A) | `GPIO7` | PCNT Unit 1 | Hardware quadrature pulse counter; 10 kΩ pull-up recommended on bare EC11 |
| **Encoder 2** (Channel 2) | `DT` (B) | `GPIO15` | PCNT Unit 1 | Hardware quadrature pulse counter; 10 kΩ pull-up recommended on bare EC11 |
| **Encoder 2** (Channel 2) | `SW` | `GPIO16` | `INPUT_PULLUP` | Active-low (connect other side to `GND`); next mixer / mute / Mode Select confirm |
| **Momentary Switch 1** | `SW1` | `GPIO17` | `INPUT_PULLUP` | Active-low (connect to `GND`); short-press = Slot 1, `SW1+SW2` chord (≤80 ms) = Mode Select |
| **Momentary Switch 2** | `SW2` | `GPIO18` | `INPUT_PULLUP` | Active-low (connect to `GND`); short-press = Slot 2, `SW1+SW2` chord (≤80 ms) = Mode Select |

## Power & Assembly Notes

1. **3.3V Logic Only**: All peripherals (SSD1306 OLEDs, EC11 encoders, and tactile switches) must operate at **3.3V**. Do not connect 5V (`VBUS`) to any GPIO pin.
2. **Dual I2C Buses (`Wire` & `Wire1`)**: Both SSD1306 displays use the default `0x3C` I2C address without requiring `0x3D` resistor modification because they are wired to independent hardware I2C controllers (`Wire` on GPIO8/9 and `Wire1` on GPIO10/11).
3. **Debouncing**: Switch inputs (`GPIO6`, `GPIO16`, `GPIO17`, `GPIO18`) use internal pull-ups (`INPUT_PULLUP`) and software debouncing in firmware. Optional 100 nF ceramic capacitors to `GND` can be added across switch contacts for hardware filtering.
