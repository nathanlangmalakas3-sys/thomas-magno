#include "MedicineBoxApp.h"

#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>

namespace {
bool isSafeStaticPath(const String &path) { return path.startsWith("/") && path.indexOf("..") < 0; }
constexpr uint32_t kMdnsMinHeapToStart = 30000;
constexpr uint32_t kMdnsMinHeapToKeep = 12000;
constexpr const char *kBootModeNamespace = "bootmode";
constexpr const char *kWebOnceKey = "web_once";
constexpr const char *kPlayOnceKey = "play_once";
constexpr const char *kConfiguredKey = "configured";

bool consumeWebModeRequestFlag() {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, false)) {
    return false;
  }
  const bool requested = prefs.getBool(kWebOnceKey, false);
  if (requested) {
    prefs.remove(kWebOnceKey);
  }
  prefs.end();
  return requested;
}

bool consumePlayModeRequestFlag() {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, false)) {
    return false;
  }
  const bool requested = prefs.getBool(kPlayOnceKey, false);
  if (requested) {
    prefs.remove(kPlayOnceKey);
  }
  prefs.end();
  return requested;
}

void setWebModeRequestFlag() {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, false)) {
    return;
  }
  prefs.putBool(kWebOnceKey, true);
  prefs.end();
}

void setPlayModeRequestFlag() {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, false)) {
    return;
  }
  prefs.putBool(kPlayOnceKey, true);
  prefs.end();
}

bool isConfiguredFlagSet() {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, true)) {
    return false;
  }
  const bool configured = prefs.getBool(kConfiguredKey, false);
  prefs.end();
  return configured;
}

void setConfiguredFlag(bool configured) {
  Preferences prefs;
  if (!prefs.begin(kBootModeNamespace, false)) {
    return;
  }
  prefs.putBool(kConfiguredKey, configured);
  prefs.end();
}

String contentTypeForPath(const String &path) {
  if (path.endsWith(".html")) return "text/html";
  if (path.endsWith(".css")) return "text/css";
  if (path.endsWith(".js")) return "application/javascript";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".txt")) return "text/plain";
  if (path.endsWith(".svg")) return "image/svg+xml";
  if (path.endsWith(".png")) return "image/png";
  if (path.endsWith(".jpg") || path.endsWith(".jpeg")) return "image/jpeg";
  if (path.endsWith(".ico")) return "image/x-icon";
  return "application/octet-stream";
}
}  // namespace

void MedicineBoxApp::begin() {
  Serial.begin(115200);
  delay(300);

  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS mount failed");
  }

  if (!store_.begin()) {
    Serial.println("Store init failed");
  }

  const bool webConfigMode = shouldEnterWebConfigMode();
  a2dpActive_ = app_config::kEnableA2dpSource && !webConfigMode;
  webEnabled_ = app_config::kEnableWifiAp && !a2dpActive_;
  webStarted_ = false;

  if (webConfigMode) {
    Serial.println("Boot mode: Web config mode (A2DP paused).");
  } else if (a2dpActive_) {
    Serial.println("Boot mode: A2DP playback mode.");
  } else if (webEnabled_) {
    Serial.println("Boot mode: Web-only mode.");
  }

  buttons_.begin([this](size_t buttonIndex) { playForButton(buttonIndex); });

  if (!webEnabled_) {
    WiFi.mode(WIFI_OFF);
    Serial.println("Wi-Fi AP disabled.");
  }

  startAudio();

  if (a2dpActive_) {
    Serial.println("Bluetooth mode: A2DP source to external speaker.");
  } else if (app_config::kEnableA2dpSource) {
    Serial.println("Bluetooth mode: paused (web config mode).");
  } else if (app_config::kEnableBluetoothScan) {
    Serial.println("Bluetooth mode: scan-only from web UI.");
  } else {
    Serial.println("Bluetooth mode: disabled.");
  }

  if (!webEnabled_) {
    Serial.println("Web server disabled.");
    return;
  }

  startWebStack();
}

void MedicineBoxApp::startWebStack() {
  if (!webEnabled_ || webStarted_) {
    return;
  }
  startAccessPoint();
  startMdns();
  setupWebRoutes();
  webStarted_ = true;
}

void MedicineBoxApp::loop() {
  if (restartPending_ && millis() >= restartAtMs_) {
    Serial.println("Restarting into playback mode...");
    ESP.restart();
  }

  if (app_config::kEnableRuntimeConfigRequest && a2dpActive_ && !webEnabled_) {
    static uint32_t holdStartMs = 0;
    static bool requestIssued = false;
    const uint8_t pin = app_config::kButtonPins[app_config::kBootConfigButtonIndex];
    const bool pressed = digitalRead(pin) == LOW;
    if (pressed) {
      if (holdStartMs == 0) {
        holdStartMs = millis();
      } else if (!requestIssued && (millis() - holdStartMs) >= app_config::kRuntimeConfigHoldMs) {
        requestIssued = true;
        Serial.println("Runtime config request detected. Rebooting into web config mode...");
        setWebModeRequestFlag();
        delay(120);
        ESP.restart();
      }
    } else {
      holdStartMs = 0;
      requestIssued = false;
    }
  }

  if (webEnabled_) {
    server_.handleClient();
  }
  buttons_.poll();
  if (mdnsReady_) {
    const uint32_t freeHeap = ESP.getFreeHeap();
    if (freeHeap < kMdnsMinHeapToKeep) {
      MDNS.end();
      mdnsReady_ = false;
      Serial.print("mDNS stopped due to low heap: ");
      Serial.println(freeHeap);
    }
  }
  if (a2dpActive_) {
    a2dp_.loop();
  } else {
    audio_.loop();
  }
}

void MedicineBoxApp::sendJson(int statusCode, JsonDocument &doc) {
  String body;
  serializeJson(doc, body);
  server_.send(statusCode, "application/json", body);
}

void MedicineBoxApp::handleRoot() {
  if (serveFileFromFs(app_config::kIndexPath, "text/html")) {
    return;
  }

  server_.send(500, "text/plain",
               "Missing /index.html in LittleFS.\nRun: pio run -t uploadfs\n");
}

void MedicineBoxApp::handleApiState() {
  DynamicJsonDocument doc(4096);
  store_.appendState(doc);
  doc["ip"] = webEnabled_ ? WiFi.softAPIP().toString() : "0.0.0.0";
  doc["mdns_host"] = app_config::kMdnsHost;
  doc["mdns_url"] = String("http://") + app_config::kMdnsHost + ".local";
  doc["mdns_ready"] = mdnsReady_;
  doc["bluetooth_name"] = a2dpActive_ ? app_config::kBluetoothLocalName : "disabled";
  doc["bluetooth_ready"] = a2dpActive_ ? a2dp_.isReady() : false;
  doc["bluetooth_scan_supported"] = app_config::kEnableBluetoothScan && !app_config::kEnableA2dpSource;
  doc["preferred_speaker_name"] = app_config::kPreferredSpeakerName;
  doc["preferred_speaker_address"] = app_config::kPreferredSpeakerAddress;
  sendJson(200, doc);
}

void MedicineBoxApp::handleApiConfig() {
  if (!server_.hasArg("plain")) {
    DynamicJsonDocument errorDoc(128);
    errorDoc["error"] = "Missing request body";
    sendJson(400, errorDoc);
    return;
  }

  DynamicJsonDocument reqDoc(4096);
  DeserializationError err = deserializeJson(reqDoc, server_.arg("plain"));
  if (err) {
    DynamicJsonDocument errorDoc(128);
    errorDoc["error"] = "Invalid JSON";
    sendJson(400, errorDoc);
    return;
  }

  JsonArray map = reqDoc["map"].as<JsonArray>();
  if (map.isNull() || map.size() != app_config::kButtonCount) {
    DynamicJsonDocument errorDoc(160);
    errorDoc["error"] = "Expected map array with 7 entries";
    sendJson(400, errorDoc);
    return;
  }

  std::array<String, app_config::kButtonCount> proposed{};
  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    proposed[i] = map[i].as<String>();
  }

  size_t invalidIndex = 0;
  if (!store_.applyMap(proposed, &invalidIndex)) {
    DynamicJsonDocument errorDoc(192);
    errorDoc["error"] = "Unknown audio file";
    errorDoc["index"] = invalidIndex + 1;
    sendJson(400, errorDoc);
    return;
  }

  DynamicJsonDocument okDoc(96);
  okDoc["ok"] = true;
  setConfiguredFlag(true);
  if (app_config::kAutoSwitchToPlaybackAfterSave && webEnabled_) {
    setPlayModeRequestFlag();
    restartPending_ = true;
    restartAtMs_ = millis() + app_config::kRebootAfterSaveDelayMs;
    okDoc["restarting"] = true;
  }
  sendJson(200, okDoc);
}

void MedicineBoxApp::handleApiPlay() {
  if (server_.hasArg("path")) {
    const String candidate = store_.normalizeAudioPath(server_.arg("path"));
    if (candidate.isEmpty() || !store_.fileExists(candidate)) {
      server_.send(400, "text/plain", "Unknown path");
      return;
    }
    playPath(candidate);
    server_.send(200, "text/plain", "OK");
    return;
  }

  if (!server_.hasArg("button")) {
    server_.send(400, "text/plain", "Missing button or path");
    return;
  }

  const int buttonOneBased = server_.arg("button").toInt();
  if (buttonOneBased < 1 || buttonOneBased > static_cast<int>(app_config::kButtonCount)) {
    server_.send(400, "text/plain", "Button out of range");
    return;
  }

  playForButton(static_cast<size_t>(buttonOneBased - 1));
  server_.send(200, "text/plain", "OK");
}

void MedicineBoxApp::handleApiRescan() {
  store_.rescanAndKeepValidMappings();
  server_.send(200, "text/plain", "OK");
}

void MedicineBoxApp::handleApiBluetoothScan() {
  DynamicJsonDocument errorDoc(192);
  errorDoc["error"] = "Bluetooth scan endpoint disabled in this firmware build";
  sendJson(503, errorDoc);
}

void MedicineBoxApp::setupWebRoutes() {
  server_.on("/", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/api/state", HTTP_GET, [this]() { handleApiState(); });
  server_.on("/api/config", HTTP_POST, [this]() { handleApiConfig(); });
  server_.on("/api/play", HTTP_POST, [this]() { handleApiPlay(); });
  server_.on("/api/rescan", HTTP_POST, [this]() { handleApiRescan(); });
  server_.on("/api/bluetooth/scan", HTTP_POST, [this]() { handleApiBluetoothScan(); });
  server_.onNotFound([this]() { handleNotFound(); });
  server_.begin();
}

void MedicineBoxApp::startAccessPoint() {
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  WiFi.persistent(false);
  WiFi.softAPdisconnect(true);
  delay(120);

  bool apStarted = WiFi.softAP(app_config::kApSsid, app_config::kApPassword, 1, false, 1);
  if (!apStarted) {
    Serial.println("AP start failed with password. Trying open AP.");
    apStarted = WiFi.softAP(app_config::kApSsid);
  }

  if (!apStarted) {
    Serial.println("AP start failed.");
    return;
  }

  Serial.print("AP SSID: ");
  Serial.println(app_config::kApSsid);
  Serial.print("AP Password: ");
  if (String(app_config::kApPassword).length() >= 8) {
    Serial.println(app_config::kApPassword);
  } else {
    Serial.println("(open)");
  }
  Serial.print("Local web UI: http://");
  Serial.println(WiFi.softAPIP());
}

void MedicineBoxApp::startMdns() {
  const uint32_t freeHeap = ESP.getFreeHeap();
  if (freeHeap < kMdnsMinHeapToStart) {
    mdnsReady_ = false;
    Serial.print("mDNS disabled due to low heap: ");
    Serial.println(freeHeap);
    return;
  }

  mdnsReady_ = MDNS.begin(app_config::kMdnsHost);
  if (!mdnsReady_) {
    Serial.println("mDNS start failed (use IP fallback).");
    return;
  }

  MDNS.addService("http", "tcp", 80);
  Serial.print("mDNS URL: http://");
  Serial.print(app_config::kMdnsHost);
  Serial.println(".local");
}

void MedicineBoxApp::startAudio() {
  if (a2dpActive_) {
    if (!a2dp_.begin()) {
      Serial.println("A2DP start failed, using I2S fallback.");
      audio_.setPinout(app_config::kI2SBclk, app_config::kI2SLrc, app_config::kI2SDout);
      audio_.setVolume(app_config::kAudioVolume);
      a2dpActive_ = false;
    }
    return;
  }

  audio_.setPinout(app_config::kI2SBclk, app_config::kI2SLrc, app_config::kI2SDout);
  audio_.setVolume(app_config::kAudioVolume);
}

void MedicineBoxApp::playForButton(size_t buttonIndex) {
  const String path = store_.pathForButton(buttonIndex);
  if (path.isEmpty()) {
    return;
  }
  playPath(path);
}

void MedicineBoxApp::playPath(const String &path) {
  if (!store_.fileExists(path)) {
    return;
  }
  if (a2dpActive_) {
    if (!a2dp_.playWav(path)) {
      Serial.print("A2DP play failed for: ");
      Serial.println(path);
    }
    return;
  }
  audio_.connecttoFS(LittleFS, path.c_str());
}

bool MedicineBoxApp::shouldEnterWebConfigMode() {
  if (!app_config::kEnableWifiAp) {
    return false;
  }

  if (consumeWebModeRequestFlag()) {
    return true;
  }

  if (consumePlayModeRequestFlag()) {
    return false;
  }

  if (app_config::kStartInWebConfigUntilSaved) {
    return true;
  }

  if (!isConfiguredFlagSet()) {
    return true;
  }

  if (!app_config::kEnableBootConfigMode || !app_config::kEnableWifiAp || !app_config::kEnableA2dpSource) {
    return false;
  }
  if (app_config::kBootConfigButtonIndex >= app_config::kButtonCount) {
    return false;
  }

  const uint8_t pin = app_config::kButtonPins[app_config::kBootConfigButtonIndex];
  pinMode(pin, INPUT_PULLUP);

  const uint32_t start = millis();
  while ((millis() - start) < app_config::kBootConfigHoldMs) {
    if (digitalRead(pin) != LOW) {
      return false;
    }
    delay(10);
  }
  return true;
}

bool MedicineBoxApp::serveFileFromFs(const String &path, const String &fallbackType) {
  if (!isSafeStaticPath(path) || !LittleFS.exists(path)) {
    return false;
  }

  File file = LittleFS.open(path, "r");
  if (!file) {
    return false;
  }

  const String contentType = fallbackType.isEmpty() ? contentTypeForPath(path) : fallbackType;
  server_.streamFile(file, contentType);
  file.close();
  return true;
}

void MedicineBoxApp::handleNotFound() {
  String path = server_.uri();
  if (path.isEmpty()) {
    path = "/";
  }
  if (path.endsWith("/")) {
    path += "index.html";
  }

  if (serveFileFromFs(path, "")) {
    return;
  }

  server_.send(404, "text/plain", "Not Found");
}
