import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import DEVICE_CLASS_RESTART, ENTITY_CATEGORY_CONFIG

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT, teltonika_ns

TeltonikaButton = teltonika_ns.class_(
    "TeltonikaButton", button.Button, cg.Parented.template(TeltonikaRUT)
)

# key: (Schreibregister on-wire, Schreibwert, Icon, Device-Class)
BUTTONS = {
    "reboot": (206, 1, "mdi:restart", DEVICE_CLASS_RESTART),
    "use_sim_1": (205, 1, "mdi:sim", None),
    "use_sim_2": (205, 2, "mdi:sim", None),
    "toggle_sim": (205, 0, "mdi:sim", None),
}


def _schema(icon, device_class):
    if device_class is not None:
        return button.button_schema(
            TeltonikaButton,
            icon=icon,
            device_class=device_class,
            entity_category=ENTITY_CATEGORY_CONFIG,
        )
    return button.button_schema(
        TeltonikaButton,
        icon=icon,
        entity_category=ENTITY_CATEGORY_CONFIG,
    )


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_TELTONIKA_RUT_ID): cv.use_id(TeltonikaRUT),
        **{
            cv.Optional(key): _schema(icon, device_class)
            for key, (reg, value, icon, device_class) in BUTTONS.items()
        },
    }
)


async def to_code(config):
    for key, (reg, value, _, _) in BUTTONS.items():
        if key in config:
            var = await button.new_button(config[key])
            await cg.register_parented(var, config[CONF_TELTONIKA_RUT_ID])
            cg.add(var.set_write_register(reg))
            cg.add(var.set_write_value(value))
