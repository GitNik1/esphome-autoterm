"""ESPHome external component for Autoterm diesel heaters.

Sniffs / drives the 5V UART bus between the heater and its control panel.
Supports both the Air 2D (air heater) and Flow 5D (liquid/coolant heater)
families via the ``model:`` option — the transport is identical, only a few
status bytes are interpreted differently. Byte maps: see PROTOCOL.md (2D) and
PROTOCOL_5D.md (5D) in the repo root.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import (
    binary_sensor,
    sensor,
    text_sensor,
    uart,
)
from esphome.const import (
    CONF_ID,
    CONF_MODEL,
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_FREQUENCY,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    ICON_FAN,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_HERTZ,
    UNIT_VOLT,
)

CODEOWNERS = ["@GitNik1"]
DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "text_sensor", "binary_sensor", "number", "switch", "select"]
MULTI_CONF = True

autoterm_ns = cg.esphome_ns.namespace("autoterm")
Autoterm = autoterm_ns.class_("Autoterm", cg.PollingComponent, uart.UARTDevice)

AutotermModel = autoterm_ns.enum("AutotermModel")
MODELS = {
    "air_2d": AutotermModel.MODEL_AIR_2D,
    "flow_5d": AutotermModel.MODEL_FLOW_5D,
}

CONF_VOLTAGE = "voltage"
CONF_CORE_TEMPERATURE = "core_temperature"
CONF_INTAKE_TEMPERATURE = "intake_temperature"
CONF_EXTERNAL_TEMPERATURE = "external_temperature"
CONF_COOLANT_TEMPERATURE = "coolant_temperature"
CONF_FAN_SETPOINT = "fan_setpoint"
CONF_FAN_ACTUAL = "fan_actual"
CONF_FUEL_PUMP = "fuel_pump"
CONF_WATER_PUMP = "water_pump"
CONF_RUN_STATE = "run_state"
CONF_RUNNING = "running"
CONF_CONNECTED = "connected"
CONF_ERROR = "error"
CONF_AS_CLIMATE = "as_climate"
CONF_AUTOTERM_ID = "autoterm_id"
CONF_PANEL_TEMPERATURE = "panel_temperature"
CONF_EXPERIMENTAL_CONTROL = "experimental_control"


def _temperature_schema():
    return sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    )


def _fan_schema():
    return sensor.sensor_schema(
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        icon=ICON_FAN,
    )


CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Autoterm),
            cv.Optional(CONF_MODEL, default="air_2d"): cv.enum(MODELS, lower=True),
            cv.Optional(CONF_VOLTAGE): sensor.sensor_schema(
                unit_of_measurement=UNIT_VOLT,
                accuracy_decimals=1,
                device_class=DEVICE_CLASS_VOLTAGE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_CORE_TEMPERATURE): _temperature_schema(),
            # p3. Air 2D: intake air. Flow 5D: ~28 C, meaning still tentative.
            cv.Optional(CONF_INTAKE_TEMPERATURE): _temperature_schema(),
            # Air 2D P4: 0x7F in all captures = no external sensor connected.
            cv.Optional(CONF_EXTERNAL_TEMPERATURE): cv.invalid(
                "external_temperature is not supported: no capture with a connected "
                "external sensor exists. Use panel_temperature for a cabin sensor."
            ),
            # Flow 5D only: p4 = coolant / water temperature (verified).
            cv.Optional(CONF_COOLANT_TEMPERATURE): _temperature_schema(),
            cv.Optional(CONF_FAN_SETPOINT): _fan_schema(),
            cv.Optional(CONF_FAN_ACTUAL): _fan_schema(),
            cv.Optional(CONF_FUEL_PUMP): sensor.sensor_schema(
                unit_of_measurement=UNIT_HERTZ,
                accuracy_decimals=2,
                device_class=DEVICE_CLASS_FREQUENCY,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            # Flow 5D only: byte18 = circulation water pump on/off.
            cv.Optional(CONF_WATER_PUMP): binary_sensor.binary_sensor_schema(),
            cv.Optional(CONF_RUN_STATE): text_sensor.text_sensor_schema(),
            cv.Optional(CONF_RUNNING): binary_sensor.binary_sensor_schema(),
            # off when the heater has not answered for 10 s (at least 5 polls)
            cv.Optional(CONF_CONNECTED): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_CONNECTIVITY,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            # "OK" or "<code>: <meaning>" (status p2)
            cv.Optional(CONF_ERROR): text_sensor.text_sensor_schema(
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            # Air 2D: sensor reported to the heater in the 0x11 keepalive
            # (regulation in mode "By T panel", current temperature of the climate).
            cv.Optional(CONF_PANEL_TEMPERATURE): cv.use_id(sensor.Sensor),
            # Flow 5D: enable the undecoded 2-byte start command (00 <temp>).
            cv.Optional(CONF_EXPERIMENTAL_CONTROL, default=False): cv.boolean,
            cv.Optional(CONF_AS_CLIMATE): cv.invalid(
                "as_climate was replaced by the climate platform: "
                "'climate: - platform: autoterm, autoterm_id: <id>'"
            ),
        }
    )
    .extend(cv.polling_component_schema("1s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)

# Air 2D bus = 9600 baud, Flow 5D bus = 2400 baud (verified), both 8N1.
MODEL_BAUD_RATES = {
    "air_2d": 9600,
    "flow_5d": 2400,
}


def _final_validate(config):
    model = config[CONF_MODEL]
    if model == "flow_5d" and CONF_PANEL_TEMPERATURE in config:
        raise cv.Invalid(
            "panel_temperature is only used by air_2d (0x11 keepalive)",
            path=[CONF_PANEL_TEMPERATURE],
        )
    if model == "air_2d":
        if config[CONF_EXPERIMENTAL_CONTROL]:
            raise cv.Invalid(
                "experimental_control only applies to flow_5d",
                path=[CONF_EXPERIMENTAL_CONTROL],
            )
        for key in (CONF_COOLANT_TEMPERATURE, CONF_WATER_PUMP):
            if key in config:
                raise cv.Invalid(
                    f"{key} is only available on flow_5d, an air heater has no coolant",
                    path=[key],
                )
    return uart.final_validate_device_schema(
        "autoterm",
        baud_rate=MODEL_BAUD_RATES[config[CONF_MODEL]],
        data_bits=8,
        parity="NONE",
        stop_bits=1,
    )(config)


FINAL_VALIDATE_SCHEMA = _final_validate


def final_validate_air_2d_only(*keys):
    """For the platforms: reject ``keys`` (or the whole platform) when the hub is not an Air 2D."""

    def validator(config):
        full_config = fv.full_config.get()
        hub_path = full_config.get_path_for_id(config[CONF_AUTOTERM_ID])[:-1]
        if full_config.get_config_for_path(hub_path)[CONF_MODEL] != "air_2d":
            if not keys:
                raise cv.Invalid(
                    "this platform is only supported by air_2d",
                    path=[CONF_AUTOTERM_ID],
                )
            for key in keys:
                if key in config:
                    raise cv.Invalid(f"{key} is only supported by air_2d", path=[key])
        return config

    return validator


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    cg.add(var.set_model(config[CONF_MODEL]))

    if CONF_VOLTAGE in config:
        cg.add(var.set_voltage_sensor(await sensor.new_sensor(config[CONF_VOLTAGE])))
    if CONF_CORE_TEMPERATURE in config:
        cg.add(
            var.set_core_temperature_sensor(
                await sensor.new_sensor(config[CONF_CORE_TEMPERATURE])
            )
        )
    if CONF_INTAKE_TEMPERATURE in config:
        cg.add(
            var.set_intake_temperature_sensor(
                await sensor.new_sensor(config[CONF_INTAKE_TEMPERATURE])
            )
        )
    if CONF_COOLANT_TEMPERATURE in config:
        cg.add(
            var.set_coolant_temperature_sensor(
                await sensor.new_sensor(config[CONF_COOLANT_TEMPERATURE])
            )
        )
    if CONF_FAN_SETPOINT in config:
        cg.add(
            var.set_fan_setpoint_sensor(
                await sensor.new_sensor(config[CONF_FAN_SETPOINT])
            )
        )
    if CONF_FAN_ACTUAL in config:
        cg.add(
            var.set_fan_actual_sensor(await sensor.new_sensor(config[CONF_FAN_ACTUAL]))
        )
    if CONF_FUEL_PUMP in config:
        cg.add(
            var.set_fuel_pump_sensor(await sensor.new_sensor(config[CONF_FUEL_PUMP]))
        )
    if CONF_WATER_PUMP in config:
        cg.add(
            var.set_water_pump_binary_sensor(
                await binary_sensor.new_binary_sensor(config[CONF_WATER_PUMP])
            )
        )
    if CONF_RUN_STATE in config:
        cg.add(
            var.set_run_state_text_sensor(
                await text_sensor.new_text_sensor(config[CONF_RUN_STATE])
            )
        )
    if CONF_RUNNING in config:
        cg.add(
            var.set_running_binary_sensor(
                await binary_sensor.new_binary_sensor(config[CONF_RUNNING])
            )
        )
    if CONF_CONNECTED in config:
        cg.add(
            var.set_connected_binary_sensor(
                await binary_sensor.new_binary_sensor(config[CONF_CONNECTED])
            )
        )
    if CONF_ERROR in config:
        cg.add(
            var.set_error_text_sensor(
                await text_sensor.new_text_sensor(config[CONF_ERROR])
            )
        )

    if CONF_PANEL_TEMPERATURE in config:
        panel = await cg.get_variable(config[CONF_PANEL_TEMPERATURE])
        cg.add(var.set_panel_temperature_sensor(panel))
    cg.add(var.set_experimental_control(config[CONF_EXPERIMENTAL_CONTROL]))
