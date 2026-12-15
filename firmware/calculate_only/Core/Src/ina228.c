#include "ina228.h"

extern I2C_HandleTypeDef hi2c1;

// Parameters based on the Adafruit INA228 board
#define R_SHUNT 0.015f      // 15 milliohm shunt resistor (R015)
#define CURRENT_LSB 0.00001f // LSB = 10 uA for best resolution

void INA228_Init(void) {
    uint8_t data[3];

    // 1. Load the calibration constant into SHUNT_CAL (0x02)
    // Calculation: 13107.2 * 10^6 * 0.00001 * 0.015 = 1966.08 -> 0x07AE
    data[0] = 0x02;   // Thanh ghi SHUNT_CAL
    data[1] = 0x07;   // MSB
    data[2] = 0xAE;   // LSB
    HAL_I2C_Master_Transmit(&hi2c1, INA228_ADDRESS, data, 3, 100);
}

float INA228_Read_VBUS(void) {
    uint8_t reg = 0x05; // Thanh ghi VBUS
    uint8_t data[3] = {0};
    HAL_I2C_Master_Transmit(&hi2c1, INA228_ADDRESS, &reg, 1, 100);
    HAL_I2C_Master_Receive(&hi2c1, INA228_ADDRESS, data, 3, 100);

    // Assemble 20-bit value
    uint32_t vbus_raw = (data[0] << 12) | (data[1] << 4) | (data[2] >> 4);

    // Conversion factor: 195.3125 uV / LSB
    return (float)vbus_raw * 0.0001953125f;
}

float INA228_Read_Current(void) {
    uint8_t reg = 0x07; // Internal CURRENT register
    uint8_t data[3] = {0};
    HAL_I2C_Master_Transmit(&hi2c1, INA228_ADDRESS, &reg, 1, 100);
    HAL_I2C_Master_Receive(&hi2c1, INA228_ADDRESS, data, 3, 100);

    uint32_t raw = (data[0] << 12) | (data[1] << 4) | (data[2] >> 4);

    // Two's complement handling for 20-bit value
    int32_t signed_raw = raw;
    if (raw & 0x80000) signed_raw |= 0xFFF00000;

    return (float)signed_raw * CURRENT_LSB;
}

float INA228_Read_Power(void) {
    uint8_t reg = 0x08; // Thanh ghi POWER
    uint8_t data[3] = {0};
    HAL_I2C_Master_Transmit(&hi2c1, INA228_ADDRESS, &reg, 1, 100);
    HAL_I2C_Master_Receive(&hi2c1, INA228_ADDRESS, data, 3, 100);

    // Assemble 24-bit value (unsigned)
    uint32_t raw = (data[0] << 16) | (data[1] << 8) | data[2];

    // Power [W] = 3.2 * CURRENT_LSB * POWER_Reg
    return (float)raw * 3.2f * CURRENT_LSB;
}

float INA228_Read_mAh(void) {
    uint8_t reg = 0x0A; // CHARGE register (40-bit accumulator)
    uint8_t data[5] = {0};
    HAL_I2C_Master_Transmit(&hi2c1, INA228_ADDRESS, &reg, 1, 100);
    HAL_I2C_Master_Receive(&hi2c1, INA228_ADDRESS, data, 5, 100);

    // Join 5 bytes into a 40-bit integer
    uint64_t raw = ((uint64_t)data[0] << 32) | ((uint32_t)data[1] << 24) |
                   ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 8)  | data[4];

    int64_t signed_raw = raw;
    if (raw & 0x8000000000) signed_raw |= 0xFFFFFF0000000000; // Sign extension

    // Charge [C] = signed_raw * CURRENT_LSB
    // Capacity [mAh] = Charge [C] / 3.6
    return ((float)signed_raw * CURRENT_LSB) / 3.6f;
}
