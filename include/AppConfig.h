#pragma once

#include <Arduino.h>

#include <array>

namespace app_config {
constexpr size_t kButtonCount = 7;
constexpr uint32_t kDebounceMs = 35;
constexpr int kAudioVolume = 12;

// Change these pins to match your wiring.
constexpr std::array<uint8_t, kButtonCount> kButtonPins = {13, 12, 14, 27, 26, 25, 33};
constexpr uint8_t kI2SBclk = 18;
constexpr uint8_t kI2SLrc = 19;
constexpr uint8_t kI2SDout = 23;

constexpr const char *kApSsid = "Smartdose";
constexpr const char *kApPassword = "Magno123";
constexpr const char *kMdnsHost = "smartdose";
constexpr bool kEnableWifiAp = true;
constexpr bool kEnableBluetoothServer = false;
constexpr bool kEnableBluetoothScan = false;
constexpr bool kEnableA2dpSource = true;
constexpr bool kBluetoothVerboseLogs = false;
constexpr uint32_t kA2dpConnectPriorityMs = 0;
constexpr bool kEnableBootConfigMode = true;
constexpr size_t kBootConfigButtonIndex = 0;  // Button 1
constexpr uint32_t kBootConfigHoldMs = 1200;
constexpr bool kEnableRuntimeConfigRequest = true;
constexpr uint32_t kRuntimeConfigHoldMs = 5000;
constexpr bool kStartInWebConfigUntilSaved = true;
constexpr bool kAutoSwitchToPlaybackAfterSave = true;
constexpr uint32_t kRebootAfterSaveDelayMs = 1200;
constexpr uint32_t kBluetoothScanTimeoutMs = 6400;
constexpr const char *kBluetoothLocalName = "Smartdose";
// Hardwired preferred speaker target. Update this to your exact speaker name/address.
constexpr const char *kPreferredSpeakerName = "MI BT 18I";
constexpr const char *kPreferredSpeakerAddress = "";
constexpr const char *kPrefNamespace = "btnmap";

constexpr const char *kIndexPath = "/index.html";
constexpr const char *kAudioFolder = "/audio";
}  // namespace app_config
