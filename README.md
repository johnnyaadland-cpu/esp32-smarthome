# Apps

A small collection of projects for my 3D printer and desk gadgets.

## Apps

### Bambu Control
Control and monitor a Bambu Lab printer from one place. The original 2.8" ESP32 dashboard shows print status, progress and temperatures.

- **Platform:** ESP32
- **Connects to:** Bambu printer over local network (MQTT)
- **Status:** in progress

### 2.8" Dashboard
A compact dashboard for a 2.8 inch ESP32 display. Shows glanceable info such as time, weather and status.

- **Platform:** ESP32 with 2.8" display
- **Data sources:** _(weather API, Home Assistant, Bambu Control, etc.)_
- **Status:** _(idea / in progress / working)_

### Bambu Control 5 — 5-inch
A separate, larger-screen Bambu printer dashboard in [`bambu-control-5/`](bambu-control-5/) for the Guition ESP32-S3 5-inch 800×480 capacitive-touch display. Adds expanded telemetry, AMS inventory, chamber-light and display settings.

- **Platform:** Guition ESP32-S3 with PSRAM
- **Connects to:** Bambu printer over local network (MQTT)
- **Status:** in progress; A1 Mini is the only printer available for hardware verification

## Getting started

1. Clone the repo.
2. Open the folder of the app you want to use.
3. Add your Wi-Fi and printer details to the config file.
4. Build and flash or run, depending on the app.

## Notes

- Keep access codes and Wi-Fi passwords out of the repo.
- More apps may be added later.
