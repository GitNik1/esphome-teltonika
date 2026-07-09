import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import select
from esphome.const import ENTITY_CATEGORY_CONFIG

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT, teltonika_ns

TeltonikaSimSelect = teltonika_ns.class_(
    "TeltonikaSimSelect", select.Select, cg.Parented.template(TeltonikaRUT)
)

CONF_ACTIVE_SIM = "active_sim"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_TELTONIKA_RUT_ID): cv.use_id(TeltonikaRUT),
        cv.Optional(CONF_ACTIVE_SIM): select.select_schema(
            TeltonikaSimSelect,
            icon="mdi:sim",
            entity_category=ENTITY_CATEGORY_CONFIG,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_TELTONIKA_RUT_ID])
    if CONF_ACTIVE_SIM in config:
        var = await select.new_select(config[CONF_ACTIVE_SIM], options=["SIM 1", "SIM 2"])
        await cg.register_parented(var, config[CONF_TELTONIKA_RUT_ID])
        cg.add(hub.set_sim_select(var))
