# Wiring

English translation of the original wiring notes (`Wiring diagram.docx`, May 2026), checked against the final firmware (`firmware/full_cycling_ai`). Where the two differ, the firmware value is given and the difference is noted.

![Power and information flow](images/system_diagram.png)

## Components

| Part | Role | Interface |
|---|---|---|
| STM32 NUCLEO-H753ZI (3.3 V logic, 480 MHz) | Main controller, runs preprocessing and the distilled model | - |
| Adafruit INA228 | Bus voltage, current, power and charge (coulomb counter), 15 mΩ shunt | I2C1 |
| 2004 LCD with PCF8574 I2C backpack | Local display | I2C2 |
| 4-channel 5 V relay module (Active Low) | Switches the charger and the load | GPIO |
| TP4056 charging module | Constant-current constant-voltage (CCCV) charging of the 18650 cell | via relay CH1 |
| 5 V fan | Discharge load | via relay CH2 |
| HC-05 Bluetooth module | Wireless serial link | USART1 |
| Switch 1 | Selects the first phase after reset (charge or discharge) | GPIO input |
| 5 V DC power supply (from 110 V AC) | Powers charger and relay coils | - |

## Pin map (from `main.c` and `stm32h7xx_hal_msp.c`)

| Signal | STM32 pin | Notes |
|---|---|---|
| I2C1 SCL / SDA (INA228) | PB8 / PB9 | INA228 address 0x40 (0x80 shifted for HAL) |
| I2C2 SCL / SDA (LCD) | PF1 / PF0 | |
| USART1 TX / RX (HC-05) | PB6 / PB7 | 9600 baud; HC-05 TX → PB7, RX → PB6 |
| USART3 TX / RX (ST-LINK virtual COM port to PC) | PD8 / PD9 | 115200 baud; data stream read by `tools/data_logger.py` |
| Relay CH1 IN1: charger | PG14 | Output; LOW = relay ON |
| Relay CH2 IN2: fan load | PE13 | Output; LOW = relay ON |
| Switch 1: start mode | PE14 | Input, pull-up; closed to GND = start in CHARGE, open = start in DISCHARGE |
| Switch 2: manual load | PE11 | Input, pull-up; configured, but not read by the final `app_logic.c` |

## Power

- Relay module: GND common with STM32 and the external 5 V supply. VCC from the STM32 5 V pin (input side), JD-VCC from the external 5 V supply (coil side). Remove the VCC–JD-VCC jumper.
- INA228: VCC 3.3 V from STM32, common GND. The charger output passes through the INA228 shunt to the cell.
- LCD: VCC 5 V from STM32 (better contrast), common GND.
- HC-05: 3.3 V or 5 V, depending on the module version.

## Differences between the notes and the code

- The notes describe the relay inputs as open-drain. The final `MX_GPIO_Init` configures PG14 and PE13 as push-pull outputs.
- The notes list relay channels 3 and 4 only in helper functions (`PE14`, `PE11` in `Relay_On/Off`). In the final code these two pins are inputs for the switches, so the CH3/CH4 helpers are not used.
- Pulse Width Modulation (PWM) fan speed control appears in early diagrams but was not used; the fan is switched ON/OFF by relay CH2.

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
