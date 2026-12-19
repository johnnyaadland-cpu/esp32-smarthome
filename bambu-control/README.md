# Bambu Lab Printer Dashboard

A small status display for Bambu Lab printers, running on a 2.8" ESP32 touchscreen board (ILI9341, 240x320, XPT2046 touch). It talks to the printer over your local network using MQTT.

![Preview](assets/preview.png)

## Supported printers

Developed and tested on the **A1 Mini**. The display adapts to what the printer reports, so it is not tied to one model:

| Printer type | What the display does | Status |
|---|---|---|
| A1 Mini | Single nozzle, AMS lite | Tested on a real printer |
| A1, P1P, P1S, X1 series | Single nozzle, one or more AMS units | Untested |
| H2D, H2D Pro, H2C, X2D (dual nozzle) | Left, right and bed temperatures, filament of the active nozzle, several AMS units and external spools | Untested, built from published sample reports |
| H3C, P3C (tool changers) | Shows the active tool and the bed | Experimental, the report format is not verified |

Only the A1 Mini has been tried on real hardware. If you test another printer, please report what works and what does not (see [Help add your printer](#help-add-your-printer)).

Known limits:
- Only the filament in use is shown, not every slot.
- AMS HT units and the seven-slot unit in the P3C are handled by assumption.
- **Light button:** it controls the printer's `chamber_light`. If your model has no controllable light, the button does nothing.

## Features

**While printing**
- Print state, file name and a progress block that fills layer by layer in the color of the filament being used
- Nozzle and bed temperatures (current / target)
- Current filament: color swatch, material and slot, for any AMS unit ("AMS 2 slot 3") or external spool
- Dual-nozzle printers: left, right and bed temperatures, with an amber bar under the nozzle in use (the small number is the target)
- Percentage, time remaining and layer count
- Touch button to turn the printer light on/off

**When idle**
- Printer icon with nozzle and bed temperatures (shows "heater off" when there is no target)
- "Print finished" / "Print failed" status
- Touch button to turn the printer light on/off

## Hardware

- ESP32 2.8" touchscreen board (ILI9341 display + XPT2046 touch)
- A Bambu Lab printer with LAN access enabled (see [Supported printers](#supported-printers))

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
   `PRINTER_IP` is the printer's address on your network. The serial number and LAN access code are in the printer's network settings. `secrets.h` is in `.gitignore`, so your passwords are not committed.
4. Build and upload.

### Touch calibration

On first boot the screen shows three crosses. Tap each one and the calibration is saved to flash. To recalibrate, hold a finger on the screen while the device boots.

### Touch library

`TOUCH_LIB_NEW` in `main.cpp` selects how the touch chip is started:
- `0` for older XPT2046_Touchscreen versions (needs `-DUSE_HSPI_PORT` in `platformio.ini`)
- `1` for newer versions that accept `ts.begin(touchSPI)`

## How it works

The ESP32 connects to the printer's MQTT broker (`mqtts://<printer-ip>:8883`, user `bblp`, password = access code), subscribes to `device/<serial>/report` and requests a full status refresh on connect and every 60 seconds. Some printers, such as the A1 series, only send changed values, so the display keeps the last known state.

## Help add your printer

If your printer is untested or something is missing, the display can print the raw reports it receives:
1. Set `#define DEBUG_REPORT 1` near the top of `src/main.cpp` and upload.
2. Open the serial monitor at 115200 baud.
3. Copy one complete report while a print is running.
4. **Remove private details before sharing it:** serial number, IP address, Wi-Fi name and any other identifiers.

If the display stays empty on a large printer, raise `MQTT_BUF` in `main.cpp`. The reports of newer printers can be big.

## Notes

- The idle icon lives in `src/icon.h` as an RGB565 array. To make your own, open `tools/icon-maker.html` in a browser (Chrome, Edge, Firefox or Safari), drop in a picture of your own printer model and download the generated `icon.h` into `src/`. It works offline.
- Fonts are in `src/fonts.h` (Barlow Semi Condensed, SIL Open Font License, converted with Adafruit's `fontconvert`). `platformio.ini` needs `-DLOAD_GFXFF=1` for them.
- Pause/stop are not included. Newer Bambu firmware may block control commands over LAN unless Developer Mode is on.
- The ESP32 uses an insecure TLS connection (the printer has a self-signed certificate), so only use this on a network you trust.
