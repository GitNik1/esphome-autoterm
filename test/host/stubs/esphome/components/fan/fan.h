#pragma once
#include "esphome/core/component.h"
namespace esphome::fan {
struct FanTraits {
  FanTraits(bool, bool, bool, int speed_count) : speed_count(speed_count) {}
  int speed_count;
};

struct Fan;
struct FanCall {
  Fan &parent;
  optional<bool> state{};
  optional<int> speed{};
  const optional<bool> &get_state() const { return state; }
  const optional<int> &get_speed() const { return speed; }
  void perform();
};

struct Fan {
  virtual ~Fan() = default;
  bool state{false};
  int speed{0};
  int published{0};
  void publish_state() { published++; }
  void turn_on() { FanCall{*this, true}.perform(); }
  void turn_on(int level) { FanCall{*this, true, level}.perform(); }
  void turn_off() { FanCall{*this, false}.perform(); }
  void set_speed(int level) { FanCall{*this, {}, level}.perform(); }
  virtual FanTraits get_traits() = 0;

 protected:
  friend FanCall;
  virtual void control(const FanCall &call) = 0;
};

// Like ESPHome: switching on without any known speed means full speed.
inline void FanCall::perform() {
  if (state.has_value() && *state && !speed.has_value() && parent.speed == 0)
    speed = parent.get_traits().speed_count;
  parent.control(*this);
}
}  // namespace esphome::fan
