#pragma once

#include "esphome/core/component.h"
#include "esphome/core/helpers.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/number/number.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/select/select.h"

#include <cmath>
#include <functional>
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
static const uint8_t AT_CMD_SETTINGS_5D = 0x20;  // Flow 5D settings (9-byte payload)

// Settings mode byte (payload[2] of START / SETTINGS)
enum AutotermMode : uint8_t {
  MODE_BY_HEATER_TEMP = 0x01,
  MODE_BY_PANEL_TEMP = 0x02,
  MODE_BY_AIR_TEMP = 0x03,
  MODE_POWER_LEVEL = 0x04,
};

// Heater family. The transport (frame/CRC/commands) is identical; only the
// interpretation of a few status bytes differs. See PROTOCOL_5D.md.
//   AIR_2D  : air heater  -> byte3 = intake air, byte4 = external/output air
//   AIR_2D  : air heater    -> P0 main state, P9 operating state (8 = ventilation)
//   FLOW_5D : liquid heater -> p0 main state, p4 coolant/water temperature
enum AutotermModel : uint8_t {
  MODEL_AIR_2D = 0,
  MODEL_FLOW_5D = 1,
};

// Main state byte (status payload p0), shared by both families.
enum AutotermRunState : uint8_t {
  RUN_STATE_STANDBY = 0x00,
  RUN_STATE_IGNITION = 0x01,
  RUN_STATE_HEATING = 0x02,
  RUN_STATE_SHUTDOWN = 0x03,  // shutdown or ventilation (2D: see op_state 8)
  RUN_STATE_COOLDOWN = 0x04,
};

// Air 2D operating state (status payload P9).
static const uint8_t AT_2D_OP_VENTILATION = 0x08;

// Decoded status, handed to listeners (climate) after every 0x0F response.
struct AutotermStatus {
  uint8_t run_state;  // p0
  uint8_t op_state;   // 2D: P9, 5D: 0
  float coolant;      // 5D: p4 (verified), 2D: NAN
};

class Autoterm : public PollingComponent, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void update() override;  // polls the heater (sends 0x0F)
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_model(AutotermModel model) { this->model_ = model; }

  void set_voltage_sensor(sensor::Sensor *s) { this->voltage_sensor_ = s; }
  void set_core_temperature_sensor(sensor::Sensor *s) { this->core_temp_sensor_ = s; }
  void set_intake_temperature_sensor(sensor::Sensor *s) { this->intake_temp_sensor_ = s; }
  void set_coolant_temperature_sensor(sensor::Sensor *s) { this->coolant_temp_sensor_ = s; }
  void set_fan_setpoint_sensor(sensor::Sensor *s) { this->fan_setpoint_sensor_ = s; }
  void set_fan_actual_sensor(sensor::Sensor *s) { this->fan_actual_sensor_ = s; }
  void set_fuel_pump_sensor(sensor::Sensor *s) { this->fuel_pump_sensor_ = s; }
  void set_water_pump_binary_sensor(binary_sensor::BinarySensor *s) { this->water_pump_binary_ = s; }
  void set_run_state_text_sensor(text_sensor::TextSensor *s) { this->run_state_text_ = s; }
  void set_running_binary_sensor(binary_sensor::BinarySensor *s) { this->running_binary_ = s; }
  // Temperature reported to the heater in the 0x11 keepalive (Air 2D, mode "By T panel").
  void set_panel_temperature_sensor(sensor::Sensor *s) { this->panel_temp_sensor_ = s; }
  // Flow 5D: allow the undecoded 2-byte start command (see PROTOCOL_5D.md).
  void set_experimental_control(bool v) { this->experimental_control_ = v; }

  AutotermModel get_model() const { return this->model_; }
  bool get_experimental_control() const { return this->experimental_control_; }
  sensor::Sensor *get_panel_temperature_sensor() const { return this->panel_temp_sensor_; }
  void add_on_status_callback(std::function<void(const AutotermStatus &)> &&cb) {
    this->status_callback_.add(std::move(cb));
  }

  // High-level control (call from automations / climate)
  void request_status();
  // Air 2D: 6-byte start {FF FF mode temp 00 power}.
  // Flow 5D: EXPERIMENTAL 2-byte start {00 temp}, only with experimental_control
  //          (mode and power are ignored).
  void start_heater(uint8_t mode, uint8_t temperature_c, uint8_t power);
  void stop_heater();
  void set_target_temperature(uint8_t temperature_c);
  void ventilate(uint8_t level);  // 0..9 fan step (0 = off via stop_heater)
  void report_panel_temperature(uint8_t temperature_c);

  // Poll current settings from heater (heater echoes stored values)
  void request_settings_air2d();  // sends CMD 0x02 len=0; response updates entities
  void request_settings_5d();     // sends CMD 0x20 len=0; response updates entities

  // Register UI entities for settings readback (call from on_boot lambda in YAML)
  void set_air2d_mode_sel(select::Select *s)      { this->air2d_mode_sel_ = s; }
  void set_air2d_temp_number(number::Number *n)   { this->air2d_temp_number_ = n; }
  void set_air2d_power_number(number::Number *n)  { this->air2d_power_number_ = n; }
  void set_air2d_vent_switch(switch_::Switch *s)  { this->air2d_vent_switch_ = s; }

  void set_5d_twait_p_number(number::Number *n)      { this->flow5d_twait_p_ = n; }
  void set_5d_warmup_switch(switch_::Switch *s)      { this->flow5d_warmup_ = s; }
  void set_5d_twait_wu_number(number::Number *n)     { this->flow5d_twait_wu_ = n; }
  void set_5d_pump_wait_switch(switch_::Switch *s)   { this->flow5d_pump_wait_ = s; }
  void set_5d_vehicle_en_switch(switch_::Switch *s)  { this->flow5d_vehicle_en_ = s; }
  void set_5d_vehicle_temp_number(number::Number *n) { this->flow5d_vehicle_temp_ = n; }
  void set_5d_pump_engine_switch(switch_::Switch *s) { this->flow5d_pump_engine_ = s; }
  void set_5d_pump_type_switch(switch_::Switch *s)   { this->flow5d_pump_type_ = s; }
  void set_5d_sign_ch_switch(switch_::Switch *s)     { this->flow5d_sign_ch_ = s; }

  // Settings commands (sent when user changes settings; heater stores them persistently)
  // Air 2D: CMD 0x02, payload {FF FF mode temp ventilation power}
  // ventilation: 0=off (modulating, stays lit), 1=on (cycling, shuts off at setpoint)
  // Byte[4]=ventilation is confirmed unused in all captures; position derived from manual.
  void send_settings_air2d(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation = 0);
  // Flow 5D: CMD 0x20, 9-byte payload (see PROTOCOL_5D.md / sniffer analysis)
  void send_settings_5d(uint8_t twait_p, uint8_t warmup_auto, uint8_t twait_wu,
                        uint8_t pump_wait, uint8_t vehicle_en, uint8_t vehicle_temp,
                        uint8_t pump_engine, uint8_t pump_type, uint8_t sign_ch);

 protected:
  static uint16_t crc16_(const uint8_t *data, uint8_t len);
  void send_frame_(uint8_t cmd, const uint8_t *payload, uint8_t len);
  void parse_buffer_();
  void handle_frame_(const uint8_t *frame, uint8_t frame_len);
  void handle_status_(const uint8_t *p, uint8_t len);
  void handle_status_2d_(const uint8_t *p, uint8_t len);
  void handle_status_5d_(const uint8_t *p, uint8_t len);
  void handle_settings_2d_(const uint8_t *p, uint8_t len);
  void handle_settings_5d_(const uint8_t *p, uint8_t len);
  static const char *run_state_to_string_(uint8_t p0);
  bool require_model_(AutotermModel model, const char *what);

  std::vector<uint8_t> rx_buf_;
  AutotermModel model_{MODEL_AIR_2D};

  sensor::Sensor *voltage_sensor_{nullptr};
  sensor::Sensor *core_temp_sensor_{nullptr};
  sensor::Sensor *intake_temp_sensor_{nullptr};
  sensor::Sensor *coolant_temp_sensor_{nullptr};
  sensor::Sensor *fan_setpoint_sensor_{nullptr};
  sensor::Sensor *fan_actual_sensor_{nullptr};
  sensor::Sensor *fuel_pump_sensor_{nullptr};
  binary_sensor::BinarySensor *water_pump_binary_{nullptr};
  text_sensor::TextSensor *run_state_text_{nullptr};
  binary_sensor::BinarySensor *running_binary_{nullptr};
  sensor::Sensor *panel_temp_sensor_{nullptr};
  bool experimental_control_{false};
  CallbackManager<void(const AutotermStatus &)> status_callback_;

  // Air 2D settings entities (registered at boot via set_* methods)
  select::Select *air2d_mode_sel_{nullptr};
  number::Number *air2d_temp_number_{nullptr};
  number::Number *air2d_power_number_{nullptr};
  switch_::Switch *air2d_vent_switch_{nullptr};

  // Flow 5D settings entities
  number::Number *flow5d_twait_p_{nullptr};
  switch_::Switch *flow5d_warmup_{nullptr};
  number::Number *flow5d_twait_wu_{nullptr};
  switch_::Switch *flow5d_pump_wait_{nullptr};
  switch_::Switch *flow5d_vehicle_en_{nullptr};
  number::Number *flow5d_vehicle_temp_{nullptr};
  switch_::Switch *flow5d_pump_engine_{nullptr};
  switch_::Switch *flow5d_pump_type_{nullptr};
  switch_::Switch *flow5d_sign_ch_{nullptr};
};

}  // namespace autoterm
}  // namespace esphome
