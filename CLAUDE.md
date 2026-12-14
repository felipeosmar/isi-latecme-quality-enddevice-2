# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build & Flash

Requires ESP-IDF v5.5.3. Always source the environment first:

```bash
. /home/felipe/.espressif/v5.5.3/esp-idf/export.sh
```

**Four hardware SKUs** — use `build.sh` for all build and flash operations:

```bash
./build.sh skus                          # list all SKUs
./build.sh build                         # build default SKU (jvtech_4mb_standard)
./build.sh build jvtech_2mb_headless     # build a specific SKU
```

| SKU | Flash | Enables |
|---|---|---|
| `jvtech_4mb_standard` | 4MB | I2C temp/humidity, OLED, WiFi, OTA |
| `jvtech_4mb_thermocouple` | 4MB | + MAX6675 thermocouple |
| `jvtech_2mb_standard` | 2MB | Same as standard, single factory partition, no OTA rollback |
| `jvtech_2mb_headless` | 2MB | I2C temp/humidity only, no OLED, no WiFi |

**Local SKU switching:** Delete `sdkconfig` before building a different SKU. `build.sh build [SKU]` does this automatically.

**Existing devices in the field:** Devices with `auto_update_branch = "salt_spray"` must change to `"main"` via the web UI (Config → Auto-Update → Branch). The auto-updater will then download `lorawan-enddevice-main-rN-jvtech_4mb_thermocouple.bin` based on the compiled variant.

Flash modes (via `./build.sh`):
- `./build.sh update` — firmware + web UI, preserves user config (most common)
- `./build.sh app` — firmware only
- `./build.sh www` — web interface only (offset detected automatically per SKU)
- `./build.sh all` — full flash of the last build + erases the `userdata` partition (factory reset). Run `./build.sh build <SKU>` first: it flashes whatever SKU `sdkconfig` holds

Monitor: `idf.py -p /dev/ttyUSB0 monitor` (exit with Ctrl+])

Set `PORT` and `BAUD` env vars for non-default serial port/baud rate.

**Host tests:** pure modules (no ESP-IDF headers) are tested on the host with `make -C test/host`. Run it before every commit, together with the SKU builds.

## Architecture

ESP32 LoRaWAN sensor node: reads I2C sensors + MAX6675 thermocouple, encodes as CayenneLPP, sends via LoRaWAN Class A OTAA to ChirpStack. Web interface for config/monitoring.

### FreeRTOS Tasks (created in main.c)

| Task | Core | Pri | Stack | Role |
|------|------|-----|-------|------|
| sensor | 0 | 5 | 6KB | Periodic I2C + MAX6675 reads |
| lorawan | 1 | 6 | 8KB | OTAA join, radio session (C++ RadioLib) |
| uplink | 0 | 4 | 4KB | Build CayenneLPP payload, send via LoRaWAN |
| display | 0 | 3 | 4KB | OLED page cycling (sensors/system) |
| alarm_sync | 0 | 3 | 6KB | Apply platform alarm limits (fPort 11 queue → config save) |

### Init Sequence (main.c → app_main)

log_buffer → buzzer → config (LittleFS) → WiFi (AP/STA) → web server → health monitor → FreeRTOS tasks

### Data Flow

Sensors → `sensor_data_t` (mutex-protected) → uplink task reads it → CayenneLPP encode → `lorawan_send()`

CayenneLPP channels: 1=I2C temperature, 2=I2C humidity, 4=thermocouple temperature.

### Key Boundaries

- **C/C++ boundary**: `lorawan_handler.cpp` wraps RadioLib (C++) with `extern "C"` API. `EspHal.h` is the ESP32 HAL for RadioLib's SPI/GPIO.
- **Config persistence**: JSON in LittleFS on `userdata` partition (64KB). This partition is NOT erased by `idf.py flash` — survives firmware updates. Changing code defaults does NOT update saved config on device; use config migration in `config_manager.c`.
- **Two LittleFS partitions**: `www` (192KB, web UI files, reflashed with firmware) and `userdata` (64KB, user config, preserved across updates).

### Device identity

- Default DevEUI = EUI-64 of the STA MAC (`FFFE` inserted, lowercase), from `main/identity/device_identity.c`. Default name = `sensor-` + last 3 MAC bytes.
- A valid saved DevEUI is never replaced (boards in the field keep their ChirpStack DevEUI). Empty/invalid → MAC default.
- Factory reset (button 30 s) keeps `dev_eui`, `join_eui`, `app_key` and `device_name` when the three credentials are complete. Full wipe = `./build.sh build <SKU>` then `./build.sh all` (erases `userdata` via `parttool.py`; `idf.py flash` alone never touches it).
- `GET /api/lorawan/config` reports `mac` and `dev_eui_default`; `POST` rejects malformed hex with JSON 400 and writes nothing.

## Code Organization

```
main/
├── main.c                    # Entry point, task creation, init sequence
├── lorawan/                  # RadioLib C++ wrapper + ESP32 HAL
├── sensors/                  # sensor_manager (auto-detect) + 4 drivers
│   ├── sensor_manager.c      # I2C bus init, probe 0x40→0x44→0x38, periodic reads
│   ├── sht20_driver.c        # I2C 0x40
│   ├── sht3x_driver.c        # I2C 0x44 (SHT30/SHT31/SHT40)
│   ├── am2315c_driver.c      # I2C 0x38 (AM2315C/AHT20)
│   └── max6675_driver.c      # SPI bit-bang thermocouple (GPIO 33/27/32)
├── config/config_manager.c   # JSON config load/save/getters, thread-safe
├── webserver/                # HTTP server + handlers/ (8 API handler files)
├── payload/cayenne_lpp.c     # CayenneLPP encoder (max 51 bytes)
├── display/oled_display.c    # SSD1306 128x64 OLED
├── wifi/wifi_manager.c       # AP/STA mode management
├── health/health_monitor.c   # Watchdog, heap monitoring
├── logs/log_buffer.c         # Ring buffer capturing ESP_LOG output
├── interface/buzzer.c        # PWM buzzer (GPIO4)
└── www/                      # Static web files (HTML/CSS/JS) → www partition
```

## Hardware Constraints (JVTECH v1.2 Board)

**Critical pin restrictions:**
- GPIO 16/17: **crash when configured as output** — never use
- GPIO 36/39: suffer WiFi interference — avoid for sensors

**Pin assignments (hardcoded in various drivers):**
- LoRa SX1276 SPI: SCK=18, MISO=19, MOSI=23, NSS=5, RST=14, DIO0=26, DIO1=13
- I2C bus (sensors + OLED): SDA=21, SCL=22
- MAX6675 (software SPI, avoids HW SPI conflict): SCK=32, SO=35, CS=33
- Buzzer: GPIO4 (via BC817 transistor, active HIGH)

## ESP-IDF Gotchas

- **sdkconfig.defaults** only applies when `sdkconfig` does not exist. `idf.py fullclean` removes `build/` but NOT `sdkconfig`. To apply sdkconfig.defaults changes: delete `sdkconfig` manually, then rebuild.
- **Interrupt WDT** (TG1WDT): timeout increased to 800ms in sdkconfig.defaults (default 300ms is too short for panic backtrace). This is the IWDT, not the task WDT.
- **Coredump to flash** is enabled — use `idf.py coredump-info` for post-mortem debugging.

## Web API Pattern

All endpoints under `/api/`. Auth via Basic Auth (config-controlled). Handlers are in `main/webserver/handlers/`. To add a new endpoint: create handler in `api_*.c`, declare in `handlers.h`, register in `web_server_init()`.

## Adding New Components

**New sensor**: Create `main/sensors/newsensor_driver.c/h` → add to `sensor_manager.c` auto-detect → add to `CMakeLists.txt` SRCS → update uplink payload channels.

**New config field**: Add to `config_t` struct + getter in `config_manager.c/h` → add default in `config_reset_defaults()` → add JSON read/write in load/save internals → update `config.json`.
