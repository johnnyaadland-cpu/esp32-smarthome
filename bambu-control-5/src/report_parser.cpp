#include "report_parser.h"

#include <ArduinoJson.h>

namespace {
bool readText(JsonVariant value, String& output) {
  if (value.isNull()) return false;
  if (value.is<const char*>()) {
    output = value.as<const char*>();
    return true;
  }
  if (value.is<int>()) {
    output = String(value.as<int>());
    return true;
  }
  return false;
}

bool readNumber(JsonVariant value, float& output) {
  if (value.isNull()) return false;
  if (value.is<const char*>()) {
    const char* text = value.as<const char*>();
    if (!text || !text[0]) return false;
    char* end = nullptr;
    const float parsed = strtof(text, &end);
    if (end == text || *end != '\0') return false;
    output = parsed;
    return true;
  }
  if (value.is<int>() || value.is<float>()) {
    output = value.as<float>();
    return true;
  }
  return false;
}

void readNumber(JsonObject object, const char* key, float& output) {
  readNumber(object[key], output);
}

void readInteger(JsonObject object, const char* key, int& output) {
  float value;
  if (readNumber(object[key], value)) output = static_cast<int>(value);
}

String normalizedColor(JsonVariant value) {
  String color;
  if (!readText(value, color)) return String();
  color.trim();
  if (color.startsWith("#")) color.remove(0, 1);
  if (color.length() > 6) color.remove(6);
  color.toUpperCase();
  return color;
}

void parseAms(JsonObject print, PrinterState& state) {
  JsonObject amsObject = print["ams"].as<JsonObject>();
  if (!amsObject.isNull()) readInteger(amsObject, "tray_now", state.activeTray);

  JsonArray units = amsObject["ams"].as<JsonArray>();
  if (!units.isNull()) {
    state.amsCount = 0;
    for (JsonObject unit : units) {
      if (state.amsCount >= MaxAmsUnits) break;
      AmsUnit& destination = state.ams[state.amsCount++];
      destination.present = true;
      readText(unit["id"], destination.id);

      JsonArray trays = unit["tray"].as<JsonArray>();
      size_t index = 0;
      for (JsonObject tray : trays) {
        int id = static_cast<int>(index);
        readInteger(tray, "id", id);
        ++index;
        if (id < 0 || id >= static_cast<int>(MaxAmsTrays)) continue;
        AmsTray& slot = destination.trays[id];
        String color = normalizedColor(tray["tray_color"]);
        String type;
        const bool hasType = readText(tray["tray_type"], type);
        const bool hasColor = !tray["tray_color"].isNull();
        if (hasType || hasColor) {
          slot.type = type;
          slot.color = color;
          slot.present = type.length() > 0 || (color.length() > 0 && color != "000000");
        }
      }
    }
  }

  JsonObject external = print["vt_tray"].as<JsonObject>();
  if (!external.isNull()) {
    String color = normalizedColor(external["tray_color"]);
    String type;
    const bool hasType = readText(external["tray_type"], type);
    const bool hasColor = !external["tray_color"].isNull();
    if (hasType || hasColor) {
      state.externalType = type;
      state.externalColor = color;
      state.hasExternalSpool = type.length() > 0 || (color.length() > 0 && color != "000000");
    }
  }
}

void parseLights(JsonObject print, PrinterState& state) {
  JsonArray lights = print["lights_report"].as<JsonArray>();
  for (JsonObject light : lights) {
    String node;
    String mode;
    if (!readText(light["node"], node) || !readText(light["mode"], mode)) continue;
    if (node == "chamber_light") state.chamberLightOn = mode == "on";
  }
}
}

bool parseBambuReport(const uint8_t* payload, size_t length, PrinterState& state, String& error) {
  JsonDocument document;
  const DeserializationError result = deserializeJson(document, payload, length);
  if (result) {
    error = String("JSON parse failed: ") + result.c_str();
    return false;
  }

  JsonObject print = document["print"].as<JsonObject>();
  if (print.isNull()) {
    error = "Report has no print object";
    return false;
  }

  readText(print["gcode_state"], state.state);
  readText(print["subtask_name"], state.fileName);
  readText(print["active_tool"], state.activeTool);
  readText(print["active_tool_id"], state.activeTool);
  readInteger(print, "mc_percent", state.progress);
  readInteger(print, "mc_remaining_time", state.remainingMinutes);
  readInteger(print, "mc_elapsed_time", state.elapsedMinutes);
  readInteger(print, "layer_num", state.layer);
  readInteger(print, "total_layer_num", state.totalLayers);
  readNumber(print, "nozzle_temper", state.nozzleTemperature[0]);
  readNumber(print, "nozzle_target_temper", state.nozzleTarget[0]);
  readNumber(print, "left_nozzle_temper", state.nozzleTemperature[0]);
  readNumber(print, "left_nozzle_target_temper", state.nozzleTarget[0]);
  readNumber(print, "nozzle_temper_1", state.nozzleTemperature[1]);
  readNumber(print, "nozzle_target_temper_1", state.nozzleTarget[1]);
  readNumber(print, "nozzle_temper_2", state.nozzleTemperature[1]);
  readNumber(print, "nozzle_target_temper_2", state.nozzleTarget[1]);
  readNumber(print, "right_nozzle_temper", state.nozzleTemperature[1]);
  readNumber(print, "right_nozzle_target_temper", state.nozzleTarget[1]);
  readNumber(print, "nozzle_right_temper", state.nozzleTemperature[1]);
  readNumber(print, "nozzle_right_target_temper", state.nozzleTarget[1]);
  readNumber(print, "bed_temper", state.bedTemperature);
  readNumber(print, "bed_target_temper", state.bedTarget);
  readNumber(print, "chamber_temper", state.chamberTemperature);
  readNumber(print, "chamber_target_temper", state.chamberTarget);
  readNumber(print, "cooling_fan_speed", state.fanPercent[0]);
  readNumber(print, "heatbreak_fan_speed", state.fanPercent[1]);
  readNumber(print, "big_fan1_speed", state.fanPercent[2]);
  readNumber(print, "big_fan2_speed", state.fanPercent[3]);
  readNumber(print, "chamber_fan_speed", state.fanPercent[3]);

  JsonObject toolhead = print["toolhead"].as<JsonObject>();
  readText(toolhead["active_tool"], state.activeTool);
  readText(toolhead["tool_id"], state.activeTool);

  parseAms(print, state);
  parseLights(print, state);
  state.progress = constrain(state.progress, 0, 100);
  error = "";
  return true;
}
