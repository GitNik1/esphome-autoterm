"""Number platform for the Autoterm Air 2D: target temperature and power level.

    number:
      - platform: autoterm
        autoterm_id: heater
        target_temperature:
          name: "Heater Target Temperature"
        power:
          name: "Heater Power"
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import (
    CONF_POWER,
    CONF_TARGET_TEMPERATURE,
    DEVICE_CLASS_TEMPERATURE,
    ICON_FAN,
    UNIT_CELSIUS,
)

from .. import CONF_AUTOTERM_ID, Autoterm, autoterm_ns, final_validate_air_2d_only

DEPENDENCIES = ["autoterm"]

AutotermNumber = autoterm_ns.class_(
    "AutotermNumber", number.Number, cg.Parented.template(Autoterm)
)
AutotermSetting = autoterm_ns.enum("AutotermSetting")

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(CONF_AUTOTERM_ID): cv.use_id(Autoterm),
            cv.Optional(CONF_TARGET_TEMPERATURE): number.number_schema(
                AutotermNumber,
                device_class=DEVICE_CLASS_TEMPERATURE,
                unit_of_measurement=UNIT_CELSIUS,
            ),
            cv.Optional(CONF_POWER): number.number_schema(
                AutotermNumber, icon=ICON_FAN
            ),
        }
    ),
    cv.has_at_least_one_key(CONF_TARGET_TEMPERATURE, CONF_POWER),
)

FINAL_VALIDATE_SCHEMA = final_validate_air_2d_only(CONF_TARGET_TEMPERATURE, CONF_POWER)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_AUTOTERM_ID])
    if conf := config.get(CONF_TARGET_TEMPERATURE):
        var = await number.new_number(
            conf,
            AutotermSetting.SETTING_TEMPERATURE,
            min_value=1,
            max_value=30,
            step=1,
        )
        await cg.register_parented(var, parent)
        cg.add(parent.set_air2d_temp_number(var))
    if conf := config.get(CONF_POWER):
        var = await number.new_number(
            conf, AutotermSetting.SETTING_POWER, min_value=0, max_value=9, step=1
        )
        await cg.register_parented(var, parent)
        cg.add(parent.set_air2d_power_number(var))
    cg.add(parent.set_settings_sync(True))
