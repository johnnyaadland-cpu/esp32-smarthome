// Bambu Lab A1 Mini dashboard for a 2.8" ESP32 touchscreen (ILI9341 240x320, XPT2046)
// Print screen: layer-by-layer progress block in the filament color, time left, layer, temps, [Light]
// Idle screen:  printer icon, nozzle/bed temps, [Light]
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include "fonts.h"
#include "icon.h"  // printer icon (240x240 RGB565 array)

// Wi-Fi and printer details live in secrets.h (not committed to git).
// Copy secrets.example.h to secrets.h and fill it in.
#include "secrets.h"

// ---- Settings ----
#define TOUCH_DEBUG   0   // 1 = print raw + mapped touch coords on Serial

// Touch library: 1 = newer XPT2046_Touchscreen (ts.begin(touchSPI)),
//                0 = older one (SPI.begin + ts.begin(), needs -DUSE_HSPI_PORT in platformio.ini)
#define TOUCH_LIB_NEW 0
// --------------------

#define T_CLK 25
#define T_MISO 39
#define T_MOSI 32
#define T_CS 33
#define T_IRQ 36

TFT_eSPI tft;
#if TOUCH_LIB_NEW
SPIClass touchSPI(VSPI);
#endif
XPT2046_Touchscreen ts(T_CS, T_IRQ);
WiFiClientSecure net;
PubSubClient mqtt(net);

String topicReport, topicRequest;

// Latest known state (A1 Mini sends partial updates, so values are kept between messages)
String gstate = "...", fname = "";
int pct = 0, remainMin = 0, layer = 0, layers = 0;
float nozzle = 0, nozzleT = 0, bed = 0, bedT = 0;
bool lightOn = false;

// Filament info
int trayNow = 255;                 // 0-3 = AMS lite slot, 254 = external spool, 255 = none/unknown
String trayColor[4], trayType[4];  // AMS lite slots
String vtColor, vtType;            // external spool

bool dirty = true, needFull = true;
unsigned long lastDraw = 0, lastPushAll = 0;
int lastKey = -1;

struct Btn { int x, y, w, h; };
const Btn B_LIGHT = {12, 264, 216, 48};

bool isPrinting() {
  return gstate == "RUNNING" || gstate == "PAUSE" || gstate == "PREPARE" || gstate == "SLICING";
}

// ---------- Filament helpers ----------
// tray_color is "RRGGBBAA" hex
uint16_t hexToColor(const String& hex) {
  long v = strtol(hex.substring(0, 6).c_str(), nullptr, 16);
  return tft.color565((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

bool currentFilament(uint16_t& col, String& type, String& label) {
  if (trayNow >= 0 && trayNow <= 3 && trayColor[trayNow].length() >= 6) {
    col = hexToColor(trayColor[trayNow]);
    type = trayType[trayNow];
    label = "Slot " + String(trayNow + 1);
    return true;
  }
  if (vtColor.length() >= 6) {
    col = hexToColor(vtColor);
    type = vtType;
    label = "Spool";
    return true;
  }
  return false;
}

// ---------- MQTT ----------
void onMessage(char*, byte* payload, unsigned int len) {
  JsonDocument filter;
  JsonObject f = filter["print"].to<JsonObject>();
  for (const char* k : {"gcode_state", "mc_percent", "mc_remaining_time", "layer_num",
                        "total_layer_num", "nozzle_temper", "nozzle_target_temper",
                        "bed_temper", "bed_target_temper", "subtask_name"})
    f[k] = true;
  f["lights_report"][0]["mode"] = true;
  f["ams"]["tray_now"] = true;
  f["ams"]["ams"][0]["tray"][0]["id"] = true;
  f["ams"]["ams"][0]["tray"][0]["tray_color"] = true;
  f["ams"]["ams"][0]["tray"][0]["tray_type"] = true;
  f["vt_tray"]["tray_color"] = true;
  f["vt_tray"]["tray_type"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, payload, len, DeserializationOption::Filter(filter))) return;
  JsonObject pr = doc["print"];
  if (pr.isNull()) return;

  if (pr["gcode_state"].is<const char*>())  gstate = pr["gcode_state"].as<String>();
  if (pr["subtask_name"].is<const char*>()) fname  = pr["subtask_name"].as<String>();
  if (pr["mc_percent"].is<int>())           pct = pr["mc_percent"];
  if (pr["mc_remaining_time"].is<int>())    remainMin = pr["mc_remaining_time"];
  if (pr["layer_num"].is<int>())            layer = pr["layer_num"];
  if (pr["total_layer_num"].is<int>())      layers = pr["total_layer_num"];
  if (pr["nozzle_temper"].is<float>())      nozzle = pr["nozzle_temper"];
  if (pr["nozzle_target_temper"].is<float>()) nozzleT = pr["nozzle_target_temper"];
  if (pr["bed_temper"].is<float>())         bed = pr["bed_temper"];
  if (pr["bed_target_temper"].is<float>())  bedT = pr["bed_target_temper"];
  JsonArray lights = pr["lights_report"];
  for (JsonObject l : lights)
    lightOn = strcmp(l["mode"] | "off", "on") == 0;

  // AMS lite slots + which slot is active
  JsonObject amsObj = pr["ams"];
  if (!amsObj.isNull()) {
    if (amsObj["tray_now"].is<const char*>()) trayNow = atoi(amsObj["tray_now"]);
    JsonArray units = amsObj["ams"];
    if (!units.isNull() && units.size() > 0) {
      JsonArray trays = units[0]["tray"];
      for (JsonObject t : trays) {
        int id = t["id"].is<int>() ? (int)t["id"] : atoi(t["id"] | "0");
        if (id < 0 || id > 3) continue;
        if (t["tray_color"].is<const char*>()) trayColor[id] = t["tray_color"].as<String>();
        if (t["tray_type"].is<const char*>())  trayType[id]  = t["tray_type"].as<String>();
      }
    }
  }
  // External spool (also used when there is no AMS)
  JsonObject vt = pr["vt_tray"];
  if (!vt.isNull()) {
    if (vt["tray_color"].is<const char*>()) vtColor = vt["tray_color"].as<String>();
    if (vt["tray_type"].is<const char*>())  vtType  = vt["tray_type"].as<String>();
  }
  dirty = true;
}

void sendLight(bool on) {
  char b[200];
  snprintf(b, sizeof(b),
    "{\"system\":{\"sequence_id\":\"2\",\"command\":\"ledctrl\",\"led_node\":\"chamber_light\","
    "\"led_mode\":\"%s\",\"led_on_time\":500,\"led_off_time\":500,\"loop_times\":0,\"interval_time\":0}}",
    on ? "on" : "off");
  mqtt.publish(topicRequest.c_str(), b);
  lightOn = on;               // optimistic; printer report will confirm
  needFull = true;
}

void connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) delay(300);
}

void connectMqtt() {
  while (!mqtt.connected()) {
    String id = "bambu-dash-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    if (mqtt.connect(id.c_str(), "bblp", ACCESS_CODE)) {
      mqtt.subscribe(topicReport.c_str());
      mqtt.publish(topicRequest.c_str(), "{\"pushing\":{\"sequence_id\":\"1\",\"command\":\"pushall\"}}");
    } else {
      delay(3000);
    }
  }
}

// ---------- Look ----------
// Enamel faceplate, navy ink, one amber accent (taken from the toolhead mark in the icon).
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
const uint16_t C_BG    = RGB(232, 236, 241);
const uint16_t C_INK   = RGB(14, 27, 61);
const uint16_t C_STEEL = RGB(90, 103, 132);
const uint16_t C_TRACK = RGB(201, 208, 220);
const uint16_t C_AMBER = RGB(242, 169, 0);
const uint16_t C_RED   = RGB(214, 64, 69);
const uint16_t C_TEAL  = RGB(31, 157, 139);
const uint16_t C_PANEL = RGB(247, 249, 252);

// Print block (the part that grows layer by layer)
const int BX = 15, BY = 69, BW = 78, BH = 128;
int blkPct = -1;
uint16_t blkCol = 0;

void txt(const String& s, int x, int y, const GFXfont* f, uint16_t c, uint8_t datum = L_BASELINE) {
  tft.setFreeFont(f);
  tft.setTextDatum(datum);
  tft.setTextPadding(0);
  tft.setTextColor(c);              // single color = transparent background
  tft.drawString(s, x, y);
}

String fitText(String s, int maxW, const GFXfont* f) {
  tft.setFreeFont(f);
  if (tft.textWidth(s) <= maxW) return s;
  while (s.length() > 1 && tft.textWidth(s + "...") > maxW) s.remove(s.length() - 1);
  return s + "...";
}

// Draws "215" followed by a small degree ring; returns the width used
int drawTemp(float v, int x, int y, const GFXfont* f, uint16_t c, int capH) {
  char b[8];
  snprintf(b, sizeof(b), "%.0f", v);
  txt(b, x, y, f, c);
  int w = tft.textWidth(b);
  int cy = y - capH + 2;
  tft.drawCircle(x + w + 5, cy, 3, c);
  tft.drawCircle(x + w + 5, cy, 2, c);
  return w + 12;
}

// Layer lines: slightly darker than the filament, or lighter if the filament is very dark
uint16_t lineColor(uint16_t c) {
  int r = ((c >> 11) & 31) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
  int lum = (r * 3 + g * 6 + b) / 10;
  if (lum >= 70) { r = r * 8 / 10; g = g * 8 / 10; b = b * 8 / 10; }
  else { r += (255 - r) * 28 / 100; g += (255 - g) * 28 / 100; b += (255 - b) * 28 / 100; }
  return RGB(r, g, b);
}

void drawBlock(int p, uint16_t fil) {
  tft.fillRect(BX, BY, BW, BH, C_TRACK);
  int fh = BH * constrain(p, 0, 100) / 100;
  if (fh > 0) {
    int top = BY + BH - fh;
    tft.fillRect(BX, top, BW, fh, fil);
    uint16_t lc = lineColor(fil);
    for (int y = BY + BH - 6; y > top; y -= 6) tft.drawFastHLine(BX, y, BW, lc);
    tft.drawFastHLine(BX, top, BW, C_INK);
  }
  blkPct = p;
  blkCol = fil;
}

void drawButton() {
  tft.fillRoundRect(B_LIGHT.x, B_LIGHT.y, B_LIGHT.w, B_LIGHT.h, 10, C_INK);
  tft.fillRoundRect(B_LIGHT.x + 3, B_LIGHT.y + 3, B_LIGHT.w - 6, B_LIGHT.h - 6, 7, lightOn ? C_AMBER : C_PANEL);
  txt(lightOn ? "Light on" : "Light off", B_LIGHT.x + B_LIGHT.w / 2, B_LIGHT.y + 30, FONT_MD, C_INK, C_BASELINE);
}

void drawFull() {
  tft.fillScreen(C_BG);
  blkPct = -1;
  if (isPrinting()) {
    tft.fillRoundRect(12, 66, 84, 134, 6, C_INK);       // frame of the print block
    tft.fillRoundRect(8, 198, 92, 10, 3, C_INK);        // print bed
    tft.fillRect(12, 214, 216, 2, C_TRACK);
  } else {
    tft.pushImage((240 - ICON_W) / 2, 40, ICON_W, ICON_H, printerIcon);
    tft.fillRect(12, 160, 216, 2, C_TRACK);
  }
  drawButton();
}

void drawValues() {
  char buf[40];
  if (isPrinting()) {
    // Status band
    uint16_t band = C_INK, bandText = C_BG;
    const char* label = "Printing";
    if (gstate == "PAUSE") { band = C_AMBER; bandText = C_INK; label = "Paused"; }
    else if (gstate != "RUNNING") { band = C_STEEL; label = "Preparing"; }
    tft.fillRect(0, 0, 240, 34, band);
    txt(label, 12, 24, FONT_MD, bandText);

    // File name
    tft.fillRect(0, 38, 240, 24, C_BG);
    txt(fitText(fname, 216, FONT_SM), 12, 57, FONT_SM, C_INK);

    // Filament (also colors the print block)
    uint16_t fil = C_AMBER;
    String type, slot;
    bool haveFil = currentFilament(fil, type, slot);
    if (!haveFil) fil = C_AMBER;

    if (pct != blkPct || fil != blkCol) drawBlock(pct, fil);

    // Right column
    tft.fillRect(104, 66, 136, 146, C_BG);
    if (remainMin >= 60) snprintf(buf, sizeof(buf), "%dh %02dm", remainMin / 60, remainMin % 60);
    else snprintf(buf, sizeof(buf), "%dm", remainMin);
    txt(buf, 110, 98, FONT_LG, C_INK);
    txt("remaining", 110, 118, FONT_SM, C_STEEL);
    snprintf(buf, sizeof(buf), "%d%%", pct);
    txt(buf, 110, 148, FONT_MD, C_INK);
    if (layers > 0) snprintf(buf, sizeof(buf), "Layer %d of %d", layer, layers);
    else snprintf(buf, sizeof(buf), "Layer %d", layer);
    txt(buf, 110, 168, FONT_SM, C_STEEL);

    tft.fillCircle(122, 190, 9, haveFil ? fil : C_TRACK);
    tft.drawCircle(122, 190, 9, C_INK);
    tft.drawCircle(122, 190, 8, C_INK);
    if (haveFil) {
      txt(type.length() ? type : String("Filament"), 138, 189, FONT_MD, C_INK);
      txt(slot, 138, 206, FONT_SM, C_STEEL);
    } else {
      txt("Filament", 138, 189, FONT_MD, C_STEEL);
      txt("not reported", 138, 206, FONT_SM, C_STEEL);
    }

    // Temperatures
    tft.fillRect(0, 218, 240, 42, C_BG);
    tft.fillRect(120, 222, 1, 36, C_TRACK);
    txt("Nozzle", 12, 232, FONT_SM, C_STEEL);
    int w = drawTemp(nozzle, 12, 254, FONT_MD, C_INK, 16);
    snprintf(buf, sizeof(buf), "/ %.0f", nozzleT);
    txt(buf, 12 + w, 254, FONT_SM, C_STEEL);
    txt("Bed", 128, 232, FONT_SM, C_STEEL);
    w = drawTemp(bed, 128, 254, FONT_MD, C_INK, 16);
    snprintf(buf, sizeof(buf), "/ %.0f", bedT);
    txt(buf, 128 + w, 254, FONT_SM, C_STEEL);
  } else {
    uint16_t band = C_STEEL, bandText = C_BG;
    const char* label = "Waiting for printer";
    if (gstate == "IDLE")        { band = C_INK;  label = "Ready"; }
    else if (gstate == "FINISH") { band = C_TEAL; bandText = C_PANEL; label = "Print finished"; }
    else if (gstate == "FAILED") { band = C_RED;  bandText = C_PANEL; label = "Print failed"; }
    tft.fillRect(0, 0, 240, 34, band);
    txt(label, 12, 24, FONT_MD, bandText);

    tft.fillRect(0, 166, 240, 84, C_BG);
    tft.fillRect(120, 170, 1, 74, C_TRACK);
    txt("Nozzle", 12, 184, FONT_SM, C_STEEL);
    drawTemp(nozzle, 12, 218, FONT_LG, C_INK, 22);
    if (nozzleT > 0) snprintf(buf, sizeof(buf), "target %.0f", nozzleT); else snprintf(buf, sizeof(buf), "heater off");
    txt(buf, 12, 240, FONT_SM, C_STEEL);
    txt("Bed", 128, 184, FONT_SM, C_STEEL);
    drawTemp(bed, 128, 218, FONT_LG, C_INK, 22);
    if (bedT > 0) snprintf(buf, sizeof(buf), "target %.0f", bedT); else snprintf(buf, sizeof(buf), "heater off");
    txt(buf, 128, 240, FONT_SM, C_STEEL);
  }
  tft.setTextPadding(0);
}

// ---------- Touch ----------
bool hit(const Btn& b, int x, int y) {
  return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

// ---------- Touch calibration (stored in flash) ----------
// On first boot you tap three crosses. Hold a finger on the screen during boot to redo it.
struct Cal { bool sw; float ax, bx, ay, by; } cal = {false, 0, 0, 0, 0};
bool calLoaded = false;
Preferences prefs;

void loadCal() {
  prefs.begin("touch", true);
  calLoaded = prefs.getBool("ok", false);
  if (calLoaded) {
    cal.sw = prefs.getBool("sw", false);
    cal.ax = prefs.getFloat("ax", 0); cal.bx = prefs.getFloat("bx", 0);
    cal.ay = prefs.getFloat("ay", 0); cal.by = prefs.getFloat("by", 0);
  }
  prefs.end();
}

void saveCal() {
  prefs.begin("touch", false);
  prefs.putBool("ok", true);
  prefs.putBool("sw", cal.sw);
  prefs.putFloat("ax", cal.ax); prefs.putFloat("bx", cal.bx);
  prefs.putFloat("ay", cal.ay); prefs.putFloat("by", cal.by);
  prefs.end();
  calLoaded = true;
}

void drawTarget(int x, int y, const char* msg) {
  tft.fillScreen(C_BG);
  tft.drawCircle(x, y, 10, C_INK);
  tft.drawFastHLine(x - 16, y, 33, C_INK);
  tft.drawFastVLine(x, y - 16, 33, C_INK);
  txt(msg, 120, 160, FONT_SM, C_STEEL, C_BASELINE);
}

// Wait for a tap and return the averaged raw reading
void waitTap(int& rx, int& ry) {
  while (ts.touched()) delay(10);
  while (!ts.touched()) delay(10);
  delay(80);
  long sx = 0, sy = 0; int n = 0;
  for (int i = 0; i < 10; i++) {
    if (ts.touched()) { TS_Point p = ts.getPoint(); sx += p.x; sy += p.y; n++; }
    delay(10);
  }
  while (ts.touched()) delay(10);
  delay(150);
  rx = n ? sx / n : 0;
  ry = n ? sy / n : 0;
}

void calibrate() {
  const int X1 = 20, X2 = 219, Y1 = 20, Y2 = 299;
  for (;;) {
    int ax, ay, bx, by, cx, cy;
    drawTarget(X1, Y1, "Tap the cross");  waitTap(ax, ay);
    drawTarget(X2, Y1, "Tap the cross");  waitTap(bx, by);
    drawTarget(X2, Y2, "Tap the cross");  waitTap(cx, cy);

    bool sw = abs(by - ay) > abs(bx - ax);        // which raw axis follows screen X?
    float sxa = sw ? ay : ax, sxb = sw ? by : bx; // raw value driving screen X at tap A and B
    float syb = sw ? bx : by, syc = sw ? cx : cy; // raw value driving screen Y at tap B and C
    if (fabsf(sxb - sxa) < 300 || fabsf(syc - syb) < 300) {
      drawTarget(120, 100, "Missed - try again");
      delay(1200);
      continue;
    }
    cal.sw = sw;
    cal.ax = (X2 - X1) / (sxb - sxa);  cal.bx = X1 - cal.ax * sxa;
    cal.ay = (Y2 - Y1) / (syc - syb);   cal.by = Y1 - cal.ay * syb;
    saveCal();
    return;
  }
}

void mapTouch(int rawX, int rawY, int& x, int& y) {
  float sx = cal.sw ? rawY : rawX;
  float sy = cal.sw ? rawX : rawY;
  x = constrain((int)(cal.ax * sx + cal.bx), 0, 239);
  y = constrain((int)(cal.ay * sy + cal.by), 0, 319);
}

void handleTouch() {
  static bool wasTouched = false;
  if (!ts.touched()) { wasTouched = false; return; }
  if (wasTouched) return;           // act once per press
  wasTouched = true;

  TS_Point p = ts.getPoint();
  int x, y;
  mapTouch(p.x, p.y, x, y);
#if TOUCH_DEBUG
  Serial.printf("touch raw %d,%d -> %d,%d\n", p.x, p.y, x, y);
#endif

  if (hit(B_LIGHT, x, y)) sendLight(!lightOn);
}

// ---------- Main ----------
void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setSwapBytes(true);          // needed for pushImage() with RGB565 arrays
  tft.setRotation(0);               // portrait 240x320
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.fillScreen(C_BG);
  txt("Starting...", 12, 60, FONT_MD, C_INK);

#if TOUCH_LIB_NEW
  touchSPI.begin(T_CLK, T_MISO, T_MOSI, T_CS);
  ts.begin(touchSPI);
#else
  SPI.begin(T_CLK, T_MISO, T_MOSI, T_CS);
  ts.begin();
#endif
  ts.setRotation(0);

  loadCal();
  bool redo = !calLoaded;
  if (calLoaded) {
    tft.fillScreen(C_BG);
    txt("Hold a finger on the screen", 120, 150, FONT_SM, C_INK, C_BASELINE);
    txt("to recalibrate touch", 120, 172, FONT_SM, C_STEEL, C_BASELINE);
    unsigned long t0 = millis();
    while (millis() - t0 < 2000) { if (ts.touched()) { redo = true; break; } delay(20); }
  }
  if (redo) calibrate();
  tft.fillScreen(C_BG);
  txt("Connecting to printer...", 12, 60, FONT_MD, C_INK);

  topicReport  = String("device/") + PRINTER_SN + "/report";
  topicRequest = String("device/") + PRINTER_SN + "/request";

  connectWifi();
  net.setInsecure();                // printer uses a self-signed cert
  mqtt.setServer(PRINTER_IP, 8883);
  mqtt.setBufferSize(24576);
  mqtt.setCallback(onMessage);
  connectMqtt();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) connectWifi();
  if (!mqtt.connected()) connectMqtt();
  mqtt.loop();
  handleTouch();

  if (millis() - lastPushAll > 60000) {   // A1 Mini otherwise only sends changes
    mqtt.publish(topicRequest.c_str(), "{\"pushing\":{\"sequence_id\":\"1\",\"command\":\"pushall\"}}");
    lastPushAll = millis();
  }

  // Redraw the whole screen only when the layout changes (screen or light state)
  int key = (isPrinting() ? 1 : 0) | (lightOn ? 2 : 0);
  if (key != lastKey) { lastKey = key; needFull = true; }

  if ((needFull || dirty) && millis() - lastDraw > 250) {
    if (needFull) { drawFull(); needFull = false; }
    drawValues();
    dirty = false;
    lastDraw = millis();
  }
}
