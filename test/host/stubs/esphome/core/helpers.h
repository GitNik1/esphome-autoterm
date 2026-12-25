#pragma once
#include <algorithm>
#include "component.h"
namespace esphome {
template<typename T> T clamp(T v, T lo, T hi) { return std::min(std::max(v, lo), hi); }
template<typename T> class Parented {
 public:
  void set_parent(T *parent) { parent_ = parent; }

 protected:
  T *parent_{nullptr};
};
}  // namespace esphome
