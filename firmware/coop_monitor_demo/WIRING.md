# Classic ESP32 DevKit Demo Wiring

This wiring is for the separate **demo/showcase unit** (`coop-monitor-demo`) on a full-size **classic ESP32 DevKit (ESP32-WROOM-32)** with real sensors and **no microSD or OLED attached** (microSD backup is simulated in firmware; OLED is retired per the 18 November 2026 project decision).

> **Safety:** Never connect the MQ-135 `AO` pin directly to the ESP32. Its output can approach 5 V; always pass it through the equal 10 kΩ / 10 kΩ voltage divider so the ADC pin sees half the module output voltage.

## Pin table

| Component | Module pin | Classic ESP32 DevKit pin | Notes |
|---|---|---|---|
| **MQ-135** (gas response) | `VCC` | `5V` / `VIN` | Stable 5 V USB supply for the heater |
| **MQ-135** | `GND` | `GND` | Common ground with ESP32 and I2C sensors |
| **MQ-135** | `AO` | `10 kΩ` → **`GPIO34`** ← `10 kΩ` → `GND` | **ADC1_CH6** (input-only). Must be an ADC1 pin because ADC2 cannot be read while Wi-Fi is active. |
| **MQ-135** | `DO` | *Not connected* | Unused; firmware computes thresholds from `AO` |
| **AHT20 + BMP280** combo | `VIN` / `VCC` | `3V3` | 3.3 V logic and supply |
| **AHT20 + BMP280** combo | `GND` | `GND` | Common ground |
| **AHT20 + BMP280** combo | `SDA` | **`GPIO25`** | Matches the board's wired sensor I2C bus (100 kHz) |
| **AHT20 + BMP280** combo | `SCL` | **`GPIO26`** | Matches the board's wired sensor I2C bus (100 kHz) |
| **MicroSD reader** | — | *Not wired* | Emulated in RAM (`demo_sd_backup.h`) so all SD dashboard features and Console commands still work live |
| **OLED** | — | *Not wired* | Retired (18 Nov 2026); `OLED_ERROR` badge can still be triggered via `DEMO FAULT OLED` |

## Voltage divider diagram (MQ-135 AO → GPIO34)

```text
MQ-135 AO ──[ 10 kΩ ]──┬──> ESP32 GPIO34 (ADC1_CH6)
                       │
                   [ 10 kΩ ]
                       │
                      GND (shared with ESP32 GND & MQ-135 GND)
```

## Quick hardware check after flashing

Open Serial Monitor at **115200 baud** with **Newline** line ending and send:

1. `I2C SCAN` — expect ACKs at `0x38` (AHT20) and `0x77` or `0x76` (BMP280).
2. `SENSOR STATUS` — confirm `aht=ready`, `bmp=ready`, `bmp_chip=0x58`.
3. `MQ CHECK` — confirm steady 12-bit ADC readings with `zero_raw=0`, `full_raw=0`, `adc_high=0`.
4. `NET STATUS` — confirm `CLOUD CONNECTED`, `clock=ready`, `http=200`.
