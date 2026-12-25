# Autoterm Flow 5D — Protocol Notes (status bytes partially hardware-verified)

> **Status: verified against real captures (standby + ignition).** The frame
> transport and the static status bytes below are confirmed from first-hand
> 2400-baud bus captures (see [`docs/logs/`](docs/logs/), files `5d_*`). The
> *dynamic* run bytes (fan, fuel pump, water pump, flame temp) are still 0 in the
> available captures and need a **steady-state heating capture** to locate.

## TL;DR — what's the same, what changes

The Flow **5D is a *liquid* (coolant) heater** and, crucially, **runs the bus at
2400 baud** (the Air 2D uses 9600). The frame transport is identical, but the
status payload is **18 bytes (LEN 0x12), not 19**, with a different byte layout.

| Layer | 2D (Air) | 5D (Flow / liquid) | Confidence |
|---|---|---|---|
| Bus baud rate | 9600 | **2400** | verified |
| Frame format | `AA SRC LEN 00 CMD …` | **same** | verified |
| CRC16-MODBUS, HI-then-LO | yes | **same** | verified |
| Panel status poll | `AA 03 00 00 0F 58 7C` | **identical** | verified |
| Status payload length | 19 | **18** | verified |
| Supply voltage | bytes 5–6 (uint16 BE) /10 | same | verified |
| Water/coolant temp | n/a | **byte 4** | verified (=27 °C) |
| Glow-plug / ignition flag | byte 17 | **byte 12** | verified |
| Fan / fuel / water-pump bytes | 11/12/14 | **unknown (need heating capture)** | open |

## Frame format (unchanged from 2D)

```
AA | SRC | LEN | 00 | CMD | PAYLOAD[LEN] | CRC16_HI | CRC16_LO
```

- `SRC`: `0x03` panel→heater, `0x04` heater→panel, `0x02` diagnostic broadcast, `0x00` init
- CRC16-MODBUS (poly `0xA001` reflected / `0x8005`, init `0xFFFF`), appended **HI then LO**.
  - Cross-check: schroeder-robert (Air 2D) appends `(crc>>8)` then `(crc&0xff)` → HI,LO,
    matching our 2D captures. The kalutep 4D doc states LO,HI — treat that as a
    documentation convention difference, **our 2D captures win** for the panel bus.
- 5V TTL UART, 8N1, request/response ~1 Hz. Panel autobauds (1200/2400/9600; 9600 common).

## Command set (unchanged)

| ID | Name | Dir | Payload | Purpose |
|----|------|-----|---------|---------|
| 0x01 | Start | →H | 2 or 6 | Ignition with config |
| 0x02 | Settings | ↔ | 6 | Read/update config |
| 0x03 | Stop | →H | 0 | Shutdown |
| 0x07 | Diag mode | →H | 1 | Enable 72-byte telemetry broadcast |
| 0x08 | Fan speed | →H | 1 | Direct fan control |
| 0x0B | History | ↔ | 0/7/9 | Run hours, errors |
| 0x0D | Unlock | →H | 0 | Clear hard-lock error |
| 0x0F | Status | ↔ | 0 (poll) / **18** (5D resp) | Sensor poll |
| 0x11 | Panel/controller temp | →H | 1 | Ambient temp report |
| 0x13 | Fuel pump prime | →H | 1 | Priming |
| 0x1C | Handshake | ↔ | 0 | Power-up init |
| 0x23 | Ventilation | →H | 4 | Fan-only mode |

### Start / Settings (0x01 / 0x02) — 6-byte payload of the 2D, for comparison

The 5D panel uses a different start payload, see [Control commands](#control-commands--partially-captured-not-yet-decoded).

| Off | Field | Notes |
|----|-------|-------|
| 0–1 | Work time (uint16 BE) | minutes |
| 2 | Mode | 1=heater temp, 2=panel temp, 3=external/air, 4=power level |
| 3 | Target temp | °C (1–30) |
| 4 | Ventilation flag | 0/1 |
| 5 | Power level | 0–9 |

## Status response (0x0F) — **18-byte** payload (LEN 0x12), VERIFIED

Byte offsets are payload-relative (payload starts at frame byte 5).
Reference frames (own 2400-baud captures):

```
standby :  AA 04 12 00 0F | 00 01 00 1C 1B 00 7A 1A 00 00 01 2A 00 00 00 00 00 00 | 3D 55
ignition:  AA 04 12 00 0F | 02 01 00 1C 1B 00 77 1A 00 00 01 2A FF 00 00 00 00 00 | 59 0D
```

| Off | Field | Standby | Ignition | Scaling | Conf |
|----|-------|---------|----------|---------|------|
| 0 | Major state | 00 | 02 | 0=standby, 2=ignition | verified |
| 1 | Minor state | 01 | 01 | — | verified |
| 2 | Error code | 00 | 00 | 0=none | high |
| 3 | Temperature | 1C=28 | 1C | int8 °C — 2nd coolant? (tentative) | med |
| **4** | **Coolant / water temp** | **1B=27** | 1B | int8 °C | **verified (=27 °C)** |
| 5–6 | Supply voltage | 00 7A | 00 77 | uint16 BE ÷10 → 12.2 / 11.9 V | verified |
| 7 | Temperature | 1A=26 | 1A | int8 °C — heat-exchanger? (tentative) | med |
| 8–9 | unknown | 00 00 | 00 00 | — | low |
| 10 | constant | 01 | 01 | — | low |
| 11 | constant | 2A=42 | 2A | — | low |
| **12** | **Glow-plug / ignition flag** | **00** | **FF** | 0/0xFF | verified |
| 13–17 | Fan / fuel / water-pump | all 00 | all 00 | **0 in these captures** | open |

> The dynamic bytes (fan setpoint/actual, fuel-pump Hz, water-pump on/off, flame
> temperature) sit somewhere in 8–17 but are all zero in standby + ignition. A
> capture during **steady-state heating** (fuel pump ticking, blower spinning,
> coolant rising) is required to pin them down. Until then the component does NOT
> publish fan/fuel/water-pump for the 5D.

## Status codes (byte 0–1)

| major.minor | State |
|---|---|
| 0.0 | Off / sleep |
| 0.1 | Standby |
| 1.x | Purge / ventilate chamber |
| 2.x | Pre-heat (glow plug) / ignition ramp |
| 3.0 | Heating (PID active) |
| 3.4 | Cooling down |
| 4.0 | Shutdown complete |

## Error codes relevant to liquid heaters

Same table as the 2D, see [`PROTOCOL.md`](PROTOCOL.md#error-codes). The entries that matter most
on a liquid heater:

| Code | Description |
|---|---|
| 0x0E | **Water pump fault** (liquid only) |
| 0x4E | **Flame failure during run** (liquid only) |
| 0x01 | Overheat — **liquid threshold >102 °C** (air: >250 °C) |
| 0x0C | Overvoltage |
| 0x0F | Undervoltage |

## Control commands — partially captured, NOT yet decoded

The 5D panel **Start (0x01) uses a 2-byte payload**, unlike the 2D's 6 bytes:

```
PANEL  AA 03 02 00 01 00 28 27 39      ignition request, payload = 00 28
HEATER AA 04 02 00 01 00 28 90 38      ack
```

`0x28`=40 — meaning (mode? target? combined) unknown from a single sample. The
component assumes `00 <target °C>` and sends this 2-byte form only with
`experimental_control: true`. Without the option, start commands are ignored with a
warning. Stop (`0x03`, no payload) is always sent and repeated until the heater
acknowledges it or reports standby or cooldown.

Right after the first start frame the heater also sent `AA 02 00 00 04 63 3C` (`SRC` = `0x02`,
`CMD` = `0x04`, no payload). Its meaning is unknown, the component ignores it.

## Settings (CMD `0x20`) — 9-byte payload, PARTIALLY VERIFIED

The 5D uses **CMD `0x20`** for settings — different from the Air 2D's CMD `0x02`.
Capture at 2400 baud (not included in `docs/logs/`):

```
PANEL  AA 03 00 00 20 84 3D           ← poll (len 0)
HEATER AA 04 09 00 20 58 00 55 00 28 00 00 00 00 99 EC  ← echo (9 bytes)
```

Payload byte map (derived from PU-27 manual + default values in echo):

| Off | Field | Default (hex) | Default (dec) | Range | Conf |
|-----|-------|---------------|---------------|-------|------|
| 0 | Twait preheater (standby-switch temp) | 58 | 88 °C | 20–95 °C | verified (matches manual default) |
| 1 | Warming up auto (preheater mode) | 00 | off | 0/1 | assumed |
| 2 | Twait warm up (preheater target temp) | 55 | 85 °C | 75–95 °C | verified (matches manual default) |
| 3 | Wait mode pump (pump in standby) | 00 | permanent | 0=permanent / 1=sync | assumed |
| 4 | Vehicle heater temp threshold | 28 | 40 °C | 30–60 °C | verified (matches manual default) |
| 5 | Vehicle heater enable | 00 | off | 0/1 | assumed |
| 6 | Pump with engine | 00 | off | 0/1 | assumed |
| 7 | Pump type (0=Bosch, 1=ADVERS) | 00 | Bosch | 0/1 | assumed |
| 8 | Sign channel (alarm input) | 00 | off | 0/1 | assumed |

> **Write path unverified:** Only the heater's echo response was captured — never a panel
> write (panel → heater with 9-byte payload). The payload order is inferred from the manual
> field order matching the default values. All flag fields are assumed 0/1; actual encoding
> (e.g. toggle vs bitmask) is unknown until a write capture is available.

## What still needs a capture

1. **Steady-state heating** capture to locate fan / fuel-pump / water-pump / flame
   bytes (bytes 8–17, all zero in standby + ignition).
2. Identify byte 3 (~28 °C) and byte 7 (~26 °C) sensors precisely.
3. Decode the 0x01 Start 2-byte payload (`00 28`) by varying target temp / mode.
   The component sends `00 <target °C>` as a hypothesis, only with `experimental_control: true`.
4. **CMD `0x20` write path:** capture a panel→heater settings write (after changing a value
   in the PU-27 display) to verify byte order and flag encoding.
5. **CMD `0x11` keepalive requirement:** confirmed mandatory for Air 2D; unknown for 5D.
   The component does NOT send `0x11` for the 5D — if the 5D also stalls in ignition,
   this is the first thing to add.
6. **Does the 5D also poll CMD `0x02` (Air 2D settings)?** The settings capture
   shows only CMD `0x20`; it's unclear whether the PU-27 additionally sends `0x02` to 5D.

## Sources

- kalutep/AutotermHeaterController — `serial_communication_protocol.md` (44D/4D, most complete spec)
- schroeder-robert/autoterm-air-2d-serial-control — Air 2D, confirms CRC HI,LO + byte map
- prclm/AutotermHeaterController — Python reference (4D + PU-27)
- grimoire314.wordpress.com — original Planar reverse engineering
- autoterm.com Flow 5D manuals — confirms 5D = liquid/coolant heater, 5 kW, circulation pump
- This repo's verified 2D byte map: [`PROTOCOL.md`](PROTOCOL.md) + [`docs/logs/`](docs/logs/)
