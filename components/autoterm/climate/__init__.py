"""Climate platform for the Autoterm heater component.

    climate:
      - platform: autoterm
        autoterm_id: heater_2d
        name: "Air heater"

Air 2D : OFF / HEAT (target 1-30 C) / FAN_ONLY (ventilation, fan LOW/MEDIUM/HIGH =
         level 3/6/9). temperature_source selects the sensor to regulate against and
         to show: panel = panel_temperature of the hub (mode "By T panel", default),
         heater = intake air sensor of the heater (mode "By T heater").
Flow 5D: OFF, plus HEAT only with experimental_control: true on the hub
         (undecoded 2-byte start). Current temperature = coolant (p4).
"""

import logging

import esphome.codegen as cg
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.components import climate
from esphome.const import CONF_MODEL, CONF_POWER

from .. import (
    CONF_AUTOTERM_ID,
    CONF_PANEL_TEMPERATURE,
    Autoterm,
    autoterm_ns,
    final_validate_air_2d_only,
)

_LOGGER = logging.getLogger(__name__)

DEPENDENCIES = ["autoterm"]

CONF_TEMPERATURE_SOURCE = "temperature_source"
SOURCE_PANEL = "panel"
SOURCE_HEATER = "heater"

AutotermClimate = autoterm_ns.class_(
    "AutotermClimate", climate.Climate, cg.Component
)

CONFIG_SCHEMA = (
    climate.climate_schema(AutotermClimate)
    .extend(
        {
            cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
            # Air 2D: power byte sent with start/settings.
            cv.Optional(CONF_POWER, default=5): cv.int_range(min=0, max=9),
            # Air 2D: without this option "panel"
            cv.Optional(CONF_TEMPERATURE_SOURCE): cv.one_of(
                SOURCE_PANEL, SOURCE_HEATER, lower=True
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


def _final_validate(config):
    final_validate_air_2d_only(CONF_TEMPERATURE_SOURCE)(config)
    full_config = fv.full_config.get()
    hub_path = full_config.get_path_for_id(config[CONF_AUTOTERM_ID])[:-1]
    hub = full_config.get_config_for_path(hub_path)
    if (
        hub[CONF_MODEL] == "air_2d"
        and CONF_PANEL_TEMPERATURE not in hub
        and config.get(CONF_TEMPERATURE_SOURCE) != SOURCE_HEATER
    ):
        _LOGGER.warning(
            "The autoterm climate has no room temperature: the heater always gets 20 °C and "
            "cannot regulate. Set panel_temperature or temperature_source: heater."
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    cg.add(var.set_parent(parent))
    cg.add(var.set_power(config[CONF_POWER]))
    if config.get(CONF_TEMPERATURE_SOURCE) == SOURCE_HEATER:
        cg.add(var.set_use_heater_sensor(True))
