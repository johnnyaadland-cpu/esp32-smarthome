# ESP32 Dashboard

A small standalone dashboard for a 2.8" ESP32 touch display (ESP32-2432S028R, the "Cheap Yellow Display"). It shows a clock, the weather from [yr.no](https://www.yr.no), and your Google Calendar. No Home Assistant or ESPHome needed.

```
 12:34            [icon]  -2°C
 Sun 29 Nov               5 m/s
 ------------------------------------
 Today  Mon   Tue   Wed   Thu
 [icon] [icon] ...
 2/-3   4/0    ...
 ------------------------------------
 14:00  Meeting at the office
 15:30  Dentist
 09:00  Birthday (tomorrow, dimmed)
```

## How it works

A small Google Apps Script (`dashboard.gs`) reads your calendar and fetches the forecast from MET Norway (yr.no), then returns everything as one small JSON. The ESP32 fetches that JSON every 15 minutes, keeps time over NTP, and draws the screen with [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI).

## Hardware

- ESP32-2432S028R (2.8" 320x240 ILI9341 display, ESP32-WROOM) or a compatible board
- USB cable with data lines

## Setup

1. **Apps Script:** go to [script.google.com](https://script.google.com), create a project, and paste in `dashboard.gs`. Set `SECRET` (a long random string) and your email in `USER_AGENT` (required by yr.no), and set `"timeZone": "Europe/Oslo"` in `appsscript.json`. Run `doGet` once to authorize, then choose *Deploy > New deployment > Web app* (Execute as: Me, Access: Anyone). Test `…/exec?key=YOUR_SECRET` in a browser.
2. **Firmware settings:** edit `src/config.h` with your Wi-Fi name and password and the Apps Script URL ending in `?key=YOUR_SECRET`.
3. **Flash:** open the folder in VS Code with the [PlatformIO](https://platformio.org) extension and click *Upload*.

Press **BOOT** on the board to refresh immediately.

## Settings

| File | What |
|------|------|
| `src/config.h` | Wi-Fi, Apps Script URL, time zone, refresh interval |
| `dashboard.gs` | Location (`LAT`/`LON`), forecast days, calendar, quotes |
| `platformio.ini` | Display driver and pins |

## Troubleshooting

- **Upside down or mirrored:** change `tft.setRotation(1)` to `3` in `src/main.cpp`.
- **Wrong or inverted colors:** add `-DTFT_INVERSION_ON=1` to `platformio.ini`.
- **Blank screen:** try `-DTFT_BL=27`. Some variants use a different backlight pin.
- **Dual-USB board variant (ST7789 panel):** see the comments in `platformio.ini`.
- **"Unauthorized" from the script:** the `key` in the URL must match `SECRET`. After editing the script, redeploy as a *new version*.
- **Build fails with odd file errors on Windows:** delete the `.pio` folder and keep the project path short, without spaces.

## Notes

- The built-in display fonts are ASCII-only, so Norwegian letters are shown as ae, o, and a.
- The HTTPS connection skips certificate verification (`setInsecure`) to keep things simple.
- Don't commit your real `src/config.h` or Apps Script key to a public repository. Add `.pio/` to `.gitignore` too.

## Credits

Weather data from the [MET Norway Locationforecast API](https://api.met.no) (CC BY 4.0). Display driver: [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI). JSON: [ArduinoJson](https://arduinojson.org).
