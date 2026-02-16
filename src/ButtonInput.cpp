#include "ButtonInput.h"

void ButtonInput::begin(PressHandler handler) {
  handler_ = handler;

  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    pinMode(app_config::kButtonPins[i], INPUT_PULLUP);
    const bool pressedNow = digitalRead(app_config::kButtonPins[i]) == LOW;
    lastReading_[i] = pressedNow;
    stablePressed_[i] = pressedNow;
    lastChangeAt_[i] = millis();
  }
}

void ButtonInput::poll() {
  const uint32_t now = millis();

  for (size_t i = 0; i < app_config::kButtonCount; ++i) {
    const bool reading = digitalRead(app_config::kButtonPins[i]) == LOW;
    if (reading != lastReading_[i]) {
      lastReading_[i] = reading;
      lastChangeAt_[i] = now;
    }

    if ((now - lastChangeAt_[i]) > app_config::kDebounceMs && reading != stablePressed_[i]) {
      stablePressed_[i] = reading;
      if (stablePressed_[i] && handler_) {
        handler_(i);
      }
    }
  }
}
