#pragma once

#include "esphome/core/component.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"

#include <vector>

namespace esphome {
namespace autoterm {

// Frame layout:  AA | SRC | LEN | 00 | CMD | PAYLOAD[LEN] | CRC_HI | CRC_LO
static const uint8_t AT_PREAMBLE = 0xAA;
static const uint8_t AT_SRC_PANEL = 0x03;   // panel -> heater (we emulate this)
static const uint8_t AT_SRC_HEATER = 0x04;  // heater -> panel (responses)

// Command IDs
static const uint8_t AT_CMD_START = 0x01;
static const uint8_t AT_CMD_SETTINGS = 0x02;
static const uint8_t AT_CMD_STOP = 0x03;
static const uint8_t AT_CMD_STATUS = 0x0F;
static const uint8_t AT_CMD_PANEL_TEMP = 0x11;
static const uint8_t AT_CMD_VENTILATE = 0x23;

// Settings mode byte (payload[2] of START / SETTINGS)
enum AutotermMode : uint8_t {
  MODE_BY_HEATER_TEMP = 0x01,
  MODE_BY_PANEL_TEMP = 0x02,
  MODE_BY_AIR_TEMP = 0x03,
  MODE_POWER_LEVEL = 0x04,
};

class Autoterm : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void update() override;  // polls the heater (sends 0x0F)
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_voltage_sensor(sensor::Sensor *s) { this->voltage_sensor_ = s; }
  void set_core_temperature_sensor(sensor::Sensor *s) { this->core_temp_sensor_ = s; }
  void set_fan_setpoint_sensor(sensor::Sensor *s) { this->fan_setpoint_sensor_ = s; }
  void set_fan_actual_sensor(sensor::Sensor *s) { this->fan_actual_sensor_ = s; }
  void set_fuel_pump_sensor(sensor::Sensor *s) { this->fuel_pump_sensor_ = s; }
  void set_run_state_text_sensor(text_sensor::TextSensor *s) { this->run_state_text_ = s; }
  void set_running_binary_sensor(binary_sensor::BinarySensor *s) { this->running_binary_ = s; }

  // High-level control (call from automations / climate)
  void request_status();
  void start_heater(uint8_t mode, uint8_t temperature_c, uint8_t power);
  void stop_heater();
  void set_target_temperature(uint8_t temperature_c);
  void ventilate(uint8_t level);  // 0..9 fan step (0 = off via stop_heater)
  void report_panel_temperature(uint8_t temperature_c);

 protected:
  static uint16_t crc16_(const uint8_t *data, uint8_t len);
  void send_frame_(uint8_t cmd, const uint8_t *payload, uint8_t len);
  void parse_buffer_();
  void handle_frame_(const uint8_t *frame, uint8_t frame_len);
  void handle_status_(const uint8_t *p, uint8_t len);
  static const char *run_state_to_string_(uint8_t p0);

  std::vector<uint8_t> rx_buf_;

  sensor::Sensor *voltage_sensor_{nullptr};
  sensor::Sensor *core_temp_sensor_{nullptr};
  sensor::Sensor *fan_setpoint_sensor_{nullptr};
  sensor::Sensor *fan_actual_sensor_{nullptr};
  sensor::Sensor *fuel_pump_sensor_{nullptr};
  text_sensor::TextSensor *run_state_text_{nullptr};
  binary_sensor::BinarySensor *running_binary_{nullptr};
};

}  // namespace autoterm
}  // namespace esphome
