#pragma once

#include <Arduino.h>
#include <BluetoothA2DPSource.h>
#include <FS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

class A2dpSpeakerOutput {
 public:
  bool begin();
  void loop();
  bool playWav(const String &path);
  bool isReady() const;

 private:
  struct WavState {
    File file;
    uint32_t dataRemaining = 0;
    uint16_t channels = 0;
    uint16_t bitsPerSample = 0;
    uint32_t sampleRate = 0;
    bool active = false;
  };

  BluetoothA2DPSource source_;
  SemaphoreHandle_t mutex_{nullptr};
  WavState wav_;
  bool connected_{false};
  esp_a2d_connection_state_t lastConnectionState_{ESP_A2D_CONNECTION_STATE_DISCONNECTED};

  static A2dpSpeakerOutput *instance_;

  static int32_t dataCallback(uint8_t *data, int32_t len);
  int32_t provideAudio(uint8_t *data, int32_t len);
  static bool ssidCallback(const char *ssid, esp_bd_addr_t address, int rssi);
  static void discoveryModeCallback(esp_bt_gap_discovery_state_t state);

  static void connectionStateCallback(esp_a2d_connection_state_t state, void *ctx);

  bool openWavLocked(const String &path);
  bool parseWavHeaderLocked(File &file, uint32_t *dataStart, uint32_t *dataSize);
  void closeWavLocked();
};
