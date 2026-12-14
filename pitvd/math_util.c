#include "pitvd.h"

#include <math.h>

static double abs64_d(int32_t v)
{
    int64_t av = (v < 0) ? -(int64_t)v : (int64_t)v;
    return (double)av;
}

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
    double abs_v = abs64_d(raw_axis);
    double norm;
    double mag;

    if (abs_v <= (double)deadzone || deadzone >= 32767) {
        return 0.0;
    }

    norm = (abs_v - (double)deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    mag = pow(norm, accel) * speed;
    if (precision) {
        mag *= precision_scale;
    }
    return (raw_axis < 0) ? -mag : mag;
}

double pitv_calc_scroll_delta(int32_t raw_axis, int deadzone, double speed)
{
    double abs_v = abs64_d(raw_axis);
    double norm;
    double mag;

    if (abs_v <= (double)deadzone || deadzone >= 32767) {
        return 0.0;
    }

    norm = (abs_v - (double)deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    mag = (norm * norm) * speed;
    return (raw_axis < 0) ? -mag : mag;
}

void pitv_calc_pointer_vec(int32_t raw_x, int32_t raw_y, int deadzone, double speed,
                           double accel, bool precision, double precision_scale,
                           double *dx_out, double *dy_out)
{
    double fx = (double)raw_x;
    double fy = (double)raw_y;
    double r = hypot(fx, fy);

    if (r <= (double)deadzone || deadzone >= 32767 || r <= 0.0) {
        *dx_out = 0.0;
        *dy_out = 0.0;
        return;
    }

    double norm = (r - (double)deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    double mag = pow(norm, accel) * speed;
    if (precision) {
        mag *= precision_scale;
    }

    *dx_out = (fx / r) * mag;
    *dy_out = (fy / r) * mag;
}

void pitv_calc_scroll_vec(int32_t raw_x, int32_t raw_y, int deadzone, double speed,
                          double *sx_out, double *sy_out)
{
    double fx = (double)raw_x;
    double fy = (double)raw_y;
    double r = hypot(fx, fy);

    if (r <= (double)deadzone || deadzone >= 32767 || r <= 0.0) {
        *sx_out = 0.0;
        *sy_out = 0.0;
        return;
    }

    double norm = (r - (double)deadzone) / (double)(32767 - deadzone);
    if (norm > 1.0) norm = 1.0;

    double mag = (norm * norm) * speed;
    *sx_out = (fx / r) * mag;
    *sy_out = (fy / r) * mag;
}
