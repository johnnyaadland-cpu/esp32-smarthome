// Bambu Lab A1 Mini dashboard for a 2.8" ESP32 touchscreen (ILI9341 240x320, XPT2046)
// Print screen: state, progress ring, time left, layer, temps, filament color, [Light]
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
#include "icon.h"

// ---- EDIT THESE ----
const char* WIFI_SSID   = "your-wifi";
const char* WIFI_PASS   = "your-wifi-password";
const char* PRINTER_IP  = "192.168.1.50";
const char* PRINTER_SN  = "your-printer-serial"; // serial number
const char* ACCESS_CODE = "your-lan-access-code";  // LAN access code from printer screen     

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
const Btn B_LIGHT_PRINT = {6, 266, 228, 46};
const Btn B_LIGHT_IDLE  = {6, 252, 228, 60};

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

// ---------- Drawing ----------
uint16_t stateColor() {
  if (gstate == "RUNNING") return TFT_GREEN;
  if (gstate == "PAUSE")   return TFT_YELLOW;
  if (gstate == "FAILED")  return TFT_RED;
  if (gstate == "FINISH")  return TFT_CYAN;
  return TFT_LIGHTGREY;
}

void drawButton(const Btn& b, const char* label, uint16_t color) {
  tft.fillRoundRect(b.x, b.y, b.w, b.h, 8, color);
  tft.setTextDatum(MC_DATUM);
  tft.setTextPadding(0);
  tft.setTextColor(TFT_BLACK, color);
  tft.drawString(label, b.x + b.w / 2, b.y + b.h / 2, 2);
}

void drawPrinterIcon(int cx, int top) {
  tft.fillRoundRect(cx - 70, top + 90, 140, 14, 3, 0x7BEF);      // base
  tft.fillRect(cx - 38, top + 80, 76, 8, TFT_SKYBLUE);            // bed
  tft.fillRect(cx - 58, top, 10, 92, 0x4208);                     // Z column
  tft.fillRect(cx - 58, top + 10, 112, 10, 0x4208);               // X arm
  tft.fillRect(cx - 14, top + 20, 26, 22, TFT_ORANGE);            // toolhead
  tft.fillTriangle(cx - 6, top + 42, cx + 4, top + 42, cx - 1, top + 52, TFT_LIGHTGREY); // nozzle
}

void drawFull() {
  tft.fillScreen(TFT_BLACK);
  tft.setTextPadding(0);
  uint16_t lightCol = lightOn ? TFT_YELLOW : 0x7BEF;
  const char* lightLbl = lightOn ? "Light ON" : "Light OFF";

  if (isPrinting()) {
    drawButton(B_LIGHT_PRINT, lightLbl, lightCol);
    tft.drawSmoothArc(120, 100, 50, 39, 0, 360, 0x2104, TFT_BLACK);
  } else {
    tft.pushImage(120 - ICON_W / 2, 42, ICON_W, ICON_H, printerIcon);
    tft.drawRoundRect(10, 160, 105, 78, 8, TFT_ORANGE);
    tft.drawRoundRect(125, 160, 105, 78, 8, TFT_SKYBLUE);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
    tft.drawString("Nozzle", 62, 166, 2);
    tft.setTextColor(TFT_SKYBLUE, TFT_BLACK);
    tft.drawString("Bed", 177, 166, 2);
    drawButton(B_LIGHT_IDLE, lightLbl, lightCol);
  }
}

void drawValues() {
  char buf[40];
  if (isPrinting()) {
    tft.setTextDatum(TL_DATUM);
    tft.setTextPadding(220);
    tft.setTextColor(stateColor(), TFT_BLACK);
    tft.drawString(gstate, 10, 6, 4);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString(fname.length() > 26 ? fname.substring(0, 26) : fname, 10, 34, 2);

    if (pct > 0) tft.drawSmoothArc(120, 100, 50, 39, 0, (pct * 360) / 100, stateColor(), 0x2104);
    tft.setTextDatum(MC_DATUM);
    tft.setTextPadding(60);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    snprintf(buf, sizeof(buf), "%d%%", pct);
    tft.drawString(buf, 120, 100, 4);

    tft.setTextPadding(220);
    snprintf(buf, sizeof(buf), "%dh %02dm left", remainMin / 60, remainMin % 60);
    tft.drawString(buf, 120, 166, 4);
    snprintf(buf, sizeof(buf), "Layer %d / %d", layer, layers);
    tft.drawString(buf, 120, 188, 2);

    tft.setTextDatum(TL_DATUM);
    tft.setTextPadding(110);
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
    snprintf(buf, sizeof(buf), "Nozzle %.0f/%.0f", nozzle, nozzleT);
    tft.drawString(buf, 10, 206, 2);
    tft.setTextColor(TFT_SKYBLUE, TFT_BLACK);
    snprintf(buf, sizeof(buf), "Bed %.0f/%.0f", bed, bedT);
    tft.drawString(buf, 125, 206, 2);

    // Filament: color swatch + material + slot
    uint16_t col;
    String type, label;
    tft.fillRect(10, 230, 220, 28, TFT_BLACK);
    if (currentFilament(col, type, label)) {
      tft.fillRoundRect(10, 231, 40, 26, 5, col);
      tft.drawRoundRect(10, 231, 40, 26, 5, TFT_WHITE);
      tft.setTextPadding(170);
      tft.setTextColor(TFT_WHITE, TFT_BLACK);
      String txt = (type.length() ? type : String("Filament")) + "  " + label;
      tft.drawString(txt, 58, 237, 2);
    } else {
      tft.setTextPadding(220);
      tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
      tft.drawString("Filament: unknown", 10, 237, 2);
    }
  } else {
    const char* label = gstate == "FINISH" ? "Print finished"
                      : gstate == "FAILED" ? "Print failed"
                      : gstate == "IDLE"   ? "Idle" : gstate.c_str();
    tft.setTextDatum(TC_DATUM);
    tft.setTextPadding(220);
    tft.setTextColor(stateColor(), TFT_BLACK);
    tft.drawString(label, 120, 8, 4);

    tft.setTextDatum(MC_DATUM);
    tft.setTextPadding(90);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    snprintf(buf, sizeof(buf), "%.0f C", nozzle);
    tft.drawString(buf, 62, 196, 4);
    snprintf(buf, sizeof(buf), "%.0f C", bed);
    tft.drawString(buf, 177, 196, 4);
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    snprintf(buf, sizeof(buf), "target %.0f", nozzleT);
    tft.drawString(buf, 62, 224, 2);
    snprintf(buf, sizeof(buf), "target %.0f", bedT);
    tft.drawString(buf, 177, 224, 2);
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
  tft.fillScreen(TFT_BLACK);
  tft.drawCircle(x, y, 10, TFT_WHITE);
  tft.drawFastHLine(x - 16, y, 33, TFT_WHITE);
  tft.drawFastVLine(x, y - 16, 33, TFT_WHITE);
  tft.setTextDatum(MC_DATUM);
  tft.setTextPadding(0);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(msg, 120, 160, 2);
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

  if (hit(isPrinting() ? B_LIGHT_PRINT : B_LIGHT_IDLE, x, y)) sendLight(!lightOn);
}

// ---------- Main ----------
void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setSwapBytes(true);          // needed for pushImage() with RGB565 arrays
  tft.setRotation(0);               // portrait 240x320
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);
  tft.fillScreen(TFT_BLACK);
  tft.drawString("Connecting...", 10, 10, 4);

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
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawString("Hold finger on screen", 120, 150, 2);
    tft.drawString("to recalibrate touch", 120, 170, 2);
    unsigned long t0 = millis();
    while (millis() - t0 < 2000) { if (ts.touched()) { redo = true; break; } delay(20); }
  }
  if (redo) calibrate();
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(TL_DATUM);
  tft.drawString("Connecting...", 10, 10, 4);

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
