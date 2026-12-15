#include "data_processing.h"
#include <string.h>

/* ================= USER CONFIG AREA ================= */
#define MIN_V 3.6f
#define MAX_V 4.1f
#define UNIQUE_EPSILON_V 0.0001f
#define DISCARD_TAIL_SAMPLES 0U
#define POLYFIT_SCALE_DIV 10000000.0
/* ==================================================== */

BatteryData_t charge_data[MAX_LOG_SAMPLES];
float ai_input_vector[AI_INPUT_SIZE];
uint32_t log_index = 0;

static uint8_t Is_Active_Segment(uint32_t seg)
{
    return ((seg >= ACTIVE_FIRST_SEGMENT) &&
            (seg < (ACTIVE_FIRST_SEGMENT + ACTIVE_SEGMENT_COUNT))) ? 1U : 0U;
}

static uint32_t Get_Feature_Offset(uint32_t seg)
{
#if (PACK_ACTIVE_SEGMENTS_TO_FRONT == 1U)
    return (seg - ACTIVE_FIRST_SEGMENT) * FEATURES_PER_SEG;
#else
    return seg * FEATURES_PER_SEG;
#endif
}

void Data_Log_Reset(void)
{
    log_index = 0;
    for (uint32_t i = 0; i < AI_INPUT_SIZE; i++)
    {
        ai_input_vector[i] = 0.0f;
    }
}

bool Data_Log_Charge_Sample(float voltage, float coulomb_mAh)
{
    if (log_index >= MAX_LOG_SAMPLES)
    {
        return false;
    }
    if (!isfinite(voltage) || !isfinite(coulomb_mAh))
    {
        return false;
    }

    charge_data[log_index].voltage_1e4 = Data_FloatToFixed1e4(voltage);
    charge_data[log_index].coulomb_1e4 = Data_FloatToFixed1e4(coulomb_mAh);
    log_index++;
    return true;
}

static float get_q_mAh(uint32_t idx)
{
    return Data_Fixed1e4ToFloat(charge_data[idx].coulomb_1e4);
}

static float get_v_V(uint32_t idx)
{
    return Data_Fixed1e4ToFloat(charge_data[idx].voltage_1e4);
}

static uint8_t solve_6x6_system(double A[6][6], double B[6], double X[6])
{
    for (int i = 0; i < 6; i++)
    {
        int pivot = i;
        for (int j = i + 1; j < 6; j++)
        {
            if (fabs(A[j][i]) > fabs(A[pivot][i]))
            {
                pivot = j;
            }
        }

        if (pivot != i)
        {
            for (int j = 0; j < 6; j++)
            {
                const double temp = A[i][j];
                A[i][j] = A[pivot][j];
                A[pivot][j] = temp;
            }
            const double temp = B[i];
            B[i] = B[pivot];
            B[pivot] = temp;
        }

        if (fabs(A[i][i]) < 1e-12)
        {
            return 0;
        }

        const double div = A[i][i];
        for (int j = 0; j < 6; j++)
        {
            A[i][j] /= div;
        }
        B[i] /= div;

        for (int j = 0; j < 6; j++)
        {
            if (j == i)
            {
                continue;
            }
            const double factor = A[j][i];
            for (int k = 0; k < 6; k++)
            {
                A[j][k] -= factor * A[i][k];
            }
            B[j] -= factor * B[i];
        }
    }

    for (int i = 0; i < 6; i++)
    {
        X[i] = B[i];
    }
    return 1;
}

static uint8_t calculate_polyfit_deg5(uint32_t start_idx, uint32_t n, float *coeffs_out)
{
    if (n < 6U)
    {
        return 0;
    }

    double A[6][6] = {{0.0}};
    double B[6] = {0.0};
    double X[6] = {0.0};

    for (uint32_t i = 0; i < n; i++)
    {
        const uint32_t idx = start_idx + i;
        const double x = (double)get_v_V(idx);
        const double y = (double)get_q_mAh(idx);
        double px[11];
        px[0] = 1.0;
        for (int p = 1; p <= 10; p++)
        {
            px[p] = px[p - 1] * x;
        }
        for (int r = 0; r < 6; r++)
        {
            for (int c = 0; c < 6; c++)
            {
                A[r][c] += px[r + c];
            }
            B[r] += y * px[r];
        }
    }

    if (!solve_6x6_system(A, B, X))
    {
        return 0;
    }

    /* X[0] = c0, X[5] = c5. Reverse order to match np.polyfit: c5..c0. */
    for (int i = 0; i < 6; i++)
    {
        coeffs_out[i] = (float)(X[5 - i] / POLYFIT_SCALE_DIV);
    }
    return 1;
}

static float calculate_median_q_monotonic(uint32_t start_idx, uint32_t n)
{
    if (n == 0U)
    {
        return 0.0f;
    }
    if ((n % 2U) == 0U)
    {
        const uint32_t i0 = start_idx + (n / 2U) - 1U;
        const uint32_t i1 = start_idx + (n / 2U);
        return 0.5f * (get_q_mAh(i0) + get_q_mAh(i1));
    }
    return get_q_mAh(start_idx + (n / 2U));
}

static void zero_fill_segment_features(uint32_t feature_offset)
{
    for (uint32_t f = 0; f < FEATURES_PER_SEG; f++)
    {
        ai_input_vector[feature_offset + f] = 0.0f;
    }
}

DataProcessStatus_t Data_Process_Prepare_AI(void)
{
    for (uint32_t i = 0; i < AI_INPUT_SIZE; i++)
    {
        ai_input_vector[i] = 0.0f;
    }

    if (log_index <= (DISCARD_TAIL_SAMPLES + 6U))
    {
        return DATA_PREPROCESS_NOT_ENOUGH_RAW;
    }

    const uint32_t valid_len = log_index - DISCARD_TAIL_SAMPLES;
    uint32_t clean_count = 0;
    float last_v = -1000.0f;

    /* Compact clean data in-place:
     * - keep only MIN_V..MAX_V
     * - keep strictly increasing voltage points
     */
    for (uint32_t i = 0; i < valid_len; i++)
    {
        const float v = get_v_V(i);
        if ((v >= MIN_V) && (v <= MAX_V))
        {
            if ((clean_count == 0U) || (v > (last_v + UNIQUE_EPSILON_V)))
            {
                charge_data[clean_count] = charge_data[i];
                last_v = v;
                clean_count++;
            }
        }
    }

    if (clean_count < 6U)
    {
        return DATA_PREPROCESS_NOT_ENOUGH_CLEAN;
    }

    const float seg_step = (MAX_V - MIN_V) / (float)NUM_SEGMENTS;
    uint32_t data_idx = 0;

    /* IMPORTANT:
     * Loop over all source segments so data_idx stays aligned with voltage bins.
     * Only ACTIVE_FIRST_SEGMENT..ACTIVE_FIRST_SEGMENT+ACTIVE_SEGMENT_COUNT-1
     * are calculated. Other segments remain zero because ai_input_vector was
     * cleared at function start.
     */
    for (uint32_t seg = 0; seg < NUM_SEGMENTS; seg++)
    {
        const float seg_left = MIN_V + ((float)seg * seg_step);
        const float seg_right = (seg == (NUM_SEGMENTS - 1U)) ? MAX_V : (seg_left + seg_step);

        while ((data_idx < clean_count) && (get_v_V(data_idx) < seg_left))
        {
            data_idx++;
        }

        const uint32_t seg_start = data_idx;
        while (data_idx < clean_count)
        {
            const float v = get_v_V(data_idx);
            const bool in_segment =
                ((seg == (NUM_SEGMENTS - 1U)) && (v <= (seg_right + UNIQUE_EPSILON_V))) ||
                ((seg < (NUM_SEGMENTS - 1U)) && (v < seg_right));

            if (!in_segment)
            {
                break;
            }
            data_idx++;
        }

        const uint32_t seg_count = data_idx - seg_start;

        if (!Is_Active_Segment(seg))
        {
            continue;
        }

        const uint32_t feature_offset = Get_Feature_Offset(seg);

        /* If selected segment has fewer than 6 points, keep its 10 features zero
         * and continue. This avoids aborting the whole AI cycle.
         */
        if (seg_count < 6U)
        {
            zero_fill_segment_features(feature_offset);
            continue;
        }

        double mean = 0.0;
        for (uint32_t i = 0; i < seg_count; i++)
        {
            mean += (double)get_q_mAh(seg_start + i);
        }
        mean /= (double)seg_count;

        double var = 0.0;
        for (uint32_t i = 0; i < seg_count; i++)
        {
            const double d = (double)get_q_mAh(seg_start + i) - mean;
            var += d * d;
        }
        var /= (double)(seg_count - 1U);

        double skew = 0.0;
        double kurt = 0.0;
        const double std_dev = sqrt(var);

        if ((std_dev > 1e-12) && (seg_count > 3U))
        {
            for (uint32_t i = 0; i < seg_count; i++)
            {
                const double z = ((double)get_q_mAh(seg_start + i) - mean) / std_dev;
                skew += z * z * z;
                kurt += z * z * z * z;
            }

            const double n = (double)seg_count;
            skew *= n / ((n - 1.0) * (n - 2.0));
            const double factor1 = (n * (n + 1.0)) / ((n - 1.0) * (n - 2.0) * (n - 3.0));
            const double factor2 = (3.0 * (n - 1.0) * (n - 1.0)) / ((n - 2.0) * (n - 3.0));
            kurt = factor1 * kurt - factor2;
        }

        const float median = calculate_median_q_monotonic(seg_start, seg_count);
        float coeffs[6] = {0.0f};

        if (!calculate_polyfit_deg5(seg_start, seg_count, coeffs))
        {
            zero_fill_segment_features(feature_offset);
            continue;
        }

        float max_dqdv = -3.402823466e+38F;
        for (uint32_t i = 0; i < seg_count; i++)
        {
            float dqdv = 0.0f;
            float dq = 0.0f;
            float dv = 0.0f;

            if (i == 0U)
            {
                dq = get_q_mAh(seg_start + 1U) - get_q_mAh(seg_start);
                dv = get_v_V(seg_start + 1U) - get_v_V(seg_start);
            }
            else if (i == (seg_count - 1U))
            {
                dq = get_q_mAh(seg_start + i) - get_q_mAh(seg_start + i - 1U);
                dv = get_v_V(seg_start + i) - get_v_V(seg_start + i - 1U);
            }
            else
            {
                dq = get_q_mAh(seg_start + i + 1U) - get_q_mAh(seg_start + i - 1U);
                dv = get_v_V(seg_start + i + 1U) - get_v_V(seg_start + i - 1U);
            }

            if (fabsf(dv) > 1e-8f)
            {
                dqdv = dq / dv;
                if (dqdv > max_dqdv)
                {
                    max_dqdv = dqdv;
                }
            }
        }

        ai_input_vector[feature_offset + 0U] = (float)kurt;
        ai_input_vector[feature_offset + 1U] = (float)skew;
        ai_input_vector[feature_offset + 2U] = median;
        ai_input_vector[feature_offset + 3U] = coeffs[0];
        ai_input_vector[feature_offset + 4U] = coeffs[1];
        ai_input_vector[feature_offset + 5U] = coeffs[2];
        ai_input_vector[feature_offset + 6U] = coeffs[3];
        ai_input_vector[feature_offset + 7U] = coeffs[4];
        ai_input_vector[feature_offset + 8U] = coeffs[5];
        ai_input_vector[feature_offset + 9U] = max_dqdv;
    }

    return DATA_PREPROCESS_OK;
}

const char *Data_Process_StatusString(DataProcessStatus_t status)
{
    switch (status)
    {
    case DATA_PREPROCESS_OK:
        return "OK";
    case DATA_PREPROCESS_NOT_ENOUGH_RAW:
        return "NOT_ENOUGH_RAW";
    case DATA_PREPROCESS_NOT_ENOUGH_CLEAN:
        return "NOT_ENOUGH_CLEAN";
    case DATA_PREPROCESS_SEGMENT_TOO_SHORT:
        return "SEGMENT_TOO_SHORT";
    case DATA_PREPROCESS_POLYFIT_FAIL:
        return "POLYFIT_FAIL";
    default:
        return "UNKNOWN";
    }
}
