# esphome-openblt

ESPHome component that updates a microcontroller running the [OpenBLT](https://github.com/feaser/openblt)
bootloader over a UART. The firmware is packed into the ESP's own firmware and shows up in Home Assistant as a
normal update.

> **ESPHome is working on built-in support for updating other chips.** The draft
> [esphome/esphome#22311](https://github.com/esphome/esphome/pull/22311) lets ESPHome's own `http_request` update
> platform install through any component, such as one for a second microcontroller. It does not contain OpenBLT
> support itself. If it gets merged, this component will probably be rewritten to fit in, and the
> configuration below may change.

## Status

Used on one device: an ESP8266 with an STM32F103VC, over a 115200 baud link. For the ESP32 it has only been
compiled. Other microcontrollers that OpenBLT supports have not been tried. Needs ESPHome 2026.12.1 or later.

## Use

```yaml
external_components:
  - source: github://firepinn/esphome-openblt
    components: [openblt]

uart:
  id: mcu
  tx_pin: GPIO1
  rx_pin: GPIO3
  baud_rate: 9600                  # the speed your firmware uses

update:
  - platform: openblt
    id: mcu_firmware
    name: "Board firmware"
    uart_id: mcu
    file: firmware.bin             # next to the configuration
    address: 0x08004000            # where the firmware starts in flash
    version_marker: "MY-FW "
    enter_bootloader:
      - uart.write: "restart\n"    # whatever makes your firmware restart
```

| Option | |
|---|---|
| `file` | the firmware, at least 1024 bytes and a multiple of 4, with its OpenBLT checksum filled in |
| `address` | its start address |
| `version_marker` | text in the firmware that comes right before its version: `"MY-FW 1.2.3"`, ended by a zero byte. It has to occur once; the version has 1 to 23 characters without spaces. |
| `enter_bootloader` | actions that make the microcontroller restart, at the normal baud rate |
| `bootloader_baud_rate` | default 115200 |
| `timeout` | how long to try to reach the bootloader, default 20s |

Three functions for lambdas:

- `id(mcu_firmware).set_current_version("1.2.3")`: **needed.** Call it with the version your firmware reports. An
  update is offered when it differs from the one in `file`.
- `id(mcu_firmware).is_active()`: while true, leave the UART alone.
- `id(mcu_firmware).recover()`: call it when the microcontroller has been silent for a while. If it is waiting in
  the bootloader after an interrupted update, the firmware is installed again, at most twice in a row.

A complete example, with the STM32 side: [mcohome-a8-9-firmware](https://github.com/firepinn/mcohome-a8-9-firmware).

## OpenBLT settings

Two settings differ from OpenBLT's defaults. Without them it does not work:

```c
#define BOOT_COM_RS232_CS_TYPE    (1)   /* a checksum byte after every packet */
#define BOOT_XCP_UPLOAD_ENABLE    (1)   /* reading back, to verify */
```

Seed/key protection is not supported. `BOOT_BACKDOOR_ENTRY_TIMEOUT_MS` has to be long enough for the ESP to get
through after a restart; 500 works.

## Good to know

- The old firmware is erased first. After an interruption the microcontroller stays in the bootloader until the
  update has been done again.
- During an update the ESP is held up for up to about a second at a time, and ESPHome logs a warning about it.
- One update per ESP: a second one is refused.
- The firmware has to fit in the ESP's flash next to ESPHome, twice when updating over Wi-Fi.

## Licence

MIT, see [LICENSE](LICENSE). `session.*`, `xcploader.*` and `port.*` are copies from
[LibMicroBLT](https://github.com/feaser/libmicroblt) commit c93a596, MIT, see
[its licence](components/openblt/LICENSE.libmicroblt). Only the `#include` lines for `microtbx.h` and `ff.h` were changed. `microtbx.h` and `ff.h` stand in for the few names they use
from MicroTBX and FatFs.
