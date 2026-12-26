# Autoterm Air 2D: protocol byte map

> Reference for the **Air 2D**, derived from the captures in [`docs/logs/`](docs/logs/)
> (files `2d_*`) and compared with the published notes listed under [Sources](#8-sources).
> Where captures and notes disagree, the capture wins.
> For the liquid heater see [`PROTOCOL_5D.md`](PROTOCOL_5D.md).
>
> All values are **hexadecimal** unless a unit is given. In the logs, "Display" is
> panel → heater and "Heater" is heater → panel.

---

## 1. Frame format

```
AA | SRC | LEN | 00 | CMD | PAYLOAD[LEN] | CRC_HI | CRC_LO
```

| Field   | Size | Meaning                                                |
|---------|------|--------------------------------------------------------|
| `AA`    | 1    | Preamble                                               |
| `SRC`   | 1    | `03` = panel → heater (request), `04` = heater → panel |
| `LEN`   | 1    | Number of payload bytes (after `CMD`)                  |
| `00`    | 1    | Constant                                               |
| `CMD`   | 1    | Command / message type                                 |
| Payload | LEN  | Depends on the command                                 |
| CRC     | 2    | **CRC16-MODBUS** over all bytes from `AA` up to the CRC |

- Strict request → response, about one message per second (a mix of `11`, `02` and `0F`).
- The heater handles **one request at a time**: with `11` and `0F` sent back to back, an Air 2D
  answered only the `11`, in every cycle. The component keeps 300 ms between its frames, with
  that the same heater answers every request.
- UART 9600 baud, 8N1, **5 V** level: an ESP needs a level shifter to 3.3 V.
- The CRC (poly `A001`, init `FFFF`) is appended **high byte first**. Example:
  `AA 03 00 00 0F` has the CRC `587C` and is sent as `AA 03 00 00 0F 58 7C`.

---

## 2. Commands (CMD)

| CMD  | Sent by panel | Function                                  | Example from the logs                      |
|------|---------------|-------------------------------------------|--------------------------------------------|
| `01` | LEN 6         | **Start** the heater (mode/temp/power)    | `AA,3,6,0,1,FF,FF,4,F,0,5`                 |
| `02` | LEN 0 or 6    | **Settings**: LEN 0 = read, LEN 6 = write | `AA,3,0,0,2` / `AA,3,6,0,2,FF,FF,2,1E,0,5` |
| `03` | LEN 0         | **Stop** (heating and ventilation)        | `AA,3,0,0,3`, acknowledged with `AA,4,0,0,3` |
| `04` | LEN 0         | Read the **serial number** (startup only) | reply `AA,4,5,0,4,18,7A,xx,xx,xx`          |
| `06` | LEN 0         | Read the firmware version (startup only)  | reply `AA,4,5,0,6,2,1,7,3,3`               |
| `0F` | LEN 0         | **Read status**, 19-byte reply            | `AA,3,0,0,F`                               |
| `11` | LEN 1         | Report the **panel temperature** (echoed) | `AA,3,1,0,11,12`                           |
| `23` | LEN 4         | **Ventilation only**, set the fan level   | `AA,3,4,0,23,FF,FF,6,F`                    |

`03` is **stop** on the Air 2D, not "ventilation" as in the grimoire314 notes.

> **Before you publish your own captures:** the reply to `04` contains the unique
> serial number of the heater. Mask it together with its CRC, as done here with `xx`.

---

## 3. Settings payload (CMD `01` start and `02` write, LEN 6)

```
FF FF | MODE | TEMP | VENT | POWER
```

| Pos | Field   | Values                                                                              |
|-----|---------|-------------------------------------------------------------------------------------|
| 0–1 | `FF FF` | Work time in minutes (uint16 BE) in other notes; reads `00 78` = 120 or `FF FF` here |
| 2   | MODE    | `01` = heater temp · `02` = panel temp · `03` = air temp · `04` = power level       |
| 3   | TEMP    | Target in °C (log: `11` → `1E` = 17 → 30 °C while adjusting)                        |
| 4   | VENT    | `01` = stop burning above the target, restart below · `02` = off, reduce the power at the target · `00` = not set (see below) |
| 5   | POWER   | Power level `0`–`9`, not always the setting when read (see below)                   |

A write is answered with the payload, except for VENT `00` (see below). While the heater is
heating to a temperature, the reply also repeats a POWER that it does not use. Read again
(LEN 0) to be sure that a value was accepted.

**VENT:** `00` does not switch it off. An Air 2D that had stored `01` answered `00` with `01`
and kept it, both in a write (`02`) and in a start (`01`). `02` switches it off: the same heater
accepted it and returned `02` in every read afterwards. The schroeder-robert and kalutep notes
also list `02` as "off". The panel in our captures always sends `00`.

**POWER when reading:** while ventilating it contains the fan level (`05` → `06` → `07` in the
`2d_ventilation_level_*.txt` captures), while heating to a temperature the level the heater has
chosen itself (`05` → `04` → `03` in a run with MODE `01`). This value **stays behind as the
setting** when the heater is back in standby: 9 before, 6 after ventilating with level 6. The
component writes the previous value again.

## 4. Ventilation payload (CMD `23`, LEN 4)

```
FF FF | LEVEL | 0F
```

The reply repeats the payload with the actual fan speed in the last byte (e.g. `41`).

| Level | Shown on the panel | File                         |
|-------|--------------------|------------------------------|
| `05`  | default            | `2d_ventilation_level_5.txt` |
| `06`  | about 70 %         | `2d_ventilation_level_6.txt` |
| `07`  | about 80 %         | `2d_ventilation_level_7.txt` |

In the captures the panel starts ventilation only from standby. The reaction of a burning heater
is unknown, so the component does not send `23` in that state.

**A start (`01`) while ventilating does not ignite.** An Air 2D acknowledged it five times with the
usual reply and took over mode, target and power, but stayed in state 3.23 and used the power as the
fan level. After a stop (`03`) it reports standby within a second, and the same start ignites from
there. The component therefore stops the ventilation first.

---

## 5. Status reply (CMD `0F`), 19 payload bytes

Frame: `AA 04 13 00 0F  P0..P18  CRC_HI CRC_LO`

`P` is the payload index (P0 = first byte after CMD), "Abs" the position in the whole
frame (Abs = P + 5).

| P       | Abs   | Field                       | Scaling / values                                         | Confidence |
|---------|-------|-----------------------------|----------------------------------------------------------|------------|
| **P0**  | 5     | **Major state**             | see the table below                                      | high |
| **P1**  | 6     | **Minor state**             | see the table below                                      | high |
| P2      | 7     | Error code                  | see [Error codes](#error-codes), always `00` in the logs | from other notes |
| P3      | 8     | Intake air temperature      | int8, °C                                                 | medium |
| P4      | 9     | External sensor             | always `7F` = no sensor connected                        | from other notes |
| **P5–6** | 10–11 | **Supply voltage**         | uint16 BE × 0.1 V (`00 80` = 12.8 V)                     | high |
| **P7–8** | 12–13 | **Heat exchanger temperature** | uint16 BE in **Kelvin** (`01 25` = 293 K = 20 °C)     | high |
| **P9**  | 14    | **Operating state**         | `0` off · `1` starting · `4` running · `5` cooling down · `6` seen with state 1.1 · `8` ventilation | high |
| P10     | 15    | unknown                     | always `00`                                              | – |
| **P11** | 16    | **Combustion fan setpoint** | plateau at `46`                                          | high |
| **P12** | 17    | **Combustion fan actual**   | `45`–`47` at the plateau                                 | high |
| P13     | 18    | unknown                     | always `00`, maybe the high byte of P14                  | low |
| **P14** | 19    | **Fuel pump**               | × 0.01 Hz (`96` = 1.50 Hz)                               | high |
| P15     | 20    | unknown                     | always `00`                                              | – |
| P16     | 21    | unknown                     | always equal to P14                                      | low |
| **P17** | 22    | **Glow plug**               | high during ignition, `00` at full power                 | qualitative |
| P18     | 23    | unknown                     | `60` in all captures, `61` seen once later in standby    | – |

Notes:

- **P3 is not an echo of the panel temperature.** In 141 of 173 status frames it differs
  from the value the panel last reported with `11`, e.g. 12 °C against 19 °C.
- **P7–8 in Kelvin** matches a cold heater: 20 °C with the panel at 20 °C. P8 on its own
  would read 37 °C.

### Major and minor state

| P0.P1 | P9  | Meaning                      | Seen in the logs                              | Component shows |
|-------|-----|------------------------------|-----------------------------------------------|-----------------|
| 0.1   | `0` | Standby                      | yes                                           | `Standby`       |
| 1.0   | `1` | Start sequence / purge       | yes, first state after the start command      | `Ignition`      |
| 1.1   | `6` | Purge, waiting for demand    | yes                                           | `Ignition`, with P11 = 0 `Waiting` |
| 2.0–2.3 | `1` | Glow plug, ignition        | 2.0–2.2                                       | `Ignition`      |
| 2.4   | `1` | Ramp-up, flame burning       | yes                                           | `Heating`       |
| 3.0   | `4` | **Regular heating**          | yes                                           | `Heating`       |
| 3.4   | `5` | Stops burning, no demand     | yes, far above the target                     | `Shutdown`      |
| 3.`23` | `8` | Ventilation only            | yes                                           | `Ventilation`   |
| 4.0   | `5` | Cooling down after a stop    | yes                                           | `Cooldown`      |

The major state `3` alone is ambiguous. 3.0 means regular heating and not a shutdown: in a run
with this component it followed two minutes after 2.4 had begun and lasted until the stop
command, with the fuel pump running and the temperature rising. A stop then led directly to 4.0.

A start normally passes 1.1 within two seconds. Started with MODE `01` while the intake air (P3)
is above the target, an Air 2D **waits in 1.1**, with the combustion fan at 0 (P11 and P12), no glow
plug and no fuel. Raising the target from 4 to 30 °C after 73 s at 21 °C intake air led to 2.0 within
a second. So a waiting heater can ignite by itself at any time. A stop from 1.1 leads directly to
standby, without cooling down.

3.4 followed when the target was lowered from 30 to 4 °C while heating at 18 °C intake air, with VENT
`02`: the fuel pump stopped within seconds, the glow plug came on for a while and the fan kept
running at 50. A stop after 2.5 minutes led to 4.0. What follows without a stop has not been
recorded, probably waiting in 1.1.

### Error codes

P2, for both heater families. From the kalutep notes, not seen in our own captures.

| Code (decimal) | Meaning                                        |
|----------------|------------------------------------------------|
| 0  | No error                                                   |
| 1  | Overheating (air: heat exchanger, liquid: coolant)         |
| 2  | Still too hot at shutdown                                  |
| 5  | Flame sensor                                               |
| 6  | Temperature sensor (air: intake air, liquid: coolant)      |
| 9  | Glow plug                                                  |
| 10 | Fan motor                                                  |
| 11 | Intake air sensor (air heaters)                            |
| 12 | Supply voltage too high                                    |
| 13 | Ignition failed twice                                      |
| 14 | Water pump (liquid heaters)                                |
| 15 | Supply voltage too low                                     |
| 16 | Ventilation time exceeded during shutdown                  |
| 17 | Fuel pump                                                  |
| 20 | No communication with the panel                            |
| 29 | Flame went out during operation                            |
| 30 | Flame detected before the start                            |
| 31 | Overheating at the outlet (air heaters)                    |
| 33 | Locked after three overheatings in a row                   |
| 37 | Locked after three failed starts or overheatings in a row  |
| 78 | Flame went out and the restart failed (liquid heaters)     |

---

## 6. Reference frames from the logs

```
Standby:      AA,4,13,0,F, 0,1,0,12,7F,0,83,1,25,0,0,0,0,0,0,0,0,0,60, ..      (0.1)
Start:        AA,4,13,0,F, 1,0,0,12,7F,0,82,1,29,1,0,17,1B,0,0,0,0,0,60, ..    (1.0)
Ramp-up:      AA,4,13,0,F, 2,4,0,A,7F,0,80,1,98,1,0,46,46,0,96,0,96,0,60, ..   (2.4, 135 °C, pump 1.5 Hz)
Heating:      AA,4,13,0,F, 3,0,0,C,7F,0,7F,1,A1,4,0,46,46,0,96,0,96,0,60, ..   (3.0, 144 °C, pump 1.5 Hz)
Cooling down: AA,4,13,0,F, 4,0,0,D,7F,0,74,1,A2,5,0,46,47,0,0,0,0,35,60, ..    (4.0, 145 °C, pump off)
Ventilation:  AA,4,13,0,F, 3,23,0,12,7F,0,83,1,24,8,0,41,42,0,0,0,0,0,60, ..   (3.23)
```

---

## 7. Open points

1. **State 3.4**: seen when there is no demand, not after a stop (3.0 goes directly to 4.0). The
   state after it has not been recorded.
2. **P4**: needs a capture with a connected external sensor.
3. **P13–P16**: unknown, see the table.
4. **VENT (settings byte 4)**: what it does at the target is from the kalutep notes and the PU-27
   manual (`-` / `+`), not from our own captures. With `02` the heater still stops burning when it
   is far above the target (14 °C in our run).
5. **Work time (settings bytes 0–1)**: whether `FF FF` means "unlimited" is not confirmed.
6. **Keepalive (`11`)**: the frame must be sent in every polling cycle, otherwise the
   heater stays in ignition (reproduced). The component sends 20 °C if no
   `panel_temperature` sensor is configured.
7. **Error codes (P2)**: needs a capture of a real fault.
8. **MODE `01` (heater temp)**: it reacts to the target as if it regulates against its intake air
   (P3), see 1.1 and 3.4 above. Regulating close to the target has not been recorded. P3 fell from
   18 to 11 °C while heating in `2d_heating_until_warm.txt`, so it depends on where the heater
   draws its air from.
9. **Ventilation levels**: 1, 3, 5, 6, 7 and 9 have been accepted, 2, 4 and 8 have not been tried.

---

## 8. Sources

- schlussdienst.net, `html/planar-2d-protocol.md`
- grimoire314.wordpress.com, "Autoterm/Planar diesel heater reverse engineering (part 2)"
- kalutep/AutotermHeaterController, `serial_communication_protocol.md`
- schroeder-robert/autoterm-air-2d-serial-control
- prclm/AutotermHeaterController (Python reference)
- daoudeddy/cdh-esphome (example of a UART component for ESPHome)
- Own captures: [`docs/logs/`](docs/logs/), files `2d_*`
