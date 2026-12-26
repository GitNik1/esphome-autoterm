#include "autoterm_climate.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace autoterm {

static const char *const TAG = "autoterm.climate";

// Grace period after a command before the heater state may override the mode.
static const uint32_t COMMAND_GRACE_MS = 20000;

// Target ranges. 2D: panel range 1-30 C (PROTOCOL.md). 5D: coolant target,
// only hypothesis (single capture 0x28 = 40 C), therefore wide.
static const float AIR2D_MIN = 1.0f, AIR2D_MAX = 30.0f, AIR2D_DEFAULT = 20.0f;
static const float FLOW5D_MIN = 20.0f, FLOW5D_MAX = 90.0f, FLOW5D_DEFAULT = 40.0f;

void AutotermClimate::setup() {
  const bool is2d = this->is_2d_();
  this->mode = climate::CLIMATE_MODE_OFF;
  this->action = climate::CLIMATE_ACTION_OFF;
  this->target_temperature = is2d ? AIR2D_DEFAULT : FLOW5D_DEFAULT;
  if (is2d)
    this->fan_mode = climate::CLIMATE_FAN_MEDIUM;

  // Restore only the target temperature. Restoring the mode would start the
  // heater on every boot.
  auto restore = this->restore_state_();
  if (restore.has_value() && !std::isnan(restore->target_temperature))
    this->target_temperature = restore->target_temperature;

  if (is2d && !this->use_heater_sensor_) {
    sensor::Sensor *panel = this->parent_->get_panel_temperature_sensor();
    if (panel != nullptr) {
      if (panel->has_state())
        this->current_temperature = panel->state;
      panel->add_on_state_callback([this](float state) {
        this->current_temperature = state;
        this->publish_state();
      });
    }
  }

  this->parent_->add_on_status_callback([this](const AutotermStatus &st) { this->on_status_(st); });
  this->publish_state();
}

climate::ClimateTraits AutotermClimate::traits() {
  auto traits = climate::ClimateTraits();
  const bool is2d = this->is_2d_();
  uint32_t flags = climate::CLIMATE_SUPPORTS_ACTION;
  if (!is2d || this->use_heater_sensor_ || this->parent_->get_panel_temperature_sensor() != nullptr)
    flags |= climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE;
  traits.add_feature_flags(flags);

  traits.add_supported_mode(climate::CLIMATE_MODE_OFF);
  if (this->heat_allowed_())
    traits.add_supported_mode(climate::CLIMATE_MODE_HEAT);
  if (is2d) {
    traits.add_supported_mode(climate::CLIMATE_MODE_FAN_ONLY);
    traits.set_supported_fan_modes(
        {climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM, climate::CLIMATE_FAN_HIGH});
  }
  traits.set_visual_min_temperature(is2d ? AIR2D_MIN : FLOW5D_MIN);
  traits.set_visual_max_temperature(is2d ? AIR2D_MAX : FLOW5D_MAX);
  traits.set_visual_target_temperature_step(1.0f);
  traits.set_visual_current_temperature_step(is2d ? 0.1f : 1.0f);
  return traits;
}

uint8_t AutotermClimate::fan_level_() const {
  if (!this->fan_mode.has_value())
    return 6;
  switch (*this->fan_mode) {
    case climate::CLIMATE_FAN_LOW:
      return 3;
    case climate::CLIMATE_FAN_HIGH:
      return 9;
    default:
      return 6;
  }
}

uint8_t AutotermClimate::target_byte_() const {
  const bool is2d = this->is_2d_();
  float t = clamp(this->target_temperature, is2d ? AIR2D_MIN : FLOW5D_MIN, is2d ? AIR2D_MAX : FLOW5D_MAX);
  return (uint8_t) lroundf(t);
}

void AutotermClimate::control(const climate::ClimateCall &call) {
  const climate::ClimateMode old_mode = this->mode;
  const float old_target = this->target_temperature;
  const auto old_fan = this->fan_mode;

  if (call.get_target_temperature().has_value())
    this->target_temperature = *call.get_target_temperature();
  if (call.get_fan_mode().has_value())
    this->fan_mode = *call.get_fan_mode();
  climate::ClimateMode new_mode = call.get_mode().has_value() ? *call.get_mode() : old_mode;

  if (new_mode == climate::CLIMATE_MODE_HEAT && !this->heat_allowed_()) {
    ESP_LOGW(TAG, "HEAT needs experimental_control: true on the Flow 5D hub");
    new_mode = old_mode;
  }

  // An explicit OFF always sends the stop, even if we already show OFF: the
  // heater may be burning without us knowing (e.g. right after a reboot).
  const bool explicit_off = call.get_mode().has_value() && *call.get_mode() == climate::CLIMATE_MODE_OFF;

  const bool is2d = this->is_2d_();
  switch (new_mode) {
    case climate::CLIMATE_MODE_OFF:
      if (explicit_off)
        this->parent_->stop_heater();
      break;

    case climate::CLIMATE_MODE_HEAT:
      if (old_mode != climate::CLIMATE_MODE_HEAT) {
        this->parent_->start_heater(this->heat_mode_(), this->target_byte_(), this->power_);
      } else if (this->target_temperature != old_target) {
        if (is2d) {
          this->parent_->send_settings_air2d(this->heat_mode_(), this->target_byte_(), this->power_, 0);
        } else {
          // 5D: no decoded settings path for the target, re-send the start.
          this->parent_->start_heater(0, this->target_byte_(), 0);
        }
      }
      break;

    case climate::CLIMATE_MODE_FAN_ONLY:
      if ((old_mode != climate::CLIMATE_MODE_FAN_ONLY || this->fan_mode != old_fan) &&
          !this->parent_->ventilate(this->fan_level_())) {
        // refused, only possible from standby
        new_mode = old_mode;
        this->fan_mode = old_fan;
      }
      break;

    default:
      ESP_LOGW(TAG, "Unsupported mode %u", (unsigned) new_mode);
      new_mode = old_mode;
      break;
  }

  if (new_mode != old_mode || explicit_off) {
    this->last_command_ms_ = millis();
    this->commanded_ = true;
  }
  this->mode = new_mode;
  this->publish_state();
}

void AutotermClimate::on_status_(const AutotermStatus &st) {
  const bool is2d = this->is_2d_();
  bool changed = false;

  // Connection lost: keep mode and action (the flame may still be on), only a
  // temperature measured by the heater is dropped.
  if (st.phase == AutotermPhase::NO_CONNECTION) {
    if (!is2d || this->use_heater_sensor_) {
      this->current_temperature = NAN;
      this->publish_state();
    }
    return;
  }

  const bool standby = st.phase == AutotermPhase::STANDBY;
  const bool ventilating = is2d && st.phase == AutotermPhase::VENTILATION;
  // 5D: only standby and preheat are captured, so everything else counts as burning.
  const bool burning =
      st.phase == AutotermPhase::IGNITION || st.phase == AutotermPhase::HEATING || (!is2d && !standby);

  // --- action ---
  climate::ClimateAction action;
  if (ventilating)
    action = climate::CLIMATE_ACTION_FAN;
  else if (burning)
    action = climate::CLIMATE_ACTION_HEATING;
  else if (standby)
    action = this->mode == climate::CLIMATE_MODE_OFF ? climate::CLIMATE_ACTION_OFF : climate::CLIMATE_ACTION_IDLE;
  else
    action = climate::CLIMATE_ACTION_IDLE;  // shutdown / cooldown / waiting for demand
  if (action != this->action) {
    this->action = action;
    changed = true;
  }

  // --- mode sync (heater started/stopped from the panel or by itself) ---
  if (!this->commanded_ || millis() - this->last_command_ms_ > COMMAND_GRACE_MS) {
    this->commanded_ = false;
    climate::ClimateMode m = this->mode;
    if (ventilating)
      m = climate::CLIMATE_MODE_FAN_ONLY;
    else if (burning || st.phase == AutotermPhase::WAITING)
      m = climate::CLIMATE_MODE_HEAT;
    else if (standby)
      m = climate::CLIMATE_MODE_OFF;
    if (m != this->mode) {
      ESP_LOGD(TAG, "Mode follows heater phase %u", (unsigned) st.phase);
      this->mode = m;
      changed = true;
    }
    // Level set somewhere else (fan entity, lambda): show the nearest fan mode.
    const int level = this->parent_->get_fan_level();
    if (ventilating && level > 0) {
      const climate::ClimateFanMode fan = level <= 4   ? climate::CLIMATE_FAN_LOW
                                          : level <= 7 ? climate::CLIMATE_FAN_MEDIUM
                                                       : climate::CLIMATE_FAN_HIGH;
      if (this->fan_mode != fan) {
        this->fan_mode = fan;
        changed = true;
      }
    }
  }

  // --- current temperature measured by the heater (5D: coolant, 2D: intake air) ---
  const float measured = is2d ? (this->use_heater_sensor_ ? st.intake : NAN) : st.coolant;
  if (!std::isnan(measured) && measured != this->current_temperature) {
    this->current_temperature = measured;
    changed = true;
  }

  if (changed)
    this->publish_state();
}

void AutotermClimate::dump_config() {
  LOG_CLIMATE("", "Autoterm Climate", this);
  ESP_LOGCONFIG(TAG, "  Model: %s", this->is_2d_() ? "Air 2D" : "Flow 5D");
  if (this->is_2d_()) {
    ESP_LOGCONFIG(TAG, "  Power: %u", this->power_);
    ESP_LOGCONFIG(TAG, "  Temperature source: %s", this->use_heater_sensor_ ? "heater" : "panel");
  } else {
    ESP_LOGCONFIG(TAG, "  HEAT: %s", this->heat_allowed_() ? "EXPERIMENTAL" : "disabled (status only)");
  }
}

}  // namespace autoterm
}  // namespace esphome
