#pragma once
#include "esphome/core/component.h"
namespace esphome::button {
struct Button {
  virtual ~Button() = default;
  void press() { press_action(); }

 protected:
  virtual void press_action() = 0;
};
}  // namespace esphome::button
