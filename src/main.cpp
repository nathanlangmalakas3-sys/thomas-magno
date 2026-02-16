#include <Arduino.h>

#include "MedicineBoxApp.h"

namespace {
MedicineBoxApp app;
}

void setup() { app.begin(); }

void loop() { app.loop(); }
