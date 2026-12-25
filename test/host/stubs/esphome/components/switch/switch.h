#pragma once
#include "esphome/core/component.h"
namespace esphome::switch_ {
struct Switch : TestEntity<bool> {
  virtual ~Switch() = default;
  void perform(bool state) { write_state(state); }

 protected:
  virtual void write_state(bool state) = 0;
};
}  // namespace esphome::switch_
