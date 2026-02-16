#pragma once

#include <Arduino.h>

#include "michael_left.h"
#include "michael_right.h"
#include "michael_go.h"

struct AudioClip {
  const uint8_t* data;
  uint32_t len;
};

// Forward clip symbol name comes from the generated header.
static const AudioClip kClipLeft = {
  reinterpret_cast<const uint8_t*>(michael_left),
  static_cast<uint32_t>(sizeof(michael_left))
};

static const AudioClip kClipRight = {
  reinterpret_cast<const uint8_t*>(michael_right),
  static_cast<uint32_t>(sizeof(michael_right))
};

static const AudioClip kClipForward = {
  reinterpret_cast<const uint8_t*>(
    michael_go),
  static_cast<uint32_t>(sizeof(
    michael_go))
};
