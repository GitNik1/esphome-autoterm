# esphome-autoterm

ESPHome external component for **Autoterm** (Planar) diesel heaters — the **Air 2D**
air heater and the **Flow 5D** liquid/coolant heater. It talks the heater's UART bus
directly — reading live status and sending control commands — so the heater can be
monitored and controlled from Home Assistant without the original control panel.

> **Model select:** the bus protocol is identical across models; only a few status
> bytes differ. Pick your heater with `model: air_2d` (default) or `model: flow_5d`.
> The 5D mapping (coolant temp, water pump, intake on byte 4) is **research-derived
> and not yet hardware-verified** — see [`PROTOCOL_5D.md`](PROTOCOL_5D.md). Run in
> receive-only mode and compare frames before trusting the 5D control path.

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
  model: air_2d            # air_2d (default) or flow_5d
  update_interval: 1s      # how often the heater is polled (0x0F)
  voltage:
    name: "Heater Voltage"
  core_temperature:
    name: "Heater Core Temperature"
  panel_temperature: cabin_temp  # sensor id sent in the 0x11 keepalive (default 20 °C)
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

The Air 2D status frame has **no** intake or external air temperature (P3 is
only the echo of the 0x11 panel temperature, P4 is a constant `0x7F`), so
`intake_temperature` is rejected for `air_2d` and `external_temperature` was
removed. Feed a real cabin sensor via `panel_temperature` instead — the heater
regulates against it in mode "By T panel".

All sensor blocks are **optional** — omit any you don't need. See
[`example.yaml`](example.yaml) for a full config with control buttons and a
target-temperature number.

### Flow 5D (liquid heater)

The Flow 5D runs the bus at **2400 baud** (not 9600!) and reports a different,
verified 18-byte status layout. Set `baud_rate: 2400` on the UART and
`model: flow_5d`. Currently published from real captures: `coolant_temperature`
(byte 4, = water temp), `voltage`, `core_temperature`, run state. Fan / fuel-pump
/ water-pump positions are **not yet decoded** (need a steady-state heating
capture), so those sensors stay empty on the 5D for now — see
[`PROTOCOL_5D.md`](PROTOCOL_5D.md).

```yaml
uart:
  id: heater_uart
  tx_pin: GPIO17
  rx_pin: GPIO16
  baud_rate: 2400          # Flow 5D bus speed

autoterm:
  id: heater
  uart_id: heater_uart
  model: flow_5d
  coolant_temperature:     # 5D byte 4 = water/coolant temp (verified)
    name: "Heater Coolant Temperature"
  voltage:
    name: "Heater Voltage"
  core_temperature:        # 5D byte 7 (tentative: heat exchanger)
    name: "Heater Core Temperature"
  run_state:
    name: "Heater State"
  experimental_control: false  # true = allow the UNDECODED 5D start (00 <temp>)
```

The 5D start command is not decoded yet (one capture: `00 28`). Without
`experimental_control: true`, `start_heater()` and climate HEAT are ignored on
the 5D with a warning; `stop_heater()` always works.

### Climate

```yaml
climate:
  - platform: autoterm
    autoterm_id: heater      # Air 2D: OFF / HEAT (By T panel, 1–30 °C) / FAN_ONLY
    name: "Heater"           #         fan LOW/MEDIUM/HIGH = ventilation level 3/6/9
    power: 5                 # 2D power byte for start/settings
```

On the Flow 5D the climate shows the coolant temperature and heating action;
it offers HEAT (target 20–90 °C) only with `experimental_control: true`. The
climate follows the heater state, so a start/stop from the original panel is
reflected after a few seconds. The old `as_climate:` option is replaced by this
platform.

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

## Tools — bus sniffer (Arduino Mega)

[`tools/autoterm_sniffer_mega/`](tools/autoterm_sniffer_mega/) is a passive,
**receive-only** logger used to reverse-engineer the protocol. It taps both bus
directions on an Arduino Mega 2560 (4 hardware UARTs, 5 V logic) and prints each
frame, direction-labelled and CRC-checked, to USB serial @ 115200.

**Wiring** — the Mega is 5 V, so the bus connects *directly* to the RX pins
(no level shifter); just share GND. (Never connect anything to the Mega TX pins —
the sniffer only listens.)

```
Heater TX line ──► pin 17  (Serial2 RX)
Panel  TX line ──► pin 19  (Serial1 RX)
Heater GND ─────► Mega GND
```

**Auto-baud:** with `AUTO_SCAN` on (default) it cycles 2400 / 4800 / 9600 / 1200 /
19200, counts valid `0xAA`+CRC frames and locks onto the right one — the **Air 2D
runs at 9600, the Flow 5D at 2400**. Run it *while the panel and heater are talking*,
then open the Serial Monitor at 115200:

```
  2400 baud -> 8 valid frames
>> locking onto 2400 baud
---- live capture ----
PANEL  AA 03 00 00 0F 58 7C | CRC ok
HEATER AA 04 12 00 0F 00 01 00 1C 1B 00 7A 1A ... | CRC ok
```

> A capture full of `0x00/0x78/0x80/0xF8` means the baud was ~4× too high (each
> real bit sampled four times) — let `AUTO_SCAN` find the correct rate.

## Roadmap

- [ ] Full panel emulation: baud probing, init (`0x04`/`0x06`), cyclic `0x11` keep-alive
- [ ] Native `climate` thermostat entity
- [ ] Error/fault-code text sensor
- [ ] **5D:** locate fan / fuel-pump / water-pump / flame bytes from a heating capture
- [ ] **5D:** decode the 2-byte `0x01` Start payload and enable the control path

## Credits

Protocol groundwork: schlussdienst.net (Planar 2D notes), grimoire314 reverse
engineering, and the prclm/AutotermHeaterController Python reference. Byte map in
this repo refined from first-hand 2D bus captures (see [`docs/logs/`](docs/logs/)).

## License

MIT — see [LICENSE](LICENSE).
