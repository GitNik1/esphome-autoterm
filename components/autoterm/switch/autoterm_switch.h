#pragma once

#include "esphome/components/switch/switch.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

class AutotermStopAtTargetSwitch : public switch_::Switch, public Parented<Autoterm> {
 protected:
  void write_state(bool state) override { this->parent_->change_setting(SETTING_VENTILATION, state); }
};

}  // namespace autoterm
}  // namespace esphome
