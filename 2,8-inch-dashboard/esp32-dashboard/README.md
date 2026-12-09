# Standalone ESP32 dashboard (2.8" touch display, no ESPHome)

Shows a clock, current weather + 5-day forecast (yr.no) and your Google Calendar.

## Setup
1. Deploy `dashboard.gs` as a Google Apps Script web app (see comments at the top
   of the file). Set `SECRET` and your email in `USER_AGENT`.
2. Edit `src/config.h`: Wi-Fi name/password and the Apps Script URL ending in
   `?key=YOUR_SECRET`.
3. Open this folder in PlatformIO (VS Code) and click Upload.
4. Press the BOOT button on the board to refresh immediately.

## If something looks wrong
- Image mirrored/upside down: `tft.setRotation(1)` -> `3` in `src/main.cpp`.
- Colors wrong/inverted: add `-DTFT_INVERSION_ON=1` in `platformio.ini`.
- Blank screen with the backlight off: try `-DTFT_BL=27`.
- Dual-USB board variant (ST7789 panel): see the comments in `platformio.ini`.

## Notes
- Norwegian letters are shown as ae / o / a (the built-in fonts are ASCII-only).
- The HTTPS connection skips certificate checking (`setInsecure`) to keep the
  firmware simple. The secret key in the URL is still encrypted in transit.
