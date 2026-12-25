"""Select platform for the Autoterm Air 2D: what the heater regulates by.

    select:
      - platform: autoterm
        autoterm_id: heater
        mode:
          name: "Heater Mode"
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import CONF_MODE

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns, final_validate_air_2d_only

DEPENDENCIES = ["autoterm"]

AutotermModeSelect = autoterm_ns.class_(
    "AutotermModeSelect", select.Select, cg.Parented.template(Autoterm)
)

# Order = mode byte 1-4, the texts are the ones published by the hub.
MODES = ["By T heater", "By T panel", "By T air", "By power"]

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
        cv.Required(CONF_MODE): select.select_schema(
            AutotermModeSelect, icon="mdi:thermostat"
        ),
    }
)

FINAL_VALIDATE_SCHEMA = final_validate_air_2d_only(CONF_MODE)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    var = await select.new_select(config[CONF_MODE], options=MODES)
    await cg.register_parented(var, parent)
    cg.add(parent.set_air2d_mode_sel(var))
    cg.add(parent.set_settings_sync(True))
