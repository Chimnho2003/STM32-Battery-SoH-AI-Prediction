# Firmware

Target: STM32 NUCLEO-H753ZI (Arm Cortex-M7, 480 MHz), STM32CubeIDE 1.19 + X-CUBE-AI 10.2.

## How these files were recovered

The original STM32CubeIDE workspace was not kept. The application code survived as Word/PDF printouts made during the internship, and the `.c`/`.h` files here were rebuilt from them:

- `full_cycling_ai/` ← `CODE.docx` (22 May 2026, last version of the stand-alone platform)
- `calculate_only/` ← `CODE_Calculate_Only.docx` (1 Jun 2026, hardware-in-the-loop version)
- `inference_benchmark/` ← `CODE_Calculate_Only_3_260520.pdf` (20 May 2026). Kept as a translated text extract only: the PDF wraps long lines, so a rebuilt `.c` file could not be trusted to compile.

Changes made while rebuilding: Vietnamese comments and UART messages translated to English, typographic quotes replaced with ASCII quotes, trailing spaces removed. No logic was changed.

`i2c-lcd.h` was not in the printouts; it was reconstructed from the function definitions in `i2c-lcd.c`.

## Files not included

| Missing | Where to get it |
|---|---|
| CubeMX-generated system files (`system_stm32h7xx.c`, `sysmem.c`, `syscalls.c`, `stm32h7xx_hal_conf.h`, startup file, linker script) | Generate a new NUCLEO-H753ZI project in STM32CubeIDE with the pins listed in [`docs/Wiring.md`](../docs/Wiring.md) |
| STM32 HAL drivers | STM32CubeH7 package |
| X-CUBE-AI network (`network.c/.h`, `network_data.c/.h`, runtime library) | Run X-CUBE-AI on [`model/student_model.onnx`](../model/student_model.onnx), network name `network` |

## Peripherals used

| Peripheral | Use |
|---|---|
| I2C1 | INA228 power monitor |
| I2C2 | 2004 LCD |
| USART3 (ST-LINK virtual COM port) | Data stream to PC: 115200 baud (`full_cycling_ai`), 921600 baud (`calculate_only`) |
| USART1 | HC-05 Bluetooth, 9600 baud |
| TIM6 | Periodic interrupt |
| GPIO PG14, PE13 | Charger relay, fan relay (Active Low) |
| GPIO PE14 | Start-mode switch |

See [`docs/Operating_Flow.md`](../docs/Operating_Flow.md) for the state machine and the feature extraction.

## Abbreviations

| Term | Meaning |
|---|---|
| GPIO | General-purpose input/output |
| HAL | Hardware Abstraction Layer (STM32Cube driver library) |
| I2C (SCL / SDA) | Inter-Integrated Circuit bus (serial clock / serial data) |
| LCD | Liquid crystal display |
| PWM | Pulse Width Modulation |
| ST-LINK | STMicroelectronics on-board debugger, also a virtual serial (COM) port |
| TIM | Timer peripheral |
| UART / USART (TX / RX) | (Universal) asynchronous receiver-transmitter (transmit / receive) |
