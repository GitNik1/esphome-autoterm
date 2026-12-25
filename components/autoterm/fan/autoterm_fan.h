#pragma once

#include "esphome/core/component.h"
#include "esphome/components/fan/fan.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

// Ventilation without heating (CMD 0x23), speed 1-9 = fan level.
class AutotermFan : public fan::Fan, public Component, public Parented<Autoterm> {
 public:
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA - 1.0f; }
  fan::FanTraits get_traits() override;

 protected:
  void control(const fan::FanCall &call) override;
  void on_status_(const AutotermStatus &st);

  // Status frames right after our own command may still be older than the command.
  uint32_t last_command_ms_{0};
  bool commanded_{false};
};

}  // namespace autoterm
}  // namespace esphome
