#pragma once
#include "esphome/core/component.h"
namespace esphome::select {
struct Select : TestEntity<std::string> {
  virtual ~Select() = default;
  void perform(size_t index) { control(index); }

 protected:
  virtual void control(size_t index) = 0;
};
}  // namespace esphome::select
