# Bambu A1 Mini Dashboard

A small status display for a Bambu Lab A1 Mini, running on a 2.8" ESP32 touchscreen board (ILI9341, 240x320, XPT2046 touch). It talks to the printer over your local network using MQTT.

## Features

**While printing**
- Print state, file name and a progress block that fills layer by layer in the color of the filament being used
- Nozzle and bed temperatures (current / target)
- Current filament: color swatch, material and slot (AMS lite or external spool)
- Percentage, time remaining and layer count
- Touch button to turn the printer light on/off

**When idle**
- Printer icon with nozzle and bed temperatures (shows "heater off" when there is no target)
- "Print finished" / "Print failed" status
- Touch button to turn the printer light on/off

## Hardware

- ESP32 2.8" touchscreen board (ILI9341 display + XPT2046 touch)
- Bambu Lab A1 Mini with LAN access enabled

## Setup

1. Install [PlatformIO](https://platformio.org/) (VS Code extension).
2. Clone the repo and open the folder in VS Code.
3. Copy `src/secrets.example.h` to `src/secrets.h` and fill in your details:
   ```cpp
   const char* WIFI_SSID   = "your-wifi";
   const char* WIFI_PASS   = "your-wifi-password";
   const char* PRINTER_IP  = "192.168.1.50";
   const char* PRINTER_SN  = "your-printer-serial";
   const char* ACCESS_CODE = "your-lan-access-code";
   ```
   The serial number and LAN access code are in the printer's network settings. `secrets.h` is in `.gitignore`, so your passwords are not committed.
4. Build and upload.

### Touch calibration

On first boot the screen shows three crosses. Tap each one and the calibration is saved to flash. To recalibrate, hold a finger on the screen while the device boots.

### Touch library

`TOUCH_LIB_NEW` in `main.cpp` selects how the touch chip is started:
- `0` for older XPT2046_Touchscreen versions (needs `-DUSE_HSPI_PORT` in `platformio.ini`)
- `1` for newer versions that accept `ts.begin(touchSPI)`

## How it works

The ESP32 connects to the printer's MQTT broker (`mqtts://<printer-ip>:8883`, user `bblp`, password = access code), subscribes to `device/<serial>/report` and requests a full status refresh on connect and every 60 seconds. The A1 Mini only sends changed values, so the display keeps the last known state.

## Notes

- The idle icon lives in `src/icon.h` as an RGB565 array. To make your own, open `tools/icon-maker.html` in a browser (Chrome, Edge, Firefox or Safari), drop in a picture of your printer and download the generated `icon.h` into `src/`. It works offline.
- Fonts are in `src/fonts.h` (Barlow Semi Condensed, SIL Open Font License, converted with Adafruit's `fontconvert`). `platformio.ini` needs `-DLOAD_GFXFF=1` for them.
- Pause/stop are not included. Newer Bambu firmware may block them over LAN unless Developer Mode is on.
- The ESP32 uses an insecure TLS connection (the printer has a self-signed certificate), so only use this on a network you trust.
