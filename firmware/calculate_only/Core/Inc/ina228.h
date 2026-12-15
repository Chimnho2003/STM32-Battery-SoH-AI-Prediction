#ifndef INC_INA228_H_
#define INC_INA228_H_

#include "stm32h7xx_hal.h"

// I2C address left-shifted 1 bit for STM32 HAL (7-bit address 0x40)
#define INA228_ADDRESS 0x80

void INA228_Init(void);
float INA228_Read_VBUS(void);
float INA228_Read_Current(void);
float INA228_Read_Power(void);
float INA228_Read_mAh(void);

#endif /* INC_INA228_H_ */
