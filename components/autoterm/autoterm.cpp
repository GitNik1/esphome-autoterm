#include "autoterm.h"
#include "esphome/core/log.h"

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
}

void Autoterm::update() {
  // Air 2D requires a 0x11 panel-temperature frame every cycle as keepalive.
  // Without it the heater gets stuck in Ignition and never transitions to Heating.
  if (this->model_ == MODEL_AIR_2D) {
    uint8_t panel_temp = (this->intake_temp_sensor_ != nullptr && this->intake_temp_sensor_->has_state())
                             ? (uint8_t) this->intake_temp_sensor_->state
                             : 20;
    this->report_panel_temperature(panel_temp);
  }
  this->request_status();
}

void Autoterm::loop() {
  while (this->available()) {
    uint8_t c;
    this->read_byte(&c);
    this->rx_buf_.push_back(c);
    if (this->rx_buf_.size() > 64)  // safety cap
      this->rx_buf_.erase(this->rx_buf_.begin());
  }
  this->parse_buffer_();
}

void Autoterm::parse_buffer_() {
  // Drop leading garbage until a preamble.
  while (!this->rx_buf_.empty() && this->rx_buf_.front() != AT_PREAMBLE)
    this->rx_buf_.erase(this->rx_buf_.begin());

  // Need at least header (5) + crc (2)
  while (this->rx_buf_.size() >= 7) {
    uint8_t len = this->rx_buf_[2];
    uint8_t frame_len = 5 + len + 2;  // AA SRC LEN 00 CMD + payload + crc
    if (this->rx_buf_.size() < frame_len)
      return;  // wait for more bytes

    uint16_t calc = crc16_(this->rx_buf_.data(), frame_len - 2);
    uint8_t crc_hi = this->rx_buf_[frame_len - 2];
    uint8_t crc_lo = this->rx_buf_[frame_len - 1];
    if (((calc >> 8) & 0xFF) == crc_hi && (calc & 0xFF) == crc_lo) {
      this->handle_frame_(this->rx_buf_.data(), frame_len);
      this->rx_buf_.erase(this->rx_buf_.begin(), this->rx_buf_.begin() + frame_len);
    } else {
      // Bad CRC: drop the preamble and resync.
      ESP_LOGW(TAG, "CRC mismatch (calc=%04X), resyncing", calc);
      this->rx_buf_.erase(this->rx_buf_.begin());
      while (!this->rx_buf_.empty() && this->rx_buf_.front() != AT_PREAMBLE)
        this->rx_buf_.erase(this->rx_buf_.begin());
    }
  }
}

void Autoterm::handle_frame_(const uint8_t *frame, uint8_t frame_len) {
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
    case AT_CMD_SETTINGS:
      this->handle_settings_2d_(payload, len);
      break;
    case AT_CMD_SETTINGS_5D:
      this->handle_settings_5d_(payload, len);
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

// 2D (air) 19-byte payload. Indices verified against PROTOCOL.md captures.
void Autoterm::handle_status_2d_(const uint8_t *p, uint8_t len) {
  if (len < 19) {
    ESP_LOGW(TAG, "2D status frame too short (%u)", len);
    return;
  }
  uint8_t p0 = p[0];
  float voltage = p[6] * 0.1f;
  float core_temp = (float) p[8];
  uint8_t fan_set = p[11];
  uint8_t fan_act = p[12];
  float fuel_hz = p[14] * 0.01f;
  float intake = (float) (int8_t) p[3];   // intake air
  float external = (float) (int8_t) p[4]; // external / output air

  if (this->voltage_sensor_ != nullptr) this->voltage_sensor_->publish_state(voltage);
  if (this->core_temp_sensor_ != nullptr) this->core_temp_sensor_->publish_state(core_temp);
  if (this->intake_temp_sensor_ != nullptr) this->intake_temp_sensor_->publish_state(intake);
  if (this->external_temp_sensor_ != nullptr) this->external_temp_sensor_->publish_state(external);
  if (this->fan_setpoint_sensor_ != nullptr) this->fan_setpoint_sensor_->publish_state(fan_set);
  if (this->fan_actual_sensor_ != nullptr) this->fan_actual_sensor_->publish_state(fan_act);
  if (this->fuel_pump_sensor_ != nullptr) this->fuel_pump_sensor_->publish_state(fuel_hz);
  if (this->run_state_text_ != nullptr) this->run_state_text_->publish_state(run_state_to_string_(p0));
  if (this->running_binary_ != nullptr) this->running_binary_->publish_state(p0 == 0x01 || p0 == 0x02);

  ESP_LOGD(TAG, "[2D] mode=%u V=%.1f core=%.0f intake=%.0f ext=%.0f fan=%u/%u pump=%.2fHz",
           p0, voltage, core_temp, intake, external, fan_act, fan_set, fuel_hz);
}

// Flow 5D (liquid) 18-byte payload. Byte map VERIFIED against real 2400-baud
// captures (water = 27 C -> byte 4; 12.2 V -> bytes 5/6). See PROTOCOL_5D.md.
//   p0   major state (0=standby, 2=ignition)   p2  error code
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
  uint8_t p0 = p[0];
  float coolant = (float) (int8_t) p[4];                  // verified = water temp
  float voltage = ((p[5] << 8) | p[6]) * 0.1f;            // uint16 BE / 10
  float temp3 = (float) (int8_t) p[3];                    // ~28 C (tentative)
  float core_temp = (float) (int8_t) p[7];                // ~26 C, likely heat-exchanger
  bool glow = p[12] != 0x00;

  if (this->voltage_sensor_ != nullptr) this->voltage_sensor_->publish_state(voltage);
  if (this->coolant_temp_sensor_ != nullptr) this->coolant_temp_sensor_->publish_state(coolant);
  if (this->intake_temp_sensor_ != nullptr) this->intake_temp_sensor_->publish_state(temp3);
  if (this->core_temp_sensor_ != nullptr) this->core_temp_sensor_->publish_state(core_temp);
  if (this->run_state_text_ != nullptr) this->run_state_text_->publish_state(run_state_to_string_(p0));
  if (this->running_binary_ != nullptr) this->running_binary_->publish_state(p0 != 0x00);

  ESP_LOGD(TAG, "[5D] state=%u V=%.1f coolant=%.0f t3=%.0f core=%.0f glow=%u",
           p0, voltage, coolant, temp3, core_temp, glow);
}

const char *Autoterm::run_state_to_string_(uint8_t p0) {
  switch (p0) {
    case 0x00:
      return "Standby";
    case 0x01:
      return "Ignition";
    case 0x02:
      return "Heating";
    case 0x03:
      return "Shutdown / Ventilation";
    case 0x04:
      return "Cooldown";
    default:
      return "Unknown";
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
  this->write_array(f);
  ESP_LOGV(TAG, "TX cmd 0x%02X (len %u)", cmd, len);
}

void Autoterm::request_status() { this->send_frame_(AT_CMD_STATUS, nullptr, 0); }

void Autoterm::request_settings_air2d() { this->send_frame_(AT_CMD_SETTINGS, nullptr, 0); }

void Autoterm::request_settings_5d() { this->send_frame_(AT_CMD_SETTINGS_5D, nullptr, 0); }

void Autoterm::handle_settings_2d_(const uint8_t *p, uint8_t len) {
  if (len < 6) {
    ESP_LOGW(TAG, "[2D] settings response too short (%u)", len);
    return;
  }
  // payload: FF FF mode temp ventilation power
  uint8_t mode = p[2];
  uint8_t temp = p[3];
  uint8_t vent = p[4];
  uint8_t power = p[5];

  if (this->air2d_mode_sel_ != nullptr) {
    const char *s = "By power";
    if (mode == MODE_BY_HEATER_TEMP) s = "By T heater";
    else if (mode == MODE_BY_PANEL_TEMP) s = "By T panel";
    else if (mode == MODE_BY_AIR_TEMP) s = "By T air";
    this->air2d_mode_sel_->publish_state(s);
  }
  if (this->air2d_temp_number_ != nullptr)  this->air2d_temp_number_->publish_state(temp);
  if (this->air2d_power_number_ != nullptr) this->air2d_power_number_->publish_state(power);
  if (this->air2d_vent_switch_ != nullptr)  this->air2d_vent_switch_->publish_state(vent != 0);
  ESP_LOGD(TAG, "[2D] settings: mode=0x%02X temp=%u power=%u vent=%u", mode, temp, power, vent);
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

void Autoterm::stop_heater() { this->send_frame_(AT_CMD_STOP, nullptr, 0); }

void Autoterm::start_heater(uint8_t mode, uint8_t temperature_c, uint8_t power) {
  uint8_t payload[6] = {0xFF, 0xFF, mode, temperature_c, 0x00, power};
  this->send_frame_(AT_CMD_START, payload, sizeof(payload));
}

void Autoterm::set_target_temperature(uint8_t temperature_c) {
  uint8_t payload[6] = {0xFF, 0xFF, MODE_BY_PANEL_TEMP, temperature_c, 0x00, 0x05};
  this->send_frame_(AT_CMD_SETTINGS, payload, sizeof(payload));
}

void Autoterm::ventilate(uint8_t level) {
  uint8_t payload[4] = {0xFF, 0xFF, level, 0x0F};
  this->send_frame_(AT_CMD_VENTILATE, payload, sizeof(payload));
}

void Autoterm::report_panel_temperature(uint8_t temperature_c) {
  uint8_t payload[1] = {temperature_c};
  this->send_frame_(AT_CMD_PANEL_TEMP, payload, sizeof(payload));
}

void Autoterm::send_settings_air2d(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation) {
  uint8_t payload[6] = {0xFF, 0xFF, mode, temperature_c, ventilation, power};
  this->send_frame_(AT_CMD_SETTINGS, payload, sizeof(payload));
  ESP_LOGD(TAG, "[2D] settings: mode=0x%02X temp=%u power=%u vent=%u", mode, temperature_c, power, ventilation);
}

void Autoterm::send_settings_5d(uint8_t twait_p, uint8_t warmup_auto, uint8_t twait_wu,
                                 uint8_t pump_wait, uint8_t vehicle_en, uint8_t vehicle_temp,
                                 uint8_t pump_engine, uint8_t pump_type, uint8_t sign_ch) {
  uint8_t payload[9] = {twait_p, warmup_auto, twait_wu, pump_wait, vehicle_temp,
                        vehicle_en, pump_engine, pump_type, sign_ch};
  this->send_frame_(AT_CMD_SETTINGS_5D, payload, sizeof(payload));
  ESP_LOGD(TAG, "[5D] settings: twait_p=%u warmup=%u twait_wu=%u pump_wait=%u",
           twait_p, warmup_auto, twait_wu, pump_wait);
}

void Autoterm::dump_config() {
  ESP_LOGCONFIG(TAG, "Autoterm (%s):",
                this->model_ == MODEL_FLOW_5D ? "Flow 5D / liquid" : "Air 2D");
  // Air 2D bus = 9600 baud, Flow 5D bus = 2400 baud (verified).
  this->check_uart_settings(this->model_ == MODEL_FLOW_5D ? 2400 : 9600);
  LOG_SENSOR("  ", "Voltage", this->voltage_sensor_);
  LOG_SENSOR("  ", "Core temperature", this->core_temp_sensor_);
  LOG_SENSOR("  ", "Intake temperature", this->intake_temp_sensor_);
  LOG_SENSOR("  ", "External temperature", this->external_temp_sensor_);
  LOG_SENSOR("  ", "Coolant temperature", this->coolant_temp_sensor_);
  LOG_SENSOR("  ", "Fan setpoint", this->fan_setpoint_sensor_);
  LOG_SENSOR("  ", "Fan actual", this->fan_actual_sensor_);
  LOG_SENSOR("  ", "Fuel pump", this->fuel_pump_sensor_);
  LOG_BINARY_SENSOR("  ", "Water pump", this->water_pump_binary_);
  LOG_TEXT_SENSOR("  ", "Run state", this->run_state_text_);
  LOG_BINARY_SENSOR("  ", "Running", this->running_binary_);
}

#ifdef AUTOTERM_AS_CLIMATE
void AutotermClimate::control(const climate::ClimateCall &call) {
  if (call.get_mode()) {
    auto mode = *call.get_mode();
    if (mode == climate::CLIMATE_MODE_HEAT) {
      this->autoterm_->start_heater(MODE_BY_HEATER_TEMP, 40, 5);
      this->mode = climate::CLIMATE_MODE_HEAT;
    } else if (mode == climate::CLIMATE_MODE_OFF) {
      this->autoterm_->stop_heater();
      this->mode = climate::CLIMATE_MODE_OFF;
    }
  }
  this->publish_state();
}

climate::ClimateTraits AutotermClimate::traits() {
  auto traits = climate::ClimateTraits();
  traits.set_supports_heat_mode(true);
  traits.set_supports_off_mode(true);
  traits.set_min_temperature(20.0f);
  traits.set_max_temperature(60.0f);
  traits.set_temperature_step(1.0f);
  return traits;
}
#endif

}  // namespace autoterm
}  // namespace esphome
