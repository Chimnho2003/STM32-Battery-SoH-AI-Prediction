#ifndef DATA_PROCESSING_H
#define DATA_PROCESSING_H

#include <stdint.h>
#include <stdbool.h>
#include <math.h>

/* ================= USER CONFIG AREA ================= */
#define AI_INPUT_SIZE       100U
#define NUM_SEGMENTS        10U
#define FEATURES_PER_SEG    10U
#define MAX_LOG_SAMPLES     30000U
#define DATA_SCALE_1E4      10000.0f
#define VOLTAGE_RESOLUTION  0.0001f
#define COULOMB_RESOLUTION  0.0001f
/* ==================================================== */

typedef struct {
    int32_t voltage_1e4;
    int32_t coulomb_1e4;
} BatteryData_t;

typedef enum {
    DATA_PREPROCESS_OK = 0,
    DATA_PREPROCESS_NOT_ENOUGH_RAW,
    DATA_PREPROCESS_NOT_ENOUGH_CLEAN,
    DATA_PREPROCESS_SEGMENT_TOO_SHORT,
    DATA_PREPROCESS_POLYFIT_FAIL
} DataProcessStatus_t;

extern BatteryData_t charge_data[MAX_LOG_SAMPLES];
extern float ai_input_vector[AI_INPUT_SIZE];
extern uint32_t log_index;

static inline int32_t Data_FloatToFixed1e4(float x) {
    return (int32_t)lroundf(x * DATA_SCALE_1E4);
}

static inline float Data_Fixed1e4ToFloat(int32_t x) {
    return ((float)x) / DATA_SCALE_1E4;
}

void Data_Log_Reset(void);
bool Data_Log_Charge_Sample(float voltage, float coulomb_mAh);
DataProcessStatus_t Data_Process_Prepare_AI(void);
const char* Data_Process_StatusString(DataProcessStatus_t status);

#endif /* DATA_PROCESSING_H */
