#pragma once

#include <Arduino.h>
#include <Audio.h>
#include <WebServer.h>

#include <ArduinoJson.h>

#include "AppConfig.h"
#include "A2dpSpeakerOutput.h"
#include "ButtonInput.h"
#include "MedicineStore.h"

class MedicineBoxApp {
 public:
  void begin();
  void loop();

 private:
  WebServer server_{80};
  Audio audio_;
  A2dpSpeakerOutput a2dp_;
  MedicineStore store_;
  ButtonInput buttons_;
  bool mdnsReady_{false};
  bool webEnabled_{false};
  bool webStarted_{false};
  bool a2dpActive_{false};
  bool restartPending_{false};
  uint32_t restartAtMs_{0};

  void startAudio();
  void startAccessPoint();
  void startMdns();
  void startWebStack();
  bool shouldEnterWebConfigMode();
  void setupWebRoutes();

  void sendJson(int statusCode, JsonDocument &doc);
  void handleRoot();
  void handleNotFound();
  void handleApiState();
  void handleApiConfig();
  void handleApiPlay();
  void handleApiRescan();
  void handleApiBluetoothScan();

  void playForButton(size_t buttonIndex);
  void playPath(const String &path);
  bool serveFileFromFs(const String &path, const String &fallbackType);
};
