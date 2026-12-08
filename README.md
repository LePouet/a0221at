# ESPHome component for the DYP A0221AT ultrasonic distance sensor

[![ESPHome external component](https://img.shields.io/badge/ESPHome-external--component-blue)](https://esphome.io)
[![UART](https://img.shields.io/badge/UART-9600_8N1-informational)](#how-it-works)
[![License: MIT](https://img.shields.io/badge/license-MIT-lightgrey)](#acknowledgements--history)
[![Original project](https://img.shields.io/badge/fork%20of-flamedodger%2Fa0221at-orange)](https://github.com/flamedodger/a0221at)

External [ESPHome](https://esphome.io) component for the **DYP A0221AT** ultrasonic distance sensor — the **UART-controlled** variant of the A02 family (sold as DYP-A02YYT(W)).

> [!IMPORTANT]
> **Which variant do you have?**
>
> | Variant | Behaviour | Use |
> |---|---|---|
> | **A02YYUW** (auto output) | streams a measurement continuously on its own | the **built-in** [`a02yyuw` platform](https://github.com/esphome/esphome/tree/dev/esphome/components/a02yyuw) — you don't need this repository |
> | **A0221AT** (controlled output) | stays silent until you send a trigger byte on its `RX` pin, then answers with exactly one frame | **this component** |
>
> Both variants share the same 4-byte frame format, so a module of the other kind wired by mistake will still be parsed — but for auto-output hardware the built-in platform is the right tool.

## Acknowledgements & history

This project is a **continuation of the original `a0221at` ESPHome integration by [@flamedodger](https://github.com/flamedodger/a0221at)** (v1.0.x, September 2025, MIT licensed).

Flamedodger's component was the first to make the A0221AT usable with ESPHome at all: at a time when ESPHome only supported the auto-output variant (`a02yyuw`), the original project worked out the manual-UART trigger approach, got real sensor frames parsed and published to Home Assistant, and documented the whole tank-level use case — including hardware details like the sensor running reliably at 3.3 V on ESP32 despite its 5 V rating. It was published under MIT, which is what makes this rewrite possible.

This repository keeps that architecture (trigger on `update()`, parse on `loop()`, millimetre frames) and hardens it against the manufacturer's official interface specification. Nothing here would exist without the original.

**What v1 got right (and v2 keeps):**

- the trigger-based polling model for the manual-UART variant, when no built-in platform fitted
- the tank-level / fill-percentage use case, with Home Assistant telemetry
- the practical hardware notes: 3.3 V operation on ESP32, "avoid the PWM version, avoid the auto-UART version"
- MIT licensing

**What v2 changes:**

| | v1.x — original by [@flamedodger](https://github.com/flamedodger/a0221at) | v2.0 — this rewrite |
|---|---|---|
| Trigger | string `"R\r\n"` (3 bytes → up to 3 triggers per poll) | single `0xFF` byte, per the datasheet |
| `update()` | `delay(50)` — blocked the whole ESP main loop every cycle | non-blocking: trigger in `update()`, parsing in `loop()` |
| Frame parsing | 3 of 4 bytes, no checksum | fixed 4-byte buffer, header resync + checksum & range validation |
| UART access | hand-rolled `set_uart_parent()` | proper `uart::UARTDevice` + `PollingComponent` inheritance |
| Config schema | hand-written allow-list of 6 keys — `filters:` and `internal:` were rejected with `Extra keys not allowed` | built on `sensor.sensor_schema()`, the same base as built-ins → the full standard option set, wired entirely by the framework (`sensor.new_sensor()`) |
| Compile-time validation | none (a wrong baud rate failed silently) | `uart.final_validate_device_schema()`, `update_interval > 70 ms`, and one sensor per UART bus |
| Output unit | cm | mm (protocol-native) |
| `dump_config()` | missing | `LOG_SENSOR` + `LOG_UPDATE_INTERVAL` + boot-time interval check |
| Code layout | `a0221at_sensor.cpp/.h` + committed `__pycache__/` | consolidated into one component pair (`.h` / `.cpp`) |

## Features

- **Non-blocking by design** — the trigger is sent in `update()`, the frame is received and parsed in `loop()`; no `delay()`, the main loop is never stalled
- **Spec-compliant trigger** — a single `0xFF` byte (the datasheet accepts *a falling-edge pulse or any one serial byte*), with a built-in >70 ms minimum-interval guard even for manual `component.update` calls
- **Robust frame parsing** — zero heap allocation (fixed 4-byte buffer), resynchronisation on `0xFF` (preserving shifted headers after noise), **checksum validation**, and valid range checking (`31–4500 mm`)
- **Protocol-native output** — distance in **millimetres**, with `device_class: distance` and `state_class: measurement` (long-term statistics work in Home Assistant out of the box)
- **Full standard `sensor:` & `PollingComponent` support** — `filters`, `internal`, `icon`, `entity_category`, `on_value`, `on_value_range`, `force_update`, `component.update`, `component.suspend`, `component.resume`, …
- **Compile-time validation** — enforces 9600 8N1, required `tx_pin` & `rx_pin`, `update_interval > 70 ms` (or `never`), and at most one `a0221at` sensor per UART bus
- **Health tracking without log spam** — sets ESPHome component warning status on missed responses and publishes `NaN` after 3 consecutive missed triggers instead of holding stale readings forever

## Installation

```yaml
external_components:
  - source: github://LePouet/a0221at@main
    components: [a0221at]
    # refresh: 0s   # uncomment while hacking on the component
```

For a local copy of this repository, use `source: components` (path relative to your YAML file).

## Configuration

### Minimal

```yaml
uart:
  tx_pin: GPIO17        # → sensor RX  (trigger input, required)
  rx_pin: GPIO16        # ← sensor TX  (data output)
  baud_rate: 9600

sensor:
  - platform: a0221at
    name: "Distance"
```

The sensor publishes **millimetres** and polls every second by default (`update_interval: 1s`). The interval must be **greater than 70 ms** (enforced at compile time; ≥ 100 ms recommended), or `never` for on-demand polling.

### Centimetres (the unit v1 published)

```yaml
sensor:
  - platform: a0221at
    name: "Distance"
    unit_of_measurement: "cm"
    accuracy_decimals: 1
    filters:
      - multiply: 0.1        # mm → cm
```

### On-demand polling (deep sleep / multi-sensor anti-crosstalk)

Because the A0221AT only fires when triggered, you can disable periodic polling and trigger readings manually (e.g. from a button, script, or alternating between two sensors on separate UARTs so their ultrasonic pulses never collide):

```yaml
sensor:
  - platform: a0221at
    id: distance_sensor
    name: "Distance"
    update_interval: never

button:
  - platform: template
    name: "Measure now"
    on_press:
      - component.update: distance_sensor
```

### Tank level — the original project's use case, now with on-device maths

`internal`, `filters`, and `platform: copy` all work out of the box:

```yaml
sensor:
  # Hidden, heavily filtered raw distance in mm
  - platform: a0221at
    id: distance_raw
    internal: true                   # not exposed to Home Assistant
    update_interval: 250ms
    filters:
      - median:
          window_size: 5
          send_every: 1
          send_first_at: 1
      - sliding_window_moving_average:
          window_size: 10
          send_every: 2

  # Exposed to Home Assistant, recomputed on every new filtered reading
  - platform: copy
    source_id: distance_raw
    id: tank_level
    name: "Tank level"
    unit_of_measurement: "%"
    accuracy_decimals: 0
    device_class: ""
    icon: mdi:water-percent
    state_class: measurement
    filters:
      # 2 m deep tank: 0 % when the sensor reads 2000 mm, 100 % at 0 mm
      - lambda: "return (2000.0f - x) / 2000.0f * 100.0f;"
      - clamp:
          min_value: 0.0
          max_value: 100.0
```

<details>
<summary><strong>Migration from v1.x — breaking changes</strong></summary>

The differences are summarised in the table under [Acknowledgements & history](#acknowledgements--history). In practice, migrating means:

1. The published unit changed from **cm to mm**. To keep the old behaviour add:
   ```yaml
   unit_of_measurement: "cm"
   accuracy_decimals: 1
   filters:
     - multiply: 0.1
   ```
2. The `uart:` bus **must** define a `tx_pin` (validation error otherwise) — the controlled variant cannot work without it.
3. Your existing YAML keys (`name`, `update_interval`, `accuracy_decimals`, `unit_of_measurement`, `force_update`, `disabled_by_default`) keep working unchanged.

</details>

## How it works

Protocol summary (source: the [manufacturer's interface specification](https://www.dypcn.com/uploads/A02-Output-Interfaces.pdf)):

- UART **9600 baud, 8 data bits, no parity, 1 stop bit**, TTL logic (tracks `VCC`)
- A measurement starts when the module's `RX` sees **a falling-edge pulse or any single serial byte**; this component sends one `0xFF` byte
- **More than 70 ms** must pass between two triggers
- After each trigger the module replies with exactly one 4-byte frame:

```
ESP ── trigger: 0xFF ──────────────────────►  module RX
ESP ◄── [0xFF][DATA_H][DATA_L][SUM] ────────  module TX

distance (mm) = DATA_H * 256 + DATA_L
SUM           = (0xFF + DATA_H + DATA_L) & 0xFF
```

| Byte | Field | Meaning |
|---|---|---|
| 0 | `0xFF` | frame header |
| 1 | `DATA_H` | distance, high byte |
| 2 | `DATA_L` | distance, low byte |
| 3 | `SUM` | checksum: `(0xFF + DATA_H + DATA_L) & 0xFF` |

- Distances **≤ 30 mm** (blind zone, 3 cm) or **> 4500 mm** (beyond the 4.5 m datasheet range, including error sentinels like `0xFFFE`) are logged as invalid instead of being published

What the component does with this:

1. `update()` — first parses any complete reply already waiting in the UART RX FIFO, enforces the >70 ms minimum gap since the previous trigger, tracks missed responses (setting component warning status on the first miss and publishing `NaN` on the 3rd consecutive miss), clears stale partial bytes, and sends the `0xFF` trigger
2. `loop()` — collects bytes into a fixed 4-byte buffer, resynchronises on `0xFF` (preserving any trailing `0xFF` on checksum mismatch), and validates the checksum of every complete frame
3. On a valid frame — clears the pending-response & warning flags and publishes the distance in mm if within `31–4500 mm`

## Wiring

![A0221AT sensor module](https://www.espboards.dev/img/GZGsogluph-1000.avif)
*Photo from the original project's documentation.*

| Module pin | Connects to | Note |
|---|---|---|
| `VCC` | 3.3 V or 5 V | rated 3.3–5 V; **3.3 V** gives native 3.3 V UART logic (tested up to ~350 cm); **5 V** gives full 450 cm range |
| `GND` | `GND` | common ground with the ESP |
| `RX` | any TX-capable GPIO | **required** — trigger input |
| `TX` | any RX-capable GPIO | data output (tracks `VCC` logic level — see warning below) |
| other pins (`RTS`/`ADC`) | — | leave unconnected for UART use |

> [!WARNING]
> **Logic levels on 3.3 V boards (ESP32 / ESP8266 / RP2040):**
> The module's `TX` pin swings to roughly `VCC`.
> - **Safest & simplest:** power the module from **3.3 V** so `TX` stays at 3.3 V and connects directly to any GPIO.
> - **If powering from 5 V** (for maximum 4.5 m range): put a simple resistor divider (e.g. `1 kΩ` series / `2 kΩ` to GND) or a logic level shifter on sensor `TX → MCU RX` so you do not drive 5 V into a non-5V-tolerant GPIO.

Watch out for the other A02-family variants: the **PWM version** outputs pulse-width, not serial, and the **auto-UART version** transmits continuously — neither is meant for this component (a note inherited from the original project).

## Troubleshooting

| Log / error message | Cause | Fix |
|---|---|---|
| `Sensor did not respond to the last trigger, check wiring and baud rate` | no valid frame arrived before the next trigger | `TX`/`RX` swapped? baud 9600? module powered? — sets component warning status and publishes `NaN` after 3 consecutive misses |
| `Sensor missed 3 consecutive triggers, publishing NaN` | sensor still unresponsive | check power and wiring; normal readings resume automatically once valid frames return |
| `Checksum failed: expected XX, got XX` | garbled frame (noise, loose wire, wrong baud) | prefer hardware UART pins, re-check wiring and ground |
| `Invalid distance read from sensor: X mm (valid range: 31-4500 mm)` | object inside the 3 cm blind zone, beyond 4.5 m, or no reflection | expected when target is too close or out of range |
| `update_interval ... is below the recommended 100 ms` | polling between 71 ms and 99 ms | raise `update_interval` to ≥ 100 ms for reliability |
| Compile error: `update_interval must be greater than 70 ms` | `update_interval` set to ≤ 70 ms | raise `update_interval` above 70 ms (or use `never`) |
| Compile error: `Only one a0221at sensor can share UART bus` | two `a0221at` sensors attached to the same `uart:` | use separate `uart:` buses, or derive extra sensors with `platform: copy` |
| Compile error about a missing `tx_pin` | the `uart:` bus has no `tx_pin` | this variant must be triggered; add `tx_pin:` to the `uart:` bus |

<details>
<summary><strong>Technical notes</strong></summary>

- Tested against current ESPHome releases (via GitHub Actions CI) and kept compatible with older releases via the documented [`ESPHOME_LOG_TAG` fallback](https://developers.esphome.io/architecture/logging/best_practices/) and classic `available()` / `read_byte()` UART reads (instead of requiring ESPHome 2026.11's `read_available()`).
- The A02 frame format is shared across the family, so this parser also tolerates an auto-output module wired by mistake — but for that hardware, use the built-in `a02yyuw` platform.
- Works on any board supported by the ESPHome `uart` core (ESP32, ESP8266, RP2040, …). Prefer hardware UART pins; software UART at 9600 baud is generally fine.
- **License:** MIT, continuing the original project's license — see `LICENSE`.

Repository layout:

```
a0221at/
├── .github/
│   └── workflows/
│       └── ci.yml           # ESPHome config & compile verification
├── README.md
├── LICENSE
├── .gitignore
├── a0221at-example.yaml
├── tests/
│   └── ...                  # CI compile & validation configs
└── components/
    └── a0221at/
        ├── __init__.py      # code owners
        ├── sensor.py        # config schema, UART & interval validation, codegen
        ├── a0221at.h        # component class
        └── a0221at.cpp      # trigger + frame parser implementation
```

</details>

## References

- [flamedodger/a0221at](https://github.com/flamedodger/a0221at) — **the original component** (v1.0.x, MIT), first to bring the A0221AT to ESPHome; this project builds on it
- [DYP — A02 output interface specification (PDF)](https://www.dypcn.com/uploads/A02-Output-Interfaces.pdf) — trigger and frame format
- [`esphome/components/a02yyuw`](https://github.com/esphome/esphome/tree/dev/esphome/components/a02yyuw) — the built-in component for the auto-output variant, used here as the quality reference
- [RobTillaart/A02YYUW](https://github.com/RobTillaart/A02YYUW) — independent Arduino implementation, used to cross-check the protocol
