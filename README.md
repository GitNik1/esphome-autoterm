# esphome-autoterm

ESPHome external component for the **Autoterm 2D** (Planar) diesel parking heater.
It talks the heater's UART bus directly — reading live status and sending control
commands — so the heater can be monitored and controlled from Home Assistant without
the original control panel.

> **Status: working proof of concept.** Reading status (`0x0F`) and sending
> Start / Stop / Set-Temperature / Ventilate commands are implemented. The CRC,
> frame parser and status decoder are verified byte-for-byte against real bus
> captures (see [`test/`](test/) and [`docs/logs/`](docs/logs/)). The full panel
> handshake (baud-rate probing, init, cyclic keep-alive) is **not yet** emulated.

## Features

- Live sensors from the heater status frame:
  - supply voltage, heat-exchanger (core) temperature
  - combustion fan setpoint / actual, fuel-pump frequency
  - run state (text) and a running (binary) flag
- Control methods callable from automations / buttons / numbers:
  - `start_heater(mode, temp, power)`, `stop_heater()`
  - `set_target_temperature(temp)`, `ventilate(level)`
  - `report_panel_temperature(temp)`, `request_status()`

## Hardware / wiring

The heater bus is **5 V UART**, request/response, ~1 message per second.

- Use a **logic-level shifter** between the 5 V bus and the 3.3 V ESP.
- Connect heater **TX → ESP RX**, **ESP TX → heater RX**, and common **GND**.
- Baud rate: the panel auto-negotiates; **9600** is the common default
  (try 19200 / 38400 if you see no valid frames).

> ⚠️ **Safety:** this drives a fuel-burning appliance. Test in **receive-only**
> mode first and compare the frames the component sends against a known-good
> capture before enabling control. Use at your own risk (see LICENSE).

## Installation

```yaml
external_components:
  - source: github://GitNik1/esphome-autoterm@main
    components: [autoterm]
```

During development you can also load it from a local folder:

```yaml
external_components:
  - source:
      type: local
      path: components
    components: [autoterm]
```

## Configuration

```yaml
uart:
  id: heater_uart
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 9600

autoterm:
  id: heater
  uart_id: heater_uart
  update_interval: 1s      # how often the heater is polled (0x0F)
  voltage:
    name: "Heater Voltage"
  core_temperature:
    name: "Heater Core Temperature"
  fan_setpoint:
    name: "Heater Fan Setpoint"
  fan_actual:
    name: "Heater Fan Actual"
  fuel_pump:
    name: "Heater Fuel Pump"
  run_state:
    name: "Heater State"
  running:
    name: "Heater Running"
```

All sensor blocks are **optional** — omit any you don't need. See
[`example.yaml`](example.yaml) for a full config with control buttons and a
target-temperature number.

### Control from lambdas

```cpp
id(heater).start_heater(autoterm::MODE_BY_PANEL_TEMP, 22, 5);  // mode, °C, power 0–9
id(heater).set_target_temperature(22);
id(heater).ventilate(6);     // fan level 0–9
id(heater).stop_heater();
```

## Protocol

The full reverse-engineered byte map for the 2D variant is in
[`PROTOCOL.md`](PROTOCOL.md). Frame format:

```
AA | SRC | LEN | 00 | CMD | PAYLOAD[LEN] | CRC16_HI | CRC16_LO
```

`SRC` = `0x03` panel→heater / `0x04` heater→panel. Checksum is **CRC16-MODBUS**
(poly `0xA001`, init `0xFFFF`), appended big-endian (HI then LO).

## Testing

[`test/test_logic.ps1`](test/test_logic.ps1) re-implements the CRC, frame builder
and status decoder and checks them against real captured frames — no hardware or
C++ toolchain required:

```powershell
pwsh -File test/test_logic.ps1
```

The component also compiles cleanly under ESPHome / ESP-IDF for `esp32dev`.

> On Windows, build from a path **without spaces** and keep the PlatformIO core
> dir short (e.g. `PLATFORMIO_CORE_DIR=C:\pio`) to avoid ESP-IDF path issues.

## Roadmap

- [ ] Full panel emulation: baud probing, init (`0x04`/`0x06`), cyclic `0x11` keep-alive
- [ ] Native `climate` thermostat entity
- [ ] Decode remaining status bytes (P3, vent flag, 16-bit pump/glow pairs)
- [ ] Error/fault-code text sensor

## Credits

Protocol groundwork: schlussdienst.net (Planar 2D notes), grimoire314 reverse
engineering, and the prclm/AutotermHeaterController Python reference. Byte map in
this repo refined from first-hand 2D bus captures (see [`docs/logs/`](docs/logs/)).

## License

MIT — see [LICENSE](LICENSE).
