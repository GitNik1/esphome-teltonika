import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import text_sensor
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT

TYPES = {
    "network_operator": text_sensor.text_sensor_schema(
        icon="mdi:antenna",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "network_type": text_sensor.text_sensor_schema(
        icon="mdi:signal",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "network_registration": text_sensor.text_sensor_schema(
        icon="mdi:radio-tower",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "wan_ip": text_sensor.text_sensor_schema(
        icon="mdi:ip-network",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "imei": text_sensor.text_sensor_schema(
        icon="mdi:cellphone",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "imsi": text_sensor.text_sensor_schema(
        icon="mdi:sim",
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "gps_position": text_sensor.text_sensor_schema(
        icon="mdi:map-marker",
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
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_text_sensor")(sens))
