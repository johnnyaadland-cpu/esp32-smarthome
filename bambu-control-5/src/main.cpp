#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>

#include "board_config.h"
#include "report_parser.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#include "secrets.example.h"
#endif

namespace {
constexpr uint16_t Color(uint8_t red, uint8_t green, uint8_t blue) {
  return static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
}

constexpr uint16_t Background = Color(13, 17, 23);
constexpr uint16_t Header = Color(22, 27, 34);
constexpr uint16_t Panel = Color(22, 27, 34);
constexpr uint16_t Ink = Color(230, 237, 243);
constexpr uint16_t DarkInk = Color(13, 17, 23);
constexpr uint16_t Muted = Color(139, 148, 158);
constexpr uint16_t Track = Color(48, 54, 61);
constexpr uint16_t ButtonIdle = Color(33, 38, 45);
constexpr uint16_t Amber = Color(242, 169, 0);
constexpr uint16_t Green = Color(63, 185, 80);
constexpr uint16_t Red = Color(248, 81, 73);
constexpr uint16_t White = Color(255, 255, 255);

constexpr uint16_t Gt911Address = Board::TouchAddress;
constexpr uint16_t Gt911StatusRegister = 0x814E;
constexpr uint16_t Gt911PointRegister = 0x814F;
constexpr unsigned long MqttRetryMs = 5000;
constexpr unsigned long FullReportMs = 60000;

Arduino_ESP32RGBPanel* rgbPanel = new Arduino_ESP32RGBPanel(
    40, 41, 39, 42,
    45, 48, 47, 21, 14,
    5, 6, 7, 15, 16, 4,
    8, 3, 46, 9, 1,
    0, 8, 4, 8,
    0, 8, 4, 8,
    1, 16000000);
Arduino_RGB_Display* display = new Arduino_RGB_Display(
    Board::Width, Board::Height, rgbPanel, 0, true);

WiFiClientSecure tlsClient;
PubSubClient mqtt(tlsClient);
PrinterState printer;
Preferences preferences;
String reportTopic;
String requestTopic;
String lastReportError;

enum class Screen : uint8_t { Print, Ams, System };
Screen currentScreen = Screen::Print;
bool wifiStarted = false;
bool screenDirty = true;
bool wasTouched = false;
uint8_t screenBrightness = 255;
unsigned long lastMqttAttempt = 0;
unsigned long lastWifiAttempt = 0;
unsigned long lastFullReport = 0;
unsigned long lastRender = 0;
unsigned long lastReport = 0;
unsigned long lastTouchPoll = 0;

void text(int x, int y, uint8_t size, uint16_t color, const String& value) {
  display->setTextSize(size);
  display->setTextColor(color);
  display->setCursor(x, y);
  display->print(value);
}

void drawButton(int x, int y, int width, int height, const String& label, bool active = false) {
  display->fillRoundRect(x, y, width, height, 12, active ? Amber : ButtonIdle);
  display->drawRoundRect(x, y, width, height, 12, Track);
  display->setTextSize(2);
  display->setTextColor(active ? DarkInk : Ink);
  int textWidth = display->width() > 0 ? label.length() * 12 : 0;
  display->setCursor(x + (width - textWidth) / 2, y + (height - 16) / 2);
  display->print(label);
}

void drawCard(int x, int y, int width, int height, const String& title) {
  display->fillRoundRect(x, y, width, height, 14, Panel);
  display->drawRoundRect(x, y, width, height, 14, Track);
  text(x + 16, y + 14, 2, Muted, title);
}

String minutesText(int minutes) {
  if (minutes < 0) return "--";
  if (minutes >= 60) return String(minutes / 60) + "h " + String(minutes % 60) + "m";
  return String(minutes) + "m";
}

String printerStatus() {
  if (printer.state == "RUNNING") return "PRINTING";
  if (printer.state == "PAUSE") return "PAUSED";
  if (printer.state == "FINISH") return "FINISHED";
  if (printer.state == "FAILED") return "FAILED";
  if (printer.state == "IDLE") return "READY";
  if (printer.state == "PREPARE" || printer.state == "SLICING") return "PREPARING";
  return printer.state;
}

uint16_t printerStatusColor() {
  if (printer.state == "FAILED") return Red;
  if (printer.state == "FINISH" || printer.state == "IDLE") return Green;
  if (printer.state == "RUNNING" || printer.state == "PAUSE" ||
      printer.state == "PREPARE" || printer.state == "SLICING") return Amber;
  return Muted;
}

bool reportIsRecent() {
  return lastReport && millis() - lastReport < 15000;
}

void drawHeader() {
  display->fillRect(0, 0, Board::Width, 72, Header);
  text(24, 20, 3, White, "BAMBU CONTROL");
  drawButton(436, 14, 100, 44, "PRINT", currentScreen == Screen::Print);
  drawButton(546, 14, 100, 44, "AMS", currentScreen == Screen::Ams);
  drawButton(656, 14, 100, 44, "SYSTEM", currentScreen == Screen::System);
  display->fillCircle(780, 36, 8, mqtt.connected() && reportIsRecent() ? Green : Red);
}

void drawMetric(int x, int y, int width, const String& label, const String& value) {
  drawCard(x, y, width, 86, label);
  text(x + 16, y + 48, 2, Ink, value);
}

void drawTemperatureMetric(int x, int y, int width, const String& label, float current, float target) {
  drawCard(x, y, width, 86, label);
  text(x + 16, y + 42, 2, Ink, current < 0 ? "--" : String(current, 0) + " C");
  text(x + 16, y + 66, 1, Muted, target < 0 ? "Target --" : "Target " + String(target, 0) + " C");
}

void drawPrintScreen() {
  drawHeader();

  drawCard(24, 92, 250, 340, "PRINT PROGRESS");
  text(48, 154, 6, Ink, String(printer.progress) + "%");
  display->fillRoundRect(48, 196, 202, 22, 10, Track);
  display->fillRoundRect(48, 196, 202 * printer.progress / 100, 22, 10, Amber);
  text(48, 254, 2, Muted, "TIME REMAINING");
  text(48, 286, 3, Ink, minutesText(printer.remainingMinutes));
  text(48, 334, 2, Muted, "LAYER");
  text(48, 366, 3, Ink, printer.totalLayers > 0
      ? String(printer.layer) + " / " + String(printer.totalLayers)
      : String(printer.layer));

  drawCard(294, 92, 482, 100, "PRINTER STATUS");
  text(314, 144, 3, printerStatusColor(), printerStatus());
  String fileName = printer.fileName.length() ? printer.fileName : "No active job";
  if (fileName.length() > 36) fileName = fileName.substring(0, 33) + "...";
  text(314, 172, 2, Muted, fileName);

  drawTemperatureMetric(294, 210, 150, "NOZZLE 1", printer.nozzleTemperature[0], printer.nozzleTarget[0]);
  drawTemperatureMetric(456, 210, 150, "NOZZLE 2", printer.nozzleTemperature[1], printer.nozzleTarget[1]);
  drawTemperatureMetric(618, 210, 158, "BED", printer.bedTemperature, printer.bedTarget);

  drawTemperatureMetric(294, 310, 226, "CHAMBER", printer.chamberTemperature, printer.chamberTarget);
  drawMetric(532, 310, 244, "COOLING FAN", printer.fanPercent[0] < 0
      ? "--" : String(printer.fanPercent[0], 0) + "%");

  String material = "No filament data";
  if (printer.hasExternalSpool) {
    material = printer.externalType.length() ? printer.externalType : "External spool";
  } else if (printer.amsCount) {
    material = String(printer.amsCount) + " AMS unit(s) detected";
  }
  text(298, 425, 2, Muted, "FILAMENT");
  text(410, 425, 2, Ink, material);
  if (printer.activeTool.length()) {
    text(620, 425, 2, Muted, "TOOL " + printer.activeTool);
  }
}

uint16_t trayColor(const String& hex) {
  if (hex.length() < 6) return Track;
  const uint32_t value = strtoul(hex.substring(0, 6).c_str(), nullptr, 16);
  return display->color565((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
}

void drawTray(int x, int y, const AmsTray& tray, int trayNumber) {
  const uint16_t fill = tray.present ? trayColor(tray.color) : Track;
  display->fillRoundRect(x, y, 78, 40, 6, Panel);
  display->drawRoundRect(x, y, 78, 40, 6, Track);
  display->fillRoundRect(x + 5, y + 8, 16, 24, 4, fill);
  text(x + 25, y + 5, 1, Ink, tray.present
      ? (tray.type.length() ? tray.type : "Filament")
      : "Empty");
  text(x + 25, y + 23, 1, Muted, "Slot " + String(trayNumber + 1));
}

void drawAmsScreen() {
  drawHeader();
  text(26, 94, 2, Muted, "FILAMENT INVENTORY REPORTED BY PRINTER");

  if (printer.amsCount == 0) {
    drawCard(24, 124, 752, 128, "AMS");
    text(48, 190, 3, Ink, "No AMS units reported");
  }

  for (size_t unitIndex = 0; unitIndex < printer.amsCount; ++unitIndex) {
    const AmsUnit& unit = printer.ams[unitIndex];
    const int column = unitIndex % 2;
    const int row = unitIndex / 2;
    const int x = 24 + column * 382;
    const int y = 124 + row * 150;
    drawCard(x, y, 370, 138, "AMS " + (unit.id.length() ? unit.id : String(unitIndex + 1)));
    for (size_t slot = 0; slot < MaxAmsTrays; ++slot) {
      drawTray(x + 12 + (slot % 4) * 86, y + 40 + (slot / 4) * 46, unit.trays[slot], slot);
    }
  }

  if (printer.hasExternalSpool) {
    drawCard(24, 432, 752, 36, "EXTERNAL SPOOL");
    text(250, 440, 2, Ink, printer.externalType.length() ? printer.externalType : "Connected");
  }
}

void drawSystemScreen() {
  drawHeader();
  drawCard(24, 96, 360, 210, "NETWORK");
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const bool mqttConnected = mqtt.connected();
  text(44, 146, 2, Muted, "Wi-Fi");
  text(180, 146, 2, wifiConnected ? Green : Red, wifiConnected ? "Connected" : "Disconnected");
  text(44, 184, 2, Muted, "IP address");
  text(180, 184, 2, Ink, wifiConnected ? WiFi.localIP().toString() : "--");
  text(44, 222, 2, Muted, "Signal");
  text(180, 222, 2, Ink, wifiConnected
      ? String(WiFi.RSSI()) + " dBm" : "--");
  text(44, 260, 2, Muted, "MQTT");
  text(180, 260, 2, mqttConnected ? Green : Red, mqttConnected ? "Connected" : "Disconnected");
  text(44, 284, 1, Muted, "Printer report");
  const bool reportInvalid = lastReportError.length() > 0;
  const bool reportRecent = reportIsRecent();
  text(180, 284, 1, reportInvalid ? Red : reportRecent ? Green : Muted,
      reportInvalid ? "Invalid report" : reportRecent ? "Recent" : "Waiting");

  drawCard(404, 96, 372, 210, "PRINTER");
  text(424, 146, 2, Muted, "Model support");
  text(424, 180, 1, Ink, "A1 Mini verified; other models unverified");
  text(424, 222, 2, Muted, "State");
  text(424, 256, 3, printerStatusColor(), printerStatus());
  text(424, 298, 2, Muted, "Serial");
  text(520, 298, 2, Ink, PRINTER_SN);

  drawCard(24, 326, 360, 130, "FAN TELEMETRY");
  const char* fanNames[] = {"Cooling", "Heatbreak", "Aux", "Chamber"};
  for (size_t fan = 0; fan < 4; ++fan) {
    const int column = fan % 2;
    const int row = fan / 2;
    const int x = 44 + column * 164;
    const int y = 372 + row * 38;
    text(x, y, 1, Muted, fanNames[fan]);
    text(x + 90, y, 1, Ink, printer.fanPercent[fan] < 0
        ? "--" : String(printer.fanPercent[fan], 0) + "%");
  }

  drawCard(404, 326, 372, 130, "DISPLAY & LIGHT");
  text(424, 372, 1, Muted, "BRIGHTNESS");
  display->fillRoundRect(424, 390, 180, 16, 7, Track);
  display->fillRoundRect(424, 390, 180 * screenBrightness / 255, 16, 7, Amber);
  text(424, 422, 1, Ink, String(screenBrightness * 100 / 255) + "%");
  drawButton(620, 374, 132, 54, printer.chamberLightOn ? "LIGHT OFF" : "LIGHT ON", printer.chamberLightOn);
}

void renderScreen() {
  display->fillScreen(Background);
  switch (currentScreen) {
    case Screen::Print: drawPrintScreen(); break;
    case Screen::Ams: drawAmsScreen(); break;
    case Screen::System: drawSystemScreen(); break;
  }
  screenDirty = false;
  lastRender = millis();
}

bool readGt911Register(uint16_t address, uint8_t* destination, size_t length) {
  Wire.beginTransmission(Gt911Address);
  Wire.write(static_cast<uint8_t>(address >> 8));
  Wire.write(static_cast<uint8_t>(address));
  if (Wire.endTransmission(false) != 0) return false;
  const size_t received = Wire.requestFrom(Gt911Address, static_cast<uint8_t>(length));
  if (received != length) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (size_t index = 0; index < length; ++index) destination[index] = Wire.read();
  return true;
}

void acknowledgeGt911() {
  Wire.beginTransmission(Gt911Address);
  Wire.write(static_cast<uint8_t>(Gt911StatusRegister >> 8));
  Wire.write(static_cast<uint8_t>(Gt911StatusRegister));
  Wire.write(0);
  Wire.endTransmission();
}

bool readTouch(int& x, int& y, bool& fresh) {
  fresh = false;
  uint8_t status = 0;
  if (!readGt911Register(Gt911StatusRegister, &status, 1) || !(status & 0x80)) return false;
  fresh = true;
  const uint8_t points = status & 0x0F;
  uint8_t point[8] = {};
  const bool havePoint = points > 0 && readGt911Register(Gt911PointRegister, point, sizeof(point));
  acknowledgeGt911();
  if (!havePoint) return false;
  x = point[0] | (point[1] << 8);
  y = point[2] | (point[3] << 8);
  return x < Board::Width && y < Board::Height;
}

void publishLight(bool turnOn) {
  if (!mqtt.connected()) {
    Serial.println("Cannot change chamber light: MQTT is disconnected");
    return;
  }
  char payload[200];
  snprintf(payload, sizeof(payload),
      "{\"system\":{\"sequence_id\":\"2\",\"command\":\"ledctrl\",\"led_node\":\"chamber_light\","
      "\"led_mode\":\"%s\",\"led_on_time\":500,\"led_off_time\":500,\"loop_times\":0,\"interval_time\":0}}",
      turnOn ? "on" : "off");
  if (!mqtt.publish(requestTopic.c_str(), payload)) {
    Serial.println("Failed to publish chamber-light command");
    return;
  }
  printer.chamberLightOn = turnOn;
  screenDirty = true;
}

void saveSettings() {
  preferences.begin("bambu5", false);
  preferences.putUChar("screen", static_cast<uint8_t>(currentScreen));
  preferences.putUChar("brightness", screenBrightness);
  preferences.end();
}

void requestFullReport() {
  if (!mqtt.connected()) return;
  if (!mqtt.publish(requestTopic.c_str(),
      "{\"pushing\":{\"sequence_id\":\"1\",\"command\":\"pushall\"}}")) {
    Serial.println("Failed to request full printer report");
  }
  lastFullReport = millis();
}

void handleTap(int x, int y) {
  if (y < 72) {
    if (x >= 436 && x < 536) currentScreen = Screen::Print;
    else if (x >= 546 && x < 646) currentScreen = Screen::Ams;
    else if (x >= 656 && x < 756) currentScreen = Screen::System;
    saveSettings();
    screenDirty = true;
    return;
  }
  if (currentScreen == Screen::System && x >= 424 && x < 604 && y >= 380 && y < 418) {
    screenBrightness = static_cast<uint8_t>(map(x, 424, 604, 32, 255));
    analogWrite(Board::BacklightPin, screenBrightness);
    saveSettings();
    screenDirty = true;
    return;
  }
  if (currentScreen == Screen::System && x >= 620 && x < 752 && y >= 374 && y < 428) {
    publishLight(!printer.chamberLightOn);
  }
}

void handleTouch() {
  if (millis() - lastTouchPoll < 20) return;
  lastTouchPoll = millis();
  int x = 0;
  int y = 0;
  bool fresh = false;
  const bool touched = readTouch(x, y, fresh);
  if (!fresh) return;
  if (!touched) {
    wasTouched = false;
    return;
  }
  if (wasTouched) return;
  wasTouched = true;
  handleTap(x, y);
}

void onMessage(char*, uint8_t* payload, unsigned int length) {
  String error;
  if (!parseBambuReport(payload, length, printer, error)) {
    lastReportError = error;
    Serial.printf("Ignoring printer report: %s\n", error.c_str());
    return;
  }
  lastReportError = "";
  lastReport = millis();
  screenDirty = true;
}

void beginWifi() {
  if (WiFi.status() == WL_CONNECTED) return;
  if (!wifiStarted) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    wifiStarted = true;
    lastWifiAttempt = millis();
  } else if (millis() - lastWifiAttempt > 10000) {
    WiFi.reconnect();
    lastWifiAttempt = millis();
  }
}

void connectMqttIfDue() {
  if (WiFi.status() != WL_CONNECTED || mqtt.connected() ||
      millis() - lastMqttAttempt < MqttRetryMs) return;
  lastMqttAttempt = millis();
  const String clientId = "bambu-5inch-" + String(static_cast<uint32_t>(ESP.getEfuseMac()), HEX);
  if (mqtt.connect(clientId.c_str(), "bblp", ACCESS_CODE)) {
    Serial.println("Connected to printer MQTT");
    if (!mqtt.subscribe(reportTopic.c_str())) {
      Serial.println("Failed to subscribe to printer report topic");
    }
    requestFullReport();
    screenDirty = true;
  } else {
    Serial.printf("Printer MQTT connect failed, state=%d\n", mqtt.state());
  }
}
}

void setup() {
  Serial.begin(115200);
  pinMode(Board::BacklightPin, OUTPUT);
  preferences.begin("bambu5", true);
  const uint8_t savedScreen = preferences.getUChar("screen", 0);
  screenBrightness = preferences.getUChar("brightness", 255);
  preferences.end();
  if (savedScreen <= static_cast<uint8_t>(Screen::System)) {
    currentScreen = static_cast<Screen>(savedScreen);
  }
  analogWrite(Board::BacklightPin, screenBrightness);
  Wire.begin(Board::TouchSdaPin, Board::TouchSclPin);
  Wire.setClock(400000);

  if (!display->begin()) {
    Serial.println("Display initialization failed");
    while (true) delay(1000);
  }
  display->fillScreen(Background);
  text(24, 24, 3, Ink, "Starting Bambu Control...");

  reportTopic = String("device/") + PRINTER_SN + "/report";
  requestTopic = String("device/") + PRINTER_SN + "/request";
  tlsClient.setInsecure();
  mqtt.setServer(PRINTER_IP, 8883);
  if (!mqtt.setBufferSize(32768)) {
    Serial.println("Failed to allocate the MQTT report buffer");
  }
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);
  mqtt.setCallback(onMessage);
  beginWifi();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    beginWifi();
  } else {
    connectMqttIfDue();
  }

  if (mqtt.connected()) {
    mqtt.loop();
    if (millis() - lastFullReport > FullReportMs) requestFullReport();
  }

  handleTouch();
  if (screenDirty && millis() - lastRender > 100) renderScreen();
}
