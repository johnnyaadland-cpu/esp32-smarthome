#pragma once

#include <Arduino.h>

namespace Board {
constexpr int Width = 800;
constexpr int Height = 480;
constexpr int BacklightPin = 2;
constexpr int TouchSdaPin = 19;
constexpr int TouchSclPin = 20;
constexpr uint8_t TouchAddress = 0x5D;
}
