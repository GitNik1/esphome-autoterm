#pragma once

#include "esphome/core/component.h"
#include "esphome/components/climate/climate.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

class AutotermClimate : public climate::Climate, public Component {
 public:
  void set_parent(Autoterm *parent) { this->parent_ = parent; }
  void set_power(uint8_t power) { this->power_ = power; }
  // Air 2D: regulate with the sensor of the heater ("By T heater") instead of panel_temperature
  void set_use_heater_sensor(bool use) { this->use_heater_sensor_ = use; }

  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA - 1.0f; }

 protected:
  void control(const climate::ClimateCall &call) override;
  climate::ClimateTraits traits() override;

  void on_status_(const AutotermStatus &st);
  bool is_2d_() const { return this->parent_->get_model() == MODEL_AIR_2D; }
  bool heat_allowed_() const { return this->is_2d_() || this->parent_->get_experimental_control(); }
  uint8_t fan_level_() const;
  uint8_t target_byte_() const;
  AutotermMode heat_mode_() const { return this->use_heater_sensor_ ? MODE_BY_HEATER_TEMP : MODE_BY_PANEL_TEMP; }

  Autoterm *parent_{nullptr};
  uint8_t power_{5};
  bool use_heater_sensor_{false};
  // Ignore heater state for mode sync right after our own command (heater
  // needs a few polls until P0 follows).
  uint32_t last_command_ms_{0};
  bool commanded_{false};
};

}  // namespace autoterm
}  // namespace esphome
