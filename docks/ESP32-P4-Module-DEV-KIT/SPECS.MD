# ESP32-P4-Module-DEV-KIT — Agent pin reference

Target: `esp32p4` | Companion: `esp32c6` | Framework: ESP-IDF

Source: https://docs.waveshare.com/ESP32-P4-Module-DEV-KIT

## 40-pin header

Physical pin numbers are not GPIO numbers. All GPIO identifiers refer to ESP32-P4 unless explicitly marked otherwise.

| Odd pin | Signal | Even pin | Signal |
|---:|---|---:|---|
| 1 | 3V3 | 2 | 5V |
| 3 | GPIO7 (I2C SDA) | 4 | 5V |
| 5 | GPIO8 (I2C SCL) | 6 | GND |
| 7 | GPIO22 | 8 | GPIO37 (UART TX) |
| 9 | GND | 10 | GPIO38 (UART RX) |
| 11 | GPIO23 | 12 | GPIO20 |
| 13 | GPIO21 | 14 | GND |
| 15 | GPIO6 | 16 | GPIO5 |
| 17 | 3V3 | 18 | GPIO4 |
| 19 | GPIO3 | 20 | GND |
| 21 | GPIO2 | 22 | GPIO1 |
| 23 | GPIO0 | 24 | GPIO36 |
| 25 | GND | 26 | GPIO32 |
| 27 | GPIO24 | 28 | GPIO25 |
| 29 | GPIO33 | 30 | GND |
| 31 | GPIO26 | 32 | GPIO54 |
| 33 | GPIO48 | 34 | GND |
| 35 | GPIO53 | 36 | GPIO46 |
| 37 | GPIO47 | 38 | GPIO27 |
| 39 | GND | 40 | GPIO45 |

## Peripheral pin assignments

```yaml
i2c:
  sda: 7
  scl: 8
  shared: [audio_codec, display_touch, camera_control]
i3c:
  sda: 32
  scl: 33
  related_gpio: 3
uart_console:
  tx: 37
  rx: 38
audio:
  interface: I2S
  codec: ES8311
  mclk: 13
  bclk: 12
  ws: 10
  dout: 11
  din: 9
  amplifier_enable: 53
  amplifier_enable_active: high
  speaker: {connector: MX1.25-2P, impedance_ohm: 8, power_w: 2}
ethernet:
  interface: RMII
  speed_mbps: 100
  txd0: 34
  txd1: 35
  tx_en: 49
  rxd0: 29
  rxd1: 30
  crs_dv: 28
  ref_clk: 50
  mdc: 31
  mdio: 52
  reset: 51
microsd:
  interface: SDMMC
  bus_width: 4
  clk: 43
  cmd: 44
  d0: 39
  d1: 40
  d2: 41
  d3: 42
display:
  interface: MIPI-DSI
  lanes: 2
  dedicated_pins: true
  touch_sda: 7
  touch_scl: 8
camera:
  interface: MIPI-CSI
  lanes: 2
  dedicated_pins: true
  control_sda: 7
  control_scl: 8
wireless:
  chip: ESP32-C6
  interface: SDIO
  host_gpio_mapping: unknown
  debug_header_signals: [C6_IO9, GND, C6_RXD, C6_TXD]
usb:
  interface: USB_OTG_HS
  dedicated_pins: true
  mode_selection: jumper
  modes: [HOST, DEVICE]
buttons:
  boot: {gpio: 35, active: low}
  reset: {signal: ESP_EN, active: low, gpio: null}
power:
  input_voltage: 5V
  header_supply: 3V3
  power_connector: {type: SH1.0-2P, signals: [5V, GND]}
  rtc_battery: {rechargeable_only: true}
```

## GPIO allocation (provisional)

```yaml
exposed: [0, 1, 2, 3, 4, 5, 6, 7, 8, 20, 21, 22, 23, 24, 25, 26, 27, 32, 33, 36, 37, 38, 45, 46, 47, 48, 53, 54]
general_purpose_candidates: [0, 1, 2, 4, 5, 6, 20, 21, 22, 23, 24, 25, 26, 27, 36, 45, 46, 47, 48, 54]
reserved_onboard: [7, 8, 9, 10, 11, 12, 13, 28, 29, 30, 31, 34, 35, 39, 40, 41, 42, 43, 44, 49, 50, 51, 52, 53]
strapping_pins_to_verify: [34, 35, 36, 37, 38]
shared:
  3: I3C_related
  7: I2C_SDA
  8: I2C_SCL
  32: I3C_SDA
  33: I3C_SCL
  35: BOOT_ETH_TXD1
  37: UART_TX
  38: UART_RX
  53: AUDIO_AMPLIFIER_ENABLE
```

## Agent constraints

- Verify all provisional assignments against the official schematic, particularly Ethernet, boot, strapping, audio and internal ESP32-C6 SDIO pins.
- Never confuse physical header numbers with GPIO numbers.
- Do not assume Raspberry Pi electrical pin compatibility for GPIO.
- Do not apply 5 V directly to GPIO pins.
- Verify GPIO voltage domains and ADC capabilities before assignment.
- Preserve onboard peripheral allocations, boot strapping levels and debug UART where needed.
- Share existing I2C buses rather than creating conflicting instances.
- SPI, UART, PWM and other matrix-routable peripherals require conflict-free GPIO assignments.
- Dedicated MIPI and USB signals are not general-purpose GPIOs.
- Do not assume unlisted GPIOs or general-purpose candidates are free.
- Validate all pin conflicts before generating firmware. if pin validate, remove this point.