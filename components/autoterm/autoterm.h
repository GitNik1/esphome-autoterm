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

#include <array>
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

// Air 2D settings, in payload order (bytes 2-5 of START and SETTINGS).
enum AutotermSetting : uint8_t {
  SETTING_MODE,
  SETTING_TEMPERATURE,
  SETTING_VENTILATION,  // stop at target: 0 = reduce the power, 1 = stop burning
  SETTING_POWER,
  SETTING_COUNT,
};
using AutotermSettings = std::array<uint8_t, SETTING_COUNT>;
// The same setting in a frame. 0 means "not set": an Air 2D that has stored 1 keeps it when
// 0 is written, so off needs its own value.
static const uint8_t AT_STOP_AT_TARGET_ON = 0x01;
static const uint8_t AT_STOP_AT_TARGET_OFF = 0x02;

// Longest payload that is still accepted as a frame (the real ones are <= 19 bytes).
// A bigger LEN byte is noise and must not make the parser wait or overflow.
static const uint8_t AT_MAX_PAYLOAD = 57;
static const uint8_t AT_FRAME_OVERHEAD = 7;  // AA SRC LEN 00 CMD + CRC_HI CRC_LO
static const uint8_t AT_RX_BUFFER = AT_MAX_PAYLOAD + AT_FRAME_OVERHEAD;

// A stop is repeated until the heater acknowledges it.
static const uint32_t AT_STOP_RETRY_MS = 1000;
// Start while ventilating: an Air 2D acknowledges it but keeps ventilating. It is stopped first
// and started once it has reported standby for the settle time (the fan runs out meanwhile). If
// that takes longer than the limit the start is dropped, so that it cannot ignite much later.
static const uint32_t AT_START_SETTLE_MS = 2000;
static const uint32_t AT_START_LIMIT_MS = 15000;
// No status reply for this long (at least 5 poll intervals) = connection lost.
static const uint32_t AT_LINK_TIMEOUT_MS = 10000;

// Settings entities: read interval, also the retry while nothing is known yet.
static const uint32_t AT_SETTINGS_INTERVAL_MS = 10000;
static const uint32_t AT_SETTINGS_FIRST_READ_MS = 2000;
static const uint32_t AT_SETTINGS_REPLY_MS = 1000;
static const uint8_t AT_SETTINGS_ATTEMPTS = 3;
// The heater handles one request at a time: a request right behind another one is ignored
// (seen on an Air 2D), so all our frames keep this distance.
static const uint32_t AT_TX_GAP_MS = 300;

// Heater family. The transport (frame/CRC) is identical, the status layout and
// the start/settings payloads differ. See PROTOCOL.md and PROTOCOL_5D.md.
enum AutotermModel : uint8_t {
  MODEL_AIR_2D = 0,
  MODEL_FLOW_5D = 1,
};

// Status payload p0 (major state) and p1 (minor state), shared by both families.
// The major state alone is ambiguous: 3 is regular heating, stopping and ventilation.
static const uint8_t AT_STATE_STANDBY = 0x00;
static const uint8_t AT_STATE_PURGE = 0x01;
static const uint8_t AT_STATE_IGNITION = 0x02;
static const uint8_t AT_STATE_RUNNING = 0x03;
static const uint8_t AT_STATE_COOLDOWN = 0x04;
static const uint8_t AT_MINOR_RAMP_UP = 0x04;      // 2.4: flame burning, power rising
static const uint8_t AT_MINOR_STOPPING = 0x04;     // 3.4
static const uint8_t AT_MINOR_VENTILATION = 0x23;  // 3.35 = CMD 0x23

// Air 2D operating state (status payload P9).
static const uint8_t AT_2D_OP_PURGE = 0x06;  // also while waiting, then with the fan off
static const uint8_t AT_2D_OP_VENTILATION = 0x08;

// What the heater is doing, decoded from major and minor state.
enum class AutotermPhase : uint8_t {
  STANDBY,
  IGNITION,     // purge, glow plug, ignition
  WAITING,      // Air 2D: started, but warm enough. Ignites by itself when heat is needed
  HEATING,      // flame burning: ramp-up and regular operation
  SHUTDOWN,     // stopping
  VENTILATION,  // fan only
  COOLDOWN,
  UNKNOWN,
  NO_CONNECTION,  // the heater stopped answering, nothing is known about it
};

// Decoded status, handed to listeners (climate) after every 0x0F response and once
// when the connection is lost.
struct AutotermStatus {
  AutotermPhase phase;
  float coolant;  // 5D: p4 (verified), 2D: NAN
  float intake;   // 2D: P3, sensor of the heater itself, 5D: NAN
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
  void set_connected_binary_sensor(binary_sensor::BinarySensor *s) { this->connected_binary_ = s; }
  void set_error_text_sensor(text_sensor::TextSensor *s) { this->error_text_ = s; }
  // Temperature reported to the heater in the 0x11 keepalive (Air 2D, mode "By T panel").
  void set_panel_temperature_sensor(sensor::Sensor *s) { this->panel_temp_sensor_ = s; }
  // Flow 5D: allow the undecoded 2-byte start command (see PROTOCOL_5D.md).
  void set_experimental_control(bool v) { this->experimental_control_ = v; }

  static AutotermPhase decode_phase(uint8_t major, uint8_t minor);

  AutotermModel get_model() const { return this->model_; }
  bool get_experimental_control() const { return this->experimental_control_; }
  sensor::Sensor *get_panel_temperature_sensor() const { return this->panel_temp_sensor_; }
  AutotermPhase get_phase() const { return this->phase_; }
  int get_fan_level() const { return this->fan_level_; }  // while ventilating, -1 = not known
  // Used by the fan platform: read the level if ventilation was already running at boot.
  void set_fan_level_sync(bool v) { this->fan_level_sync_ = v; }
  void add_on_status_callback(std::function<void(const AutotermStatus &)> &&cb) {
    this->status_callback_.add(std::move(cb));
  }

  // High-level control (call from automations / climate)
  void request_status();
  // Air 2D: 6-byte start {FF FF mode temp ventilation power}. While ventilating the heater is
  //         stopped first and started a few seconds later, see start_is_waiting().
  // Flow 5D: EXPERIMENTAL 2-byte start {00 temp}, only with experimental_control
  //          (mode and power are ignored).
  void start_heater(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation = 0);
  // The start waits until the ventilation has ended. stop_heater() or ventilate() cancel it.
  bool start_is_waiting() const { return this->start_after_stop_; }
  // Repeated every second until the heater acknowledges it.
  void stop_heater();
  void set_target_temperature(uint8_t temperature_c);
  // Fan level 0..9, off with stop_heater(). Only from standby or while ventilating: how the
  // heater reacts to it with a burning flame is unknown. Returns false if it was refused.
  bool ventilate(uint8_t level);
  void report_panel_temperature(uint8_t temperature_c);

  // Air 2D, used by the select, number, switch and button platforms.
  // Sync: read the settings regularly and write changes until the heater confirms them.
  void set_settings_sync(bool v) { this->settings_sync_ = v; }
  void change_setting(AutotermSetting setting, uint8_t value);
  void start_with_settings();

  // Poll current settings from heater (heater echoes stored values)
  void request_settings_air2d();  // sends CMD 0x02 len=0; response updates entities
  void request_settings_5d();     // sends CMD 0x20 len=0; response updates entities

  // Register UI entities for settings readback (the platforms do this, own template
  // entities can be registered from an on_boot lambda)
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
  // ventilation: 1 = on (cycling, shuts off at setpoint), else off (modulating, stays lit).
  void send_settings_air2d(uint8_t mode, uint8_t temperature_c, uint8_t power, uint8_t ventilation = 0);
  // Flow 5D: CMD 0x20, 9-byte payload (see PROTOCOL_5D.md / sniffer analysis)
  void send_settings_5d(uint8_t twait_p, uint8_t warmup_auto, uint8_t twait_wu,
                        uint8_t pump_wait, uint8_t vehicle_en, uint8_t vehicle_temp,
                        uint8_t pump_engine, uint8_t pump_type, uint8_t sign_ch);

 protected:
  static uint16_t crc16_(const uint8_t *data, uint8_t len);
  void send_frame_(uint8_t cmd, const uint8_t *payload, uint8_t len);
  void send_next_();
  bool start_waiting_() const;
  void parse_buffer_();
  void resync_();
  void handle_frame_(const uint8_t *frame);
  void handle_status_(const uint8_t *p, uint8_t len);
  void handle_status_2d_(const uint8_t *p, uint8_t len);
  void handle_status_5d_(const uint8_t *p, uint8_t len);
  void handle_settings_2d_(const uint8_t *p, uint8_t len);
  void handle_settings_5d_(const uint8_t *p, uint8_t len);
  static const char *phase_to_string_(AutotermPhase phase);
  static const char *error_to_string_(uint8_t code);
  void status_received_(AutotermPhase phase, uint8_t error);
  void send_stop_();
  void check_stop_();
  void send_start_(const AutotermSettings &s);
  void check_start_();
  void check_link_();
  bool require_model_(AutotermModel model, const char *what);
  void write_settings_(uint8_t cmd, const AutotermSettings &s);
  void note_settings_sent_(const AutotermSettings &s);
  bool take_settings_(const uint8_t *p, bool power_valid);
  void check_settings_();
  void check_fan_level_();
  bool tx_gap_() const;
  void finish_settings_write_(bool replied, bool power_valid);
  AutotermSettings effective_settings_() const;
  void publish_settings_();

  std::vector<uint8_t> rx_buf_;
  std::vector<std::vector<uint8_t>> tx_queue_;  // frames waiting for the gap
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
  binary_sensor::BinarySensor *connected_binary_{nullptr};
  text_sensor::TextSensor *error_text_{nullptr};
  sensor::Sensor *panel_temp_sensor_{nullptr};
  bool experimental_control_{false};

  bool stop_pending_{false};  // stop sent, not acknowledged yet
  uint32_t stop_attempts_{0};
  uint32_t last_stop_ms_{0};
  bool start_after_stop_{false};  // Air 2D: start as soon as the ventilation has ended
  bool standby_seen_{false};      // the heater reported standby after that stop
  uint32_t standby_ms_{0};
  uint32_t start_request_ms_{0};
  AutotermSettings start_settings_{};
  bool link_lost_{false};
  uint32_t last_status_ms_{0};
  int last_error_{-1};  // -1 = nothing published yet
  uint32_t last_tx_ms_{0};
  AutotermPhase phase_{AutotermPhase::NO_CONNECTION};
  int8_t fan_level_{-1};
  bool fan_level_sync_{false};
  bool fan_level_read_{false};  // the settings were requested only for the fan level

  // Air 2D settings. Changes from the entities stay in wanted_ (bit in dirty_) until a
  // separate read confirms them; the direct reply to a write only repeats the payload.
  enum class SettingsStep : uint8_t { IDLE, WRITTEN, VERIFYING };
  bool settings_sync_{false};
  bool settings_known_{false};  // all four values have been read
  SettingsStep settings_step_{SettingsStep::IDLE};
  uint8_t settings_attempts_{0};
  uint8_t dirty_{0};
  uint8_t sent_mask_{0};
  uint32_t settings_ms_{0};  // last read request
  AutotermSettings known_{};
  // Level for "By power". The heater overwrites its own copy while ventilating (fan level) and
  // while heating to a temperature (level it has chosen itself).
  int16_t kept_power_{-1};
  bool power_overwritten_{false};
  AutotermSettings wanted_{};
  AutotermSettings sent_{};
  std::array<int16_t, SETTING_COUNT> published_{{-1, -1, -1, -1}};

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
