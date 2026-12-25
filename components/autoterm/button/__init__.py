"""Button platform for the Autoterm heaters: start and stop.

    button:
      - platform: autoterm
        autoterm_id: heater
        start:                 # Air 2D only, starts with the settings of the heater
          name: "Heater Start"
        stop:
          name: "Heater Stop"
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import CONF_STOP

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns, final_validate_air_2d_only

DEPENDENCIES = ["autoterm"]

CONF_START = "start"

AutotermStartButton = autoterm_ns.class_(
    "AutotermStartButton", button.Button, cg.Parented.template(Autoterm)
)
AutotermStopButton = autoterm_ns.class_(
    "AutotermStopButton", button.Button, cg.Parented.template(Autoterm)
)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
            cv.Optional(CONF_START): button.button_schema(
                AutotermStartButton, icon="mdi:radiator"
            ),
            cv.Optional(CONF_STOP): button.button_schema(
                AutotermStopButton, icon="mdi:radiator-off"
            ),
        }
    ),
    cv.has_at_least_one_key(CONF_START, CONF_STOP),
)

FINAL_VALIDATE_SCHEMA = final_validate_air_2d_only(CONF_START)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    if conf := config.get(CONF_START):
        var = await button.new_button(conf)
        await cg.register_parented(var, parent)
        cg.add(parent.set_settings_sync(True))
    if conf := config.get(CONF_STOP):
        var = await button.new_button(conf)
        await cg.register_parented(var, parent)
