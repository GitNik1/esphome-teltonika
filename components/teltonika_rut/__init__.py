import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import automation
from esphome.components import modbus
from esphome.const import CONF_ADDRESS, CONF_ID

CODEOWNERS = ["@GitNik1"]
DEPENDENCIES = ["modbus"]
AUTO_LOAD = ["sensor", "text_sensor", "binary_sensor", "switch", "button", "select"]
MULTI_CONF = True

teltonika_ns = cg.esphome_ns.namespace("teltonika_rut")
# Nicht modbus.ModbusClientDevice: das fehlt in altem ESPHome, dort soll die Versionspruefung greifen
ModbusClientDevice = modbus.modbus_ns.class_("ModbusClientDevice")
TeltonikaRUT = teltonika_ns.class_(
    "TeltonikaRUT", cg.PollingComponent, ModbusClientDevice
)
SendSmsAction = teltonika_ns.class_("SendSmsAction", automation.Action)

CONF_TELTONIKA_RUT_ID = "teltonika_rut_id"
CONF_SLOW_UPDATE_INTERVAL = "slow_update_interval"
CONF_PHONE = "phone"
CONF_MESSAGE = "message"


def _validate_address(config):
    # Adresse 0 ist Broadcast: darauf antwortet nie ein Geraet
    if not 1 <= config[CONF_ADDRESS] <= 247:
        raise cv.Invalid(
            "Die Modbus-Adresse des Routers muss zwischen 1 und 247 liegen",
            path=[CONF_ADDRESS],
        )
    return config


CONFIG_SCHEMA = cv.All(
    cv.require_esphome_version(2026, 8, 0),
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(TeltonikaRUT),
            cv.Optional(
                CONF_SLOW_UPDATE_INTERVAL, default="5min"
            ): cv.positive_time_period_milliseconds,
        }
    )
    .extend(cv.polling_component_schema("30s"))
    .extend(modbus.modbus_device_schema(0x01)),
    _validate_address,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await modbus.register_modbus_client_device(var, config)
    cg.add(
        var.set_slow_update_interval(
            config[CONF_SLOW_UPDATE_INTERVAL].total_milliseconds
        )
    )


SEND_SMS_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.use_id(TeltonikaRUT),
        cv.Required(CONF_PHONE): cv.templatable(cv.string),
        cv.Required(CONF_MESSAGE): cv.templatable(cv.string),
    }
)


@automation.register_action("teltonika_rut.send_sms", SendSmsAction, SEND_SMS_SCHEMA)
async def send_sms_action_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_phone(await cg.templatable(config[CONF_PHONE], args, cg.std_string)))
    cg.add(
        var.set_message(await cg.templatable(config[CONF_MESSAGE], args, cg.std_string))
    )
    return var
