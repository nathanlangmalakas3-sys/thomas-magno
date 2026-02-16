#include "MedicineStore.h"

#include <LittleFS.h>

#include <algorithm>

bool MedicineStore::begin() {
  if (!prefs_.begin(app_config::kPrefNamespace, false)) {
    return false;
  }

  scanAudioFiles();
  loadMappingsFromNvs();
  return true;
}

void MedicineStore::rescanAndKeepValidMappings() {
  scanAudioFiles();
  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    if (!fileExists(map_[i])) {
      map_[i] = "";
      persistMapping(i);
    }
  }
}

bool MedicineStore::applyMap(const std::array<String, app_config::kButtonCount> &rawMap,
                             size_t *invalidIndex) {
  std::array<String, app_config::kButtonCount> normalizedMap{};

  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    const String normalized = normalizeAudioPath(rawMap[i]);
    if (!rawMap[i].isEmpty() && normalized.isEmpty()) {
      if (invalidIndex != nullptr) {
        *invalidIndex = i;
      }
      return false;
    }
    if (!normalized.isEmpty() && !fileExists(normalized)) {
      if (invalidIndex != nullptr) {
        *invalidIndex = i;
      }
      return false;
    }
    normalizedMap[i] = normalized;
  }

  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    map_[i] = normalizedMap[i];
    persistMapping(i);
  }
  return true;
}

const std::array<String, app_config::kButtonCount> &MedicineStore::map() const { return map_; }

String MedicineStore::pathForButton(size_t buttonIndex) const {
  if (buttonIndex >= app_config::kButtonCount) {
    return "";
  }
  return map_[buttonIndex];
}

bool MedicineStore::fileExists(const String &path) const { return !path.isEmpty() && LittleFS.exists(path); }

bool MedicineStore::hasSupportedExtension(const String &path) const {
  String lowered = path;
  lowered.toLowerCase();
  return lowered.endsWith(".wav") || lowered.endsWith(".mp3") || lowered.endsWith(".m4a");
}

String MedicineStore::normalizeAudioPath(String value) const {
  value.trim();
  if (value.isEmpty()) {
    return "";
  }
  value.replace("\\", "/");

  // If we only got a bare filename from FS iteration, assume /audio/<name>.
  if (value.indexOf('/') < 0) {
    value = String(app_config::kAudioFolder) + "/" + value;
  }

  if (!value.startsWith("/")) {
    value = "/" + value;
  }

  // Some FS layers report absolute prefixes like /littlefs/audio/...
  while (value.startsWith("/littlefs/") || value.startsWith("/spiffs/")) {
    if (value.startsWith("/littlefs/")) {
      value = value.substring(String("/littlefs").length());
    } else if (value.startsWith("/spiffs/")) {
      value = value.substring(String("/spiffs").length());
    }
  }

  // Another possible form: /A.wav while iterating /audio.
  const int secondSlash = value.indexOf('/', 1);
  if (secondSlash < 0) {
    value = String(app_config::kAudioFolder) + value;
  }

  if (!value.startsWith(String(app_config::kAudioFolder) + "/")) {
    return "";
  }
  if (!hasSupportedExtension(value)) {
    return "";
  }
  return value;
}

void MedicineStore::appendState(JsonDocument &doc) const {
  JsonArray files = doc.createNestedArray("files");
  for (const String &path : audioFiles_) {
    files.add(path);
  }

  JsonArray mapping = doc.createNestedArray("map");
  for (const String &path : map_) {
    mapping.add(path);
  }

  doc["button_count"] = app_config::kButtonCount;
}

void MedicineStore::scanAudioFiles() {
  audioFiles_.clear();

  auto scanFrom = [this](const char *basePath) {
    File folder = LittleFS.open(basePath);
    if (!folder || !folder.isDirectory()) {
      return;
    }

    for (File file = folder.openNextFile(); file; file = folder.openNextFile()) {
      if (!file.isDirectory()) {
        const String path = normalizeAudioPath(file.name());
        if (!path.isEmpty() && fileExists(path)) {
          audioFiles_.push_back(path);
        }
      }
      file.close();
    }
    folder.close();
  };

  if (LittleFS.exists(app_config::kAudioFolder)) {
    scanFrom(app_config::kAudioFolder);
  } else {
    // Fallback: scan root in case /audio is reported differently by VFS layer.
    scanFrom("/");
  }

  std::sort(audioFiles_.begin(), audioFiles_.end(),
            [](const String &left, const String &right) { return left.compareTo(right) < 0; });
  audioFiles_.erase(std::unique(audioFiles_.begin(), audioFiles_.end()), audioFiles_.end());
}

void MedicineStore::loadMappingsFromNvs() {
  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    const String key = prefKeyForButton(i);
    String stored = "";
    if (prefs_.isKey(key.c_str())) {
      stored = prefs_.getString(key.c_str(), "");
    }
    stored = normalizeAudioPath(stored);
    if (!stored.isEmpty() && !fileExists(stored)) {
      stored = "";
    }
    map_[i] = stored;
    persistMapping(i);
  }
}

void MedicineStore::persistMapping(size_t buttonIndex) {
  const String key = prefKeyForButton(buttonIndex);
  if (map_[buttonIndex].isEmpty()) {
    if (prefs_.isKey(key.c_str())) {
      prefs_.remove(key.c_str());
    }
  } else {
    prefs_.putString(key.c_str(), map_[buttonIndex]);
  }
}

String MedicineStore::prefKeyForButton(size_t index) const { return String("b") + String(index + 1); }
