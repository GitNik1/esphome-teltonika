import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor
from esphome.const import (
    DEVICE_CLASS_DATA_SIZE,
    DEVICE_CLASS_DURATION,
    DEVICE_CLASS_SIGNAL_STRENGTH,
    DEVICE_CLASS_TEMPERATURE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_CELSIUS,
    UNIT_DECIBEL_MILLIWATT,
    UNIT_DEGREES,
    UNIT_KILOMETER_PER_HOUR,
    UNIT_METER,
    UNIT_SECOND,
)

from . import CONF_TELTONIKA_RUT_ID, TeltonikaRUT

TYPES = {
    "uptime": sensor.sensor_schema(
        unit_of_measurement=UNIT_SECOND,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_DURATION,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:timer-outline",
    ),
    "signal_strength": sensor.sensor_schema(
        unit_of_measurement=UNIT_DECIBEL_MILLIWATT,
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
        state_class=STATE_CLASS_MEASUREMENT,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    ),
    "temperature": sensor.sensor_schema(
        unit_of_measurement=UNIT_CELSIUS,
        accuracy_decimals=1,
        device_class=DEVICE_CLASS_TEMPERATURE,
        state_class=STATE_CLASS_MEASUREMENT,
    ),
    "analog_input": sensor.sensor_schema(
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:sine-wave",
    ),
    "active_sim": sensor.sensor_schema(
        accuracy_decimals=0,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        icon="mdi:sim",
    ),
    "gps_latitude": sensor.sensor_schema(
        unit_of_measurement=UNIT_DEGREES,
        accuracy_decimals=6,
        icon="mdi:latitude",
    ),
    "gps_longitude": sensor.sensor_schema(
        unit_of_measurement=UNIT_DEGREES,
        accuracy_decimals=6,
        icon="mdi:longitude",
    ),
    "gps_speed": sensor.sensor_schema(
        unit_of_measurement=UNIT_KILOMETER_PER_HOUR,
        accuracy_decimals=1,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:speedometer",
    ),
    "gps_satellites": sensor.sensor_schema(
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:satellite-variant",
    ),
    "gps_accuracy": sensor.sensor_schema(
        unit_of_measurement=UNIT_METER,
        accuracy_decimals=1,
        state_class=STATE_CLASS_MEASUREMENT,
        icon="mdi:crosshairs-gps",
    ),
    "data_rx_today": sensor.sensor_schema(
        unit_of_measurement="B",
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_DATA_SIZE,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        icon="mdi:download",
    ),
    "data_tx_today": sensor.sensor_schema(
        unit_of_measurement="B",
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_DATA_SIZE,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        icon="mdi:upload",
    ),
    "data_rx_month": sensor.sensor_schema(
        unit_of_measurement="B",
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_DATA_SIZE,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        icon="mdi:download",
    ),
    "data_tx_month": sensor.sensor_schema(
        unit_of_measurement="B",
        accuracy_decimals=0,
        device_class=DEVICE_CLASS_DATA_SIZE,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        icon="mdi:upload",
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
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, f"set_{key}_sensor")(sens))
