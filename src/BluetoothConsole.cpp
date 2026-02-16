#include "BluetoothConsole.h"

#include "AppConfig.h"

namespace {
constexpr const char *kLegacyBluetoothConsoleName = "MedicineBox_BT";
}

void BluetoothConsole::begin(MedicineStore *store, PlayButtonHandler playButtonHandler,
                             PlayPathHandler playPathHandler, RescanHandler rescanHandler) {
  store_ = store;
  playButtonHandler_ = playButtonHandler;
  playPathHandler_ = playPathHandler;
  rescanHandler_ = rescanHandler;

  enabled_ = btSerial_.begin(kLegacyBluetoothConsoleName);
  if (enabled_) {
    Serial.print("Bluetooth ready as ");
    Serial.println(kLegacyBluetoothConsoleName);
  } else {
    Serial.println("Bluetooth failed to start");
  }
}

void BluetoothConsole::loop() {
  if (!enabled_) {
    return;
  }

  while (btSerial_.available()) {
    const char c = static_cast<char>(btSerial_.read());
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      if (!inputBuffer_.isEmpty()) {
        processLine(inputBuffer_);
        inputBuffer_.clear();
      }
      continue;
    }
    inputBuffer_ += c;
  }
}

bool BluetoothConsole::enabled() const { return enabled_; }

void BluetoothConsole::processLine(String line) {
  line.trim();
  if (line.isEmpty()) {
    return;
  }

  DynamicJsonDocument reqDoc(4096);
  DeserializationError err = deserializeJson(reqDoc, line);
  if (err) {
    sendError("Invalid JSON");
    return;
  }

  const String cmd = reqDoc["cmd"] | "";
  if (cmd == "state") {
    DynamicJsonDocument resp(4096);
    resp["ok"] = true;
    if (store_ != nullptr) {
      store_->appendState(resp);
    }
    sendJson(resp);
    return;
  }

  if (cmd == "set") {
    if (store_ == nullptr) {
      sendError("Store not ready");
      return;
    }

    JsonArray map = reqDoc["map"].as<JsonArray>();
    if (map.isNull() || map.size() != app_config::kButtonCount) {
      sendError("Expected map array with 7 entries");
      return;
    }

    std::array<String, app_config::kButtonCount> proposed{};
    for (size_t i = 0; i < app_config::kButtonCount; ++i) {
      proposed[i] = map[i].as<String>();
    }

    size_t invalidIndex = 0;
    if (!store_->applyMap(proposed, &invalidIndex)) {
      sendError("Unknown audio file", static_cast<int>(invalidIndex + 1));
      return;
    }

    sendOk();
    return;
  }

  if (cmd == "rescan") {
    if (rescanHandler_) {
      rescanHandler_();
    }
    sendOk();
    return;
  }

  if (cmd == "play_button") {
    const int buttonOneBased = reqDoc["button"] | 0;
    if (buttonOneBased < 1 || buttonOneBased > static_cast<int>(app_config::kButtonCount)) {
      sendError("Button out of range");
      return;
    }
    if (playButtonHandler_) {
      playButtonHandler_(static_cast<size_t>(buttonOneBased - 1));
    }
    sendOk();
    return;
  }

  if (cmd == "play_path") {
    if (store_ == nullptr) {
      sendError("Store not ready");
      return;
    }

    const String normalized = store_->normalizeAudioPath(reqDoc["path"].as<String>());
    if (normalized.isEmpty() || !store_->fileExists(normalized)) {
      sendError("Unknown path");
      return;
    }

    if (playPathHandler_) {
      playPathHandler_(normalized);
    }
    sendOk();
    return;
  }

  sendError("Unknown command");
}

void BluetoothConsole::sendJson(JsonDocument &doc) {
  String body;
  serializeJson(doc, body);
  btSerial_.println(body);
}

void BluetoothConsole::sendError(const char *message, int index) {
  DynamicJsonDocument doc(192);
  doc["ok"] = false;
  doc["error"] = message;
  if (index > 0) {
    doc["index"] = index;
  }
  sendJson(doc);
}

void BluetoothConsole::sendOk() {
  DynamicJsonDocument doc(64);
  doc["ok"] = true;
  sendJson(doc);
}
