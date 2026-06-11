"""ESPHome external component for the Autoterm 2D diesel heater.

Sniffs / drives the 5V UART bus between the heater and its control panel.
Byte map: see PROTOCOL.md in the repo root.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import (
    binary_sensor,
    sensor,
    text_sensor,
    uart,
)
from esphome.const import (
    CONF_ID,
    DEVICE_CLASS_FREQUENCY,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    ICON_FAN,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_HERTZ,
    UNIT_VOLT,
)

CODEOWNERS = ["@GitNik1"]
DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "text_sensor", "binary_sensor"]

autoterm_ns = cg.esphome_ns.namespace("autoterm")
Autoterm = autoterm_ns.class_("Autoterm", cg.PollingComponent, uart.UARTDevice)

CONF_VOLTAGE = "voltage"
CONF_CORE_TEMPERATURE = "core_temperature"
CONF_FAN_SETPOINT = "fan_setpoint"
CONF_FAN_ACTUAL = "fan_actual"
CONF_FUEL_PUMP = "fuel_pump"
CONF_RUN_STATE = "run_state"
CONF_RUNNING = "running"

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(Autoterm),
            cv.Optional(CONF_VOLTAGE): sensor.sensor_schema(
                unit_of_measurement=UNIT_VOLT,
                accuracy_decimals=1,
                device_class=DEVICE_CLASS_VOLTAGE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_CORE_TEMPERATURE): sensor.sensor_schema(
                unit_of_measurement=UNIT_CELSIUS,
                accuracy_decimals=0,
                device_class=DEVICE_CLASS_TEMPERATURE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_FAN_SETPOINT): sensor.sensor_schema(
                accuracy_decimals=0,
                state_class=STATE_CLASS_MEASUREMENT,
                icon=ICON_FAN,
            ),
            cv.Optional(CONF_FAN_ACTUAL): sensor.sensor_schema(
                accuracy_decimals=0,
                state_class=STATE_CLASS_MEASUREMENT,
                icon=ICON_FAN,
            ),
            cv.Optional(CONF_FUEL_PUMP): sensor.sensor_schema(
                unit_of_measurement=UNIT_HERTZ,
                accuracy_decimals=2,
                device_class=DEVICE_CLASS_FREQUENCY,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_RUN_STATE): text_sensor.text_sensor_schema(),
            cv.Optional(CONF_RUNNING): binary_sensor.binary_sensor_schema(),
        }
    )
    .extend(cv.polling_component_schema("1s"))
    .extend(uart.UART_DEVICE_SCHEMA)
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)

    if CONF_VOLTAGE in config:
        cg.add(var.set_voltage_sensor(await sensor.new_sensor(config[CONF_VOLTAGE])))
    if CONF_CORE_TEMPERATURE in config:
        cg.add(
            var.set_core_temperature_sensor(
                await sensor.new_sensor(config[CONF_CORE_TEMPERATURE])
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
