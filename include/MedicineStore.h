#pragma once

#include <Arduino.h>
#include <Preferences.h>

#include <ArduinoJson.h>

#include <array>
#include <vector>

#include "AppConfig.h"

class MedicineStore {
 public:
  bool begin();

  void rescanAndKeepValidMappings();
  bool applyMap(const std::array<String, app_config::kButtonCount> &rawMap, size_t *invalidIndex);

  const std::array<String, app_config::kButtonCount> &map() const;
  String pathForButton(size_t buttonIndex) const;

  bool fileExists(const String &path) const;
  String normalizeAudioPath(String value) const;
  void appendState(JsonDocument &doc) const;

 private:
  Preferences prefs_;
  std::array<String, app_config::kButtonCount> map_{};
  std::vector<String> audioFiles_;

  bool hasSupportedExtension(const String &path) const;
  void scanAudioFiles();
  void loadMappingsFromNvs();
  void persistMapping(size_t buttonIndex);
  String prefKeyForButton(size_t index) const;
};
