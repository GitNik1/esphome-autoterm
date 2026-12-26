// Host tests of the real component code (parser, status decoding, commands, all platforms)
// against the ESPHome stand-ins in stubs/. Frames marked "capture" are from docs/logs/.
// How to build and run: see "Testing" in the README.
#include "../../components/autoterm/button/autoterm_button.h"
#include "../../components/autoterm/climate/autoterm_climate.h"
#include "../../components/autoterm/fan/autoterm_fan.h"
#include "../../components/autoterm/number/autoterm_number.h"
#include "../../components/autoterm/select/autoterm_select.h"
#include "../../components/autoterm/switch/autoterm_switch.h"

#include <cstdio>

uint32_t esphome::test_millis = 1000;
using namespace esphome;
using namespace esphome::autoterm;
using Bytes = std::vector<uint8_t>;

static int checks = 0, failed = 0;
#define CHECK(cond) \
  do { \
    checks++; \
    if (!(cond)) { \
      failed++; \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
  } while (0)

// Captured 2D status frames
static const Bytes STANDBY = {0xAA, 4, 0x13, 0, 0xF, 0, 1, 0, 0x12, 0x7F, 0, 0x83, 1, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x60, 0x73, 0x81};
static const Bytes RAMP_UP = {0xAA, 4, 0x13, 0, 0xF, 2, 4, 0, 0xA, 0x7F, 0, 0x80, 1, 0x92, 1, 0, 0x46, 0x46, 0, 0x96, 0, 0x96, 0, 0x60, 0x53, 0xF1};
static const Bytes HEATING = {0xAA, 4, 0x13, 0, 0xF, 3, 0, 0, 0xC, 0x7F, 0, 0x7F, 1, 0xA1, 4, 0, 0x46, 0x46, 0, 0x96, 0, 0x96, 0, 0x60, 0x96, 0xBA};
static const Bytes VENTILATION = {0xAA, 4, 0x13, 0, 0xF, 3, 0x23, 0, 0xF, 0x7F, 0, 0x82, 1, 0x22, 8, 0, 0x41, 0x42, 0, 0, 0, 0, 0, 0x60, 0xFB, 0x98};
static const Bytes COOLDOWN = {0xAA, 4, 0x13, 0, 0xF, 4, 0, 0, 0xD, 0x7F, 0, 0x74, 1, 0xA2, 5, 0, 0x46, 0x47, 0, 0, 0, 0, 0x35, 0x60, 0xD9, 0x25};
static const Bytes PURGE = {0xAA, 4, 0x13, 0, 0xF, 1, 1, 0, 0x15, 0x7F, 0, 0x83, 1, 0x30, 6, 0, 0x22, 0x17, 0, 0, 0, 0, 0, 0x61, 0xAE, 0x7E};
static const Bytes WAITING = {0xAA, 4, 0x13, 0, 0xF, 1, 1, 0, 0x15, 0x7F, 0, 0x84, 1, 0x30, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0x61, 0x29, 0x91};
static const Bytes NO_DEMAND = {0xAA, 4, 0x13, 0, 0xF, 3, 4, 0, 0x12, 0x7F, 0, 0x82, 1, 0xE1, 5, 0, 0x37, 0x38, 0, 0, 0, 0, 2, 0x61, 0xC9, 0x15};
// Captured 5D status frames
static const Bytes STANDBY_5D = {0xAA, 4, 0x12, 0, 0xF, 0, 1, 0, 0x1C, 0x1B, 0, 0x7A, 0x1A, 0, 0, 1, 0x2A, 0, 0, 0, 0, 0, 0, 0x3D, 0x55};
static const Bytes PREHEAT_5D = {0xAA, 4, 0x12, 0, 0xF, 2, 1, 0, 0x1C, 0x1B, 0, 0x77, 0x1A, 0, 0, 1, 0x2A, 0xFF, 0, 0, 0, 0, 0, 0x59, 0x0D};
// Captured panel commands
static const Bytes STOP = {0xAA, 3, 0, 0, 3, 0x5D, 0x7C};
static const Bytes STOP_ACK = {0xAA, 4, 0, 0, 3, 0x29, 0x7D};  // reply of the heater
static const Bytes POLL = {0xAA, 3, 0, 0, 0xF, 0x58, 0x7C};
static const Bytes PANEL_18C = {0xAA, 3, 1, 0, 0x11, 0x12, 0xB0, 0xD1};

struct Rig {
  Autoterm hub;
  AutotermClimate climate;
  text_sensor::TextSensor state, error;
  binary_sensor::BinarySensor running, connected;
  sensor::Sensor voltage, core, intake, coolant, pump, fan, panel;

  explicit Rig(AutotermModel model = MODEL_AIR_2D, bool experimental = false) {
    hub.set_model(model);
    hub.set_experimental_control(experimental);
    hub.set_run_state_text_sensor(&state);
    hub.set_running_binary_sensor(&running);
    hub.set_connected_binary_sensor(&connected);
    hub.set_error_text_sensor(&error);
    hub.set_voltage_sensor(&voltage);
    hub.set_core_temperature_sensor(&core);
    hub.set_intake_temperature_sensor(&intake);
    hub.set_coolant_temperature_sensor(&coolant);
    hub.set_fuel_pump_sensor(&pump);
    hub.set_fan_actual_sensor(&fan);
    hub.set_panel_temperature_sensor(&panel);
    climate.set_parent(&hub);
    hub.update_interval = 0;  // no gap between our frames, see test_tx_gap() for that
    hub.setup();
    climate.setup();
  }
  void feed(const Bytes &b) {
    hub.rx.insert(hub.rx.end(), b.begin(), b.end());
    hub.loop();
  }
  void set_mode(climate::ClimateMode m) {
    climate::ClimateCall call;
    call.mode = m;
    climate.perform(call);
  }
  void wait(uint32_t ms) {
    test_millis += ms;
    hub.loop();
  }
  int sent(const Bytes &frame) {
    int n = 0;
    for (auto &f : hub.tx) n += f == frame;
    return n;
  }
};

// Recalculate the CRC of a changed frame.
static Bytes with_crc(Bytes f) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < f.size() - 2; i++) {
    crc ^= f[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
  }
  f[f.size() - 2] = crc >> 8;
  f[f.size() - 1] = crc & 0xFF;
  return f;
}

// Status frame with another error code (p2).
static Bytes with_error(Bytes f, uint8_t code) {
  f[7] = code;
  return with_crc(f);
}

static bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

static void test_status_2d() {
  Rig r;
  r.feed(STANDBY);
  CHECK(r.state.state == "Standby" && !r.running.state);
  CHECK(near(r.voltage.state, 13.1f) && r.core.state == 20 && r.intake.state == 18);
  r.feed(RAMP_UP);
  CHECK(r.state.state == "Heating" && r.running.state);
  CHECK(near(r.pump.state, 1.5f) && r.fan.state == 70);
  // 3.0 follows 2.4 without a stop, pump at full rate: regular heating, not a shutdown
  r.feed(HEATING);
  CHECK(r.state.state == "Heating" && r.running.state);
  CHECK(near(r.pump.state, 1.5f) && r.core.state == 144 && r.intake.state == 12);
  r.feed(VENTILATION);
  CHECK(r.state.state == "Ventilation" && !r.running.state);
  r.feed(COOLDOWN);
  CHECK(r.state.state == "Cooldown" && !r.running.state);
  r.feed(PURGE);
  CHECK(r.state.state == "Ignition" && r.running.state);
  r.feed(WAITING);
  CHECK(r.state.state == "Waiting" && !r.running.state);
  r.feed(NO_DEMAND);
  CHECK(r.state.state == "Shutdown" && !r.running.state);
}

static void test_phases() {
  CHECK(Autoterm::decode_phase(1, 0) == AutotermPhase::IGNITION);
  CHECK(Autoterm::decode_phase(2, 0) == AutotermPhase::IGNITION);
  CHECK(Autoterm::decode_phase(2, 3) == AutotermPhase::IGNITION);
  CHECK(Autoterm::decode_phase(2, 4) == AutotermPhase::HEATING);
  CHECK(Autoterm::decode_phase(3, 0) == AutotermPhase::HEATING);
  CHECK(Autoterm::decode_phase(3, 4) == AutotermPhase::SHUTDOWN);
  CHECK(Autoterm::decode_phase(3, 0x23) == AutotermPhase::VENTILATION);
  CHECK(Autoterm::decode_phase(9, 0) == AutotermPhase::UNKNOWN);
}

static void test_status_5d() {
  Rig r(MODEL_FLOW_5D);
  r.feed(STANDBY_5D);
  CHECK(r.state.state == "Standby" && !r.running.state);
  CHECK(near(r.voltage.state, 12.2f) && r.coolant.state == 27);
  r.feed(PREHEAT_5D);
  CHECK(r.state.state == "Ignition" && r.running.state);
}

static void test_parser() {
  {  // every LEN value, also those where 5 + LEN + 2 does not fit into a byte
    for (int len = 0; len < 256; len++) {
      Rig r;
      r.feed({0xAA, 0x04, (uint8_t) len, 0xF8, 0xF8, 0x00, 0xF8, 0xF8, 0x00, 0xF8});
      // the bus recovers within a few status frames
      for (int i = 0; i < 4; i++) r.feed(STANDBY);
      CHECK(r.state.state == "Standby");
    }
  }
  {  // a noise byte that looks like a huge length costs no frame at all
    Rig r;
    r.feed({0xAA, 0x04, 0xF9});
    r.feed(STANDBY);
    CHECK(r.state.published);
  }
  {  // byte by byte, with garbage in front
    Rig r;
    r.feed({0x00, 0x78, 0x80, 0xF8});
    for (uint8_t b : RAMP_UP) r.feed({b});
    CHECK(r.state.state == "Heating");
  }
  {  // wrong CRC and frames from the panel are ignored
    Rig r;
    Bytes bad = STANDBY;
    bad.back() ^= 1;
    r.feed(bad);
    r.feed(POLL);
    CHECK(!r.state.published);
    r.feed(STANDBY);
    CHECK(r.state.published);
  }
  {  // pseudo random noise, checked by the address/undefined sanitizers
    Rig r;
    uint32_t x = 1;
    for (int i = 0; i < 200000; i++) {
      x = x * 1664525u + 1013904223u;
      uint8_t b = x >> 24;
      r.feed({(uint8_t) (b < 40 ? 0xAA : b)});
    }
    for (int i = 0; i < 4; i++) r.feed(STANDBY);
    CHECK(r.state.state == "Standby");
  }
}

static void test_commands() {
  Rig r;
  r.hub.start_heater(MODE_POWER_LEVEL, 15, 5);
  CHECK(r.hub.tx.back() == with_crc({0xAA, 3, 6, 0, 1, 0xFF, 0xFF, 4, 0xF, 2, 5, 0, 0}));
  r.hub.set_target_temperature(30);
  CHECK(r.hub.tx.back() == with_crc({0xAA, 3, 6, 0, 2, 0xFF, 0xFF, 2, 0x1E, 2, 5, 0, 0}));
  for (uint8_t v : {0, 1, 2}) {  // 1 = stop at the target, everything else is off
    r.hub.send_settings_air2d(MODE_BY_AIR_TEMP, 20, 5, v);
    CHECK(r.hub.tx.back()[9] == (v == 1 ? 1 : 2));
    r.hub.start_heater(MODE_BY_AIR_TEMP, 20, 5, v);
    CHECK(r.hub.tx.back()[9] == (v == 1 ? 1 : 2));
  }
  r.feed(STANDBY);
  CHECK(r.hub.ventilate(6));
  CHECK(r.hub.tx.back() == (Bytes{0xAA, 3, 4, 0, 0x23, 0xFF, 0xFF, 6, 0xF, 0xC5, 0xF}));
  r.hub.stop_heater();
  CHECK(r.hub.tx.back() == STOP);
  r.panel.publish_state(18.2f);
  r.hub.tx.clear();
  r.hub.update();
  CHECK(r.hub.tx == (std::vector<Bytes>{PANEL_18C, POLL}));

  Rig w(MODEL_FLOW_5D);
  w.hub.start_heater(MODE_BY_HEATER_TEMP, 40, 5);  // not decoded, must stay silent
  CHECK(w.hub.tx.empty());
  Rig e(MODEL_FLOW_5D, true);
  e.hub.start_heater(MODE_BY_HEATER_TEMP, 40, 5);
  CHECK(e.hub.tx.back() == (Bytes{0xAA, 3, 2, 0, 1, 0, 0x28, 0x27, 0x39}));
}

static void test_climate() {
  {  // reboot while the heater is burning: climate picks the state up
    Rig r;
    CHECK(r.climate.mode == climate::CLIMATE_MODE_OFF);
    r.feed(HEATING);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT);
    CHECK(r.climate.action == climate::CLIMATE_ACTION_HEATING);
  }
  {  // warm enough: the climate stays on without heating, also after a reboot
    Rig r;
    r.feed(WAITING);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT && r.climate.action == climate::CLIMATE_ACTION_IDLE);
    CHECK(!r.hub.ventilate(5));  // it has been started, like during the ignition
    r.feed(HEATING);
    CHECK(r.climate.action == climate::CLIMATE_ACTION_HEATING);
    r.feed(NO_DEMAND);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT && r.climate.action == climate::CLIMATE_ACTION_IDLE);
    r.feed(WAITING);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT && r.climate.action == climate::CLIMATE_ACTION_IDLE);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    CHECK(r.sent(STOP) == 1);
    r.feed(STANDBY);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_OFF && r.climate.action == climate::CLIMATE_ACTION_OFF);
  }
  {  // OFF is sent even if the climate already shows OFF
    Rig r;
    r.set_mode(climate::CLIMATE_MODE_OFF);
    CHECK(r.sent(STOP) == 1);
    r.feed(HEATING);  // status from before the stop does not flip the mode back
    CHECK(r.climate.mode == climate::CLIMATE_MODE_OFF);
    test_millis += 21000;
    r.feed(HEATING);  // still burning after the grace period: show it
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT);
  }
  {  // changing only the target while OFF sends nothing
    Rig r;
    climate::ClimateCall call;
    call.target = 25.0f;
    r.climate.perform(call);
    CHECK(r.hub.tx.empty());
  }
  {  // normal cycle
    Rig r;
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    CHECK(r.hub.tx.back() == with_crc({0xAA, 3, 6, 0, 1, 0xFF, 0xFF, 2, 0x14, 2, 5, 0, 0}));
    r.feed(RAMP_UP);
    r.feed(HEATING);
    CHECK(r.climate.action == climate::CLIMATE_ACTION_HEATING);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    CHECK(r.sent(STOP) == 1);
    test_millis += 21000;
    r.feed(COOLDOWN);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_OFF);
    CHECK(r.climate.action == climate::CLIMATE_ACTION_IDLE);
    r.feed(VENTILATION);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY);
    CHECK(r.climate.action == climate::CLIMATE_ACTION_FAN);
  }
  {  // regulated by the sensor of the heater: other mode byte, intake air is shown
    Rig r;
    r.climate.set_use_heater_sensor(true);
    r.feed(STANDBY);
    CHECK(r.climate.current_temperature == 18);
    const int published = r.climate.published;
    r.feed(STANDBY);
    CHECK(r.climate.published == published);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    CHECK(r.hub.tx.back() == with_crc({0xAA, 3, 6, 0, 1, 0xFF, 0xFF, 1, 0x14, 2, 5, 0, 0}));
    climate::ClimateCall call;
    call.target = 24.0f;
    r.climate.perform(call);
    CHECK(r.hub.tx.back() == with_crc({0xAA, 3, 6, 0, 2, 0xFF, 0xFF, 1, 24, 2, 5, 0, 0}));
    r.feed(HEATING);
    CHECK(r.climate.current_temperature == 12 && r.climate.mode == climate::CLIMATE_MODE_HEAT);
    r.wait(10000);
    CHECK(std::isnan(r.climate.current_temperature) && r.climate.mode == climate::CLIMATE_MODE_HEAT);
    r.feed(HEATING);
    CHECK(r.climate.current_temperature == 12);
  }
  {  // regulated by the sensor of the heater: panel_temperature is not mixed in
    Autoterm hub;
    AutotermClimate climate;
    sensor::Sensor panel;
    climate.set_parent(&hub);
    CHECK(!(climate.get_traits().flags & climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE));
    climate.set_use_heater_sensor(true);
    CHECK(climate.get_traits().flags & climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
    hub.set_panel_temperature_sensor(&panel);
    climate.setup();
    panel.publish_state(25);
    CHECK(std::isnan(climate.current_temperature));
    climate.set_use_heater_sensor(false);
    CHECK(climate.get_traits().flags & climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  }
  {  // regulated by panel_temperature: the intake air is not shown
    Rig r;
    r.feed(STANDBY);
    CHECK(std::isnan(r.climate.current_temperature));
    r.panel.publish_state(21.5f);
    r.feed(HEATING);
    r.wait(10000);
    CHECK(r.climate.current_temperature == 21.5f);
  }
  {  // HEAT on the 5D only with experimental_control
    Rig r(MODEL_FLOW_5D);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    CHECK(r.hub.tx.empty() && r.climate.mode == climate::CLIMATE_MODE_OFF);
  }
}

static void test_stop() {
  {  // repeated every second until the heater acknowledges it
    Rig r;
    r.feed(HEATING);
    r.hub.stop_heater();
    r.wait(500);
    CHECK(r.sent(STOP) == 1);
    r.wait(500);
    CHECK(r.sent(STOP) == 2);
    r.feed(HEATING);  // still burning: keep trying
    r.wait(1000);
    CHECK(r.sent(STOP) == 3);
    r.feed(STOP_ACK);
    for (int i = 0; i < 5; i++) r.wait(1000);
    CHECK(r.sent(STOP) == 3);
  }
  {  // acknowledged at once: sent only once
    Rig r;
    r.hub.stop_heater();
    r.feed(STOP_ACK);
    r.wait(1000);
    CHECK(r.sent(STOP) == 1);
  }
  {  // a lost acknowledge does not repeat the stop forever
    Rig r;
    r.hub.stop_heater();
    r.feed(STANDBY);  // may be older than the stop
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
    r.feed(COOLDOWN);
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
  }
  {  // a later start or ventilation replaces the pending stop
    Rig r;
    r.hub.stop_heater();
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 5);
    r.wait(1000);
    CHECK(r.sent(STOP) == 1);
    r.feed(VENTILATION);
    r.hub.stop_heater();
    r.hub.ventilate(5);
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
  }
  {  // ventilation that is refused does not cancel the stop
    Rig r;
    r.feed(HEATING);
    r.hub.stop_heater();
    CHECK(!r.hub.ventilate(5));
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
  }
  {  // a start that is refused on the 5D does not cancel the stop
    Rig r(MODEL_FLOW_5D);
    r.hub.stop_heater();
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 40, 5);
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
  }
  {  // the climate uses the same path
    Rig r;
    r.feed(HEATING);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    r.wait(1000);
    CHECK(r.sent(STOP) == 2);
  }
}

static void test_link() {
  {  // lost and found
    Rig r;
    r.feed(HEATING);
    CHECK(r.connected.state && r.running.has_state());
    r.wait(9999);
    CHECK(r.connected.state && r.state.state == "Heating");
    r.wait(1);
    CHECK(!r.connected.state && r.state.state == "No connection" && r.error.state == "Unknown");
    CHECK(std::isnan(r.core.state) && std::isnan(r.voltage.state) && std::isnan(r.pump.state));
    CHECK(!r.running.has_state());                       // unknown, not "off"
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT);  // the flame may still be on
    r.feed(HEATING);
    CHECK(r.connected.state && r.state.state == "Heating" && r.error.state == "OK");
    CHECK(r.running.state && r.core.state == 144);
  }
  {  // never connected
    Rig r;
    r.wait(10000);
    CHECK(r.connected.published && !r.connected.state && r.state.state == "No connection");
  }
  {  // echoes of other commands do not count, the values would still be old
    Rig r;
    r.feed(STANDBY);
    r.wait(6000);
    r.feed(STOP_ACK);
    r.wait(4000);
    CHECK(!r.connected.state);
  }
  {  // slow polling gets more time, "never" switches the timeout off
    Rig r;
    r.hub.update_interval = 60000;
    r.feed(STANDBY);
    r.wait(299999);
    CHECK(r.connected.state);
    r.wait(1);
    CHECK(!r.connected.state);
    Rig n;
    n.hub.update_interval = 4294967295UL;
    n.feed(STANDBY);
    n.wait(4000000000UL);
    CHECK(n.connected.state);
  }
  {  // 5D: coolant temperature of the climate becomes unknown, the mode stays
    Rig r(MODEL_FLOW_5D, true);
    r.feed(PREHEAT_5D);
    CHECK(r.climate.current_temperature == 27);
    r.wait(10000);
    CHECK(std::isnan(r.climate.current_temperature) && r.climate.mode == climate::CLIMATE_MODE_HEAT);
    r.feed(PREHEAT_5D);
    CHECK(r.climate.current_temperature == 27);
  }
}

static void test_error() {
  Rig r;
  CHECK(with_error(STANDBY, 0) == STANDBY);
  r.feed(STANDBY);
  CHECK(r.error.state == "OK");
  r.feed(with_error(STANDBY, 13));
  CHECK(r.error.state == "13: Ignition failed");
  r.feed(with_error(STANDBY, 99));
  CHECK(r.error.state == "99: Unknown error");
  r.feed(STANDBY);
  CHECK(r.error.state == "OK");
  Rig w(MODEL_FLOW_5D);
  w.feed(with_error(STANDBY_5D, 14));
  CHECK(w.error.state == "14: Water pump");
}

// Air 2D that answers like the one in the captures, together with the settings entities.
struct SettingsRig {
  Autoterm hub;
  AutotermModeSelect mode;
  AutotermNumber temperature{SETTING_TEMPERATURE}, power{SETTING_POWER};
  AutotermStopAtTargetSwitch stop_at_target;
  AutotermStartButton start;
  AutotermStopButton stop;

  // the heater
  Bytes stored = {0, 0x78, 4, 0xF, 0, 5};  // capture: settings after power-on
  Bytes status = STANDBY;
  int fan_level = -1;     // >= 0: ventilating, reported in the power byte
  int own_power = -1;     // >= 0: heating to a temperature, reported in the power byte
  bool alive = true, accepts = true;
  bool ignore_ventilation = false;
  bool keeps_ventilating = false;  // acknowledges a stop without ending the ventilation
  int lose_writes = 0, lose_reads = 0, lose_stops = 0;
  size_t seen = 0;
  uint32_t last_request = 0;
  int ignored = 0;

  explicit SettingsRig(bool sync = true) {
    mode.set_parent(&hub);
    temperature.set_parent(&hub);
    power.set_parent(&hub);
    stop_at_target.set_parent(&hub);
    start.set_parent(&hub);
    stop.set_parent(&hub);
    hub.set_air2d_mode_sel(&mode);
    hub.set_air2d_temp_number(&temperature);
    hub.set_air2d_power_number(&power);
    hub.set_air2d_vent_switch(&stop_at_target);
    hub.set_settings_sync(sync);
    hub.setup();
  }
  void reply(uint8_t cmd, const Bytes &payload) {
    Bytes f = {0xAA, 4, (uint8_t) payload.size(), 0, cmd};
    f.insert(f.end(), payload.begin(), payload.end());
    f.resize(f.size() + 2);
    f = with_crc(f);
    hub.rx.insert(hub.rx.end(), f.begin(), f.end());
  }
  void answer(const Bytes &f) {
    Bytes payload(f.begin() + 5, f.end() - 2);
    // recorded: 0 for "stop at target" does not change the stored value
    if (f[4] <= 2 && payload.size() == 6 && payload[4] == 0) payload[4] = stored[4];
    switch (f[4]) {
      case 0x01:
        stored = payload;
        reply(1, payload);
        // recorded: a start while ventilating is acknowledged, but the heater keeps ventilating
        // and uses the power as the fan level
        if (status == VENTILATION)
          fan_level = payload[5];
        else
          status = RAMP_UP;
        break;
      case 0x02:
        if (!payload.empty()) {
          if (lose_writes > 0) {
            lose_writes--;
            return;
          }
          if (accepts) stored = payload;
          reply(2, payload);  // the reply to a write repeats the payload in any case
        } else if (lose_reads > 0) {
          lose_reads--;
        } else {
          Bytes s = stored;
          if (own_power >= 0) s[5] = own_power;
          if (fan_level >= 0) s[5] = fan_level;
          reply(2, s);
        }
        break;
      case 0x03:
        if (lose_stops > 0) {
          lose_stops--;
          return;
        }
        if (keeps_ventilating) {
          reply(3, {});
          return;
        }
        status = STANDBY;
        // recorded: the last fan level or the own power stays behind as the power setting
        if (fan_level >= 0) stored[5] = fan_level;
        if (own_power >= 0) stored[5] = own_power;
        fan_level = own_power = -1;
        reply(3, {});
        break;
      case 0x0F:
        hub.rx.insert(hub.rx.end(), status.begin(), status.end());
        break;
      case 0x23:
        if (ignore_ventilation) return;
        status = VENTILATION;
        fan_level = payload[2];
        reply(0x23, payload);
        break;
    }
  }
  void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 10) {
      test_millis += 10;
      if (test_millis % 1000 == 0) hub.update();
      hub.loop();
      for (; seen < hub.tx.size(); seen++) {
        // A real Air 2D does not answer a request right behind another one.
        const bool too_close = test_millis - last_request < 100;
        last_request = test_millis;
        ignored += too_close;
        if (alive && !too_close) answer(hub.tx[seen]);
      }
    }
  }
  void feed_stop_ack() { hub.rx.insert(hub.rx.end(), STOP_ACK.begin(), STOP_ACK.end()); }
  int writes() {
    int n = 0;
    for (auto &f : hub.tx) n += f[4] == 2 && f[2] == 6;
    return n;
  }
  int sent_stops() {
    int n = 0;
    for (auto &f : hub.tx) n += f == STOP;
    return n;
  }
  Bytes last(uint8_t cmd) {
    Bytes found;
    for (auto &f : hub.tx) {
      if (f[4] == cmd) found = f;
    }
    return found;
  }
  int reads() {
    int n = 0;
    for (auto &f : hub.tx) n += f[4] == 2 && f[2] == 0;
    return n;
  }
  bool shows(const char *m, float t, float p, bool s) {
    return mode.state == m && temperature.state == t && power.state == p && stop_at_target.state == s;
  }
};

static void test_settings() {
  {  // read after the first status, then every 10 s; only changes are published
    SettingsRig r;
    int published = 0;
    r.temperature.add_on_state_callback([&](float) { published++; });
    r.run(2000);
    CHECK(r.shows("By power", 15, 5, false) && r.reads() == 1);
    r.run(30000);
    CHECK(r.reads() == 4 && published == 1 && r.writes() == 0);
  }
  {  // a change is shown at once, written and confirmed
    SettingsRig r;
    r.stored = {0xFF, 0xFF, 2, 0xF, 0, 5};
    r.run(2000);
    r.temperature.perform(30);
    CHECK(r.temperature.state == 30 && r.writes() == 0);
    r.run(2000);
    CHECK(r.writes() == 1 && r.shows("By T panel", 30, 5, false));
    // like the original panel (2d_target_temperature_change.txt), which sends 0 for "off"
    CHECK(r.last(2)[2] == 0 && r.stored == (Bytes{0xFF, 0xFF, 2, 0x1E, 2, 5}));
  }
  {  // several changes at once go out together, the others keep the value of the heater
    SettingsRig r;
    r.stored = {0, 0x78, 4, 0xF, 1, 6};
    r.run(2000);
    r.mode.perform(0);
    r.temperature.perform(21);
    r.run(2000);
    CHECK(r.writes() == 1 && r.stored == (Bytes{0xFF, 0xFF, 1, 21, 1, 6}));
    CHECK(r.shows("By T heater", 21, 6, true));
  }
  {  // changed again while the first write is on its way
    SettingsRig r;
    r.run(2000);
    r.power.perform(7);
    for (int i = 0; i < 200 && r.writes() == 0; i++) r.run(10);
    CHECK(r.writes() == 1);
    r.power.perform(8);
    r.stop_at_target.perform(true);
    r.run(3000);
    CHECK(r.writes() == 2 && r.stored == (Bytes{0xFF, 0xFF, 4, 15, 1, 8}) && r.shows("By power", 15, 8, true));
  }
  {  // refused by the heater: a few attempts, then its own value again
    SettingsRig r;
    r.accepts = false;
    r.run(2000);
    r.power.perform(9);
    r.run(500);
    CHECK(r.power.state == 9);
    r.run(5000);
    CHECK(r.writes() == 3 && r.power.state == 5);
    r.run(20000);
    CHECK(r.writes() == 3);
  }
  {  // lost frames are repeated
    SettingsRig r;
    r.run(2000);
    r.lose_writes = 1;
    r.power.perform(3);
    r.run(5000);
    CHECK(r.writes() == 2 && r.stored[5] == 3 && r.power.state == 3);
    r.lose_reads = 1;
    r.power.perform(4);
    r.run(5000);
    CHECK(r.writes() == 4 && r.stored[5] == 4 && r.power.state == 4);
  }
  {  // nothing is written or started before the settings are known
    SettingsRig r;
    r.alive = false;
    r.run(5000);
    r.power.perform(9);
    r.start.press();
    r.run(5000);
    CHECK(r.writes() == 0 && !r.power.published && r.reads() == 0);
    for (auto &f : r.hub.tx) CHECK(f[4] != 1);
  }
  {  // connection lost: the unconfirmed change is dropped, read again afterwards
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(6);
    r.run(2000);
    r.power.perform(9);
    r.alive = false;
    r.run(15000);
    CHECK(r.power.state == 5);
    r.alive = true;
    r.hub.stop_heater();
    r.stored = {0, 0x78, 4, 20, 0, 5};
    r.run(3000);
    CHECK(r.temperature.state == 20 && r.power.state == 5 && r.writes() == 1 && r.stored[5] == 5);
  }
  {  // while ventilating the power byte is the fan level, not the setting
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(9);
    r.run(25000);
    CHECK(r.power.state == 5);
    r.temperature.perform(20);  // waits, a write could change the fan level
    r.run(5000);
    CHECK(r.writes() == 0 && r.temperature.state == 20);
    r.stop.press();
    r.run(3000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 4, 20, 2, 5}) && r.shows("By power", 20, 5, false));
  }
  // ventilation started a moment ago: at no point of the polling cycle an older status
  // that still says standby lets a write slip in
  for (uint32_t offset = 0; offset < 1000; offset += 10) {
    SettingsRig r;
    r.run(2000);
    while (test_millis % 1000 != offset) r.run(10);
    r.hub.ventilate(9);
    r.power.perform(7);
    r.run(3000);
    CHECK(r.writes() == 0 && r.fan_level == 9 && r.ignored == 0);
  }
  // the same for the lock after a start
  for (uint32_t offset = 0; offset < 1000; offset += 10) {
    SettingsRig r;
    r.run(2000);
    while (test_millis % 1000 != offset) r.run(10);
    r.start.press();
    bool refused = true;
    for (int i = 0; i < 200; i++) {
      r.run(10);
      refused &= !r.hub.ventilate(9);
    }
    CHECK(refused && r.status == RAMP_UP);
  }
  {  // the reply to a write only repeats it and does not count as confirmed
    SettingsRig r;
    r.accepts = false;
    r.run(2000);
    r.power.perform(9);
    for (int i = 0; i < 200 && r.writes() == 0; i++) r.run(10);
    CHECK(r.writes() == 1);
    r.run(100);
    r.alive = false;
    r.run(15000);
    CHECK(r.power.state == 5);
  }
  {  // start right after ventilating: with the setting, not with the fan level
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(9);
    r.run(12000);
    r.start.press();
    r.run(5000);
    CHECK(r.status == RAMP_UP && r.stored == (Bytes{0xFF, 0xFF, 4, 15, 2, 5}));
  }
  {  // reboot while ventilating: the power stays unknown until the setting can be read. The
     // heater has overwritten it by then, so there is nothing to restore.
    SettingsRig r;
    r.status = VENTILATION;
    r.fan_level = 9;
    r.run(5000);
    CHECK(r.temperature.state == 15 && !r.power.published);
    r.start.press();
    r.run(1000);
    CHECK(r.stored == (Bytes{0, 0x78, 4, 15, 0, 5}));
    r.stop.press();
    r.run(14000);
    CHECK(r.power.state == 9 && r.writes() == 0);
  }
  {  // heating to a temperature: the heater reports the power it has chosen itself
    SettingsRig r;
    r.stored = {0, 0x78, 2, 20, 0, 8};
    r.run(2000);
    r.start.press();
    r.run(1000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 2, 20, 2, 8}));
    r.own_power = 1;
    r.run(25000);
    CHECK(r.power.state == 8);
    r.temperature.perform(22);
    r.run(3000);
    CHECK(r.writes() == 1 && r.stored == (Bytes{0xFF, 0xFF, 2, 22, 2, 8}));
    r.power.perform(6);
    r.run(3000);
    CHECK(r.writes() == 2 && r.stored[5] == 6 && r.power.state == 6);
    r.stop.press();  // the heater keeps its own 1, the setting comes back
    r.run(14000);
    CHECK(r.writes() == 3 && r.stored == (Bytes{0xFF, 0xFF, 2, 22, 2, 6}) && r.power.state == 6);
  }
  {  // start with all four values, also those that are not confirmed yet
    SettingsRig r;
    r.run(2000);
    r.stop_at_target.perform(true);
    r.mode.perform(1);
    r.power.perform(7);
    r.start.press();
    r.run(300);
    CHECK(r.last(1) == with_crc({0xAA, 3, 6, 0, 1, 0xFF, 0xFF, 2, 0xF, 1, 7, 0, 0}));
    r.run(3000);
    CHECK(r.writes() == 0 && r.shows("By T panel", 15, 7, true));
    // a start from somewhere else (climate, lambda) is shown as well
    r.hub.start_heater(MODE_BY_PANEL_TEMP, 25, 4);
    r.run(1000);
    CHECK(r.shows("By T panel", 25, 4, false));
    r.hub.set_target_temperature(18);
    r.run(1000);
    CHECK(r.shows("By T panel", 18, 5, false));
    r.stop.press();
    r.run(300);
    CHECK(r.sent_stops() == 1);
  }
  {  // an unknown mode is not shown and not written back
    SettingsRig r;
    r.stored = {0, 0x78, 7, 15, 0, 5};
    r.run(5000);
    r.power.perform(9);
    r.run(3000);
    CHECK(!r.mode.published && r.writes() == 0);
  }
  {  // own template entities without the platforms: read on request only
    SettingsRig r(false);
    r.run(30000);
    CHECK(r.reads() == 0 && !r.power.published);
    r.hub.request_settings_air2d();
    r.run(400);
    CHECK(r.shows("By power", 15, 5, false));
    r.power.publish_state(9);  // edited in a menu, then discarded
    r.hub.request_settings_air2d();
    r.run(400);
    CHECK(r.power.state == 5);
    r.hub.send_settings_air2d(MODE_BY_HEATER_TEMP, 20, 3, 1);
    r.run(1000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 1, 20, 1, 3}) && r.shows("By T heater", 20, 3, true));
  }
}

static void test_stop_at_target() {
  {  // recorded: switched on and off again in standby
    SettingsRig r;
    r.run(2000);
    r.stop_at_target.perform(true);
    r.run(3000);
    CHECK(r.stored[4] == 1 && r.stop_at_target.state && r.writes() == 1);
    r.stop_at_target.perform(false);
    r.run(3000);
    CHECK(r.stored[4] == 2 && !r.stop_at_target.state && r.writes() == 2);
    r.run(20000);
    CHECK(!r.stop_at_target.state && r.writes() == 2);
  }
  {  // a heater that does not accept it shows its own value again
    SettingsRig r;
    r.stored = {0, 0x78, 4, 15, 1, 5};
    r.accepts = false;
    r.run(2000);
    r.stop_at_target.perform(false);
    r.run(20000);
    CHECK(r.stop_at_target.state && r.writes() == 3);
  }
  {  // other settings leave it on
    SettingsRig r;
    r.stored = {0, 0x78, 4, 15, 1, 5};
    r.run(2000);
    r.temperature.perform(20);
    r.run(3000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 4, 20, 1, 5}) && r.stop_at_target.state);
    r.start.press();
    r.run(12000);
    CHECK(r.last(1)[9] == 1 && r.stored[4] == 1 && r.stop_at_target.state);
    // a start without it (climate, lambda) switches it off
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 20, 5);
    r.run(12000);
    CHECK(r.stored[4] == 2 && !r.stop_at_target.state);
  }
}

// The heater overwrites the power while ventilating and while heating to a temperature.
static void test_power_restored() {
  {  // recorded: 9, ventilation with level 6, 9, 3 and 1
    SettingsRig r;
    r.stored = {0, 0x78, 4, 15, 0, 9};
    r.run(2000);
    int published = 0;
    r.power.add_on_state_callback([&](float) { published++; });
    for (uint8_t level : {6, 9, 3, 1}) {
      r.hub.ventilate(level);
      r.run(12000);
    }
    CHECK(r.writes() == 0);
    r.stop.press();
    r.run(500);
    CHECK(r.stored[5] == 1);
    r.run(14000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 4, 15, 2, 9}) && r.writes() == 1);
    CHECK(r.power.state == 9 && published == 0);
    r.run(30000);
    CHECK(r.writes() == 1);
  }
  {  // recorded: climate with its own power, the heater chooses 4 and 3 while heating
    SettingsRig r;
    r.stored = {0, 0x78, 4, 15, 0, 9};
    r.run(2000);
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 20, 5);
    r.run(12000);
    CHECK(r.shows("By T heater", 20, 5, false));
    r.own_power = 3;
    r.run(12000);
    CHECK(r.power.state == 5 && r.writes() == 0);
    r.status = COOLDOWN;
    r.run(12000);
    CHECK(r.writes() == 0);
    r.stop.press();
    r.run(14000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 1, 20, 2, 9}) && r.shows("By T heater", 20, 9, false) && r.writes() == 1);
    r.mode.perform(3);
    r.run(3000);
    r.start.press();
    r.run(1000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 4, 20, 2, 9}));
  }
  {  // changed right before a climate start: the change is the setting that comes back
    SettingsRig r;
    r.run(2000);
    r.power.perform(7);
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 20, 5);
    r.run(5000);
    r.own_power = 2;
    r.run(5000);
    r.stop.press();
    r.run(14000);
    CHECK(r.stored[5] == 7 && r.power.state == 7);
  }
  {  // changed while ventilating or right after it: the new value counts
    for (uint32_t after : {0, 200, 1500, 11000}) {
      SettingsRig r;
      r.run(2000);
      r.hub.ventilate(9);
      r.run(5000);
      if (after > 0) {
        r.stop.press();
        r.run(after);
      }
      r.power.perform(3);
      if (after == 0) r.stop.press();
      r.run(25000);
      CHECK(r.stored[5] == 3 && r.power.state == 3);
    }
  }
  {  // another setting changed while ventilating
    SettingsRig r;
    r.run(2000);
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 20, 8);
    r.run(3000);
    r.stop.press();
    r.run(14000);
    r.hub.ventilate(9);
    r.run(3000);
    r.temperature.perform(25);
    r.stop.press();
    r.run(14000);
    CHECK(r.stored == (Bytes{0xFF, 0xFF, 1, 25, 2, 5}) && r.power.state == 5);
  }
  {  // "By power": what the heater reports is the setting, also if a panel has changed it
    SettingsRig r;
    r.run(2000);
    r.start.press();
    r.run(5000);
    r.stored[5] = 8;
    r.run(12000);
    CHECK(r.power.state == 8);
    r.stored[5] = 6;  // changed a moment before the stop
    r.stop.press();
    r.run(14000);
    CHECK(r.power.state == 6 && r.stored[5] == 6 && r.writes() == 0);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);  // from a lambda
    r.run(5000);
    r.stop.press();
    r.run(1500);
    r.hub.ventilate(9);
    r.run(3000);
    r.stop.press();
    r.run(14000);
    CHECK(r.power.state == 4 && r.stored[5] == 4);
  }
  {  // refused by the heater: a few attempts, then its value is shown
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(9);
    r.run(3000);
    r.accepts = false;
    r.stop.press();
    r.run(60000);
    CHECK(r.writes() == 3 && r.power.state == 9);
  }
  {  // a lost write is repeated
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(9);
    r.run(3000);
    r.lose_writes = 2;
    r.stop.press();
    r.run(20000);
    CHECK(r.writes() == 3 && r.stored[5] == 5 && r.power.state == 5);
  }
  {  // the same after an earlier change was refused: all attempts are available again
    SettingsRig r;
    r.run(2000);
    r.accepts = false;
    r.temperature.perform(20);
    r.run(10000);
    r.accepts = true;
    r.hub.ventilate(9);
    r.run(3000);
    r.lose_writes = 2;
    r.stop.press();
    r.run(20000);
    CHECK(r.stored[5] == 5 && r.power.state == 5);
  }
  {  // "By power" start whose reply is lost, stopped before the next read
    SettingsRig r;
    r.run(2000);
    r.alive = false;
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    r.run(500);
    r.alive = true;
    r.stored = {0xFF, 0xFF, 4, 15, 2, 4};
    r.stop.press();
    r.run(1500);
    r.hub.ventilate(9);
    r.run(3000);
    r.stop.press();
    r.run(14000);
    CHECK(r.stored[5] == 4 && r.power.state == 4);
  }
  {  // start before the setting has been restored
    SettingsRig r;
    r.run(2000);
    r.hub.ventilate(9);
    r.run(3000);
    r.stop.press();
    r.run(1200);
    r.start.press();
    r.run(1000);
    CHECK(r.stored[5] == 5);
  }
  {  // without the settings entities nothing is written
    SettingsRig r(false);
    r.run(2000);
    r.hub.request_settings_air2d();
    r.run(500);
    r.hub.ventilate(9);
    r.run(3000);
    r.stop.press();
    r.run(3000);
    r.hub.request_settings_air2d();
    r.run(30000);
    CHECK(r.writes() == 0 && r.power.state == 9);
  }
}

// The heater ignores a request right behind another one.
static void test_tx_gap() {
  {  // both polls of a cycle are answered, no frame follows too early
    SettingsRig r;
    r.hub.update();
    r.hub.update();
    size_t n = r.hub.tx.size();
    CHECK(n == 1);
    uint32_t last = test_millis;
    bool ok = true;
    int polls[2] = {0, 0};
    for (int i = 0; i < 3000; i++) {
      if (i == 500) r.power.perform(8);
      if (i == 1500) {  // everything at once
        r.hub.ventilate(3);
        r.stop.press();
        r.start.press();
      }
      r.run(10);
      for (; n < r.hub.tx.size(); n++) {
        ok &= test_millis - last >= AT_TX_GAP_MS;
        last = test_millis;
        polls[0] += r.hub.tx[n][4] == 0x11;
        polls[1] += r.hub.tx[n][4] == 0x0F;
      }
    }
    CHECK(ok && r.ignored == 0);
    CHECK(polls[0] >= 29 && polls[1] >= 29);
    CHECK(r.stored[5] == 8 && r.status == RAMP_UP);  // the last command wins
  }
  {  // commands keep their order: a stop after a start still comes last
    SettingsRig r;
    r.run(2000);
    r.start.press();
    r.stop.press();
    r.run(1500);
    CHECK(r.status == STANDBY && r.sent_stops() == 1);
  }
  {  // no answers and fast polling do not fill the queue
    SettingsRig r;
    r.alive = false;
    r.hub.update_interval = 100;
    for (int i = 0; i < 600; i++) {
      r.hub.update();
      r.hub.update();
      r.hub.update();
      r.run(10);
    }
    const size_t n = r.hub.tx.size();
    r.hub.stop_heater();
    for (int i = 0; i < 10 && r.sent_stops() == 0; i++) r.run(10);
    CHECK(r.sent_stops() == 1 && n < 200);
    r.feed_stop_ack();
    const size_t before = r.hub.tx.size();
    r.run(900);
    CHECK(r.hub.tx.size() - before <= 5);  // nothing piled up
  }
}

// Climate and fan entity on the same heater.
struct VentRig : SettingsRig {
  AutotermClimate climate;
  AutotermFan fan;

  explicit VentRig(bool sync = false) : SettingsRig(sync) {
    climate.set_parent(&hub);
    climate.setup();
    fan.set_parent(&hub);
    hub.set_fan_level_sync(true);
    fan.setup();
  }
  void set_mode(climate::ClimateMode m, optional<climate::ClimateFanMode> level = {}) {
    climate::ClimateCall call;
    call.mode = m;
    call.fan = level;
    climate.perform(call);
  }
  int count(uint8_t cmd) {
    int n = 0;
    for (auto &f : hub.tx) n += f[4] == cmd;
    return n;
  }
  // level of the last command, sent within one gap
  uint8_t level() {
    run(300);
    const Bytes f = last(0x23);
    return f.empty() ? 0 : f[7];
  }
};

static void test_ventilation() {
  {  // only from standby or while ventilating
    Rig r;
    CHECK(!r.hub.ventilate(5));  // no status yet
    for (auto &f : {RAMP_UP, HEATING, COOLDOWN}) {
      r.feed(f);
      CHECK(!r.hub.ventilate(5));
    }
    CHECK(r.hub.tx.empty());
    r.feed(STANDBY);
    CHECK(r.hub.ventilate(5));
    CHECK(r.hub.ventilate(7));  // status still says standby
    r.feed(VENTILATION);
    CHECK(r.hub.ventilate(8));
    r.feed(STANDBY);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 5);
    CHECK(!r.hub.ventilate(5));  // started a moment ago
  }
  {  // fan: on, other level, off
    VentRig r;
    r.run(2000);
    CHECK(!r.fan.state && r.count(0x23) == 0);
    r.fan.turn_on();
    CHECK(r.level() == 5 && r.count(0x23) == 1 && r.fan.state);
    r.run(5000);
    CHECK(r.fan.state && r.fan.speed == 5);
    r.fan.set_speed(1);
    CHECK(r.level() == 1 && r.count(0x23) == 2);
    r.fan.turn_on(9);
    CHECK(r.level() == 9 && r.count(0x23) == 3);
    r.run(5000);
    CHECK(r.fan.state && r.fan.speed == 9 && r.reads() == 0);
    r.fan.turn_off();
    CHECK(!r.fan.state);
    r.run(5000);
    CHECK(!r.fan.state && r.sent_stops() == 1 && r.fan.speed == 9);
  }
  {  // changing only the level while off sends nothing, it is used for the next start
    VentRig r;
    r.run(2000);
    r.fan.set_speed(3);
    r.run(600);
    CHECK(r.count(0x23) == 0 && !r.fan.state);
    r.fan.turn_on();
    CHECK(r.level() == 3 && r.count(0x23) == 1);
  }
  {  // on and off in quick succession
    VentRig r;
    r.run(2000);
    r.fan.turn_on();
    r.run(100);
    r.fan.turn_off();
    r.run(5000);
    CHECK(r.sent_stops() == 1 && !r.fan.state && r.fan_level == -1);
  }
  {  // while heating: not switched on, and switching off does not stop the heating
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(2000);
    int published = r.fan.published;
    r.fan.turn_on(7);
    CHECK(!r.fan.state && r.fan.speed == 5 && r.fan.published == published + 1);
    r.fan.turn_off();
    r.run(3000);
    CHECK(r.count(0x23) == 0 && r.sent_stops() == 0 && r.climate.mode == climate::CLIMATE_MODE_HEAT);
  }
  {  // heating started while the fan entity still shows on
    VentRig r;
    r.run(2000);
    r.fan.turn_on();
    r.run(5000);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 5);
    CHECK(r.fan.state);
    r.fan.turn_off();
    r.run(5000);
    CHECK(r.sent_stops() == 1 && !r.fan.state);  // only the one before the start
    CHECK(r.count(0x01) == 1 && r.status == RAMP_UP);
  }
  {  // ignored by the heater: the entity shows it after a few seconds
    VentRig r;
    r.run(2000);
    r.ignore_ventilation = true;
    r.fan.turn_on();
    r.run(2000);
    CHECK(r.fan.state);
    r.run(3000);
    CHECK(!r.fan.state && r.climate.mode == climate::CLIMATE_MODE_OFF);
  }
  {  // both entities show the same ventilation
    VentRig r;
    r.run(2000);
    r.fan.turn_on(8);
    r.run(5000);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY && r.climate.fan_mode == climate::CLIMATE_FAN_HIGH);
    r.fan.turn_on(2);
    r.run(5000);
    CHECK(r.climate.fan_mode == climate::CLIMATE_FAN_LOW);
    r.fan.turn_off();
    r.run(5000);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_OFF);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_FAN_MEDIUM);
    CHECK(r.level() == 6);
    r.run(5000);
    CHECK(r.fan.state && r.fan.speed == 6);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    r.run(5000);
    CHECK(!r.fan.state);
  }
  {  // climate: refused while burning and during the cooldown, the old mode stays
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_FAN_HIGH);
    r.run(600);
    CHECK(r.count(0x23) == 0 && r.climate.mode == climate::CLIMATE_MODE_HEAT);
    CHECK(r.climate.fan_mode == climate::CLIMATE_FAN_MEDIUM);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    r.run(1000);
    r.status = COOLDOWN;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    r.run(600);
    CHECK(r.count(0x23) == 0 && r.climate.mode == climate::CLIMATE_MODE_OFF);
    r.status = STANDBY;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    r.run(300);
    CHECK(r.count(0x23) == 1 && r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY);
  }
  for (bool sync : {false, true}) {  // reboot while ventilating: the level is read
    VentRig r(sync);
    r.status = VENTILATION;
    r.fan_level = 7;
    r.run(5000);
    CHECK(r.fan.state && r.fan.speed == 7 && r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY);
    CHECK(!r.power.published && r.mode.published == sync);  // own template entities stay untouched
    if (!sync) CHECK(r.reads() == 1);
    r.fan.turn_off();
    r.run(5000);
    CHECK(!r.fan.state && r.status == STANDBY);
  }
  {  // started again from somewhere else: not the level of the last time
    VentRig r;
    r.run(2000);
    r.fan.turn_on(9);
    r.run(5000);
    r.fan.turn_off();
    r.run(5000);
    r.status = VENTILATION;
    r.fan_level = 4;
    r.run(5000);
    CHECK(r.fan.state && r.fan.speed == 4);
  }
  {  // a lost level read does not swallow the reply to a later request
    VentRig r;
    r.status = VENTILATION;
    r.fan_level = 7;
    r.lose_reads = 1;
    r.run(1500);
    CHECK(r.reads() == 1);
    r.hub.request_settings_air2d();
    r.run(400);
    CHECK(r.mode.published);
  }
  {  // connection lost: keep showing on, off is still sent and repeated
    VentRig r;
    r.run(2000);
    r.fan.turn_on(4);
    r.run(5000);
    r.alive = false;
    r.run(15000);
    CHECK(r.fan.state);
    r.fan.turn_off();
    r.run(3000);
    r.alive = true;
    r.run(5000);
    CHECK(r.status == STANDBY && !r.fan.state);
  }
}

// Milliseconds until the start command is sent, -1 = not within the limit.
static int time_to_start(VentRig &r, int limit) {
  for (int t = 0; t < limit; t += 10) {
    if (r.count(0x01) > 0) return t;
    r.run(10);
  }
  return -1;
}

static void test_start_while_ventilating() {
  {  // climate from FAN_ONLY to HEAT: stop, wait for standby, start
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_FAN_LOW);
    r.run(5000);
    CHECK(r.status == VENTILATION && !r.hub.start_is_waiting());
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    CHECK(r.hub.start_is_waiting());
    r.run(100);
    CHECK(r.sent_stops() == 1 && r.count(0x01) == 0);
    const int t = time_to_start(r, 10000);
    CHECK(t >= 1900 && t <= 3500);
    CHECK(!r.hub.start_is_waiting() && r.climate.mode == climate::CLIMATE_MODE_HEAT);
    r.run(30000);
    CHECK(r.status == RAMP_UP && r.count(0x01) == 1 && r.sent_stops() == 1);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_HEAT && r.climate.action == climate::CLIMATE_ACTION_HEATING);
    CHECK(!r.fan.state);
  }
  {  // from standby nothing changes: no stop, no waiting
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    CHECK(!r.hub.start_is_waiting());
    r.run(400);
    CHECK(r.count(0x01) == 1 && r.sent_stops() == 0);
  }
  {  // start button: the power setting, not the fan level
    VentRig r(true);
    r.stored = {0, 0x78, 4, 0x14, 2, 3};
    r.run(5000);
    r.fan.turn_on(7);
    r.run(15000);
    r.start.press();
    r.run(8000);
    CHECK(r.status == RAMP_UP && r.sent_stops() == 1 && r.count(0x01) == 1);
    CHECK((r.stored == Bytes{0xFF, 0xFF, 4, 0x14, 2, 3}));
    r.stop.press();
    r.run(15000);
    CHECK(r.status == STANDBY && r.stored[5] == 3 && r.power.state == 3);
  }
  {  // heating to a temperature afterwards does not lose the power setting either
    VentRig r(true);
    r.stored = {0, 0x78, 4, 0x14, 2, 9};
    r.run(5000);
    r.fan.turn_on(2);
    r.run(15000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(8000);
    CHECK(r.status == RAMP_UP && r.count(0x01) == 1);
    r.own_power = 4;
    r.run(15000);
    r.set_mode(climate::CLIMATE_MODE_OFF);
    r.run(15000);
    CHECK(r.status == STANDBY && r.stored[5] == 9 && r.power.state == 9);
  }
  for (int how = 0; how < 3; how++) {  // switched off while the start is waiting: no ignition
    VentRig r(true);
    r.run(5000);
    r.fan.turn_on(5);
    r.run(5000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(1500);
    CHECK(r.hub.start_is_waiting() && r.status == STANDBY);
    if (how == 0) r.stop.press();
    if (how == 1) r.set_mode(climate::CLIMATE_MODE_OFF);
    if (how == 2) r.hub.stop_heater();
    CHECK(!r.hub.start_is_waiting());
    r.run(40000);
    CHECK(r.count(0x01) == 0 && r.status == STANDBY && r.climate.mode == climate::CLIMATE_MODE_OFF);
  }
  for (bool by_climate : {false, true}) {  // ventilation again instead: no ignition either
    VentRig r;
    r.run(2000);
    r.fan.turn_on(5);
    r.run(5000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(1500);
    if (by_climate)
      r.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    else
      r.fan.turn_on(8);
    CHECK(!r.hub.start_is_waiting());
    r.run(40000);
    CHECK(r.count(0x01) == 0 && r.status == VENTILATION && r.fan.state);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY);
  }
  {  // changes while waiting are part of the start, nothing else is written
    VentRig r(true);
    r.stored = {0, 0x78, 4, 0x14, 2, 3};
    r.run(5000);
    r.fan.turn_on(5);
    r.run(5000);
    const int writes = r.writes();
    r.start.press();
    r.run(500);
    r.power.perform(8);
    r.stop_at_target.perform(true);
    r.run(700);
    CHECK(r.count(0x01) == 0);
    r.run(6000);
    CHECK((r.stored == Bytes{0xFF, 0xFF, 4, 0x14, 1, 8}));
    r.run(15000);
    CHECK(r.writes() == writes && r.power.state == 8 && r.stop_at_target.state);
  }
  {  // new target of the climate while waiting
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    r.run(5000);
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(500);
    climate::ClimateCall call;
    call.target = 26;
    r.climate.perform(call);
    r.run(6000);
    CHECK(r.writes() == 0 && r.count(0x01) == 1 && r.last(0x01)[8] == 26);
  }
  {  // requested twice: started once, with the last values
    VentRig r;
    r.run(2000);
    r.hub.ventilate(5);
    r.run(5000);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    r.run(1500);
    CHECK(r.hub.get_phase() == AutotermPhase::STANDBY);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 7);
    r.run(1000);
    CHECK(r.hub.start_is_waiting() && r.count(0x01) == 0);  // waits for standby again
    r.run(20000);
    CHECK(r.count(0x01) == 1 && r.last(0x01)[10] == 7 && r.status == RAMP_UP);
  }
  {  // right behind the ventilation command, the status still says standby
    VentRig r;
    r.run(2000);
    r.hub.ventilate(5);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    const int t = time_to_start(r, 10000);
    CHECK(t >= 2000 && t <= 5000);
    r.run(3000);
    CHECK(r.count(0x23) == 1 && r.sent_stops() == 1 && r.status == RAMP_UP);
  }
  {  // stop lost twice: repeated, then started
    VentRig r;
    r.run(2000);
    r.hub.ventilate(5);
    r.run(5000);
    r.lose_stops = 2;
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    r.run(1900);
    CHECK(r.count(0x01) == 0 && r.status == VENTILATION);
    r.run(8000);
    CHECK(r.sent_stops() == 3 && r.count(0x01) == 1 && r.status == RAMP_UP);
  }
  {  // the heater keeps ventilating: dropped, also if it reaches standby later
    VentRig r;
    r.run(2000);
    r.set_mode(climate::CLIMATE_MODE_FAN_ONLY);
    r.run(5000);
    r.keeps_ventilating = true;
    r.set_mode(climate::CLIMATE_MODE_HEAT);
    r.run(14900);
    CHECK(r.hub.start_is_waiting());
    r.run(200);
    CHECK(!r.hub.start_is_waiting());
    r.run(10000);
    CHECK(r.climate.mode == climate::CLIMATE_MODE_FAN_ONLY);
    r.status = STANDBY;
    r.fan_level = -1;
    r.run(30000);
    CHECK(r.count(0x01) == 0 && r.climate.mode == climate::CLIMATE_MODE_OFF);
  }
  {  // standby has to last: a single report is not enough
    Rig r;
    r.feed(VENTILATION);
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    r.feed(STANDBY);  // before the stop was acknowledged, may be older
    r.feed(STOP_ACK);
    r.wait(2500);
    CHECK(r.hub.start_is_waiting());
    r.feed(STANDBY);
    r.wait(1900);
    r.feed(VENTILATION);
    r.wait(200);
    CHECK(r.hub.start_is_waiting());
    r.feed(STANDBY);
    r.wait(1900);
    CHECK(r.hub.start_is_waiting());
    r.wait(200);
    CHECK(!r.hub.start_is_waiting());
  }
  {  // connection lost while waiting: dropped, nothing is started when the heater is back
    VentRig r;
    r.run(2000);
    r.hub.ventilate(5);
    r.run(5000);
    r.alive = false;
    r.hub.start_heater(MODE_POWER_LEVEL, 15, 4);
    r.run(11000);
    CHECK(!r.hub.start_is_waiting());
    r.alive = true;
    r.run(30000);
    CHECK(r.count(0x01) == 0 && r.status == STANDBY);  // the stop is still repeated
  }
  {  // Flow 5D: unchanged, its start is sent at once
    Rig r(MODEL_FLOW_5D, true);
    r.hub.start_heater(MODE_BY_HEATER_TEMP, 40, 5);
    CHECK(!r.hub.start_is_waiting() && r.hub.tx.size() == 1 && r.hub.tx[0][4] == 1);
  }
}

int main() {
  test_status_2d();
  test_phases();
  test_status_5d();
  test_parser();
  test_commands();
  test_climate();
  test_stop();
  test_link();
  test_error();
  test_settings();
  test_stop_at_target();
  test_power_restored();
  test_tx_gap();
  test_ventilation();
  test_start_while_ventilating();
  std::printf("%d checks, %d failed\n", checks, failed);
  return failed != 0;
}
