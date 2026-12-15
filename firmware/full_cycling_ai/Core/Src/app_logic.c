#include "app_logic.h"
#include <stdio.h>
#include <string.h>
#include "ai_platform.h"
#include "network.h"
#include "i2c-lcd.h"
#include "ina228.h"
#include "data_processing.h"

extern UART_HandleTypeDef huart3;
extern float AI_Run(float *data_in);

#define DISCHARGE_CUTOFF_VOLTAGE 2.75f
#define CHARGE_CUTOFF_CURRENT    0.048f
#define RELAX_DELAY_MS           300000UL
#define SAMPLE_PERIOD_MS         1000UL   // Sampling period: 1 s

typedef enum {
    STATE_INIT = 0,
    STATE_DISCHARGE,
    STATE_RELAX_POST_DISCHARGE,
    STATE_CHARGE,
    STATE_PROCESS_AI,
    STATE_RELAX_POST_CHARGE
} SystemState_t;

static SystemState_t current_state = STATE_INIT;

static uint8_t sample_counter = 0;
static float sum_vbus = 0.0f;
static float sum_current = 0.0f;
static float capacity_offset = 0.0f;
static uint32_t last_sample_time = 0;

static void UART_Send_Data(const char* data_str) {
    HAL_UART_Transmit(&huart3, (uint8_t*)data_str, strlen(data_str), 100);
}

static const char* State_ToFlag(SystemState_t state) {
    switch (state) {
        case STATE_DISCHARGE:             return "ADIS";
        case STATE_RELAX_POST_DISCHARGE:  return "RLX_D";
        case STATE_CHARGE:                return "CHG";
        case STATE_PROCESS_AI:            return "AI";
        case STATE_RELAX_POST_CHARGE:     return "RLX_C";
        default:                          return "INIT";
    }
}

void App_Logic_Init(void) {
    INA228_Init();
    lcd_init();
    capacity_offset = INA228_Read_mAh();
    last_sample_time = HAL_GetTick();
}

static void Read_And_Stream_Sample(void) {
    // Skip periodic sensor reading/streaming while in the AI phase
    if (current_state == STATE_PROCESS_AI) {
        sum_vbus = 0.0f;
        sum_current = 0.0f;
        sample_counter = 0;
        return;
    }

    float raw_vbus = INA228_Read_VBUS();
    float raw_current = INA228_Read_Current();
    float power = INA228_Read_Power();
    float current_coulomb = INA228_Read_mAh() - capacity_offset;

    if (raw_current < 0.0f) raw_current = -raw_current;
    if (current_coulomb < 0.0f) current_coulomb = -current_coulomb;

    sum_vbus += raw_vbus;
    sum_current += raw_current;
    sample_counter++;

    if (sample_counter >= 1) {
        float avg_vbus = sum_vbus / (float)sample_counter;
        float avg_current = sum_current / (float)sample_counter;

        char uart_buf[120];
        snprintf(uart_buf, sizeof(uart_buf),
                 "DATA: %s, %.4f V, %.4f A, %.4f W, %.3f mAh\r\n",
                 State_ToFlag(current_state),
                 avg_vbus, avg_current, power, current_coulomb);
        UART_Send_Data(uart_buf);

        if (current_state == STATE_CHARGE) {
            if (avg_vbus >= 3.6f && avg_vbus <= 4.1f) {
                if (log_index < MAX_LOG_SAMPLES) {
                    charge_data[log_index].voltage_1e4 = Data_FloatToFixed1e4(avg_vbus);
                    charge_data[log_index].coulomb_1e4 = Data_FloatToFixed1e4(current_coulomb);
                    log_index++;
                }
            }
        }

        sum_vbus = 0.0f;
        sum_current = 0.0f;
        sample_counter = 0;
    }
}

void App_Logic_Task(void) {
    char lcd_buf[21];
    char uart_buf[100];
    static uint32_t state_timer = 0;
    static uint32_t charge_end_timer = 0;

    // On the first loop, go straight to the Discharge or Charge phase
    // This ensures the MCU never sends the "INIT" flag to the Python logger
    if (current_state == STATE_INIT) {
        GPIO_PinState sw1_state = HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_14);
        if (sw1_state == GPIO_PIN_RESET) {
            current_state = STATE_CHARGE;
        } else {
            current_state = STATE_DISCHARGE;
        }
        capacity_offset = INA228_Read_mAh();
        log_index = 0;
        last_sample_time = HAL_GetTick();
        return;
    }

    if (HAL_GetTick() - last_sample_time >= SAMPLE_PERIOD_MS) {
        last_sample_time += SAMPLE_PERIOD_MS;
        Read_And_Stream_Sample();

        float current_vbus = INA228_Read_VBUS();
        float current_i = INA228_Read_Current();
        if (current_i < 0.0f) current_i = -current_i;

        switch (current_state) {
            case STATE_DISCHARGE:
                HAL_GPIO_WritePin(GPIOG, GPIO_PIN_14, GPIO_PIN_SET);
                HAL_GPIO_WritePin(GPIOE, GPIO_PIN_13, GPIO_PIN_RESET);
                if (current_vbus <= DISCHARGE_CUTOFF_VOLTAGE) {
                    current_state = STATE_RELAX_POST_DISCHARGE;
                    state_timer = HAL_GetTick();
                }
                break;

            case STATE_RELAX_POST_DISCHARGE:
                HAL_GPIO_WritePin(GPIOG, GPIO_PIN_14, GPIO_PIN_SET);
                HAL_GPIO_WritePin(GPIOE, GPIO_PIN_13, GPIO_PIN_SET);

                if (HAL_GetTick() - state_timer >= RELAX_DELAY_MS) {
                    capacity_offset = INA228_Read_mAh();
                    log_index = 0;
                    sample_counter = 0;
                    sum_vbus = 0.0f;
                    sum_current = 0.0f;
                    charge_end_timer = 0;
                    current_state = STATE_CHARGE;
                }
                break;

            case STATE_CHARGE:
                HAL_GPIO_WritePin(GPIOG, GPIO_PIN_14, GPIO_PIN_RESET);
                HAL_GPIO_WritePin(GPIOE, GPIO_PIN_13, GPIO_PIN_SET);

                if (current_i < CHARGE_CUTOFF_CURRENT) {
                    if (charge_end_timer == 0) {
                        charge_end_timer = HAL_GetTick();
                    } else if (HAL_GetTick() - charge_end_timer >= 10000UL) {
                        HAL_GPIO_WritePin(GPIOG, GPIO_PIN_14, GPIO_PIN_SET);
                        current_state = STATE_PROCESS_AI;
                    }
                } else {
                    charge_end_timer = 0;
                }
                break;

            case STATE_PROCESS_AI:
            {
                // STEP 1: Run the preprocessing algorithm
                DataProcessStatus_t status = Data_Process_Prepare_AI();
                float soh_prediction = 0.0f;
                if (status == DATA_PREPROCESS_OK) {
                    soh_prediction = AI_Run(ai_input_vector);
                }

                // STEP 2: Collect the current sample and send it once with the AI flag
                float final_vbus = INA228_Read_VBUS();
                float final_i = INA228_Read_Current();
                if (final_i < 0.0f) final_i = -final_i;
                float final_power = INA228_Read_Power();
                float final_coulomb = INA228_Read_mAh() - capacity_offset;
                if (final_coulomb < 0.0f) final_coulomb = -final_coulomb;

                snprintf(uart_buf, sizeof(uart_buf),
                         "DATA: AI, %.4f V, %.4f A, %.4f W, %.3f mAh\r\n",
                         final_vbus, final_i, final_power, final_coulomb);
                UART_Send_Data(uart_buf);

                // STEP 3: Send the neural-network result or an error code
                if (status == DATA_PREPROCESS_OK) {
                    snprintf(uart_buf, sizeof(uart_buf), "SoH Prediction: %.2f %%\r\n", soh_prediction * 100.0f);
                    UART_Send_Data(uart_buf);

                    lcd_clear();
                    lcd_put_cur(0, 0);
                    lcd_send_string("       AMRG       ");
                    sprintf(lcd_buf, "SoH: %.2f %%", soh_prediction * 100.0f);
                    lcd_put_cur(1, 0);
                    lcd_send_string(lcd_buf);
                    lcd_put_cur(2, 0);
                    lcd_send_string("AI Process Done");
                } else {
                    snprintf(uart_buf, sizeof(uart_buf), "ER, PREPROCESS_FAILED, CODE: %d\r\n", status);
                    UART_Send_Data(uart_buf);

                    lcd_clear();
                    lcd_put_cur(0, 0);
                    lcd_send_string("       AMRG       ");
                    lcd_put_cur(1, 0);
                    lcd_send_string("AI Process ERR");
                    sprintf(lcd_buf, "Code: %d", status);
                    lcd_put_cur(2, 0);
                    lcd_send_string(lcd_buf);
                }

                // STEP 4: End the AI block, go straight to the relax phase
                current_state = STATE_RELAX_POST_CHARGE;
                state_timer = HAL_GetTick();
                break;
            }

            case STATE_RELAX_POST_CHARGE:
                HAL_GPIO_WritePin(GPIOG, GPIO_PIN_14, GPIO_PIN_SET);
                HAL_GPIO_WritePin(GPIOE, GPIO_PIN_13, GPIO_PIN_SET);

                if (HAL_GetTick() - state_timer >= RELAX_DELAY_MS) {
                    capacity_offset = INA228_Read_mAh();
                    sample_counter = 0;
                    sum_vbus = 0.0f;
                    sum_current = 0.0f;
                    current_state = STATE_DISCHARGE;
                }
                break;

            default:
                break;
        }

        if (current_state != STATE_PROCESS_AI) {
            lcd_put_cur(0, 0);
            lcd_send_string("       AMRG       ");
            sprintf(lcd_buf, "V:%5.2fV I:%5.2fA", current_vbus, current_i);
            lcd_put_cur(1, 0);
            lcd_send_string(lcd_buf);

            float display_q = INA228_Read_mAh() - capacity_offset;
            if (display_q < 0) display_q = -display_q;
            sprintf(lcd_buf, "Q: %5.0f mAh", display_q);
            lcd_put_cur(2, 0);
            lcd_send_string(lcd_buf);
            lcd_put_cur(3, 0);

            if(current_state == STATE_CHARGE) lcd_send_string("Mode: CHARGING   ");
            else if(current_state == STATE_DISCHARGE) lcd_send_string("Mode: DISCHARGING");
            else if(current_state == STATE_RELAX_POST_DISCHARGE) lcd_send_string("Mode: RELAX 1 (5M)");
            else if(current_state == STATE_RELAX_POST_CHARGE) lcd_send_string("Mode: RELAX 2 (5M)");
        }
    }
}
