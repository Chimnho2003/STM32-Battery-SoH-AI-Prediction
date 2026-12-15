#ifndef DATA_PROCESSING_H
#define DATA_PROCESSING_H

#include <stdint.h>
#include <stdbool.h>
#include <math.h>

/* ================= USER CONFIG AREA ================= */
#define FEATURES_PER_SEG 10U

/* Total voltage bins over MIN_V..MAX_V.
 * Keep 10U if your X-CUBE-AI model still expects 100 inputs.
 * If you change this value, AI_INPUT_SIZE changes and the AI model input shape
 * must match.
 */
#define NUM_SEGMENTS 10U
#define AI_INPUT_SIZE (NUM_SEGMENTS * FEATURES_PER_SEG)

/* Select contiguous segment window to actually calculate.
 * Segment index is 0-based:
 *   0 = 3.60..3.65 V
 *   1 = 3.65..3.70 V
 *   2 = 3.70..3.75 V
 *   ...
 *   9 = 4.05..4.10 V
 *
 * Example: use only segment 2,3,4:
 *   #define ACTIVE_FIRST_SEGMENT 2U
 *   #define ACTIVE_SEGMENT_COUNT 3U
 */
#define ACTIVE_FIRST_SEGMENT 0U
#define ACTIVE_SEGMENT_COUNT 3U

/* 0 = keep original feature positions.
 *     Example ACTIVE_FIRST_SEGMENT=2, COUNT=3 -> fill indices 20..49, others zero.
 *     Recommended when model was trained with 100 inputs from 10 original segments.
 *
 * 1 = pack selected segments to front.
 *     Example ACTIVE_FIRST_SEGMENT=2, COUNT=3 -> fill indices 0..29, others zero.
 *     Use only if your model/training expects packed selected segments.
 */
#define PACK_ACTIVE_SEGMENTS_TO_FRONT 0U

#define MAX_LOG_SAMPLES 30000U

/* Store voltage and coulomb_mAh as fixed-point int32.
 * 1 unit = 0.0001 V or 0.0001 mAh.
 */
#define DATA_SCALE_1E4 10000.0f
#define VOLTAGE_RESOLUTION 0.0001f
#define COULOMB_RESOLUTION 0.0001f
/* ==================================================== */

#if (ACTIVE_SEGMENT_COUNT == 0U)
#error "ACTIVE_SEGMENT_COUNT must be >= 1"
#endif

#if ((ACTIVE_FIRST_SEGMENT + ACTIVE_SEGMENT_COUNT) > NUM_SEGMENTS)
#error "ACTIVE_FIRST_SEGMENT + ACTIVE_SEGMENT_COUNT must be <= NUM_SEGMENTS"
#endif

typedef struct
{
    int32_t voltage_1e4;
    int32_t coulomb_1e4;
} BatteryData_t;

typedef enum
{
    DATA_PREPROCESS_OK = 0,
    DATA_PREPROCESS_NOT_ENOUGH_RAW,
    DATA_PREPROCESS_NOT_ENOUGH_CLEAN,
    DATA_PREPROCESS_SEGMENT_TOO_SHORT,
    DATA_PREPROCESS_POLYFIT_FAIL
} DataProcessStatus_t;

extern BatteryData_t charge_data[MAX_LOG_SAMPLES];
extern float ai_input_vector[AI_INPUT_SIZE];
extern uint32_t log_index;

static inline int32_t Data_FloatToFixed1e4(float x)
{
    return (int32_t)lroundf(x * DATA_SCALE_1E4);
}

static inline float Data_Fixed1e4ToFloat(int32_t x)
{
    return ((float)x) / DATA_SCALE_1E4;
}

void Data_Log_Reset(void);
bool Data_Log_Charge_Sample(float voltage, float coulomb_mAh);
DataProcessStatus_t Data_Process_Prepare_AI(void);
const char *Data_Process_StatusString(DataProcessStatus_t status);

#endif /* DATA_PROCESSING_H */
