import esphome.codegen as cg
from esphome.components import sensor, uart
import esphome.config_validation as cv
from esphome.const import (
    CONF_PLATFORM,
    CONF_SENSOR,
    CONF_UPDATE_INTERVAL,
    DEVICE_CLASS_DISTANCE,
    ICON_ARROW_EXPAND_VERTICAL,
    STATE_CLASS_MEASUREMENT,
    UNIT_MILLIMETER,
)
import esphome.final_validate as fv
from esphome.types import ConfigType

DEPENDENCIES = ["uart"]

MIN_UPDATE_INTERVAL_MS = 71  # Datasheet requires > 70 ms between triggers

a0221at_ns = cg.esphome_ns.namespace("a0221at")
A0221ATComponent = a0221at_ns.class_(
    "A0221ATComponent", sensor.Sensor, cg.PollingComponent, uart.UARTDevice
)


def _validate_update_interval(config: ConfigType) -> ConfigType:
    interval = config.get(CONF_UPDATE_INTERVAL)
    if interval is None or interval == "never":
        return config
    ms = getattr(interval, "total_milliseconds", interval)
    if isinstance(ms, (int, float)) and ms < MIN_UPDATE_INTERVAL_MS:
        raise cv.Invalid(
            f"update_interval must be greater than 70 ms (or 'never'), got {interval}",
            path=[CONF_UPDATE_INTERVAL],
        )
    return config


def _validate_unique_uart(config: ConfigType) -> ConfigType:
    full_config = fv.full_config.get()
    uart_id = config.get(uart.CONF_UART_ID)
    matches = [
        s
        for s in full_config.get(CONF_SENSOR, [])
        if s.get(CONF_PLATFORM) == "a0221at" and s.get(uart.CONF_UART_ID) == uart_id
    ]
    if len(matches) > 1:
        raise cv.Invalid(
            f"Only one a0221at sensor can share UART bus '{uart_id}'; "
            "use a separate uart: bus or derive extra entities with platform: copy"
        )
    return config


CONFIG_SCHEMA = cv.All(
    sensor.sensor_schema(
        A0221ATComponent,
        unit_of_measurement=UNIT_MILLIMETER,
        icon=ICON_ARROW_EXPAND_VERTICAL,
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        device_class=DEVICE_CLASS_DISTANCE,
    )
    # Every measurement needs a trigger; the datasheet requires more than
    # 70 ms between two triggers.
    .extend(cv.polling_component_schema("1s"))
    .extend(uart.UART_DEVICE_SCHEMA),
    _validate_update_interval,
)

FINAL_VALIDATE_SCHEMA = cv.All(
    uart.final_validate_device_schema(
        "a0221at",
        baud_rate=9600,
        require_tx=True,  # unlike the auto-output a02yyuw, this variant must be triggered
        require_rx=True,
        data_bits=8,
        parity="NONE",
        stop_bits=1,
    ),
    _validate_unique_uart,
)


async def to_code(config: ConfigType) -> None:
    var = await sensor.new_sensor(config)
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
