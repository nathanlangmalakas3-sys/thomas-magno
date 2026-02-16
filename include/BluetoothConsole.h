#pragma once

#include <Arduino.h>
#include <BluetoothSerial.h>

#include <ArduinoJson.h>

#include <functional>

#include "MedicineStore.h"

class BluetoothConsole {
 public:
  using PlayButtonHandler = std::function<void(size_t)>;
  using PlayPathHandler = std::function<void(const String &)>;
  using RescanHandler = std::function<void()>;

  void begin(MedicineStore *store, PlayButtonHandler playButtonHandler, PlayPathHandler playPathHandler,
             RescanHandler rescanHandler);
  void loop();

  bool enabled() const;

 private:
  BluetoothSerial btSerial_;
  bool enabled_{false};
  String inputBuffer_;
  MedicineStore *store_{nullptr};
  PlayButtonHandler playButtonHandler_;
  PlayPathHandler playPathHandler_;
  RescanHandler rescanHandler_;

  void processLine(String line);
  void sendJson(JsonDocument &doc);
  void sendError(const char *message, int index = 0);
  void sendOk();
};
