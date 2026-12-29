# Mimic-Firmware

Serial command firmware for the **STM32F411CEU6 (BlackPill)** used by the [Mimic](https://github.com/aegion-dynamic/mimic-docs) hardware bridge and sensor emulation suite.

> **Status:** Early development (`v1.1.0`). Only the STM32F411CEU6 BlackPill is currently implemented.

## Pinout (STM32F411CEU6 BlackPill)

| Peripheral | Role | Pins | Notes |
| :--- | :--- | :--- | :--- |
| `USART2` | Host command interface | `PA2` (TX), `PA3` (RX) | Fixed `115200 8N1` |
| `USART1` | Peripheral UART 1 | `PA9` (TX), `PA10` (RX) | Default for GPS emulation |
| `USART6` | Peripheral UART 6 | `PA11` (TX), `PA12` (RX) | Shared with USB D-/D+ |
| `I2C1` | Master / Slave | `PB6` (SCL), `PB7` (SDA) | Interrupt-driven register map in slave mode |
| `I2C2` | Master / Slave | `PB10` (SCL), `PB3` (SDA) | Interrupt-driven register map in slave mode |
| `I2C3` | Master / Slave | `PA8` (SCL), `PB4` (SDA) | Interrupt-driven register map in slave mode |
| `SPI1` | Master / Slave | `PA5` (SCK), `PA6` (MISO), `PA7` (MOSI), `PA4` (NSS) | Register-map slave mode supported on SPI1 |
| `SPI2` | Master only | `PB13` (SCK), `PB14` (MISO), `PB15` (MOSI) | Use `SPI_CS` or `CS_PIN` arg for CS |
| `SPI3` | Master only | `PB3` (SCK), `PB4` (MISO), `PB5` (MOSI) | Use `SPI_CS` or `CS_PIN` arg for CS |
| GPIO | Digital I/O | Ports `A`, `B`, `C`, `H` | Onboard LED is `PC13` (active LOW on BlackPill) |

## Build & Flash

Requires `arm-none-eabi-gcc`, `make`, and either `openocd` or `st-flash`.

```bash
cd STM32
make
```

Outputs are generated in `STM32/build/`: `Mimic.elf`, `Mimic.hex`, and `Mimic.bin`.

Flash with OpenOCD (ST-Link):

```bash
make flash
```

Or with `st-flash`:

```bash
st-flash write build/Mimic.bin 0x08000000
```

## Serial Command Reference

Connect a 3.3V USB-to-TTL adapter to `USART2` (`PA2` TX -> adapter RX, `PA3` RX -> adapter TX, common `GND`) at `115200 8N1`. Every command returns a response ending with the `> ` prompt.

- **GPIO:** `PIN_STATUS`, `PIN_SET_OUT`, `PIN_SET_IN`, `PIN_HIGH`, `PIN_LOW`, `PIN_READ`, `PIN_TOGGLE`, `PIN_MODE`
- **UART (1 or 6):** `UART_INIT`, `UART_SEND`, `UART_RECV`, `UART_POLL`, `UART_RS485`, `UART_TEST`, `UART_STATUS`
- **SPI (1-3 master, 1 slave):** `SPI_INIT`, `SPI_SEND`, `SPI_RECV`, `SPI_TRANSFER`, `SPI_CS`, `SPI_STATUS`
- **I2C (1-3):** `I2C_INIT`, `I2C_SCAN`, `I2C_WRITE`, `I2C_READ`, `I2C_WRITE_READ`, `I2C_STATUS`
- **Shadow Register Maps:** `REG_SET <I2C|SPI> <INST> <REG> <VAL>`, `REG_DATA <I2C|SPI> <INST> <REG> <HEX>`, `REG_GET <I2C|SPI> <INST> <REG> [LEN]`
- **System:** `HELP`, `VERSION`, `STATUS`, `RESET`

Run `HELP` over serial for full argument syntax and short aliases.

## Note on `Mimic.ioc`

`STM32/Mimic.ioc` is a legacy CubeMX file kept for reference only. The active build (`Makefile`, `Core/Src/main.c`, `Core/Src/mimic_utils.c`) targets **STM32F411CEU6 (BlackPill)**.

## License

MIT License — see [LICENSE](LICENSE).
