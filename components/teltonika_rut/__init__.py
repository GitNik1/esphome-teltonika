import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import modbus
from esphome.const import CONF_ID

CODEOWNERS = ["@GitNik1"]
DEPENDENCIES = ["modbus"]
AUTO_LOAD = ["sensor", "text_sensor", "binary_sensor", "switch", "button"]
MULTI_CONF = True

teltonika_ns = cg.esphome_ns.namespace("teltonika_rut")
TeltonikaRUT = teltonika_ns.class_("TeltonikaRUT", cg.PollingComponent, modbus.ModbusDevice)

CONF_TELTONIKA_RUT_ID = "teltonika_rut_id"

CONFIG_SCHEMA = (
    cv.Schema({cv.GenerateID(): cv.declare_id(TeltonikaRUT)})
    .extend(cv.polling_component_schema("30s"))
    .extend(modbus.modbus_device_schema(0x01))
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await modbus.register_modbus_device(var, config)
