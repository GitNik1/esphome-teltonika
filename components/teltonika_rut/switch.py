import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import switch

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT, teltonika_ns

TeltonikaSwitch = teltonika_ns.class_(
    "TeltonikaSwitch", switch.Switch, cg.Parented.template(TeltonikaRUT)
)

# key: (Schreibregister on-wire, Icon)
SWITCHES = {
    "output": (201, "mdi:electric-switch"),
    "relay": (202, "mdi:electric-switch"),
    "wifi": (203, "mdi:wifi"),
    "mobile_data": (204, "mdi:signal-4g"),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_TELTONIKA_RUT_ID): cv.use_id(TeltonikaRUT),
        **{
            cv.Optional(key): switch.switch_schema(
                TeltonikaSwitch,
                icon=icon,
                default_restore_mode="DISABLED",
            )
            for key, (reg, icon) in SWITCHES.items()
        },
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_TELTONIKA_RUT_ID])
    for key, (reg, _) in SWITCHES.items():
        if key in config:
            var = await switch.new_switch(config[key])
            await cg.register_parented(var, config[CONF_TELTONIKA_RUT_ID])
            cg.add(var.set_write_register(reg))
            cg.add(hub.register_state_switch(reg, var))
