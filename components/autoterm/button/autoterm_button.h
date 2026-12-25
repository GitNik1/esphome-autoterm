#pragma once

#include "esphome/components/button/button.h"
#include "../autoterm.h"

namespace esphome {
namespace autoterm {

class AutotermStartButton : public button::Button, public Parented<Autoterm> {
 protected:
  void press_action() override { this->parent_->start_with_settings(); }
};

class AutotermStopButton : public button::Button, public Parented<Autoterm> {
 protected:
  void press_action() override { this->parent_->stop_heater(); }
};

}  // namespace autoterm
}  // namespace esphome
