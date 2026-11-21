"""Climate platform for the Autoterm heater component.

    climate:
      - platform: autoterm
        autoterm_id: heater_2d
        name: "Air heater"

Air 2D : OFF / HEAT (mode "By T panel", target 1-30 C) / FAN_ONLY (ventilation,
         fan LOW/MEDIUM/HIGH = level 3/6/9). Current temperature = the hub's
         panel_temperature sensor.
Flow 5D: OFF, plus HEAT only with experimental_control: true on the hub
         (undecoded 2-byte start). Current temperature = coolant (p4).
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate
from esphome.const import CONF_POWER

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns

DEPENDENCIES = ["autoterm"]

AutotermClimate = autoterm_ns.class_(
    "AutotermClimate", climate.Climate, cg.Component
)

CONFIG_SCHEMA = (
    climate.climate_schema(AutotermClimate)
    .extend(
        {
            cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
            # Air 2D: power byte sent with start/settings in mode "By T panel".
            cv.Optional(CONF_POWER, default=5): cv.int_range(min=0, max=9),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    cg.add(var.set_parent(parent))
    cg.add(var.set_power(config[CONF_POWER]))
