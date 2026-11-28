#include "pitvd.h"

#include <math.h>

int32_t pitv_normalize_axis(int32_t val, int32_t min_val, int32_t max_val,
                            int32_t out_min, int32_t out_max)
{
    int64_t span = (int64_t)max_val - (int64_t)min_val;
    int64_t out_span = (int64_t)out_max - (int64_t)out_min;
    int64_t scaled;

    if (span <= 0) {
        return val;
    }
    if (val < min_val) val = min_val;
    if (val > max_val) val = max_val;

    scaled = out_min + ((int64_t)(val - min_val) * out_span) / span;
    if (scaled < out_min) scaled = out_min;
    if (scaled > out_max) scaled = out_max;
    return (int32_t)scaled;
}

double pitv_calc_pointer_delta(int32_t raw_axis, int deadzone, double speed,
                               double accel, bool precision, double precision_scale)
{
    int32_t abs_v = raw_axis < 0 ? -raw_axis : raw_axis;
    double norm;
    double mag;

    if (abs_v <= deadzone || deadzone >= 32767) {
        return 0.0;
    }

    norm = (double)(abs_v - deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    mag = pow(norm, accel) * speed;
    if (precision) {
        mag *= precision_scale;
    }
    return (raw_axis < 0) ? -mag : mag;
}

double pitv_calc_scroll_delta(int32_t raw_axis, int deadzone, double speed)
{
    int32_t abs_v = raw_axis < 0 ? -raw_axis : raw_axis;
    double norm;
    double mag;

    if (abs_v <= deadzone || deadzone >= 32767) {
        return 0.0;
    }

    norm = (double)(abs_v - deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    mag = (norm * norm) * speed;
    return (raw_axis < 0) ? -mag : mag;
}
