#include "autoterm_fan.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <algorithm>

namespace esphome {
namespace autoterm {

static const char *const TAG = "autoterm.fan";

static const int FAN_LEVELS = 9;
static const int FAN_DEFAULT_LEVEL = 5;  // default of the original panel
static const uint32_t FAN_GRACE_MS = 3000;

void AutotermFan::setup() {
  this->speed = FAN_DEFAULT_LEVEL;
  this->parent_->add_on_status_callback([this](const AutotermStatus &st) { this->on_status_(st); });
}

fan::FanTraits AutotermFan::get_traits() { return fan::FanTraits(false, true, false, FAN_LEVELS); }

void AutotermFan::control(const fan::FanCall &call) {
  const bool on = call.get_state().has_value() ? *call.get_state() : this->state;
  const int level = clamp(call.get_speed().has_value() ? *call.get_speed() : this->speed, 1, FAN_LEVELS);

  if (on) {
    if (!this->parent_->ventilate(level)) {
      this->publish_state();  // refused, show the old state again
      return;
    }
  } else if (this->state) {
    // Stop only the ventilation: if the heater is heating or cooling down by now, the
    // stop would hit that instead. A waiting start has already stopped the ventilation.
    const AutotermPhase phase = this->parent_->get_phase();
    if (!this->parent_->start_is_waiting() &&
        (phase == AutotermPhase::VENTILATION || phase == AutotermPhase::STANDBY ||
         phase == AutotermPhase::NO_CONNECTION))
      this->parent_->stop_heater();
  }
  if (on || this->state) {
    this->last_command_ms_ = millis();
    this->commanded_ = true;
  }
  this->state = on;
  this->speed = level;
  this->publish_state();
}

void AutotermFan::on_status_(const AutotermStatus &st) {
  if (st.phase == AutotermPhase::NO_CONNECTION)
    return;  // the fan may still be running, keep the last state
  if (this->commanded_ && millis() - this->last_command_ms_ < FAN_GRACE_MS)
    return;
  this->commanded_ = false;

  const bool ventilating = st.phase == AutotermPhase::VENTILATION;
  const int level = this->parent_->get_fan_level();
  const int new_speed = ventilating && level > 0 ? std::min(level, FAN_LEVELS) : this->speed;
  if (ventilating == this->state && new_speed == this->speed)
    return;
  this->state = ventilating;
  this->speed = new_speed;
  this->publish_state();
}

void AutotermFan::dump_config() { LOG_FAN("", "Autoterm Fan", this); }

}  // namespace autoterm
}  // namespace esphome
