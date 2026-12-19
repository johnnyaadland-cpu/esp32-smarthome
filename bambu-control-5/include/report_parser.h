#pragma once

#include <Arduino.h>
#include "printer_state.h"

bool parseBambuReport(const uint8_t* payload, size_t length, PrinterState& state, String& error);
