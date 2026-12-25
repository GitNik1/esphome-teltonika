import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT

TYPES = {
    "digital_input": binary_sensor.binary_sensor_schema(
        icon="mdi:electric-switch",
    ),
    "isolated_input": binary_sensor.binary_sensor_schema(
        icon="mdi:electric-switch",
    ),
    "connected": binary_sensor.binary_sensor_schema(
        device_class=DEVICE_CLASS_CONNECTIVITY,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_TELTONIKA_RUT_ID): cv.use_id(TeltonikaRUT),
        **{cv.Optional(key): schema for key, schema in TYPES.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_TELTONIKA_RUT_ID])
    for key in TYPES:
        if key in config:
            sens = await binary_sensor.new_binary_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_binary_sensor")(sens))
