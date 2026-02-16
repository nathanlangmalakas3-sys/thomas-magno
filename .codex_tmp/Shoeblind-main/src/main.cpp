#include <Arduino.h>
#include <pgmspace.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#include "BluetoothA2DPSource.h"
#include "voice_clips.h"

BluetoothA2DPSource a2dp;

static const char* BT_TARGET_NAME = "";
static const bool kDebugBluetooth = true;

static bool g_bt_connected = false;

bool btNameMatches(const char* name) {
  if (name == nullptr) return false;
  if (BT_TARGET_NAME == nullptr || BT_TARGET_NAME[0] == '\0') return true;
  // case-insensitive compare
  const char* a = name;
  const char* b = BT_TARGET_NAME;
  while (*a && *b) {
    char ca = (char)tolower(*a++);
    char cb = (char)tolower(*b++);
    if (ca != cb) return false;
  }
  return (*a == '\0' && *b == '\0');
}

bool bt_ssid_callback(const char* ssid, esp_bd_addr_t address, int rssi) {
  if (kDebugBluetooth) {
    Serial.print("Found BT: ");
    Serial.print(ssid ? ssid : "(null)");
    Serial.print(" RSSI=");
    Serial.println(rssi);
  }
  return btNameMatches(ssid);
}

void bt_state_callback(esp_a2d_connection_state_t state, void*) {
  g_bt_connected = (state == ESP_A2D_CONNECTION_STATE_CONNECTED);
  if (kDebugBluetooth) {
    Serial.print("BT state: ");
    switch (state) {
      case ESP_A2D_CONNECTION_STATE_DISCONNECTED: Serial.println("DISCONNECTED"); break;
      case ESP_A2D_CONNECTION_STATE_CONNECTING:   Serial.println("CONNECTING"); break;
      case ESP_A2D_CONNECTION_STATE_CONNECTED:    Serial.println("CONNECTED"); break;
      case ESP_A2D_CONNECTION_STATE_DISCONNECTING:Serial.println("DISCONNECTING"); break;
      default: Serial.println("UNKNOWN"); break;
    }
  }
}

// -------------------- Configuration --------------------
static const uint32_t kSerialBaud = 74880;

// Ultrasonic pins (ESP32 DevKit V1 30-pin defaults)
static const uint8_t kFrontTrig = 16;
static const uint8_t kFrontEcho = 34; // input-only
static const uint8_t kLeftTrig  = 17;
static const uint8_t kLeftEcho  = 35; // input-only
static const uint8_t kRightTrig = 18;
static const uint8_t kRightEcho = 32;

// Distance thresholds (cm)
static const float kFrontThresholdCm = 15.0f;
static const float kFrontClearCm     = 22.0f;
static const float kSideThresholdCm  = 20.0f;
static const float kSideClearCm      = 28.0f;

// Filtering / ignore zone
static const float kMinIgnoreCm      = 8.0f;  // ignore very close reflections
static const float kBaselineMarginCm = 5.0f;  // ignore shoe distance + margin

// Timing
static const uint32_t kPulseTimeoutUs = 25000; // ~4.3m max
static const uint32_t kDecisionIntervalMs = 80;
static const uint32_t kPromptCooldownMs = 2500;
static const uint32_t kMinRepeatSameMs = 6000;
static const uint8_t kStableSamples = 3;
static const bool kDebugDistances = false;

// Beep tone (generated)
static const uint32_t kBeepSampleRate = 44100;
static const uint16_t kBeepFrequencyHz = 1000;
static const uint16_t kBeepDurationMs = 120;
static const float kBeepVolume = 0.35f;

// Enable/disable switch (flip switch to GND)
static const uint8_t kSwitchPin = 33;
static const bool kSwitchActiveLow = true;
static const uint32_t kSwitchDebounceMs = 50;

struct Sensor {
  uint8_t trig;
  uint8_t echo;
  float baselineCm;
};

struct SensorState {
  bool blocked;
};

Sensor frontSensor { kFrontTrig, kFrontEcho, 0.0f };
Sensor leftSensor  { kLeftTrig,  kLeftEcho,  0.0f };
Sensor rightSensor { kRightTrig, kRightEcho, 0.0f };

SensorState frontState { false };
SensorState leftState  { false };
SensorState rightState { false };

// -------------------- Audio playback --------------------
struct ClipRef {
  const uint8_t* data;
  uint32_t len;
  bool progmem;
};

static const uint8_t* current_audio = nullptr;
static uint32_t current_len = 0;
static uint32_t audio_pos = 0;
static bool current_progmem = true;

static uint32_t lastPromptMs = 0;

static ClipRef clipQueue[3];
static uint8_t clipCount = 0;
static uint8_t clipIndex = 0;

static uint8_t* beepBuffer = nullptr;
static uint32_t beepLen = 0;

uint32_t headerSkip(const uint8_t* data, uint32_t len) {
  if (len >= 12) {
    if (data[0] == 'R' && data[1] == 'I' && data[2] == 'F' && data[3] == 'F' &&
        data[8] == 'W' && data[9] == 'A' && data[10] == 'V' && data[11] == 'E') {
      return 44; // WAV header
    }
  }
  return 0; // MP3 or raw
}

void startClip(const ClipRef& clip) {
  current_audio = clip.data;
  current_len = clip.len;
  current_progmem = clip.progmem;
  audio_pos = headerSkip(clip.data, clip.len);
}

void enqueueClip(const ClipRef& clip) {
  if (clipCount < 3) {
    clipQueue[clipCount++] = clip;
  }
}

void playQueue() {
  if (clipCount == 0) return;
  clipIndex = 0;
  startClip(clipQueue[clipIndex]);
}

void playClip(const AudioClip& clip) {
  clipCount = 0;
  enqueueClip({clip.data, clip.len, true});
  playQueue();
}

void ensureBeep() {
  if (beepBuffer) return;
  uint32_t frames = (kBeepSampleRate * kBeepDurationMs) / 1000;
  uint32_t samples = frames * 2; // stereo
  beepLen = samples * sizeof(int16_t);
  beepBuffer = new uint8_t[beepLen];
  int16_t* pcm = reinterpret_cast<int16_t*>(beepBuffer);
  float phase = 0.0f;
  float inc = (2.0f * 3.14159265f * kBeepFrequencyHz) / kBeepSampleRate;
  for (uint32_t i = 0; i < frames; i++) {
    float s = sinf(phase) * kBeepVolume;
    int16_t v = (int16_t)(s * 32767.0f);
    pcm[i*2] = v;
    pcm[i*2 + 1] = v;
    phase += inc;
  }
}

void playBeep() {
  ensureBeep();
  enqueueClip({beepBuffer, beepLen, false});
}

void playBeeps(uint8_t count) {
  for (uint8_t i = 0; i < count; i++) {
    playBeep();
  }
}

int32_t audio_callback(uint8_t* out, int32_t len) {
  if (!current_audio || audio_pos >= current_len) {
    // advance queue if possible
    if (clipIndex + 1 < clipCount) {
      clipIndex++;
      startClip(clipQueue[clipIndex]);
    } else {
      // Queue finished
      current_audio = nullptr;
      current_len = 0;
      audio_pos = 0;
      clipCount = 0;
      clipIndex = 0;
      memset(out, 0, len);
      return len;
    }
  }

  uint32_t remaining = current_len - audio_pos;
  uint32_t toCopy = (remaining < (uint32_t)len) ? remaining : (uint32_t)len;

  const uint8_t* src = current_audio + audio_pos;
  if (current_progmem) {
    memcpy_P(out, src, toCopy);
  } else {
    memcpy(out, src, toCopy);
  }

  if (toCopy < (uint32_t)len) {
    memset(out + toCopy, 0, len - toCopy);
  }

  audio_pos += toCopy;
  return len;
}

// -------------------- Ultrasonic helpers --------------------
float readDistanceCm(uint8_t trig, uint8_t echo) {
  digitalWrite(trig, LOW);
  delayMicroseconds(2);
  digitalWrite(trig, HIGH);
  delayMicroseconds(10);
  digitalWrite(trig, LOW);

  uint32_t duration = pulseIn(echo, HIGH, kPulseTimeoutUs);
  if (duration == 0) {
    return 0.0f;
  }

  // speed of sound ~343 m/s
  return (duration * 0.0343f) / 2.0f;
}

float median3(float a, float b, float c) {
  if (a > b) { float t = a; a = b; b = t; }
  if (b > c) { float t = b; b = c; c = t; }
  if (a > b) { float t = a; a = b; b = t; }
  return b;
}

float readFilteredCm(Sensor& s) {
  float r1 = readDistanceCm(s.trig, s.echo);
  if (r1 == 0.0f) return 0.0f;
  return r1;
}

void calibrateSensor(Sensor& s, const char* name) {
  const int samples = 20;
  float sum = 0.0f;
  int count = 0;

  for (int i = 0; i < samples; i++) {
    float d = readDistanceCm(s.trig, s.echo);
    if (d > 0.0f) {
      sum += d;
      count++;
    }
    delay(40);
  }

  if (count > 0) {
    s.baselineCm = sum / count;
  } else {
    s.baselineCm = 0.0f;
  }

  Serial.print("Baseline ");
  Serial.print(name);
  Serial.print(" = ");
  Serial.println(s.baselineCm);
}

bool isObstacleRaw(const Sensor& s, float distanceCm, float thresholdCm) {
  if (distanceCm <= 0.0f) return false;
  float ignoreBelow = kMinIgnoreCm;
  if (s.echo == kLeftEcho && s.baselineCm > 0.0f) {
    ignoreBelow = s.baselineCm + kBaselineMarginCm;
  }
  if (ignoreBelow >= thresholdCm) {
    // Prevent baseline from masking real obstacles
    ignoreBelow = max(kMinIgnoreCm, thresholdCm * 0.6f);
  }
  if (distanceCm <= ignoreBelow) return false;
  return distanceCm < thresholdCm;
}

bool updateBlocked(const Sensor& s, SensorState& st, float distanceCm, float thresholdCm, float clearCm) {
  if (st.blocked) {
    // Stay blocked until clearly beyond clearCm
    if (distanceCm > 0.0f && distanceCm >= clearCm) {
      st.blocked = false;
    }
  } else {
    if (isObstacleRaw(s, distanceCm, thresholdCm)) {
      st.blocked = true;
    }
  }
  return st.blocked;
}

// -------------------- Decision logic --------------------
enum Direction {
  DIR_FORWARD,
  DIR_LEFT,
  DIR_RIGHT
};

Direction chooseDirection(float frontCm, float leftCm, float rightCm) {
  bool frontBlocked = updateBlocked(frontSensor, frontState, frontCm, kFrontThresholdCm, kFrontClearCm);
  bool leftBlocked  = updateBlocked(leftSensor,  leftState,  leftCm,  kSideThresholdCm,  kSideClearCm);
  bool rightBlocked = updateBlocked(rightSensor, rightState, rightCm, kSideThresholdCm,  kSideClearCm);

  if (frontBlocked) {
    float leftDist  = (leftCm  > 0.0f) ? leftCm  : 999.0f;
    float rightDist = (rightCm > 0.0f) ? rightCm : 999.0f;
    return (leftDist >= rightDist) ? DIR_LEFT : DIR_RIGHT;
  }

  if (leftBlocked) {
    return DIR_RIGHT;
  }

  if (rightBlocked) {
    return DIR_LEFT;
  }

  return DIR_FORWARD;
}

void setup() {
  Serial.begin(kSerialBaud);
  delay(300);

  pinMode(kFrontTrig, OUTPUT);
  pinMode(kFrontEcho, INPUT);
  pinMode(kLeftTrig, OUTPUT);
  pinMode(kLeftEcho, INPUT);
  pinMode(kRightTrig, OUTPUT);
  pinMode(kRightEcho, INPUT);
  pinMode(kSwitchPin, kSwitchActiveLow ? INPUT_PULLUP : INPUT_PULLDOWN);

  Serial.println("Calibrating sensors...");
  calibrateSensor(frontSensor, "front");
  calibrateSensor(leftSensor,  "left");
  calibrateSensor(rightSensor, "right");

  a2dp.set_ssp_enabled(true);
  a2dp.set_auto_reconnect(false);
  a2dp.clean_last_connection();
  a2dp.set_data_callback(audio_callback);
  a2dp.set_ssid_callback(bt_ssid_callback);
  a2dp.set_on_connection_state_changed(bt_state_callback, nullptr);

  Serial.print("Starting A2DP, target: ");
  Serial.println(BT_TARGET_NAME);
  a2dp.start(BT_TARGET_NAME);
}

void loop() {
  static uint32_t lastDecisionMs = 0;
  static bool switchStableState = true;
  static bool sensorsEnabled = true;
  static uint32_t lastSwitchChangeMs = 0;
  static uint32_t lastSpokenMs = 0;

  uint32_t now = millis();
  if (now - lastDecisionMs < kDecisionIntervalMs) {
    delay(5);
    return;
  }
  lastDecisionMs = now;

  if (!g_bt_connected) {
    // Wait for Bluetooth before speaking
    delay(10);
    return;
  }

  // Switch handling (flip switch to GND = ON)
  bool rawState = digitalRead(kSwitchPin);
  bool switchOn = kSwitchActiveLow ? (rawState == LOW) : (rawState == HIGH);
  if (switchOn != switchStableState) {
    if (now - lastSwitchChangeMs >= kSwitchDebounceMs) {
      switchStableState = switchOn;
      sensorsEnabled = switchOn;
      // Play beeps on state change
      clipCount = 0;
      if (sensorsEnabled) {
        playBeeps(2);
      } else {
        playBeeps(3);
      }
      playQueue();
      lastPromptMs = now;
      lastSpokenMs = now;
      lastSwitchChangeMs = now;
    }
  } else {
    lastSwitchChangeMs = now;
  }

  if (!sensorsEnabled) {
    delay(5);
    return;
  }

  float frontCm = readFilteredCm(frontSensor);
  float leftCm  = readFilteredCm(leftSensor);
  float rightCm = readFilteredCm(rightSensor);

  if (kDebugDistances) {
    static uint32_t lastPrint = 0;
    if (now - lastPrint >= 1000) {
      lastPrint = now;
      Serial.print("Front: "); Serial.print(frontCm);
      Serial.print(" cm, Left: "); Serial.print(leftCm);
      Serial.print(" cm, Right: "); Serial.println(rightCm);
    }
  }

    static Direction lastDir = DIR_FORWARD;
  static Direction stableDir = DIR_FORWARD;
  static uint8_t stableCount = 0;

  Direction dir = chooseDirection(frontCm, leftCm, rightCm);

  if (dir == stableDir) {
    if (stableCount < 255) stableCount++;
  } else {
    stableDir = dir;
    stableCount = 1;
  }

  bool isStable = (stableCount >= kStableSamples);
  bool changed = (dir != lastDir);
  bool canRepeat = (now - lastSpokenMs) >= kMinRepeatSameMs;
  bool canPrompt = (now - lastPromptMs) >= kPromptCooldownMs;

  bool frontBlocked = frontState.blocked;
  bool leftBlocked = leftState.blocked;
  bool rightBlocked = rightState.blocked;

  if (current_audio == nullptr && isStable && canPrompt && (changed || canRepeat)) {
    clipCount = 0;

    // If front blocked and both sides clear -> say both options with beep
    if (frontBlocked && !leftBlocked && !rightBlocked) {
      Serial.println("LEFT / RIGHT");
      enqueueClip({kClipLeft.data, kClipLeft.len, true});
      playBeep();
      enqueueClip({kClipRight.data, kClipRight.len, true});
    }
    // If left blocked (and front clear) -> forward + beep + right
    else if (!frontBlocked && leftBlocked && !rightBlocked) {
      Serial.println("FORWARD / RIGHT");
      enqueueClip({kClipForward.data, kClipForward.len, true});
      playBeep();
      enqueueClip({kClipRight.data, kClipRight.len, true});
    }
    // If right blocked (and front clear) -> forward + beep + left
    else if (!frontBlocked && rightBlocked && !leftBlocked) {
      Serial.println("FORWARD / LEFT");
      enqueueClip({kClipForward.data, kClipForward.len, true});
      playBeep();
      enqueueClip({kClipLeft.data, kClipLeft.len, true});
    }
    // If front blocked and only one side clear -> say the clear side
    else if (frontBlocked && leftBlocked && !rightBlocked) {
      Serial.println("TURN RIGHT");
      enqueueClip({kClipRight.data, kClipRight.len, true});
    }
    else if (frontBlocked && rightBlocked && !leftBlocked) {
      Serial.println("TURN LEFT");
      enqueueClip({kClipLeft.data, kClipLeft.len, true});
    }
    // Default single prompt
    else {
      switch (dir) {
        case DIR_LEFT:
          Serial.println("TURN LEFT");
          enqueueClip({kClipLeft.data, kClipLeft.len, true});
          break;
        case DIR_RIGHT:
          Serial.println("TURN RIGHT");
          enqueueClip({kClipRight.data, kClipRight.len, true});
          break;
        default:
          Serial.println("GO FORWARD");
          enqueueClip({kClipForward.data, kClipForward.len, true});
          break;
      }
    }

    playQueue();
    lastPromptMs = now;
    lastSpokenMs = now;
    lastDir = dir;
  }

  delay(5);
}
