#pragma once
#include <Arduino.h>

// Per-direction capture buffer. Kept in a header so the type is fully known
// before the Arduino IDE inserts its auto-generated function prototypes
// (otherwise prototypes referencing this struct land above its definition).
struct Streambus {
  HardwareSerial *uart;
  const char     *label;
  uint8_t         buf[96];
  uint8_t         len;
  unsigned long   lastByteUs;
};
