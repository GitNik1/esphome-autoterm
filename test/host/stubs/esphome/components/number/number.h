#pragma once
#include "esphome/core/component.h"
namespace esphome::number {
struct Number : TestEntity<float> {
  virtual ~Number() = default;
  void perform(float value) { control(value); }

 protected:
  virtual void control(float value) = 0;
};
}  // namespace esphome::number
