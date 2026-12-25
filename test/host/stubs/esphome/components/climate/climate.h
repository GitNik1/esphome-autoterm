#pragma once
#include <initializer_list>
#include "esphome/core/component.h"
namespace esphome::climate {
enum ClimateMode : uint8_t { CLIMATE_MODE_OFF, CLIMATE_MODE_HEAT, CLIMATE_MODE_FAN_ONLY };
enum ClimateAction : uint8_t { CLIMATE_ACTION_OFF, CLIMATE_ACTION_HEATING, CLIMATE_ACTION_IDLE, CLIMATE_ACTION_FAN };
enum ClimateFanMode : uint8_t { CLIMATE_FAN_LOW, CLIMATE_FAN_MEDIUM, CLIMATE_FAN_HIGH };
enum : uint32_t { CLIMATE_SUPPORTS_ACTION = 1, CLIMATE_SUPPORTS_CURRENT_TEMPERATURE = 2 };

struct ClimateTraits {
  std::vector<ClimateMode> modes;
  uint32_t flags{0};
  void add_feature_flags(uint32_t f) { flags |= f; }
  void add_supported_mode(ClimateMode m) { modes.push_back(m); }
  void set_supported_fan_modes(std::initializer_list<ClimateFanMode>) {}
  void set_visual_min_temperature(float) {}
  void set_visual_max_temperature(float) {}
  void set_visual_target_temperature_step(float) {}
  void set_visual_current_temperature_step(float) {}
};

struct ClimateCall {
  optional<ClimateMode> mode;
  optional<float> target;
  optional<ClimateFanMode> fan;
  const optional<ClimateMode> &get_mode() const { return mode; }
  const optional<float> &get_target_temperature() const { return target; }
  const optional<ClimateFanMode> &get_fan_mode() const { return fan; }
};

struct RestoreState {
  float target_temperature;
};

struct Climate {
  virtual ~Climate() = default;
  ClimateMode mode{CLIMATE_MODE_OFF};
  ClimateAction action{CLIMATE_ACTION_OFF};
  float target_temperature{NAN};
  float current_temperature{NAN};
  optional<ClimateFanMode> fan_mode;
  int published{0};
  void publish_state() { published++; }
  ClimateTraits get_traits() { return traits(); }
  void perform(const ClimateCall &call) { control(call); }

 protected:
  virtual void control(const ClimateCall &call) = 0;
  virtual ClimateTraits traits() = 0;
  optional<RestoreState> restore_state_() { return {}; }
};
}  // namespace esphome::climate
