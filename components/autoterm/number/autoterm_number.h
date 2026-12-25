#pragma once

#include "esphome/components/number/number.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

class AutotermNumber : public number::Number, public Parented<Autoterm> {
 public:
  explicit AutotermNumber(AutotermSetting setting) : setting_(setting) {}

 protected:
  void control(float value) override { this->parent_->change_setting(this->setting_, (uint8_t) lroundf(value)); }

  AutotermSetting setting_;
};

}  // namespace autoterm
}  // namespace esphome
