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

void Autoterm::setup() { ESP_LOGCONFIG(TAG, "Setting up Autoterm 2D..."); }

void Autoterm::update() {
  // We act as the panel: poll the heater once per interval.
  // A full panel emulation would also cycle 0x11 (panel temp) + 0x02 here.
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
    default:
      ESP_LOGV(TAG, "Unhandled cmd 0x%02X (len %u)", cmd, len);
      break;
  }
}

// ---------------------------------------------------------------------------
// 0x0F status payload (19 bytes). Indices per PROTOCOL_2D_bytemap.md.
// ---------------------------------------------------------------------------
void Autoterm::handle_status_(const uint8_t *p, uint8_t len) {
  if (len < 19) {
    ESP_LOGW(TAG, "Status frame too short (%u)", len);
    return;
  }

  uint8_t p0 = p[0];          // main mode
  float voltage = p[6] * 0.1f;     // P6  battery voltage
  float core_temp = (float) p[8];  // P8  heat-exchanger temp
  uint8_t fan_set = p[11];         // P11 combustion fan setpoint
  uint8_t fan_act = p[12];         // P12 combustion fan actual
  float fuel_hz = p[14] * 0.01f;   // P14 fuel pump frequency

  if (this->voltage_sensor_ != nullptr)
    this->voltage_sensor_->publish_state(voltage);
  if (this->core_temp_sensor_ != nullptr)
    this->core_temp_sensor_->publish_state(core_temp);
  if (this->fan_setpoint_sensor_ != nullptr)
    this->fan_setpoint_sensor_->publish_state(fan_set);
  if (this->fan_actual_sensor_ != nullptr)
    this->fan_actual_sensor_->publish_state(fan_act);
  if (this->fuel_pump_sensor_ != nullptr)
    this->fuel_pump_sensor_->publish_state(fuel_hz);
  if (this->run_state_text_ != nullptr)
    this->run_state_text_->publish_state(run_state_to_string_(p0));
  if (this->running_binary_ != nullptr)
    this->running_binary_->publish_state(p0 == 0x01 || p0 == 0x02);

  ESP_LOGD(TAG, "mode=%u V=%.1f core=%.0f fan=%u/%u pump=%.2fHz", p0, voltage,
           core_temp, fan_act, fan_set, fuel_hz);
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

void Autoterm::dump_config() {
  ESP_LOGCONFIG(TAG, "Autoterm 2D:");
  this->check_uart_settings(9600);
  LOG_SENSOR("  ", "Voltage", this->voltage_sensor_);
  LOG_SENSOR("  ", "Core temperature", this->core_temp_sensor_);
  LOG_SENSOR("  ", "Fan setpoint", this->fan_setpoint_sensor_);
  LOG_SENSOR("  ", "Fan actual", this->fan_actual_sensor_);
  LOG_SENSOR("  ", "Fuel pump", this->fuel_pump_sensor_);
  LOG_TEXT_SENSOR("  ", "Run state", this->run_state_text_);
  LOG_BINARY_SENSOR("  ", "Running", this->running_binary_);
}

}  // namespace autoterm
}  // namespace esphome
