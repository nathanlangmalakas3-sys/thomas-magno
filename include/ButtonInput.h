#pragma once

#include <Arduino.h>

#include <functional>
#include <array>

#include "AppConfig.h"

class ButtonInput {
 public:
  using PressHandler = std::function<void(size_t)>;

  void begin(PressHandler handler);
  void poll();

 private:
  PressHandler handler_;
  std::array<bool, app_config::kButtonCount> stablePressed_{};
  std::array<bool, app_config::kButtonCount> lastReading_{};
  std::array<uint32_t, app_config::kButtonCount> lastChangeAt_{};
};
