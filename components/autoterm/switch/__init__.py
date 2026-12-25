"""Switch platform for the Autoterm Air 2D: what happens at the target temperature.

    switch:
      - platform: autoterm
        autoterm_id: heater
        stop_at_target:        # off = reduce the power, on = stop burning
          name: "Heater Stop at Target"
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns, final_validate_air_2d_only

DEPENDENCIES = ["autoterm"]

CONF_STOP_AT_TARGET = "stop_at_target"

AutotermStopAtTargetSwitch = autoterm_ns.class_(
    "AutotermStopAtTargetSwitch", switch.Switch, cg.Parented.template(Autoterm)
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
        # The state comes from the heater, there is nothing to restore.
        cv.Required(CONF_STOP_AT_TARGET): switch.switch_schema(
            AutotermStopAtTargetSwitch,
            default_restore_mode="DISABLED",
            icon="mdi:thermometer-check",
        ),
    }
)

FINAL_VALIDATE_SCHEMA = final_validate_air_2d_only(CONF_STOP_AT_TARGET)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    var = await switch.new_switch(config[CONF_STOP_AT_TARGET])
    await cg.register_parented(var, parent)
    cg.add(parent.set_air2d_vent_switch(var))
    cg.add(parent.set_settings_sync(True))
