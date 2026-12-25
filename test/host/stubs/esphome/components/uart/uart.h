#pragma once
#include <deque>
#include "esphome/core/component.h"
namespace esphome::uart {
struct UARTDevice {
  std::deque<uint8_t> rx;                 // bytes the heater "sent"
  std::vector<std::vector<uint8_t>> tx;   // frames the component wrote
  int available() { return (int) rx.size(); }
  bool read_byte(uint8_t *b) {
    *b = rx.front();
    rx.pop_front();
    return true;
  }
  void write_array(const std::vector<uint8_t> &d) { tx.push_back(d); }
};
}  // namespace esphome::uart
