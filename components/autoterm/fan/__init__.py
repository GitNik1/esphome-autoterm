"""Fan platform for the Autoterm Air 2D: ventilation without heating, level 1-9.

    fan:
      - platform: autoterm
        autoterm_id: heater
        name: "Heater Ventilation"

It can only be switched on from standby. Switching it off never stops the heating.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import fan

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns, final_validate_air_2d_only

DEPENDENCIES = ["autoterm"]

AutotermFan = autoterm_ns.class_(
    "AutotermFan", fan.Fan, cg.Component, cg.Parented.template(Autoterm)
)

CONFIG_SCHEMA = (
    # The state comes from the heater, there is nothing to restore.
    fan.fan_schema(AutotermFan, default_restore_mode="NO_RESTORE")
    .extend({cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm)})
    .extend(cv.COMPONENT_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = final_validate_air_2d_only()


async def to_code(config):
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    var = await fan.new_fan(config)
    await cg.register_component(var, config)
    await cg.register_parented(var, parent)
    cg.add(parent.set_fan_level_sync(True))
