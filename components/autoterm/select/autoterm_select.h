#pragma once

#include "esphome/components/select/select.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

class AutotermModeSelect : public select::Select, public Parented<Autoterm> {
 protected:
  void control(size_t index) override { this->parent_->change_setting(SETTING_MODE, index + MODE_BY_HEATER_TEMP); }
};

}  // namespace autoterm
}  // namespace esphome
