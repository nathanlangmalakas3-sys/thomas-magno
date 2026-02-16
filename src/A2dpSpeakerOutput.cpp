#include "A2dpSpeakerOutput.h"

#include <LittleFS.h>
#include <ctype.h>
#include <strings.h>

#include "AppConfig.h"

namespace {
bool parseHexNibble(char c, uint8_t *value) {
  if (c >= '0' && c <= '9') {
    *value = static_cast<uint8_t>(c - '0');
    return true;
  }
  c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  if (c >= 'A' && c <= 'F') {
    *value = static_cast<uint8_t>(10 + (c - 'A'));
    return true;
  }
  return false;
}

bool parseAddress(const char *text, uint8_t out[6]) {
  if (text == nullptr || out == nullptr) {
    return false;
  }
  uint8_t nibbles[12];
  size_t nibbleCount = 0;
  for (size_t i = 0; text[i] != '\0'; ++i) {
    const char c = text[i];
    if (c == ':' || c == '-' || c == ' ') {
      continue;
    }
    if (nibbleCount >= 12) {
      return false;
    }
    if (!parseHexNibble(c, &nibbles[nibbleCount])) {
      return false;
    }
    ++nibbleCount;
  }
  if (nibbleCount != 12) {
    return false;
  }
  for (size_t i = 0; i < 6; ++i) {
    out[i] = static_cast<uint8_t>((nibbles[i * 2] << 4) | nibbles[i * 2 + 1]);
  }
  return true;
}
}  // namespace

A2dpSpeakerOutput *A2dpSpeakerOutput::instance_ = nullptr;

bool A2dpSpeakerOutput::begin() {
  if (mutex_ == nullptr) {
    mutex_ = xSemaphoreCreateMutex();
  }
  if (mutex_ == nullptr) {
    Serial.println("A2DP: failed to allocate mutex");
    return false;
  }

  instance_ = this;
  source_.set_local_name(app_config::kBluetoothLocalName);
  source_.set_ssp_enabled(true);
  source_.set_data_callback(&A2dpSpeakerOutput::dataCallback);
  source_.set_ssid_callback(&A2dpSpeakerOutput::ssidCallback);
  source_.set_discovery_mode_callback(&A2dpSpeakerOutput::discoveryModeCallback);
  source_.set_on_connection_state_changed(&A2dpSpeakerOutput::connectionStateCallback, this);
  source_.set_auto_reconnect(false);
  source_.clean_last_connection();
  const char *targetName = app_config::kPreferredSpeakerName;
  const char *targetAddress = app_config::kPreferredSpeakerAddress;
  if (targetAddress != nullptr && targetAddress[0] != '\0') {
    Serial.print("A2DP target address: ");
    Serial.println(targetAddress);
  }
  if (targetName != nullptr && targetName[0] != '\0') {
    Serial.print("A2DP target name: ");
    Serial.println(targetName);
  }
  if ((targetName == nullptr || targetName[0] == '\0') && (targetAddress == nullptr || targetAddress[0] == '\0')) {
    Serial.println("A2DP target: first available device");
  }
  source_.start();
  return true;
}

void A2dpSpeakerOutput::loop() {}

bool A2dpSpeakerOutput::playWav(const String &path) {
  if (mutex_ == nullptr) {
    return false;
  }
  if (xSemaphoreTake(mutex_, pdMS_TO_TICKS(50)) != pdTRUE) {
    return false;
  }
  const bool ok = openWavLocked(path);
  xSemaphoreGive(mutex_);
  return ok;
}

bool A2dpSpeakerOutput::isReady() const { return connected_; }

int32_t A2dpSpeakerOutput::dataCallback(uint8_t *data, int32_t len) {
  if (instance_ == nullptr) {
    memset(data, 0, len);
    return len;
  }
  return instance_->provideAudio(data, len);
}

int32_t A2dpSpeakerOutput::provideAudio(uint8_t *data, int32_t len) {
  if (len <= 0) {
    return 0;
  }
  memset(data, 0, len);

  if (mutex_ == nullptr || xSemaphoreTake(mutex_, 0) != pdTRUE) {
    return len;
  }

  int32_t written = 0;
  while (written < len && wav_.active && wav_.dataRemaining > 0) {
    if (!wav_.file || wav_.bitsPerSample != 16 || (wav_.channels != 1 && wav_.channels != 2) ||
        (wav_.sampleRate != 44100 && wav_.sampleRate != 22050)) {
      closeWavLocked();
      break;
    }

    if (wav_.channels == 2) {
      if (wav_.sampleRate == 44100) {
        size_t toRead = static_cast<size_t>(len - written);
        if (toRead > wav_.dataRemaining) {
          toRead = wav_.dataRemaining;
        }
        toRead -= (toRead % 4);
        if (toRead == 0) {
          break;
        }

        const size_t got = wav_.file.read(data + written, toRead);
        if (got == 0) {
          closeWavLocked();
          break;
        }
        written += static_cast<int32_t>(got);
        wav_.dataRemaining -= static_cast<uint32_t>(got);
        continue;
      }

      const int32_t bytesLeft = len - written;
      const size_t outFramesAvailable = static_cast<size_t>(bytesLeft / 4);
      if (outFramesAvailable < 2) {
        break;
      }
      size_t srcFramesToRead = outFramesAvailable / 2;
      if (srcFramesToRead > 128) {
        srcFramesToRead = 128;
      }
      const size_t maxSrcFramesByData = wav_.dataRemaining / 4;
      if (srcFramesToRead > maxSrcFramesByData) {
        srcFramesToRead = maxSrcFramesByData;
      }
      if (srcFramesToRead == 0) {
        closeWavLocked();
        break;
      }

      int16_t stereo[256];
      const size_t srcBytes = srcFramesToRead * 4;
      const size_t got = wav_.file.read(reinterpret_cast<uint8_t *>(stereo), srcBytes);
      if (got == 0) {
        closeWavLocked();
        break;
      }
      wav_.dataRemaining -= static_cast<uint32_t>(got);

      const size_t srcFrames = got / 4;
      for (size_t i = 0; i < srcFrames && (written + 8) <= len; ++i) {
        const int16_t left = stereo[i * 2];
        const int16_t right = stereo[i * 2 + 1];
        memcpy(data + written, &left, sizeof(left));
        memcpy(data + written + 2, &right, sizeof(right));
        memcpy(data + written + 4, &left, sizeof(left));
        memcpy(data + written + 6, &right, sizeof(right));
        written += 8;
      }
      continue;
    }

    const int32_t bytesLeft = len - written;
    size_t maxMonoSamples = static_cast<size_t>(bytesLeft / 4);
    if (wav_.sampleRate == 22050) {
      maxMonoSamples /= 2;
    }
    if (maxMonoSamples == 0) {
      break;
    }

    const size_t monoSamplesToRead = maxMonoSamples > 256 ? 256 : maxMonoSamples;
    const size_t monoBytesToRead = monoSamplesToRead * 2;
    if (wav_.dataRemaining < monoBytesToRead) {
      if (wav_.dataRemaining < 2) {
        closeWavLocked();
        break;
      }
    }
    const size_t safeMonoBytes = (wav_.dataRemaining < monoBytesToRead ? wav_.dataRemaining : monoBytesToRead) & ~1U;
    if (safeMonoBytes == 0) {
      closeWavLocked();
      break;
    }

    int16_t mono[256];
    const size_t got = wav_.file.read(reinterpret_cast<uint8_t *>(mono), safeMonoBytes);
    if (got == 0) {
      closeWavLocked();
      break;
    }
    wav_.dataRemaining -= static_cast<uint32_t>(got);

    const size_t monoCount = got / 2;
    for (size_t i = 0; i < monoCount && (written + 4) <= len; ++i) {
      const int16_t sample = mono[i];
      memcpy(data + written, &sample, sizeof(sample));
      memcpy(data + written + 2, &sample, sizeof(sample));
      written += 4;
      if (wav_.sampleRate == 22050 && (written + 4) <= len) {
        memcpy(data + written, &sample, sizeof(sample));
        memcpy(data + written + 2, &sample, sizeof(sample));
        written += 4;
      }
    }
  }

  if (wav_.active && wav_.dataRemaining == 0) {
    closeWavLocked();
  }

  xSemaphoreGive(mutex_);
  return len;
}

bool A2dpSpeakerOutput::ssidCallback(const char *ssid, esp_bd_addr_t address, int rssi) {
  if (instance_ == nullptr) {
    return false;
  }

  uint8_t preferredAddress[6];
  if (parseAddress(app_config::kPreferredSpeakerAddress, preferredAddress)) {
    bool sameAddress = true;
    for (size_t i = 0; i < 6; ++i) {
      if (address[i] != preferredAddress[i]) {
        sameAddress = false;
        break;
      }
    }
    if (sameAddress) {
      Serial.println("A2DP match by address");
      return true;
    }
  }

  if (app_config::kPreferredSpeakerName == nullptr || app_config::kPreferredSpeakerName[0] == '\0') {
    return false;
  }
  if (ssid == nullptr || ssid[0] == '\0') {
    return false;
  }

  const bool sameName = (strcasecmp(ssid, app_config::kPreferredSpeakerName) == 0);
  Serial.printf("A2DP candidate: %s [%02X:%02X:%02X:%02X:%02X:%02X] RSSI %d => %s\n", ssid, address[0], address[1],
                address[2], address[3], address[4], address[5], rssi, sameName ? "match-by-name" : "skip");
  if (sameName) {
    Serial.println("A2DP match by name");
  }
  return sameName;
}

void A2dpSpeakerOutput::discoveryModeCallback(esp_bt_gap_discovery_state_t state) {
  if (state == ESP_BT_GAP_DISCOVERY_STARTED) {
    Serial.println("A2DP discovery: started");
  } else {
    Serial.println("A2DP discovery: stopped");
  }
}

void A2dpSpeakerOutput::connectionStateCallback(esp_a2d_connection_state_t state, void *ctx) {
  auto *self = static_cast<A2dpSpeakerOutput *>(ctx);
  if (self == nullptr) {
    return;
  }
  if (self->lastConnectionState_ == state) {
    return;
  }
  self->lastConnectionState_ = state;
  self->connected_ = (state == ESP_A2D_CONNECTION_STATE_CONNECTED);

  const char *label = "unknown";
  if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    label = "disconnected";
  } else if (state == ESP_A2D_CONNECTION_STATE_CONNECTING) {
    label = "connecting";
  } else if (state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
    label = "connected";
  } else if (state == ESP_A2D_CONNECTION_STATE_DISCONNECTING) {
    label = "disconnecting";
  }

  Serial.print("A2DP connection state: ");
  Serial.println(label);
}

bool A2dpSpeakerOutput::openWavLocked(const String &path) {
  closeWavLocked();

  File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) {
    return false;
  }

  uint32_t dataStart = 0;
  uint32_t dataSize = 0;
  if (!parseWavHeaderLocked(f, &dataStart, &dataSize)) {
    f.close();
    return false;
  }

  if (wav_.bitsPerSample != 16 || (wav_.channels != 1 && wav_.channels != 2) ||
      (wav_.sampleRate != 44100 && wav_.sampleRate != 22050)) {
    Serial.printf("A2DP WAV unsupported: %s ch=%u rate=%lu bits=%u\n", path.c_str(), wav_.channels, wav_.sampleRate,
                  wav_.bitsPerSample);
    f.close();
    wav_ = {};
    return false;
  }

  if (!f.seek(dataStart)) {
    f.close();
    wav_ = {};
    return false;
  }

  wav_.file = f;
  wav_.dataRemaining = dataSize;
  wav_.active = true;
  return true;
}

bool A2dpSpeakerOutput::parseWavHeaderLocked(File &file, uint32_t *dataStart, uint32_t *dataSize) {
  uint8_t riff[12];
  if (file.read(riff, sizeof(riff)) != sizeof(riff)) {
    return false;
  }
  if (memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
    return false;
  }

  bool gotFmt = false;
  bool gotData = false;
  uint16_t format = 0;

  while (file.available() >= 8 && (!gotFmt || !gotData)) {
    uint8_t chunkHeader[8];
    if (file.read(chunkHeader, sizeof(chunkHeader)) != sizeof(chunkHeader)) {
      return false;
    }

    uint32_t chunkSize = static_cast<uint32_t>(chunkHeader[4]) |
                         (static_cast<uint32_t>(chunkHeader[5]) << 8) |
                         (static_cast<uint32_t>(chunkHeader[6]) << 16) |
                         (static_cast<uint32_t>(chunkHeader[7]) << 24);

    const uint32_t paddedChunkSize = chunkSize + (chunkSize & 1U);

    if (memcmp(chunkHeader, "fmt ", 4) == 0) {
      if (chunkSize < 16) {
        return false;
      }
      uint8_t fmt[16];
      if (file.read(fmt, sizeof(fmt)) != sizeof(fmt)) {
        return false;
      }

      format = static_cast<uint16_t>(fmt[0] | (fmt[1] << 8));
      wav_.channels = static_cast<uint16_t>(fmt[2] | (fmt[3] << 8));
      wav_.sampleRate = static_cast<uint32_t>(fmt[4]) | (static_cast<uint32_t>(fmt[5]) << 8) |
                        (static_cast<uint32_t>(fmt[6]) << 16) | (static_cast<uint32_t>(fmt[7]) << 24);
      wav_.bitsPerSample = static_cast<uint16_t>(fmt[14] | (fmt[15] << 8));

      const uint32_t remaining = paddedChunkSize - 16;
      if (remaining > 0 && !file.seek(file.position() + remaining)) {
        return false;
      }
      gotFmt = true;
      continue;
    }

    if (memcmp(chunkHeader, "data", 4) == 0) {
      *dataStart = static_cast<uint32_t>(file.position());
      *dataSize = chunkSize;
      if (!file.seek(file.position() + paddedChunkSize)) {
        return false;
      }
      gotData = true;
      continue;
    }

    if (!file.seek(file.position() + paddedChunkSize)) {
      return false;
    }
  }

  if (!gotFmt || !gotData || format != 1) {
    return false;
  }

  return true;
}

void A2dpSpeakerOutput::closeWavLocked() {
  if (wav_.file) {
    wav_.file.close();
  }
  wav_ = {};
}
