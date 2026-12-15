/* i2c-lcd.h - reconstructed: the original header was not in the printout.
 * Prototypes taken from i2c-lcd.c (HD44780 2004 LCD behind a PCF8574 I2C backpack). */
#ifndef I2C_LCD_H
#define I2C_LCD_H

#include "stm32h7xx_hal.h"

void lcd_init(void);
void lcd_send_cmd(char cmd);
void lcd_send_data(char data);
void lcd_send_string(char *str);
void lcd_put_cur(int row, int col);
void lcd_clear(void);

#endif /* I2C_LCD_H */
