#include "autoterm.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cstdio>

namespace esphome {
namespace autoterm {

static const char *const TAG = "autoterm";

// ---------------------------------------------------------------------------
// CRC16-MODBUS (poly 0xA001, init 0xFFFF). Verified against captured frames.
// Appended big-endian: HI byte first, then LO byte.
// ---------------------------------------------------------------------------
uint16_t Autoterm::crc16_(const uint8_t *data, uint8_t len) {
  uint16_t crc = 0xFFFF;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; b++) {
      if (crc & 0x0001) {
        crc = (crc >> 1) ^ 0xA001;
      } else {
        crc >>= 1;
      }
    }
  }
  return crc;
}

void Autoterm::setup() {
  ESP_LOGCONFIG(TAG, "Setting up Autoterm (%s)...",
                this->model_ == MODEL_FLOW_5D ? "Flow 5D" : "Air 2D");
  this->last_status_ms_ = millis();
  this->settings_ms_ = millis() - AT_SETTINGS_FIRST_READ_MS;  // read as soon as the heater answers
}

void Autoterm::update() {
  // Air 2D requires a 0x11 panel-temperature frame every cycle as keepalive.
  // Without it the heater gets stuck in Ignition and never transitions to Heating.
  if (this->model_ == MODEL_AIR_2D) {
    // This is the cabin temperature the heater regulates against, so it must not
    // be fed from the heater's own intake sensor. Default 20 C, clamped because
    // casting a negative float to uint8_t is undefined behaviour.
    float t = 20.0f;
    if (this->panel_temp_sensor_ != nullptr && this->panel_temp_sensor_->has_state() &&
        !std::isnan(this->panel_temp_sensor_->state))
      t = this->panel_temp_sensor_->state;
    this->report_panel_temperature((uint8_t) clamp<long>(lroundf(t), 0L, 255L));
  }
  this->request_status();
}

void Autoterm::loop() {
  while (this->available()) {
    uint8_t c;
    this->read_byte(&c);
    this->rx_buf_.push_back(c);
    if (this->rx_buf_.size() > AT_RX_BUFFER)  // safety cap
      this->rx_buf_.erase(this->rx_buf_.begin());
  }
  this->parse_buffer_();
  this->send_next_();
  this->check_stop_();
  this->check_start_();
  this->check_settings_();
  this->check_fan_level_();
  this->check_link_();
}

// Drop the first byte and everything up to the next preamble.
void Autoterm::resync_() {
  this->rx_buf_.erase(this->rx_buf_.begin(),
                      std::find(this->rx_buf_.begin() + 1, this->rx_buf_.end(), AT_PREAMBLE));
}

void Autoterm::parse_buffer_() {
  if (!this->rx_buf_.empty() && this->rx_buf_.front() != AT_PREAMBLE)
    this->resync_();

  while (this->rx_buf_.size() >= AT_FRAME_OVERHEAD) {
    uint8_t len = this->rx_buf_[2];
    if (len > AT_MAX_PAYLOAD) {
      ESP_LOGW(TAG, "Implausible length %u, resyncing", len);
      this->resync_();
      continue;
    }
    uint8_t frame_len = len + AT_FRAME_OVERHEAD;  // <= AT_RX_BUFFER, cannot overflow
    if (this->rx_buf_.size() < frame_len)
      return;  // wait for more bytes

    uint16_t calc = crc16_(this->rx_buf_.data(), frame_len - 2);
    uint8_t crc_hi = this->rx_buf_[frame_len - 2];
    uint8_t crc_lo = this->rx_buf_[frame_len - 1];
    if (((calc >> 8) & 0xFF) == crc_hi && (calc & 0xFF) == crc_lo) {
      this->handle_frame_(this->rx_buf_.data());
      this->rx_buf_.erase(this->rx_buf_.begin(), this->rx_buf_.begin() + frame_len);
      if (!this->rx_buf_.empty() && this->rx_buf_.front() != AT_PREAMBLE)
        this->resync_();
    } else {
      ESP_LOGW(TAG, "CRC mismatch (calc=%04X), resyncing", calc);
      this->resync_();
    }
  }
}

void Autoterm::handle_frame_(const uint8_t *frame) {
  uint8_t src = frame[1];
  uint8_t len = frame[2];
  uint8_t cmd = frame[4];
  const uint8_t *payload = &frame[5];

  // Only react to heater responses.
  if (src != AT_SRC_HEATER)
    return;

  switch (cmd) {
    case AT_CMD_STATUS:
      this->handle_status_(payload, len);
      break;
    case AT_CMD_START:
      // The reply repeats the settings the heater was started with.
      if (this->settings_sync_ && len >= 6 && this->take_settings_(payload, true))
        this->publish_settings_();
      break;
    case AT_CMD_SETTINGS:
      this->handle_settings_2d_(payload, len);
      break;
    case AT_CMD_SETTINGS_5D:
      this->handle_settings_5d_(payload, len);
      break;
    case AT_CMD_VENTILATE:
      if (this->model_ == MODEL_AIR_2D && len >= 3)
        this->fan_level_ = payload[2];
      break;
    case AT_CMD_STOP:
      if (this->stop_pending_) {
        ESP_LOGD(TAG, "Stop acknowledged");
      }
      this->stop_pending_ = false;
      break;
    default:
      ESP_LOGV(TAG, "Unhandled cmd 0x%02X (len %u)", cmd, len);
      break;
  }
}

// ---------------------------------------------------------------------------
// 0x0F status dispatch. The two heater families use DIFFERENT payload layouts
// and even different payload lengths (2D = 19 bytes, 5D = 18 bytes), so each
// has its own decoder.
// ---------------------------------------------------------------------------
void Autoterm::handle_status_(const uint8_t *p, uint8_t len) {
  if (this->model_ == MODEL_FLOW_5D)
    this->handle_status_5d_(p, len);
  else
    this->handle_status_2d_(p, len);
}

// 2D (air) 19-byte payload. Indices per PROTOCOL.md section 5:
//   P0/P1 major/minor state  P3 intake air (int8)  P4 external sensor (0x7F = none)
//   P5-6 voltage/10  P7-8 heat exchanger in Kelvin  P9 op state
//   P11/P12 fan  P14 pump/100
void Autoterm::handle_status_2d_(const uint8_t *p, uint8_t len) {
  if (len < 19) {
    ESP_LOGW(TAG, "2D status frame too short (%u)", len);
    return;
  }
  float voltage = ((p[5] << 8) | p[6]) * 0.1f;
  float intake = (float) (int8_t) p[3];
  float core_temp = (float) (((p[7] << 8) | p[8]) - 273);  // Kelvin -> C
  uint8_t fan_set = p[11];
  uint8_t fan_act = p[12];
  float fuel_hz = p[14] * 0.01f;
  uint8_t op_state = p[9];
  AutotermPhase phase = decode_phase(p[0], p[1]);
  if (op_state == AT_2D_OP_VENTILATION)
    phase = AutotermPhase::VENTILATION;
  else if (p[0] == AT_STATE_PURGE && op_state == AT_2D_OP_PURGE && fan_set == 0)
    phase = AutotermPhase::WAITING;
  bool running = phase == AutotermPhase::IGNITION || phase == AutotermPhase::HEATING;

  this->status_received_(phase, p[2]);
  if (this->voltage_sensor_ != nullptr) this->voltage_sensor_->publish_state(voltage);
  if (this->intake_temp_sensor_ != nullptr) this->intake_temp_sensor_->publish_state(intake);
  if (this->core_temp_sensor_ != nullptr) this->core_temp_sensor_->publish_state(core_temp);
  if (this->fan_setpoint_sensor_ != nullptr) this->fan_setpoint_sensor_->publish_state(fan_set);
  if (this->fan_actual_sensor_ != nullptr) this->fan_actual_sensor_->publish_state(fan_act);
  if (this->fuel_pump_sensor_ != nullptr) this->fuel_pump_sensor_->publish_state(fuel_hz);
  if (this->run_state_text_ != nullptr) this->run_state_text_->publish_state(phase_to_string_(phase));
  if (this->running_binary_ != nullptr) this->running_binary_->publish_state(running);

  ESP_LOGD(TAG, "[2D] state=%u.%u op=%u V=%.1f core=%.0f intake=%.0f fan=%u/%u pump=%.2fHz",
           p[0], p[1], op_state, voltage, core_temp, intake, fan_act, fan_set, fuel_hz);

  this->status_callback_.call(AutotermStatus{phase, NAN, intake});
}

// Flow 5D (liquid) 18-byte payload. Byte map VERIFIED against real 2400-baud
// captures (water = 27 C -> byte 4; 12.2 V -> bytes 5/6). See PROTOCOL_5D.md.
//   p0/p1 major/minor state (0.1=standby, 2.1=preheat)   p2  error code
//   p3   temperature ~28 C (2nd coolant?)       p4  COOLANT/water temp (verified)
//   p5-6 supply voltage uint16 BE / 10          p7  temperature ~26 C (heat exch?)
//   p12  glow-plug / ignition flag (0/0xFF)
//   Fan / fuel-pump / water-pump bytes are still 0 in standby+preheat captures;
//   they need a steady-state HEATING capture to be located -> not published yet.
void Autoterm::handle_status_5d_(const uint8_t *p, uint8_t len) {
  if (len < 13) {
    ESP_LOGW(TAG, "5D status frame too short (%u)", len);
    return;
  }
  AutotermPhase phase = decode_phase(p[0], p[1]);
  float coolant = (float) (int8_t) p[4];                  // verified = water temp
  float voltage = ((p[5] << 8) | p[6]) * 0.1f;            // uint16 BE / 10
  float temp3 = (float) (int8_t) p[3];                    // ~28 C (tentative)
  float core_temp = (float) (int8_t) p[7];                // ~26 C, likely heat-exchanger

  this->status_received_(phase, p[2]);
  if (this->voltage_sensor_ != nullptr) this->voltage_sensor_->publish_state(voltage);
  if (this->coolant_temp_sensor_ != nullptr) this->coolant_temp_sensor_->publish_state(coolant);
  if (this->intake_temp_sensor_ != nullptr) this->intake_temp_sensor_->publish_state(temp3);
  if (this->core_temp_sensor_ != nullptr) this->core_temp_sensor_->publish_state(core_temp);
  if (this->run_state_text_ != nullptr) this->run_state_text_->publish_state(phase_to_string_(phase));
  // Only standby and preheat are captured on the 5D, so report everything else as running.
  if (this->running_binary_ != nullptr) this->running_binary_->publish_state(phase != AutotermPhase::STANDBY);

  ESP_LOGD(TAG, "[5D] state=%u.%u V=%.1f coolant=%.0f t3=%.0f core=%.0f glow=%u",
           p[0], p[1], voltage, coolant, temp3, core_temp, p[12] != 0);

  this->status_callback_.call(AutotermStatus{phase, coolant, NAN});
}

// Common part of both status decoders: connection, error code, pending stop.
void Autoterm::status_received_(AutotermPhase phase, uint8_t error) {
  this->last_status_ms_ = millis();
  // While a start or ventilation is still waiting to be sent, this status is older than it.
  if (!this->start_waiting_()) {
    this->phase_ = phase;
    if (phase != AutotermPhase::VENTILATION)
      this->fan_level_ = -1;
    if (phase == AutotermPhase::VENTILATION ||
        (phase != AutotermPhase::STANDBY && this->known_[SETTING_MODE] != MODE_POWER_LEVEL))
      this->power_overwritten_ = true;
  }
  if (this->link_lost_) {
    this->link_lost_ = false;
    ESP_LOGI(TAG, "Heater answers again");
  }
  if (this->connected_binary_ != nullptr) this->connected_binary_->publish_state(true);

  // Fallback if the acknowledge itself got lost: the stop was repeated and the
  // heater is demonstrably no longer burning.
  if (this->stop_pending_ && this->stop_attempts_ > 1 &&
      (phase == AutotermPhase::STANDBY || phase == AutotermPhase::SHUTDOWN || phase == AutotermPhase::COOLDOWN))
    this->stop_pending_ = false;

  // Only a standby that is reported after the acknowledged stop counts for a waiting start.
  if (phase != AutotermPhase::STANDBY || this->stop_pending_) {
    this->standby_seen_ = false;
  } else if (!this->standby_seen_) {
    this->standby_seen_ = true;
    this->standby_ms_ = millis();
  }

  if (error == this->last_error_)
    return;
  this->last_error_ = error;
  char text[48] = "OK";
  if (error != 0) {
    snprintf(text, sizeof(text), "%u: %s", error, error_to_string_(error));
    ESP_LOGE(TAG, "Heater reports error %s", text);
  }
  if (this->error_text_ != nullptr) this->error_text_->publish_state(text);
}

// The heater no longer answers: do not leave the last values standing.
void Autoterm::check_link_() {
  if (this->link_lost_)
    return;
  const uint64_t timeout = std::max<uint64_t>(AT_LINK_TIMEOUT_MS, 5ULL * this->get_update_interval());
  if (millis() - this->last_status_ms_ < timeout)
    return;
  this->link_lost_ = true;
  this->last_error_ = -1;
  this->phase_ = AutotermPhase::NO_CONNECTION;
  this->fan_level_ = -1;
  ESP_LOGW(TAG, "No answer from the heater, check wiring and baud rate");

  for (sensor::Sensor *s : {this->voltage_sensor_, this->core_temp_sensor_, this->intake_temp_sensor_,
                            this->coolant_temp_sensor_, this->fan_setpoint_sensor_, this->fan_actual_sensor_,
                            this->fuel_pump_sensor_}) {
    if (s != nullptr) s->publish_state(NAN);
  }
  if (this->run_state_text_ != nullptr)
    this->run_state_text_->publish_state(phase_to_string_(AutotermPhase::NO_CONNECTION));
  if (this->error_text_ != nullptr) this->error_text_->publish_state("Unknown");
  if (this->running_binary_ != nullptr) this->running_binary_->invalidate_state();
  if (this->connected_binary_ != nullptr) this->connected_binary_->publish_state(false);

  // Drop unconfirmed changes and read the settings again when the heater is back.
  if (this->dirty_ != 0) {
    this->dirty_ = 0;
    this->publish_settings_();
  }
  this->settings_step_ = SettingsStep::IDLE;
  this->settings_known_ = false;
  if (this->start_after_stop_) {
    this->start_after_stop_ = false;
    ESP_LOGW(TAG, "The waiting start is dropped");
  }

  this->status_callback_.call(AutotermStatus{AutotermPhase::NO_CONNECTION, NAN, NAN});
}

bool Autoterm::require_model_(AutotermModel model, const char *what) {
  if (this->model_ == model)
    return true;
  ESP_LOGW(TAG, "%s is only supported on %s, ignored", what,
           model == MODEL_FLOW_5D ? "Flow 5D" : "Air 2D");
  return false;
}

AutotermPhase Autoterm::decode_phase(uint8_t major, uint8_t minor) {
  switch (major) {
    case AT_STATE_STANDBY:
      return AutotermPhase::STANDBY;
    case AT_STATE_PURGE:
      return AutotermPhase::IGNITION;
    case AT_STATE_IGNITION:
      return minor == AT_MINOR_RAMP_UP ? AutotermPhase::HEATING : AutotermPhase::IGNITION;
    case AT_STATE_RUNNING:
      if (minor == AT_MINOR_VENTILATION)
        return AutotermPhase::VENTILATION;
      if (minor == AT_MINOR_STOPPING)
        return AutotermPhase::SHUTDOWN;
      return AutotermPhase::HEATING;  // 3.0, and unknown minor states: assume the flame is on
    case AT_STATE_COOLDOWN:
      return AutotermPhase::COOLDOWN;
    default:
      return AutotermPhase::UNKNOWN;
  }
}

const char *Autoterm::phase_to_string_(AutotermPhase phase) {
  switch (phase) {
    case AutotermPhase::STANDBY:
      return "Standby";
    case AutotermPhase::IGNITION:
      return "Ignition";
    case AutotermPhase::WAITING:
      return "Waiting";
    case AutotermPhase::HEATING:
      return "Heating";
    case AutotermPhase::SHUTDOWN:
      return "Shutdown";
    case AutotermPhase::VENTILATION:
      return "Ventilation";
    case AutotermPhase::COOLDOWN:
      return "Cooldown";
    case AutotermPhase::NO_CONNECTION:
      return "No connection";
    default:
      return "Unknown";
  }
}

// Error codes from the kalutep notes, see PROTOCOL.md. Not seen in our own captures.
const char *Autoterm::error_to_string_(uint8_t code) {
  switch (code) {
    case 1:
      return "Overheating";
    case 2:
      return "Too hot at shutdown";
    case 5:
      return "Flame sensor";
    case 6:
      return "Temperature sensor";
    case 9:
      return "Glow plug";
    case 10:
      return "Fan motor";
    case 11:
      return "Intake air sensor";
    case 12:
      return "Supply voltage too high";
    case 13:
      return "Ignition failed";
    case 14:
      return "Water pump";
    case 15:
      return "Supply voltage too low";
    case 16:
      return "Ventilation time exceeded";
    case 17:
      return "Fuel pump";
    case 20:
      return "No communication with the panel";
    case 29:
      return "Flame went out";
    case 30:
      return "Flame detected before start";
    case 31:
      return "Outlet overheating";
    case 33:
      return "Locked after repeated overheating";
    case 37:
      return "Locked after repeated failures";
    case 78:
      return "Flame went out, restart failed";
    default:
      return "Unknown error";
  }
}

// ---------------------------------------------------------------------------
// TX
// ---------------------------------------------------------------------------
void Autoterm::send_frame_(uint8_t cmd, const uint8_t *payload, uint8_t len) {
  std::vector<uint8_t> f;
  f.reserve(7 + len);
  f.push_back(AT_PREAMBLE);
  f.push_back(AT_SRC_PANEL);
  f.push_back(len);
  f.push_back(0x00);
  f.push_back(cmd);
  for (uint8_t i = 0; i < len; i++)
    f.push_back(payload[i]);
  uint16_t crc = crc16_(f.data(), f.size());
  f.push_back((crc >> 8) & 0xFF);  // HI first
  f.push_back(crc & 0xFF);         // LO second

  // Commands keep their order and go before the polls that are still waiting. A waiting poll
  // is replaced by the new one, so that the queue cannot grow.
  const auto is_poll = [](const std::vector<uint8_t> &frame) {
    return frame[4] == AT_CMD_STATUS || frame[4] == AT_CMD_PANEL_TEMP;
  };
  auto &queue = this->tx_queue_;
  if (is_poll(f)) {
    queue.erase(std::remove_if(queue.begin(), queue.end(),
                               [cmd](const std::vector<uint8_t> &frame) { return frame[4] == cmd; }),
                queue.end());
    queue.push_back(f);
  } else {
    queue.insert(std::find_if(queue.begin(), queue.end(), is_poll), f);
  }
  this->send_next_();
}

// Send the next waiting frame once the previous one is far enough away.
void Autoterm::send_next_() {
  if (this->tx_queue_.empty() || !this->tx_gap_())
    return;
  const std::vector<uint8_t> f = this->tx_queue_.front();
  this->tx_queue_.erase(this->tx_queue_.begin());
  this->write_array(f);
  this->last_tx_ms_ = millis();
  ESP_LOGV(TAG, "TX cmd 0x%02X (len %u)", f[4], f[2]);
}

bool Autoterm::start_waiting_() const {
  return std::any_of(this->tx_queue_.begin(), this->tx_queue_.end(), [](const std::vector<uint8_t> &f) {
    return f[4] == AT_CMD_START || f[4] == AT_CMD_VENTILATE;
  });
}

// A third of the interval leaves room for both polls of a cycle and one more frame.
bool Autoterm::tx_gap_() const {
  return millis() - this->last_tx_ms_ >= std::min(AT_TX_GAP_MS, this->get_update_interval() / 3);
}

void Autoterm::request_status() { this->send_frame_(AT_CMD_STATUS, nullptr, 0); }

void Autoterm::request_settings_air2d() {
  this->fan_level_read_ = false;
  this->send_frame_(AT_CMD_SETTINGS, nullptr, 0);
}

void Autoterm::request_settings_5d() { this->send_frame_(AT_CMD_SETTINGS_5D, nullptr, 0); }

void Autoterm::handle_settings_2d_(const uint8_t *p, uint8_t len) {
  if (len < 6) {
    ESP_LOGW(TAG, "[2D] settings response too short (%u)", len);
    return;
  }
  if (this->phase_ == AutotermPhase::VENTILATION)
    this->fan_level_ = p[5];
  if (this->fan_level_read_) {
    this->fan_level_read_ = false;
    return;
  }
  if (this->settings_step_ == SettingsStep::WRITTEN)
    return;  // only the echo of our own write, the read that follows counts

  // payload: FF FF mode temp ventilation power. The power byte is not always the setting:
  // while ventilating it is the fan level, and while heating to a temperature it is the
  // power the heater has chosen itself.
  const bool power_valid = this->phase_ == AutotermPhase::STANDBY ||
                           (p[2] == MODE_POWER_LEVEL && this->phase_ != AutotermPhase::VENTILATION);
  if (!this->take_settings_(p, power_valid))
    return;
  if (this->settings_step_ == SettingsStep::VERIFYING)
    this->finish_settings_write_(true, power_valid);
  this->publish_settings_();
  ESP_LOGD(TAG, "[2D] settings: mode=0x%02X temp=%u power=%u vent=%u", p[2], p[3], p[5], p[4]);
}

bool Autoterm::take_settings_(const uint8_t *p, bool power_valid) {
  if (p[2] < MODE_BY_HEATER_TEMP || p[2] > MODE_POWER_LEVEL) {
    ESP_LOGW(TAG, "[2D] settings with unknown mode 0x%02X ignored", p[2]);
    return false;
  }
  this->known_[SETTING_MODE] = p[2];
  this->known_[SETTING_TEMPERATURE] = p[3];
  this->known_[SETTING_VENTILATION] = p[4] == AT_STOP_AT_TARGET_ON;
  // After a reboot while heating, the current power is the best value available.
  if (power_valid || (!this->settings_known_ && this->phase_ != AutotermPhase::VENTILATION)) {
    this->known_[SETTING_POWER] = p[5];
    this->settings_known_ = true;
  }
  // The setting itself is only visible in standby or with "By power". The reply to a start in a
  // temperature mode contains the level to begin with.
  const uint8_t power_bit = 1 << SETTING_POWER;
  if (!power_valid || (this->dirty_ & power_bit) ||
      (this->phase_ != AutotermPhase::STANDBY && p[2] != MODE_POWER_LEVEL))
    return true;
  if (this->phase_ == AutotermPhase::STANDBY && this->power_overwritten_) {
    this->power_overwritten_ = false;
    if (this->settings_sync_ && this->kept_power_ >= 0 && this->kept_power_ != p[5]) {
      ESP_LOGD(TAG, "[2D] power %u was overwritten by the heater, writing %d again", p[5], this->kept_power_);
      this->wanted_[SETTING_POWER] = this->kept_power_;
      this->dirty_ |= power_bit;
      this->settings_attempts_ = 0;
      return true;
    }
  }
  this->kept_power_ = p[5];
  return true;
}

// ---------------------------------------------------------------------------
// Air 2D settings entities: read regularly, write changes, confirm with a read
// ---------------------------------------------------------------------------
void Autoterm::check_settings_() {
  if (!this->settings_sync_ || this->phase_ == AutotermPhase::NO_CONNECTION || !this->tx_gap_())
    return;
  if (this->start_after_stop_)
    return;  // the start contains all settings
  const uint32_t now = millis();

  switch (this->settings_step_) {
    case SettingsStep::WRITTEN:
      this->settings_step_ = SettingsStep::VERIFYING;
      break;  // read back

    case SettingsStep::VERIFYING:
      if (now - this->settings_ms_ >= AT_SETTINGS_REPLY_MS) {
        this->finish_settings_write_(false, false);
        this->publish_settings_();
      }
      return;

    default:
      // While ventilating the power byte is the fan level, so changes wait until it ends.
      if (this->dirty_ != 0 && this->phase_ != AutotermPhase::VENTILATION) {
        this->sent_ = this->effective_settings_();
        this->sent_mask_ = this->dirty_;
        this->settings_attempts_++;
        this->settings_step_ = SettingsStep::WRITTEN;
        this->write_settings_(AT_CMD_SETTINGS, this->sent_);
        return;
      }
      if (now - this->settings_ms_ < (this->settings_known_ ? AT_SETTINGS_INTERVAL_MS : AT_SETTINGS_FIRST_READ_MS))
        return;
      break;  // regular read
  }
  this->settings_ms_ = now;
  this->request_settings_air2d();
}

// Ventilation that was not started by us, e.g. before a reboot. With the settings entities
// the regular read delivers the level.
void Autoterm::check_fan_level_() {
  if (!this->fan_level_sync_ || this->settings_sync_ || this->phase_ != AutotermPhase::VENTILATION ||
      this->fan_level_ >= 0 || !this->tx_gap_() || millis() - this->settings_ms_ < AT_SETTINGS_FIRST_READ_MS)
    return;
  this->settings_ms_ = millis();
  this->request_settings_air2d();
  this->fan_level_read_ = true;
}

// Compare what the heater reports with what was written. Anything else than the written
// value is sent again a few times, then the value of the heater wins.
void Autoterm::finish_settings_write_(bool replied, bool power_valid) {
  this->settings_step_ = SettingsStep::IDLE;
  uint8_t failed = 0;
  for (uint8_t i = 0; i < SETTING_COUNT; i++) {
    const uint8_t bit = 1 << i;
    if (!(this->sent_mask_ & bit) || this->wanted_[i] != this->sent_[i])
      continue;  // not written, or changed again in the meantime
    if (replied && i == SETTING_POWER && !power_valid)
      this->known_[i] = this->sent_[i];  // cannot be read right now
    if (replied && this->known_[i] == this->sent_[i]) {
      this->dirty_ &= ~bit;
      if (i == SETTING_POWER)
        this->kept_power_ = this->sent_[i];
    } else {
      failed |= bit;
    }
  }
  if (failed != 0 && this->settings_attempts_ >= AT_SETTINGS_ATTEMPTS) {
    ESP_LOGW(TAG, "The heater did not accept the settings, showing its own values again");
    this->dirty_ &= ~failed;
  }
}

AutotermSettings Autoterm::effective_settings_() const {
  AutotermSettings s = this->known_;
  for (uint8_t i = 0; i < SETTING_COUNT; i++) {
    if (this->dirty_ & (1 << i))
      s[i] = this->wanted_[i];
  }
  return s;
}

void Autoterm::publish_settings_() {
  static const char *const MODE_NAMES[] = {"By T heater", "By T panel", "By T air", "By power"};
  const AutotermSettings s = this->effective_settings_();
  // With the regular read only changes are published, otherwise every reply.
  auto changed = [&](AutotermSetting i) {
    if (this->settings_sync_ && this->published_[i] == s[i])
      return false;
    this->published_[i] = s[i];
    return true;
  };
  const uint8_t mode = s[SETTING_MODE];
  if (this->air2d_mode_sel_ != nullptr && mode >= MODE_BY_HEATER_TEMP && mode <= MODE_POWER_LEVEL &&
      changed(SETTING_MODE))
    this->air2d_mode_sel_->publish_state(MODE_NAMES[mode - 1]);
  if (this->air2d_temp_number_ != nullptr && changed(SETTING_TEMPERATURE))
    this->air2d_temp_number_->publish_state(s[SETTING_TEMPERATURE]);
  if (this->air2d_vent_switch_ != nullptr && changed(SETTING_VENTILATION))
    this->air2d_vent_switch_->publish_state(s[SETTING_VENTILATION] != 0);
  if (this->air2d_power_number_ != nullptr && this->settings_known_ && changed(SETTING_POWER))
    this->air2d_power_number_->publish_state(s[SETTING_POWER]);
}

void Autoterm::change_setting(AutotermSetting setting, uint8_t value) {
  // The heater only takes all four values together, so none of them may be a guess.
  if (!this->settings_known_) {
    ESP_LOGW(TAG, "Setting ignored: the settings of the heater have not been read yet");
    return;
  }
  this->wanted_[setting] = value;
  this->dirty_ |= 1 << setting;
  this->settings_attempts_ = 0;
  this->start_settings_[setting] = value;  // in case a start is waiting
  this->publish_settings_();
}

void Autoterm::start_with_settings() {
  if (!this->require_model_(MODEL_AIR_2D, "start_with_settings"))
    return;
  if (!this->settings_known_) {
    ESP_LOGW(TAG, "Start ignored: the settings of the heater have not been read yet");
    return;
  }
  const AutotermSettings s = this->effective_settings_();
  this->start_heater(s[SETTING_MODE], s[SETTING_TEMPERATURE], s[SETTING_POWER], s[SETTING_VENTILATION]);
}

// Work time FF FF like the original panel.
void Autoterm::write_settings_(uint8_t cmd, const AutotermSettings &s) {
  const uint8_t stop_at_target = s[SETTING_VENTILATION] ? AT_STOP_AT_TARGET_ON : AT_STOP_AT_TARGET_OFF;
  uint8_t payload[6] = {0xFF, 0xFF, s[SETTING_MODE], s[SETTING_TEMPERATURE], stop_at_target, s[SETTING_POWER]};
  this->send_frame_(cmd, payload, sizeof(payload));
}

// A start or a complete set of settings replaces changes that are still waiting.
void Autoterm::note_settings_sent_(const AutotermSettings &s) {
  // In the temperature modes the power is only the level to begin with, not a new setting.
  if (s[SETTING_MODE] == MODE_POWER_LEVEL)
    this->kept_power_ = s[SETTING_POWER];
  else if (this->dirty_ & (1 << SETTING_POWER))
    this->kept_power_ = this->wanted_[SETTING_POWER];
  this->known_ = s;
  this->dirty_ = 0;
  this->settings_step_ = SettingsStep::IDLE;
  this->settings_ms_ = millis();
}

void Autoterm::handle_settings_5d_(const uint8_t *p, uint8_t len) {
  if (len < 9) {
    ESP_LOGW(TAG, "[5D] settings response too short (%u)", len);
    return;
  }
  if (this->flow5d_twait_p_ != nullptr)     this->flow5d_twait_p_->publish_state(p[0]);
  if (this->flow5d_warmup_ != nullptr)      this->flow5d_warmup_->publish_state(p[1] != 0);
  if (this->flow5d_twait_wu_ != nullptr)    this->flow5d_twait_wu_->publish_state(p[2]);
  if (this->flow5d_pump_wait_ != nullptr)   this->flow5d_pump_wait_->publish_state(p[3] != 0);
  if (this->flow5d_vehicle_temp_ != nullptr) this->flow5d_vehicle_temp_->publish_state(p[4]);
  if (this->flow5d_vehicle_en_ != nullptr)  this->flow5d_vehicle_en_->publish_state(p[5] != 0);
  if (this->flow5d_pump_engine_ != nullptr) this->flow5d_pump_engine_->publish_state(p[6] != 0);
  if (this->flow5d_pump_type_ != nullptr)   this->flow5d_pump_type_->publish_state(p[7] != 0);
  if (this->flow5d_sign_ch_ != nullptr)     this->flow5d_sign_ch_->publish_state(p[8] != 0);
  ESP_LOGD(TAG, "[5D] settings: twait_p=%u warmup=%u twait_wu=%u pump_wait=%u", p[0], p[1], p[2], p[3]);
}

void Autoterm::stop_heater() {
  this->start_after_stop_ = false;
  this->stop_pending_ = true;
  this->stop_attempts_ = 0;
  this->send_stop_();
}

void Autoterm::send_stop_() {
  this->stop_attempts_++;
  this->last_stop_ms_ = millis();
  this->send_frame_(AT_CMD_STOP, nullptr, 0);
}

void Autoterm::check_stop_() {
  if (!this->stop_pending_ || millis() - this->last_stop_ms_ < AT_STOP_RETRY_MS)
    return;
  this->send_stop_();
  if (this->stop_attempts_ % 10 == 0) {
    ESP_LOGW(TAG, "Stop not acknowledged after %u attempts, still trying", (unsigned) this->stop_attempts_);
  }
}

void Autoterm::start_heater(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation) {
  if (this->model_ == MODEL_FLOW_5D) {
    // Only one capture exists: panel "AA 03 02 00 01 00 28" (0x28 = 40).
    // Hypothesis: {00, target C}. Unverified, therefore opt-in only.
    if (!this->experimental_control_) {
      ESP_LOGW(TAG, "[5D] start ignored: control path undecoded, set experimental_control: true");
      return;
    }
    this->stop_pending_ = false;  // superseded by the new command
    uint8_t payload[2] = {0x00, temperature_c};
    this->send_frame_(AT_CMD_START, payload, sizeof(payload));
    ESP_LOGW(TAG, "[5D] EXPERIMENTAL start sent: 00 %02X (%u C)", temperature_c, temperature_c);
    return;
  }
  const AutotermSettings s{{mode, temperature_c, (uint8_t) (ventilation == AT_STOP_AT_TARGET_ON), power}};
  if (this->phase_ == AutotermPhase::VENTILATION || this->start_after_stop_) {
    ESP_LOGI(TAG, "Stopping the ventilation before the start");
    this->stop_heater();
    this->start_after_stop_ = true;
    this->standby_seen_ = false;
    this->start_request_ms_ = millis();
    this->start_settings_ = s;
    return;
  }
  this->send_start_(s);
}

void Autoterm::send_start_(const AutotermSettings &s) {
  this->stop_pending_ = false;  // superseded by the new command
  this->write_settings_(AT_CMD_START, s);
  this->note_settings_sent_(s);
  if (this->phase_ != AutotermPhase::NO_CONNECTION)
    this->phase_ = AutotermPhase::IGNITION;  // the status follows later
}

// A start that was requested while ventilating.
void Autoterm::check_start_() {
  if (!this->start_after_stop_)
    return;
  const uint32_t now = millis();
  if (this->standby_seen_ && now - this->standby_ms_ >= AT_START_SETTLE_MS) {
    this->start_after_stop_ = false;
    this->send_start_(this->start_settings_);
  } else if (now - this->start_request_ms_ >= AT_START_LIMIT_MS) {
    this->start_after_stop_ = false;
    ESP_LOGW(TAG, "Not started: the heater did not return to standby after the ventilation");
  }
}

void Autoterm::set_target_temperature(uint8_t temperature_c) {
  if (!this->require_model_(MODEL_AIR_2D, "set_target_temperature"))
    return;
  this->send_settings_air2d(MODE_BY_PANEL_TEMP, temperature_c, 5);
}

bool Autoterm::ventilate(uint8_t level) {
  if (!this->require_model_(MODEL_AIR_2D, "ventilate"))
    return false;
  if (this->phase_ != AutotermPhase::STANDBY && this->phase_ != AutotermPhase::VENTILATION) {
    ESP_LOGW(TAG, "Ventilation ignored: only possible from standby (now: %s)", phase_to_string_(this->phase_));
    return false;
  }
  this->stop_pending_ = false;  // superseded by the new command
  this->start_after_stop_ = false;
  uint8_t payload[4] = {0xFF, 0xFF, level, 0x0F};
  this->send_frame_(AT_CMD_VENTILATE, payload, sizeof(payload));
  // From now on the power byte of the settings is the fan level, the status follows later.
  this->phase_ = AutotermPhase::VENTILATION;
  this->fan_level_ = level;
  return true;
}

void Autoterm::report_panel_temperature(uint8_t temperature_c) {
  if (!this->require_model_(MODEL_AIR_2D, "report_panel_temperature"))
    return;
  uint8_t payload[1] = {temperature_c};
  this->send_frame_(AT_CMD_PANEL_TEMP, payload, sizeof(payload));
}

void Autoterm::send_settings_air2d(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation) {
  if (!this->require_model_(MODEL_AIR_2D, "send_settings_air2d"))
    return;
  const AutotermSettings s{{mode, temperature_c, (uint8_t) (ventilation == AT_STOP_AT_TARGET_ON), power}};
  if (this->start_after_stop_) {
    this->start_settings_ = s;  // the waiting start contains them
    return;
  }
  this->write_settings_(AT_CMD_SETTINGS, s);
  this->note_settings_sent_(s);
  ESP_LOGD(TAG, "[2D] settings: mode=0x%02X temp=%u power=%u vent=%u", mode, temperature_c, power, ventilation);
}

void Autoterm::send_settings_5d(uint8_t twait_p, uint8_t warmup_auto, uint8_t twait_wu,
                                 uint8_t pump_wait, uint8_t vehicle_en, uint8_t vehicle_temp,
                                 uint8_t pump_engine, uint8_t pump_type, uint8_t sign_ch) {
  if (!this->require_model_(MODEL_FLOW_5D, "send_settings_5d"))
    return;
  uint8_t payload[9] = {twait_p, warmup_auto, twait_wu, pump_wait, vehicle_temp,
                        vehicle_en, pump_engine, pump_type, sign_ch};
  this->send_frame_(AT_CMD_SETTINGS_5D, payload, sizeof(payload));
  ESP_LOGD(TAG, "[5D] settings: twait_p=%u warmup=%u twait_wu=%u pump_wait=%u",
           twait_p, warmup_auto, twait_wu, pump_wait);
}

void Autoterm::dump_config() {
  ESP_LOGCONFIG(TAG, "Autoterm (%s):",
                this->model_ == MODEL_FLOW_5D ? "Flow 5D / liquid" : "Air 2D");
  LOG_UPDATE_INTERVAL(this);
  if (this->model_ == MODEL_FLOW_5D) {
    ESP_LOGCONFIG(TAG, "  Experimental control: %s", YESNO(this->experimental_control_));
  }
  LOG_SENSOR("  ", "Panel temperature source", this->panel_temp_sensor_);
  LOG_SENSOR("  ", "Voltage", this->voltage_sensor_);
  LOG_SENSOR("  ", "Core temperature", this->core_temp_sensor_);
  LOG_SENSOR("  ", "Intake temperature", this->intake_temp_sensor_);
  LOG_SENSOR("  ", "Coolant temperature", this->coolant_temp_sensor_);
  LOG_SENSOR("  ", "Fan setpoint", this->fan_setpoint_sensor_);
  LOG_SENSOR("  ", "Fan actual", this->fan_actual_sensor_);
  LOG_SENSOR("  ", "Fuel pump", this->fuel_pump_sensor_);
  LOG_BINARY_SENSOR("  ", "Water pump", this->water_pump_binary_);
  LOG_TEXT_SENSOR("  ", "Run state", this->run_state_text_);
  LOG_BINARY_SENSOR("  ", "Running", this->running_binary_);
  LOG_BINARY_SENSOR("  ", "Connected", this->connected_binary_);
  LOG_TEXT_SENSOR("  ", "Error", this->error_text_);
  if (this->settings_sync_) {
    LOG_SELECT("  ", "Mode", this->air2d_mode_sel_);
    LOG_NUMBER("  ", "Target temperature", this->air2d_temp_number_);
    LOG_NUMBER("  ", "Power", this->air2d_power_number_);
    LOG_SWITCH("  ", "Stop at target", this->air2d_vent_switch_);
  }
}

}  // namespace autoterm
}  // namespace esphome
