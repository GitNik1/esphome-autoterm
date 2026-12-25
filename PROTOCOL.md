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
| 4   | VENT    | `00` = reduce power at the target · `01` = stop burning above the target, restart below |
| 5   | POWER   | Power level `0`–`9`, not always the setting when read (see below)                   |

A write is answered with the same payload. The next read (LEN 0) returned the new values in
the captures, so read again to be sure that a value was accepted.

**POWER when reading:** while ventilating it contains the fan level (`05` → `06` → `07` in the
`2d_ventilation_level_*.txt` captures). According to the kalutep notes the heater also puts its
current power there while it is heating to a temperature. Do not write such a value back.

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
| 1.1   | `6` | Purge                        | yes                                           | `Ignition`      |
| 2.0–2.3 | `1` | Glow plug, ignition        | 2.0–2.2                                       | `Ignition`      |
| 2.4   | `1` | Ramp-up, flame burning       | yes                                           | `Heating`       |
| 3.0   | `4` | **Regular heating**          | one frame, see below                          | `Heating`       |
| 3.4   | –   | Stopping                     | no, from other notes                          | `Shutdown`      |
| 3.`23` | `8` | Ventilation only            | yes                                           | `Ventilation`   |
| 4.0   | `5` | Cooling down after a stop    | yes                                           | `Cooldown`      |

The major state `3` alone is ambiguous. That 3.0 means regular heating and not a shutdown
follows from `2d_heating_until_warm.txt`: it comes right after 2.4 without any stop
command, with the fuel pump still at 1.5 Hz and the temperature still rising. The kalutep
notes describe 3.0 the same way.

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

1. **State 3.0**: only one frame captured. A longer capture of regular heating would
   confirm it.
2. **P4**: needs a capture with a connected external sensor.
3. **P13–P16**: unknown, see the table.
4. **VENT (settings byte 4)**: `01` appears only in two settings replies
   (`2d_panel_temperature.txt`), all others have `00`. The meaning is from the kalutep notes
   and the PU-27 manual (`-` / `+`). Writing it from the component is untested.
5. **Work time (settings bytes 0–1)**: whether `FF FF` means "unlimited" is not confirmed.
6. **Keepalive (`11`)**: the frame must be sent in every polling cycle, otherwise the
   heater stays in ignition (reproduced). The component sends 20 °C if no
   `panel_temperature` sensor is configured.
7. **Error codes (P2)**: needs a capture of a real fault.
8. **MODE `01` (heater temp)**: never captured. That the heater then regulates against its
   intake air (P3) is taken from other notes. P3 fell from 18 to 11 °C while heating in
   `2d_heating_until_warm.txt`, so it depends on where the heater draws its air from.
9. **Ventilation levels** other than 5, 6 and 7 have not been captured.
10. **Writing settings (`02`)** from the component is implemented but not confirmed on a
    heater. The frames are identical to those of the panel, which only changed TEMP in the
    captures. Needed: a check of MODE, VENT and POWER.

---

## 8. Sources

- schlussdienst.net, `html/planar-2d-protocol.md`
- grimoire314.wordpress.com, "Autoterm/Planar diesel heater reverse engineering (part 2)"
- kalutep/AutotermHeaterController, `serial_communication_protocol.md`
- schroeder-robert/autoterm-air-2d-serial-control
- prclm/AutotermHeaterController (Python reference)
- daoudeddy/cdh-esphome (example of a UART component for ESPHome)
- Own captures: [`docs/logs/`](docs/logs/), files `2d_*`
