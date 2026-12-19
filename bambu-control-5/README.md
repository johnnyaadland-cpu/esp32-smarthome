# Bambu Control — 5-inch

Standalone 5-inch-screen edition derived from the repository's 2.8-inch Bambu Control. It targets the Guition/Jingcai JC8048W550C family (ESP32-S3, 5-inch 800×480 RGB panel, capacitive GT911 touch) and preserves the smaller project as a separate app.

## What it does

- Displays printer state, job name, progress, remaining time, layer, nozzle and bed temperatures.
- Shows a second nozzle, chamber temperature, and fan speeds when the printer reports them.
- Shows reported AMS units and filament slots, including material and color where available, plus an external spool.
- Provides a chamber-light button and a settings/status page with Wi-Fi, MQTT, printer connection, fan telemetry, and adjustable display brightness.
- Uses the printer's local MQTT report topic and requests a complete report every 60 seconds.

The parser keeps the latest values when a report omits fields, as Bambu printers commonly publish partial updates. It accepts common single- and dual-nozzle fields and multiple AMS units; this is not a claim that every printer model has been verified. The A1 Mini is the only printer available for physical testing. H2D, H2C, X2D, P3C, H3C, and other models need report captures from their firmware versions to confirm field mappings and features. Unsupported or absent readings stay blank instead of being inferred. Chamber-light commands may be ignored by models without a controllable light.

## Hardware

- Guition/Jingcai JC8048W550C-series board; confirm the exact revision before flashing.
- ESP32-S3 with PSRAM and 16 MB flash.
- ST7262 800×480 RGB display; GT911 touch over I²C.
- The current board profile uses RGB GPIOs and timing from Espressif's [supported `JC8048W550C` board definition](https://github.com/esp-arduino-libs/ESP32_Display_Panel/blob/master/src/board/supported/jingcai/BOARD_JINGCAI_JC8048W550C.h), touch SDA/SCL GPIO 19/20, GT911 address `0x5D`, and backlight GPIO 2. If the board label or revision differs, verify its pinout before use.
- Bambu Lab printer with LAN access enabled.

## Setup

1. Install PlatformIO (VS Code extension or PlatformIO Core) and open this folder.
2. Copy `src/secrets.example.h` to `src/secrets.h` and set your Wi-Fi name/password and printer IP, serial number, and LAN access code.
3. Build and upload the `jc8048w550c` PlatformIO environment. Open the serial monitor at 115200 baud for connection and report errors.
4. On first startup, connect to the printer on the same local network. The header indicator turns green when MQTT is connected and a recent report has arrived.

`src/secrets.h` is ignored by this project's `.gitignore`; never commit real credentials. The firmware uses an insecure TLS client because the printer uses a self-signed certificate. Use it only on a trusted local network.

## Controls

- **Print / AMS / System** tabs switch pages; the selected page and brightness are saved in ESP32 preferences.
- On the **System** page, touch the brightness bar to change backlight brightness and **LIGHT ON/OFF** to toggle the printer's chamber light.
- Pause, resume, and stop commands are intentionally not included in this version.

## Printer report support

The report parser is permissive and preserves state across partial MQTT updates. It currently recognizes the common `print` fields used by the original A1 Mini app, additional nozzle/tool aliases, several fan/chamber readings, `ams.ams[]` units and trays, and `vt_tray` external-spool data. The desired broader target includes single-nozzle printers with up to one AMS and the H2D, H2C, X2D, P3C, and H3C, but those models are not validated here. Report structures differ across printer generations and firmware. To improve a profile, capture a complete MQTT report for that model and add or verify the relevant mappings; remove serial numbers and other private identifiers before sharing captures.

## Project layout

- `src/main.cpp` — 800×480 UI, MQTT/Wi-Fi lifecycle, GT911 polling, and touch controls.
- `src/report_parser.cpp` — incremental report parsing into a shared printer state.
- `include/board_config.h` — panel and touch pin configuration.
- `assets/` and `tools/` — copied project artwork and icon-maker utility.
- `src/secrets.example.h` — safe configuration template.

## Shared assets

Pushes that change files under `bambu-control/assets/` trigger `.github/workflows/sync-bambu-control-5-assets.yml`. It copies or updates only changed source asset paths in `bambu-control-5/assets/`, removes matching target files when source assets are deleted, and leaves variant-only assets and unrelated files alone. A commit is created only when the target assets differ; that commit touches only `bambu-control-5/assets/`, so it does not retrigger the workflow. The workflow must be present on a branch for GitHub to run it there; default-branch asset updates will not sync until this workflow is added to the default branch.

The original `bambu-control/` project is not modified by this variant.
