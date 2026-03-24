# STM32 A3144 Magnet Sensor

STM32F103C8T6 firmware in C using STM32 HAL for an A3144 Hall-effect switch.

This project exposes a native USB CDC serial port over the board's USB connector and prints state-change messages when a magnet is detected or removed.

## Hardware

- MCU: `STM32F103C8T6`
- Sensor: `A3144`
- Hall input: `PA0`
- USB serial: native USB CDC over the board USB port

## Wiring

- `A3144 VCC` -> `5V` or the module's required supply
- `A3144 GND` -> `GND`
- `A3144 OUT` -> `PA0`
- `10k` pull-up resistor from `PA0` / sensor output to `3.3V`

Important:
- The A3144 output is open-collector.
- The pull-up must go to `3.3V`, not `5V`, because the STM32 GPIO input is a `3.3V` pin.
- The A3144 pulls the output `LOW` when the magnet is detected.

## Features

- native USB CDC serial output
- EXTI-based Hall detection on `PA0`
- software debounce
- state-change-only messages
- timestamped messages
- startup banner
- optional magnet removed message
- onboard LED status output

## Build

The `Makefile` fetches the required STM32CubeF1 sources automatically.

```bash
make deps
make all
```

## Flash

Requires `st-flash` and an ST-Link programmer.

```bash
make flash
```

## Serial Terminal

After flashing and plugging the board USB into the computer, find the serial device:

```bash
ls /dev/cu.*
```

Open it with:

```bash
screen /dev/cu.usbmodemXXXX 115200
```

## Main Files

- `main.c`
- `stm32f1xx_it.c`
- `stm32f1xx_hal_conf.h`
- `usbd_conf.c`
- `usbd_desc.c`
- `usbd_cdc_interface.c`
- `Makefile`
