#pragma once

#include <Arduino.h>

constexpr size_t MaxAmsUnits = 4;
constexpr size_t MaxAmsTrays = 8;

struct AmsTray {
  bool present = false;
  String type;
  String color;
};
struct AmsUnit {
  bool present = false;
  String id;
  AmsTray trays[MaxAmsTrays];
};

struct PrinterState {
  String state = "WAITING";
  String fileName;
  String activeTool;
  String externalType;
  String externalColor;
  int progress = 0;
  int remainingMinutes = 0;
  int elapsedMinutes = 0;
  int layer = 0;
  int totalLayers = 0;
  int activeTray = -1;
  float nozzleTemperature[2] = {-1, -1};
  float nozzleTarget[2] = {-1, -1};
  float bedTemperature = -1;
  float bedTarget = -1;
  float chamberTemperature = -1;
  float chamberTarget = -1;
  float fanPercent[4] = {-1, -1, -1, -1};
  bool chamberLightOn = false;
  bool hasExternalSpool = false;
  AmsUnit ams[MaxAmsUnits];
  size_t amsCount = 0;
};
