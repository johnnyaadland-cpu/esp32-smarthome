// Standalone dashboard for the 2.8" ESP32 touch display (320x240, landscape).
// Clock (NTP) + weather (yr.no) + calendar, fetched as one JSON from the
// Google Apps Script in dashboard.gs. Press BOOT to refresh immediately.

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include <time.h>
#include "config.h"
#define GFXFF 1

TFT_eSPI tft = TFT_eSPI();

// ---------------------------------------------------------------- colors
static const uint16_t C_BG = TFT_BLACK;
static const uint16_t C_DIM = 0x8410;      // grey
static const uint16_t C_ACCENT = 0x07FF;   // cyan
static const uint16_t C_SUN = 0xFEA0;      // warm yellow
static const uint16_t C_MOON = 0xDEFB;     // pale
static const uint16_t C_CLOUD = 0xC618;    // light grey
static const uint16_t C_RAIN = 0x5DFF;     // light blue
static const uint16_t C_LINE = 0x2104;     // very dark grey

// ---------------------------------------------------------------- data
struct DayForecast {
  String name;
  int minT = 0;
  int maxT = 0;
  String symbol;
};

struct CalEvent {
  int d = 0;  // 0 = today, 1 = tomorrow
  String t;
  String title;
};

struct DashData {
  bool hasWeather = false;
  bool hasEvents = false;
  bool lastFetchOk = false;
  int nowTemp = 0;
  int wind = 0;
  String nowSymbol;
  DayForecast days[5];
  int dayCount = 0;
  CalEvent events[8];
  int eventCount = 0;
} data;

uint32_t lastFetchMs = 0;
uint32_t lastButtonMs = 0;
int lastMinute = -1;

// ---------------------------------------------------------------- helpers
// The built-in TFT fonts only know ASCII, so fold Norwegian letters.
String fold(const String &in) {
  String out;
  out.reserve(in.length());
  for (size_t i = 0; i < in.length(); i++) {
    uint8_t c = (uint8_t)in[i];
    if (c < 0x80) {
      out += (char)c;
    } else if (c == 0xC3 && i + 1 < in.length()) {
      uint8_t n = (uint8_t)in[++i];
      switch (n) {
        case 0xA6: out += "ae"; break;  // ae
        case 0x86: out += "AE"; break;
        case 0xB8: out += 'o'; break;   // o-slash
        case 0x98: out += 'O'; break;
        case 0xA5: out += 'a'; break;   // a-ring
        case 0x85: out += 'A'; break;
        case 0xA4: out += 'a'; break;
        case 0xB6: out += 'o'; break;
        case 0xBC: out += 'u'; break;
        case 0xA9:
        case 0xA8: out += 'e'; break;
        default: out += '?'; break;
      }
    } else if (c == 0xE2 && i + 2 < in.length()) {
      uint8_t n1 = (uint8_t)in[i + 1];
      uint8_t n2 = (uint8_t)in[i + 2];
      i += 2;
      if (n1 == 0x80 && n2 == 0xA6) out += "...";
      else if (n1 == 0x80 && (n2 == 0x93 || n2 == 0x94)) out += '-';
      else out += '?';
    } else {
      // Skip any other multi-byte character
      int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : 1;
      i += extra;
      out += '?';
    }
  }
  return out;
}

bool has(const String &s, const char *k) { return s.indexOf(k) >= 0; }

// Shorten text so it fits in maxW pixels using the current font
String fit(String s, int maxW, int font) {
  if (tft.textWidth(s, font) <= maxW) return s;
  while (s.length() > 1 && tft.textWidth(s + "..", font) > maxW) {
    s.remove(s.length() - 1);
  }
  return s + "..";
}

// ---------------------------------------------------------------- icons
void drawSun(int cx, int cy, int r) {
  tft.fillCircle(cx, cy, r, C_SUN);
  for (int a = 0; a < 360; a += 45) {
    float rad = a * DEG_TO_RAD;
    int x1 = cx + (int)(cosf(rad) * (r + 3));
    int y1 = cy + (int)(sinf(rad) * (r + 3));
    int x2 = cx + (int)(cosf(rad) * (r + 6));
    int y2 = cy + (int)(sinf(rad) * (r + 6));
    tft.drawLine(x1, y1, x2, y2, C_SUN);
  }
}

void drawMoon(int cx, int cy, int r) {
  tft.fillCircle(cx, cy, r + 2, C_MOON);
  tft.fillCircle(cx + r / 2 + 1, cy - r / 3, r + 1, C_BG);
}

void drawCloud(int cx, int cy, int w, uint16_t col) {
  int r = w / 5;
  tft.fillCircle(cx - w / 4, cy, r, col);
  tft.fillCircle(cx, cy - w / 8, w / 4, col);
  tft.fillCircle(cx + w / 4, cy, r, col);
  tft.fillRect(cx - w / 4, cy, w / 2 + 1, r + 1, col);
}

void drawWeatherIcon(int cx, int cy, int s, const String &sym) {
  bool night = has(sym, "_night");
  bool thunder = has(sym, "thunder");
  bool snow = has(sym, "snow");
  bool sleet = has(sym, "sleet");
  bool rain = has(sym, "rain");
  bool fog = has(sym, "fog");
  bool partly = has(sym, "partlycloudy") || has(sym, "fair");
  bool clear = has(sym, "clearsky");
  int cw = s * 8 / 10;

  if (thunder || snow || sleet || rain) {
    int cloudY = cy - s / 8;
    drawCloud(cx, cloudY, cw, C_CLOUD);
    int baseY = cloudY + cw / 5 + 3;
    if (thunder) {
      tft.fillTriangle(cx + 2, baseY - 1, cx - 5, baseY + s / 4, cx, baseY + s / 4, C_SUN);
      tft.fillTriangle(cx, baseY + s / 4, cx + 6, baseY + 1, cx - 3, baseY + s / 3, C_SUN);
    } else if (snow) {
      for (int i = -1; i <= 1; i++) {
        tft.fillCircle(cx + i * (cw / 4), baseY + 4 + (i == 0 ? 5 : 0), 2, TFT_WHITE);
      }
    } else {
      for (int i = -1; i <= 1; i++) {
        int x = cx + i * (cw / 4);
        tft.drawLine(x + 2, baseY, x - 1, baseY + s / 5, C_RAIN);
        tft.drawLine(x + 3, baseY, x, baseY + s / 5, C_RAIN);
      }
    }
  } else if (fog) {
    drawCloud(cx, cy - s / 6, cw, C_DIM);
    for (int i = 0; i < 3; i++) {
      tft.drawFastHLine(cx - cw / 2, cy + s / 8 + i * 5, cw, C_CLOUD);
    }
  } else if (partly) {
    int r = s / 6;
    if (night) drawMoon(cx - s / 6, cy - s / 6, r);
    else drawSun(cx - s / 6, cy - s / 6, r);
    drawCloud(cx + s / 10, cy + s / 10, cw, C_CLOUD);
  } else if (clear) {
    if (night) drawMoon(cx, cy, s / 4);
    else drawSun(cx, cy, s / 5);
  } else {
    drawCloud(cx, cy, cw, C_CLOUD);
  }
}

// ---------------------------------------------------------------- drawing
void drawClock() {
  struct tm ti;
  if (!getLocalTime(&ti, 0)) return;
  char hm[8];
  char dt[20];
  strftime(hm, sizeof(hm), "%H:%M", &ti);
  strftime(dt, sizeof(dt), "%a %d %b", &ti);

  tft.fillRect(0, 0, 166, 78, C_BG);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(TFT_WHITE, C_BG);
  tft.drawString(hm, 4, 0, 7);
  tft.setTextColor(C_ACCENT, C_BG);
  tft.drawString(dt, 6, 52, 4);
}

void drawHeaderWeather() {
  tft.fillRect(168, 0, 152, 78, C_BG);
  if (!data.hasWeather) return;

  drawWeatherIcon(192, 30, 46, data.nowSymbol);

  String t = String(data.nowTemp);
  tft.setTextDatum(TL_DATUM);
  tft.setFreeFont(&FreeSansBold18pt7b);
  tft.setTextColor(TFT_WHITE, C_BG);
  int tw = tft.textWidth(t, GFXFF);
  int cw = tft.textWidth("C", GFXFF);
  int x = 316 - (tw + 12 + cw);
  tft.drawString(t, x, 6, GFXFF);
  tft.drawCircle(x + tw + 6, 14, 3, TFT_WHITE);
  tft.drawString("C", x + tw + 12, 6, GFXFF);
  tft.setFreeFont(nullptr);

  tft.setTextColor(C_DIM, C_BG);
  tft.setTextDatum(TR_DATUM);
  tft.drawString(String(data.wind) + " m/s", 316, 56, 2);
  tft.setTextDatum(TL_DATUM);
}

void drawForecast() {
  tft.fillRect(0, 82, 320, 74, C_BG);
  tft.drawFastHLine(0, 80, 320, C_LINE);
  if (!data.hasWeather) {
    tft.setTextColor(C_DIM, C_BG);
    tft.drawString("Weather unavailable", 8, 110, 2);
    return;
  }
  for (int i = 0; i < data.dayCount; i++) {
    int cx = i * 64 + 32;
    String name = (i == 0) ? String("Today") : data.days[i].name;

    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_ACCENT, C_BG);
    tft.drawString(name, cx, 86, 2);

    drawWeatherIcon(cx, 118, 34, data.days[i].symbol);

    String hi = String(data.days[i].maxT);
    String lo = String(data.days[i].minT);
    int wHi = tft.textWidth(hi, 2);
    int wSl = tft.textWidth("/", 2);
    int wLo = tft.textWidth(lo, 2);
    int x = cx - (wHi + wSl + wLo) / 2;
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, C_BG);
    tft.drawString(hi, x, 138, 2);
    tft.setTextColor(C_DIM, C_BG);
    tft.drawString("/", x + wHi, 138, 2);
    tft.drawString(lo, x + wHi + wSl, 138, 2);
  }
  tft.setTextDatum(TL_DATUM);
}

void drawAgenda() {
  tft.fillRect(0, 158, 320, 82, C_BG);
  tft.drawFastHLine(0, 156, 320, C_LINE);
  tft.setTextDatum(TL_DATUM);

  if (!data.hasEvents) {
    tft.setTextColor(C_DIM, C_BG);
    tft.drawString("Calendar unavailable", 8, 186, 4);
    return;
  }
  if (data.eventCount == 0) {
    tft.setTextColor(C_DIM, C_BG);
    tft.drawString("No events", 8, 186, 4);
    return;
  }

  // Font 4 is larger, so three rows fit. Tomorrow's events are dimmer.
  const int rowH = 26;
  const int timeW = 92;
  int y = 160;
  int shown = 0;
  for (int i = 0; i < data.eventCount && shown < 3; i++, shown++) {
    const CalEvent &e = data.events[i];
    bool tomorrow = (e.d == 1);
    tft.setTextColor(tomorrow ? C_DIM : C_ACCENT, C_BG);
    tft.drawString(e.t, 6, y, 4);
    tft.setTextColor(tomorrow ? C_CLOUD : TFT_WHITE, C_BG);
    tft.drawString(fit(e.title, 320 - 6 - timeW - 4, 4), 6 + timeW, y, 4);
    y += rowH;
  }
}

void drawStatusDot() {
  // Small red dot on the divider if the last refresh failed
  tft.fillCircle(312, 80, 2, data.lastFetchOk ? C_BG : TFT_RED);
}

void drawAll() {
  drawClock();
  drawHeaderWeather();
  drawForecast();
  drawAgenda();
  drawStatusDot();
}

void showStatus(const char *msg) {
  tft.fillScreen(C_BG);
  tft.setTextColor(C_DIM, C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString(msg, 160, 120, 2);
  tft.setTextDatum(TL_DATUM);
}

// ---------------------------------------------------------------- network
bool connectWifi(uint32_t timeoutMs) {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

bool fetchData() {
  if (!connectWifi(15000)) return false;

  WiFiClientSecure client;
  client.setInsecure();  // see README: fine for a hobby display, no CA bundle needed
  HTTPClient http;
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  if (!http.begin(client, DASH_URL)) return false;

  int code = http.GET();
  if (code != 200) {
    Serial.printf("HTTP %d\n", code);
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    Serial.printf("JSON error: %s\n", err.c_str());
    return false;
  }
  if (doc["error"].is<const char *>()) {
    Serial.printf("Server error: %s\n", doc["error"].as<const char *>());
    return false;
  }

  // Weather: keep the previous data if this refresh has an error
  JsonObject w = doc["weather"];
  if (w["now"].is<JsonObject>()) {
    data.nowTemp = w["now"]["temp"] | 0;
    data.wind = w["now"]["wind"] | 0;
    data.nowSymbol = w["now"]["symbol"] | "";
    data.dayCount = 0;
    for (JsonObject d : w["days"].as<JsonArray>()) {
      if (data.dayCount >= 5) break;
      DayForecast &f = data.days[data.dayCount++];
      f.name = d["day"] | "";
      f.minT = d["min"] | 0;
      f.maxT = d["max"] | 0;
      f.symbol = d["symbol"] | "";
    }
    data.hasWeather = true;
  }

  // Calendar
  if (doc["events"].is<JsonArray>()) {
    data.eventCount = 0;
    for (JsonObject e : doc["events"].as<JsonArray>()) {
      if (data.eventCount >= 8) break;
      CalEvent &c = data.events[data.eventCount++];
      c.d = e["d"] | 0;
      c.t = e["t"] | "";
      c.title = fold(String(e["title"] | ""));
    }
    data.hasEvents = true;
  }
  return true;
}

void refresh() {
  data.lastFetchOk = fetchData();
  lastFetchMs = millis();
  drawAll();
}

// ---------------------------------------------------------------- main
void setup() {
  Serial.begin(115200);
  pinMode(0, INPUT_PULLUP);  // BOOT button = refresh now

  tft.init();
  tft.setRotation(1);  // landscape; use 3 if the picture is upside down
  tft.fillScreen(C_BG);

  showStatus("Connecting to Wi-Fi...");
  if (!connectWifi(20000)) {
    showStatus("Wi-Fi failed. Check config.h");
    delay(3000);
  }

  configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");
  showStatus("Setting the clock...");
  struct tm ti;
  getLocalTime(&ti, 10000);

  showStatus("Fetching weather and calendar...");
  refresh();
}

void loop() {
  uint32_t now = millis();

  // Redraw the clock when the minute changes
  struct tm ti;
  if (getLocalTime(&ti, 0) && ti.tm_min != lastMinute) {
    lastMinute = ti.tm_min;
    drawClock();
  }

  // Refresh data on a timer, sooner after a failure, or when BOOT is pressed
  uint32_t interval = data.lastFetchOk ? FETCH_INTERVAL_MIN * 60UL * 1000UL : 60UL * 1000UL;
  bool buttonPressed = digitalRead(0) == LOW && now - lastButtonMs > 1500;
  if (buttonPressed) lastButtonMs = now;
  if (buttonPressed || now - lastFetchMs >= interval) {
    refresh();
  }

  delay(200);
}
