import re

from esphome import automation
import esphome.codegen as cg
from esphome.components import uart, update
import esphome.config_validation as cv
import esphome.final_validate as fv
from esphome.const import (
    CONF_ADDRESS,
    CONF_FILE,
    CONF_PLATFORM,
    CONF_RAW_DATA_ID,
    CONF_TIMEOUT,
)
from esphome.core import CORE, HexInt

DEPENDENCIES = ["uart"]

CONF_BOOTLOADER_BAUD_RATE = "bootloader_baud_rate"
CONF_ENTER_BOOTLOADER = "enter_bootloader"
CONF_VERSION_MARKER = "version_marker"

openblt_ns = cg.esphome_ns.namespace("openblt")
OpenBLTUpdate = openblt_ns.class_(
    "OpenBLTUpdate", update.UpdateEntity, cg.Component, uart.UARTDevice
)


def _image(config):
    data = CORE.relative_config_path(config[CONF_FILE]).read_bytes()
    marker = re.escape(config[CONF_VERSION_MARKER].encode())
    found = re.findall(marker + rb"([\x21-\x7e]{1,23})\0", data)
    if len(found) != 1:
        raise cv.Invalid(f"Found {len(found)} versions in {config[CONF_FILE]}, expected 1")
    if len(data) < 1024 or len(data) % 4:
        raise cv.Invalid(f"{config[CONF_FILE]} is not a complete firmware image")
    return data, found[0].decode()


def _validate(config):
    _image(config)
    return config


CONFIG_SCHEMA = cv.All(
    update.update_schema(OpenBLTUpdate, device_class="firmware")
    .extend(
        {
            cv.Required(CONF_FILE): cv.file_,
            cv.Required(CONF_ADDRESS): cv.hex_uint32_t,
            cv.Required(CONF_VERSION_MARKER): cv.string_strict,
            cv.Optional(CONF_BOOTLOADER_BAUD_RATE, default=115200): cv.positive_int,
            # How long to keep trying to reach the bootloader.
            cv.Optional(CONF_TIMEOUT, default="20s"): cv.positive_time_period_milliseconds,
            # Runs at the normal speed; must make the other side restart.
            cv.Required(CONF_ENTER_BOOTLOADER): automation.validate_automation(single=True),
            cv.GenerateID(CONF_RAW_DATA_ID): cv.declare_id(cg.uint8),
        }
    )
    .extend(uart.UART_DEVICE_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA),
    cv.only_on(["esp8266", "esp32"]),
    _validate,
)


def _final_validate(config):
    # LibMicroBLT keeps its state in global variables, so it can serve one device.
    updates = fv.full_config.get()["update"]
    if sum(u[CONF_PLATFORM] == "openblt" for u in updates) > 1:
        raise cv.Invalid("Only one openblt update is possible")
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = await update.new_update(config)
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    data, version = _image(config)
    array = cg.progmem_array(config[CONF_RAW_DATA_ID], [HexInt(x) for x in data])
    cg.add(var.set_image(array, len(data), config[CONF_ADDRESS], version))
    cg.add(var.set_bootloader_baud_rate(config[CONF_BOOTLOADER_BAUD_RATE]))
    cg.add(var.set_timeout(config[CONF_TIMEOUT]))
    await automation.build_automation(
        var.get_enter_bootloader_trigger(), [], config[CONF_ENTER_BOOTLOADER]
    )
