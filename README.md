# esphome-autoterm

ESPHome external component for **Autoterm** (Planar) diesel heaters — the **Air 2D**
air heater and the **Flow 5D** liquid/coolant heater. It talks the heater's UART bus
directly — reading live status and sending control commands — so the heater can be
monitored and controlled from Home Assistant without the original control panel.

> **Pick your heater** with `model: air_2d` (default) or `model: flow_5d`. The frame
> format is the same, but baud rate, status layout and start command differ.

| | Air 2D | Flow 5D |
|---|---|---|
| Baud rate | 9600 | 2400 |
| Status | decoded from captures | voltage, coolant temperature, standby and preheat decoded; fan, fuel pump and water pump still unknown |
| Start / stop | frames of the original panel, start, heating and stop checked on a heater | stop uses the 2D frame (no 5D capture yet); start is a guess and off by default (`experimental_control`) |
| Byte map | [`PROTOCOL.md`](PROTOCOL.md) | [`PROTOCOL_5D.md`](PROTOCOL_5D.md) |

The component replaces the original control panel. It does not emulate the panel's
startup sequence (baud-rate probing, init frames).

## Features

- Live sensors from the heater status frame:
  - supply voltage, heat-exchanger (core) and intake air temperature
  - combustion fan setpoint / actual, fuel-pump frequency
  - run state (text) and a running (binary) flag
  - error code and connection to the heater
- `climate` platform (off / heat / fan only)
- Settings of the Air 2D as entities: mode, target temperature, power, behaviour at the
  target, plus start and stop buttons
- Ventilation of the Air 2D as a `fan` entity with level 1–9
- Control methods callable from automations / buttons / numbers:
  - `start_heater(mode, temp, power)`, `start_with_settings()`, `stop_heater()`
  - `set_target_temperature(temp)`, `ventilate(level)`
  - `report_panel_temperature(temp)`, `request_status()`

## Hardware / wiring

The heater bus is **5 V UART**, request/response, ~1 message per second.

- Use a **logic-level shifter** between the 5 V bus and the 3.3 V ESP.
- Connect heater **TX → ESP RX**, **ESP TX → heater RX**, and common **GND**.
- Baud rate: **9600** for the Air 2D, **2400** for the Flow 5D. Other rates are
  rejected when the configuration is validated.

> ⚠️ **Safety:** this drives a fuel-burning appliance. Use it at your own risk (see
> [LICENSE](LICENSE)) and keep the original panel at hand.

**Test receive-only first.** Leave out `tx_pin` in the `uart:` block, connect only heater
TX → ESP RX and GND, and keep the original panel connected. The panel polls the heater,
the component just reads the answers. Compare the sensors with the panel. As soon as
`tx_pin` is set and wired, the component polls the heater itself: then disconnect the
panel, because both would drive the same line.

## Installation

```yaml
external_components:
  - source: github://GitNik1/esphome-autoterm@v1.0.0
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
  intake_temperature:
    name: "Heater Intake Temperature"
  panel_temperature: cabin_temp  # id of a cabin sensor, sent to the heater (default 20 °C)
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
  connected:
    name: "Heater Connected"
  error:
    name: "Heater Error"
```

With `panel_temperature` the heater gets the temperature of your own cabin sensor and
regulates against it in the mode "By T panel". `core_temperature` is the heat exchanger,
`intake_temperature` the air drawn in by the heater. An external sensor connected to the
heater is not supported yet.

`run_state` shows one of these texts:

| Text | Meaning | `running` on the Air 2D |
|---|---|---|
| `Standby` | off, waiting | off |
| `Ignition` | purge, glow plug, ignition | on |
| `Waiting` | started, but the target is already reached (Air 2D) | off |
| `Heating` | flame burning | on |
| `Shutdown` | flame going out because no more heat is needed | off |
| `Ventilation` | fan only | off |
| `Cooldown` | fan cools the heat exchanger after a stop | off |
| `No connection` | the heater does not answer | unknown |

**`Waiting` is not off:** the heater ignites by itself as soon as the temperature falls below the
target. The climate shows heat with the action idle meanwhile. Do not use `running` to decide
whether the heater is switched on.

On the Flow 5D `running` is on in every state except `Standby`, because only standby and
preheat have been captured there.

**Lost connection:** if the heater sends no status for 10 seconds (at least 5 poll
intervals), `connected` turns off and the other sensors become unknown instead of keeping
their last value. The climate keeps its mode, because the heater may still be burning.

**Errors:** `error` shows `OK` or the code with its meaning, e.g. `13: Ignition failed`. The
meanings come from other projects (see [`PROTOCOL.md`](PROTOCOL.md#error-codes)); none of
them has occurred in our own captures. The component cannot reset a locked heater.

All sensor blocks are **optional** — omit any you don't need. See
[`example.yaml`](example.yaml) for a full config with settings, control buttons and climate.

### Flow 5D (liquid heater)

The Flow 5D runs the bus at **2400 baud** (not 9600!) and reports a different,
verified 18-byte status layout. Set `baud_rate: 2400` on the UART and
`model: flow_5d`. Currently published from real captures: `coolant_temperature`
(byte 4, = water temp), `voltage`, `core_temperature` (tentative), run state. Fan / fuel-pump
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
    autoterm_id: heater      # Air 2D: OFF / HEAT (1–30 °C) / FAN_ONLY
    name: "Heater"           #         fan LOW/MEDIUM/HIGH = ventilation level 3/6/9
    power: 5                 # 2D power byte for start/settings
    temperature_source: panel  # Air 2D: panel (default) or heater
```

On the Air 2D, `temperature_source` selects the room temperature the heater regulates against
and the climate shows:

| `temperature_source` | Sensor | Heater mode |
|---|---|---|
| `panel` | `panel_temperature` of the hub, which must be set. Without it the heater always gets 20 °C and cannot regulate. | By T panel |
| `heater` | The heater's own sensor in the intake air, no extra sensor needed. Only useful if the heater draws its air from the room. After heating, the warm heater can raise its own reading for a while. | By T heater |

`heater` has been tested on an Air 2D for starting, heating and stopping, but not yet until the
target was reached. Heating with `panel` has not been tested with this component yet.

On the Flow 5D the climate shows the coolant temperature and heating action;
it offers HEAT (target 20–90 °C) only with `experimental_control: true`. The
climate follows the heater state, so a start/stop from the original panel is
reflected after a few seconds. Choosing OFF always sends the stop command, even if
the climate already shows OFF.

FAN_ONLY can only be switched on from standby, see [Ventilation](#ventilation). Otherwise the
climate keeps its mode. Changing from FAN_ONLY to HEAT works, but takes a few seconds longer.

A stop, from the climate or from `stop_heater()`, is repeated every second until the
heater acknowledges it. A later start or ventilation command replaces it.

### Settings, start and stop

```yaml
select:
  - platform: autoterm
    autoterm_id: heater
    mode:                    # By T heater / By T panel / By T air / By power
      name: "Heater Mode"

number:
  - platform: autoterm
    autoterm_id: heater
    target_temperature:      # 1–30 °C, for the three "By T" modes
      name: "Heater Target Temperature"
    power:                   # level 0–9, for "By power"
      name: "Heater Power"

switch:
  - platform: autoterm
    autoterm_id: heater
    stop_at_target:          # off = reduce the power at the target, on = stop burning
      name: "Heater Stop at Target"

button:
  - platform: autoterm
    autoterm_id: heater
    start:                   # starts with the settings above
      name: "Heater Start"
    stop:
      name: "Heater Stop"
```

Use the entities you need. All of them are for the Air 2D, only `stop` also works on the
Flow 5D.

- **The values come from the heater.** They are read every 10 seconds, so there are no
  initial values and a restart of the ESP changes nothing in the heater.
- **Changes are confirmed.** A change is written and read back. If the heater does not
  accept it after three attempts, the entity returns to the value of the heater.
- **Nothing is guessed.** The heater only takes all values together. Until they have been
  read once, changes and `start` are ignored with a warning in the log.
- **While ventilating**, the heater reports the fan level in place of the power. The power
  keeps its last value and changes are written when the ventilation ends.
- **Your power setting comes back.** The heater overwrites it with the fan level, and with a
  level of its own choice while it heats to a temperature. The component writes your value
  again when the heater is back in standby. This does not work if the ESP was restarted in the
  meantime.

"By T panel" regulates against `panel_temperature`. Without that option the heater always
gets 20 °C.

The climate uses "By T panel" or "By T heater" (see [Climate](#climate)) with its own target
and `power` and turns `stop_at_target` off. These entities then show the values of the climate.
Afterwards the power returns to your setting, mode and target temperature stay.
Use the climate to heat to a room temperature, and these entities to choose mode and power
yourself.

### Ventilation

```yaml
fan:
  - platform: autoterm
    autoterm_id: heater      # Air 2D, speed 1–9 = fan level
    name: "Heater Ventilation"
```

Optional, and independent of the climate, which offers three levels. You can use both, they
show the same state.

- **Only from standby:** while the heater is burning or cooling down, switching on is ignored
  with a warning in the log. How the heater reacts to the ventilation command with a burning
  flame has not been captured. This also applies to the climate and to `ventilate()`. The
  level can be changed while ventilating.
- **Switching off** only stops the ventilation, never the heating.
- **Starting to heat while ventilating:** the Air 2D acknowledges such a start but does not
  ignite. The component therefore stops the ventilation, waits until the heater has been in
  standby for two seconds and starts then. A stop or a new ventilation command in the meantime
  cancels the start. If the heater does not reach standby within 15 seconds, the start is dropped
  with a warning in the log.

### Home Assistant dashboard

[`docs/home-assistant-dashboard.yaml`](docs/home-assistant-dashboard.yaml) is a ready-made
dashboard for the Air 2D with built-in cards only:

![Air 2D dashboard: thermostat, settings and status](docs/dashboard.png)

- **Heater:** a coloured card with the current state, the error if there is one, and the climate
  as a thermostat card (off / heat / fan only, three fan levels).
- **Settings:** mode, target temperature, power, stop at target, start, stop and ventilation.
  Start asks for confirmation.
- **Status:** state, error, connection, voltage and temperatures, with graphs of the last 6 hours.

To use it, create an empty dashboard, open **Edit → ⋮ → Raw configuration editor** and paste the
file. It is written for the entities in [`example.yaml`](example.yaml). Your entity IDs can start
differently: replace `autoterm_2d_heater` with the beginning of your own, and remove the cards you
have no entity for.

### Control from lambdas

```cpp
id(heater).start_heater(autoterm::MODE_BY_PANEL_TEMP, 22, 5);  // mode, °C, power 0–9
id(heater).start_with_settings();  // like the start button, needs one of the entities above
id(heater).set_target_temperature(22);
id(heater).ventilate(6);     // fan level 0–9, only from standby or while ventilating
id(heater).stop_heater();
```

## Protocol

The reverse-engineered byte maps are in [`PROTOCOL.md`](PROTOCOL.md) (Air 2D) and
[`PROTOCOL_5D.md`](PROTOCOL_5D.md) (Flow 5D). Frame format:

```
AA | SRC | LEN | 00 | CMD | PAYLOAD[LEN] | CRC16_HI | CRC16_LO
```

`SRC` = `0x03` panel→heater / `0x04` heater→panel. Checksum is **CRC16-MODBUS**
(poly `0xA001`, init `0xFFFF`), appended big-endian (HI then LO).

## Testing

The host tests run the real component code (parser, status decoding, commands and all
platforms) against captured frames and a simulated heater, without ESPHome or hardware:

```bash
C=components/autoterm
g++ -std=gnu++20 -Wall -Wextra -Werror -fsanitize=address,undefined -I test/host/stubs \
  test/host/test_component.cpp $C/*.cpp $C/*/*.cpp -o test_component
./test_component
```

[`test/test_logic.ps1`](test/test_logic.ps1) re-implements the CRC, frame builder and
status decoder and needs no C++ toolchain:

```powershell
pwsh -File test/test_logic.ps1
```

CI runs both and compiles the configurations in [`test/`](test/) and
[`example.yaml`](example.yaml) with the current ESPHome release (ESP-IDF and Arduino).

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

- [ ] Full panel emulation: baud probing and init (`0x04`/`0x06`)
- [ ] **2D:** external temperature sensor (needs a capture with a connected sensor)
- [ ] **5D:** locate fan / fuel-pump / water-pump / flame bytes from a heating capture
- [ ] **5D:** decode the 2-byte `0x01` Start payload, then drop `experimental_control`

## Credits

Protocol groundwork by others: schlussdienst.net (Planar 2D notes), grimoire314 (reverse
engineering), [kalutep](https://github.com/kalutep/AutotermHeaterController),
[prclm](https://github.com/prclm/AutotermHeaterController) and
[schroeder-robert](https://github.com/schroeder-robert/autoterm-air-2d-serial-control).
[cdh-esphome](https://github.com/daoudeddy/cdh-esphome) served as an example of a UART
component for ESPHome. The byte maps in this repo are refined with our own bus captures
(see [`docs/logs/`](docs/logs/)).

This project is not affiliated with Autoterm.

## License

MIT — see [LICENSE](LICENSE).
