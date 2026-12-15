#include "app_logic.h"
#include "data_processing.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdarg.h>
#include "ai_platform.h"

extern UART_HandleTypeDef huart3;
extern float AI_Run(float *data_in);

// ============================================================
// USER CONFIG
// ============================================================
#define UART_RX_LINE_MAX 160U
#define UART_TX_LINE_MAX 240U
#define UART_LINE_READ_TIMEOUT_MS 1U
#define UART_TX_TIMEOUT_MS 100U
#define READY_REPEAT_MS 1000U

// Time unit: 0.0001 ms = 100 ns
#define TIME_TICKS_PER_SECOND_0P0001MS 10000000ULL
// ============================================================

typedef enum
{
    RX_STATE_WAIT_START = 0,
    RX_STATE_RECEIVING_RAW,
    RX_STATE_PROCESSING
} RxState_t;

typedef enum
{
    START_PARSE_NOT_START = 0,
    START_PARSE_OK,
    START_PARSE_BAD_NUMBER
} StartParseResult_t;

typedef enum
{
    SAMPLE_PARSE_NOT_SAMPLE = 0,
    SAMPLE_PARSE_OK,
    SAMPLE_PARSE_BAD_FORMAT,
    SAMPLE_PARSE_BAD_INDEX
} SampleParseResult_t;

static RxState_t rx_state = RX_STATE_WAIT_START;
static char rx_line[UART_RX_LINE_MAX];
static uint16_t rx_pos = 0;
static uint32_t expected_raw_samples = 0;
static uint32_t received_raw_samples = 0;

static void UART_SendString(const char *str)
{
    HAL_UART_Transmit(&huart3, (uint8_t *)str, strlen(str), UART_TX_TIMEOUT_MS);
}

static void UART_SendFormat(const char *fmt, ...)
{
    char tx_buf[UART_TX_LINE_MAX];
    va_list args;

    va_start(args, fmt);
    vsnprintf(tx_buf, sizeof(tx_buf), fmt, args);
    va_end(args);

    UART_SendString(tx_buf);
}

static void Reset_Session(void)
{
    expected_raw_samples = 0;
    received_raw_samples = 0;
    rx_pos = 0;
    Data_Log_Reset();
    rx_state = RX_STATE_WAIT_START;
}

static void DWT_Timer_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint32_t Cycles_To_TimeTicks_0p0001ms(uint32_t cycles)
{
    uint64_t numerator = ((uint64_t)cycles * TIME_TICKS_PER_SECOND_0P0001MS);
    uint64_t denominator = (uint64_t)SystemCoreClock;
    return (uint32_t)((numerator + (denominator / 2ULL)) / denominator);
}

static int32_t Float_To_Scaled_1e6(float x)
{
    if (x >= 0.0f)
    {
        return (int32_t)(x * 1000000.0f + 0.5f);
    }

    return (int32_t)(x * 1000000.0f - 0.5f);
}

static uint8_t UART_ReadLine_NonBlocking(char *out_line, uint16_t out_size)
{
    uint8_t ch;

    while (HAL_UART_Receive(&huart3, &ch, 1, UART_LINE_READ_TIMEOUT_MS) == HAL_OK)
    {
        if (ch == '\r')
        {
            continue;
        }

        if (ch == '\n')
        {
            rx_line[rx_pos] = '\0';

            if (rx_pos > 0U)
            {
                strncpy(out_line, rx_line, out_size - 1U);
                out_line[out_size - 1U] = '\0';
                rx_pos = 0;
                return 1;
            }

            rx_pos = 0;
            return 0;
        }

        if (rx_pos < UART_RX_LINE_MAX - 1U)
        {
            rx_line[rx_pos++] = (char)ch;
        }
        else
        {
            rx_pos = 0;
            UART_SendString("ERR,RX_LINE_TOO_LONG\r\n");
            return 0;
        }
    }

    return 0;
}

static StartParseResult_t Parse_Start_Line(const char *line, uint32_t *n_out)
{
    if (strncmp(line, "START,", 6) != 0)
    {
        return START_PARSE_NOT_START;
    }

    const char *p = line + 6;
    char *end_ptr = NULL;
    unsigned long n = strtoul(p, &end_ptr, 10);

    if ((end_ptr == p) || (n == 0UL) || (n > MAX_LOG_SAMPLES))
    {
        return START_PARSE_BAD_NUMBER;
    }

    *n_out = (uint32_t)n;
    return START_PARSE_OK;
}

/* Expected raw sample line:
 * S,<index>,<voltage_V>,<coulomb_mAh>
 * Example:
 * S,0,3.6123,0.1234
 */
static SampleParseResult_t Parse_Sample_Line(const char *line,
                                             uint32_t *idx_out,
                                             float *voltage_out,
                                             float *coulomb_out)
{
    if (strncmp(line, "S,", 2) != 0)
    {
        return SAMPLE_PARSE_NOT_SAMPLE;
    }

    const char *p = line + 2;
    char *end_ptr = NULL;

    unsigned long idx = strtoul(p, &end_ptr, 10);
    if ((end_ptr == p) || (*end_ptr != ','))
    {
        return SAMPLE_PARSE_BAD_FORMAT;
    }

    p = end_ptr + 1;
    float voltage = strtof(p, &end_ptr);
    if ((end_ptr == p) || (*end_ptr != ','))
    {
        return SAMPLE_PARSE_BAD_FORMAT;
    }

    p = end_ptr + 1;
    float coulomb = strtof(p, &end_ptr);
    if (end_ptr == p)
    {
        return SAMPLE_PARSE_BAD_FORMAT;
    }

    if ((uint32_t)idx != received_raw_samples)
    {
        *idx_out = (uint32_t)idx;
        return SAMPLE_PARSE_BAD_INDEX;
    }

    *idx_out = (uint32_t)idx;
    *voltage_out = voltage;
    *coulomb_out = coulomb;

    return SAMPLE_PARSE_OK;
}

static void Run_Preprocess_AI_And_Report(void)
{
    rx_state = RX_STATE_PROCESSING;

    __DSB();
    __ISB();
    uint32_t pre_start_cycles = DWT->CYCCNT;
    DataProcessStatus_t status = Data_Process_Prepare_AI();
    uint32_t pre_end_cycles = DWT->CYCCNT;
    __DSB();
    __ISB();

    uint32_t preprocess_cycles = pre_end_cycles - pre_start_cycles;
    uint32_t preprocess_ticks = Cycles_To_TimeTicks_0p0001ms(preprocess_cycles);

    if (status != DATA_PREPROCESS_OK)
    {
        UART_SendFormat(
            "ER,PREPROCESS_FAILED,CODE=%d,STATUS=%s,RAW=%lu,PRE_CYCLES=%lu,PRE_TICKS=%lu\r\n",
            (int)status,
            Data_Process_StatusString(status),
            (unsigned long)log_index,
            (unsigned long)preprocess_cycles,
            (unsigned long)preprocess_ticks);

        UART_SendFormat(
            "DONE,RAW=%lu,EXPECTED=%lu,STATUS=%s\r\n",
            (unsigned long)received_raw_samples,
            (unsigned long)expected_raw_samples,
            Data_Process_StatusString(status));

        Reset_Session();
        return;
    }

    __DSB();
    __ISB();
    uint32_t ai_start_cycles = DWT->CYCCNT;
    float output = AI_Run(ai_input_vector);
    uint32_t ai_end_cycles = DWT->CYCCNT;
    __DSB();
    __ISB();

    if (output <= -0.999f)
    {
        UART_SendString("ERR,AI_RUN_FAILED\r\n");
        Reset_Session();
        return;
    }

    uint32_t ai_cycles = ai_end_cycles - ai_start_cycles;
    uint32_t ai_ticks = Cycles_To_TimeTicks_0p0001ms(ai_cycles);
    uint32_t total_cycles = preprocess_cycles + ai_cycles;
    uint32_t total_ticks = Cycles_To_TimeTicks_0p0001ms(total_cycles);
    int32_t output_x1e6 = Float_To_Scaled_1e6(output);

    UART_SendFormat(
        "PREPROCESS,STATUS=OK,RAW=%lu,PRE_CYCLES=%lu,PRE_TICKS=%lu\r\n",
        (unsigned long)log_index,
        (unsigned long)preprocess_cycles,
        (unsigned long)preprocess_ticks);

    UART_SendFormat(
        "R,0,%ld,%lu,%lu,%lu,%lu,%lu,%lu\r\n",
        (long)output_x1e6,
        (unsigned long)preprocess_cycles,
        (unsigned long)preprocess_ticks,
        (unsigned long)ai_cycles,
        (unsigned long)ai_ticks,
        (unsigned long)total_cycles,
        (unsigned long)total_ticks);

    UART_SendFormat(
        "DONE,RAW=%lu,EXPECTED=%lu,STATUS=OK\r\n",
        (unsigned long)received_raw_samples,
        (unsigned long)expected_raw_samples);

    Reset_Session();
}

void App_Logic_Init(void)
{
    Reset_Session();
    DWT_Timer_Init();
    SystemCoreClockUpdate();

    UART_SendString("\r\nSTM32_RAW_PREPROCESS_AI_TIMER_READY\r\n");
    UART_SendFormat("SYSTEM_CORE_CLOCK,%lu\r\n", (unsigned long)SystemCoreClock);
    UART_SendFormat("HAL_SYSCLK,%lu\r\n", (unsigned long)HAL_RCC_GetSysClockFreq());
    UART_SendFormat("HAL_HCLK,%lu\r\n", (unsigned long)HAL_RCC_GetHCLKFreq());
    UART_SendFormat("INPUT_SIZE,%lu\r\n", (unsigned long)AI_INPUT_SIZE);
    UART_SendFormat("MAX_LOG_SAMPLES,%lu\r\n", (unsigned long)MAX_LOG_SAMPLES);
    UART_SendString("TIME_UNIT,0.0001_ms\r\n");
    UART_SendString("PROTOCOL,START_N__S_IDX_V_Q__AUTO_PREPROCESS_AI\r\n");
}

void App_Logic_Task(void)
{
    char line[UART_RX_LINE_MAX];
    static uint32_t last_ready_time = 0;

    if (rx_state == RX_STATE_WAIT_START)
    {
        if ((HAL_GetTick() - last_ready_time) >= READY_REPEAT_MS)
        {
            last_ready_time = HAL_GetTick();
            UART_SendString("STM32_RAW_PREPROCESS_AI_TIMER_READY\r\n");
        }
    }

    if (UART_ReadLine_NonBlocking(line, sizeof(line)) == 0)
    {
        return;
    }

    if ((strcmp(line, "RESET") == 0) || (strcmp(line, "ABORT") == 0))
    {
        Reset_Session();
        UART_SendString("RESET_DONE\r\n");
        UART_SendString("STM32_RAW_PREPROCESS_AI_TIMER_READY\r\n");
        return;
    }

    if (strcmp(line, "END") == 0)
    {
        UART_SendFormat(
            "DONE,RAW=%lu,EXPECTED=%lu,STATUS=ABORTED_BY_END\r\n",
            (unsigned long)received_raw_samples,
            (unsigned long)expected_raw_samples);
        Reset_Session();
        return;
    }

    if (rx_state == RX_STATE_WAIT_START)
    {
        uint32_t n = 0;
        StartParseResult_t result = Parse_Start_Line(line, &n);

        if (result == START_PARSE_OK)
        {
            expected_raw_samples = n;
            received_raw_samples = 0;
            Data_Log_Reset();
            rx_state = RX_STATE_RECEIVING_RAW;

            UART_SendFormat(
                "READY_RAW,N=%lu,FORMAT=S,idx,voltage_V,coulomb_mAh\r\n",
                (unsigned long)expected_raw_samples);
        }
        else if (result == START_PARSE_BAD_NUMBER)
        {
            UART_SendString("ERR,BAD_START_NUMBER_OR_TOO_LARGE\r\n");
        }
        else
        {
            UART_SendString("ERR,WAITING_FOR_START\r\n");
        }

        return;
    }

    if (rx_state == RX_STATE_RECEIVING_RAW)
    {
        uint32_t sample_index = 0;
        float voltage = 0.0f;
        float coulomb = 0.0f;

        SampleParseResult_t result = Parse_Sample_Line(line, &sample_index, &voltage, &coulomb);

        if (result == SAMPLE_PARSE_NOT_SAMPLE)
        {
            UART_SendString("ERR,WAITING_FOR_SAMPLE_LINE\r\n");
            return;
        }
        else if (result == SAMPLE_PARSE_BAD_FORMAT)
        {
            UART_SendString("ERR,BAD_SAMPLE_FORMAT\r\n");
            return;
        }
        else if (result == SAMPLE_PARSE_BAD_INDEX)
        {
            UART_SendFormat(
                "ERR,BAD_INDEX,EXPECTED=%lu,RECEIVED=%lu\r\n",
                (unsigned long)received_raw_samples,
                (unsigned long)sample_index);
            return;
        }

        if (!Data_Log_Charge_Sample(voltage, coulomb))
        {
            UART_SendString("ERR,DATA_LOG_FAIL\r\n");
            return;
        }

        received_raw_samples++;

        if (received_raw_samples >= expected_raw_samples)
        {
            UART_SendFormat("RAW_DONE,N=%lu\r\n", (unsigned long)received_raw_samples);
            Run_Preprocess_AI_And_Report();
        }

        return;
    }

    if (rx_state == RX_STATE_PROCESSING)
    {
        UART_SendString("BUSY,PROCESSING\r\n");
        return;
    }
}
