#include "i9100_sensors_norm.h"

/*
 * Arithmetic right-shift helpers (UB-free in C99 for all signed inputs,
 * including INT32_MIN and INT64_MIN, without runtime division).
 */
static int32_t i9100_asr32(int32_t v, uint8_t shift) {
    if (shift >= 31U) {
        return (v < 0) ? -1 : 0;
    }
    if (v >= 0) {
        return (int32_t)((uint32_t)v >> shift);
    }
    return (int32_t)(~((~(uint32_t)v) >> shift));
}

static int64_t i9100_asr64(int64_t v, uint8_t shift) {
    if (shift >= 63U) {
        return (v < 0) ? -1 : 0;
    }
    if (v >= 0) {
        return (int64_t)((uint64_t)v >> shift);
    }
    return (int64_t)(~((~(uint64_t)v) >> shift));
}

static int32_t i9100_scale_q12_round(int16_t raw12, int32_t scale_q12) {
    int64_t prod = (int64_t)raw12 * (int64_t)scale_q12;
    if (prod >= 0) {
        uint64_t mag = ((uint64_t)prod + 2048ULL) >> 12U;
        return (mag > (uint64_t)INT32_MAX) ? INT32_MAX : (int32_t)mag;
    } else {
        uint64_t mag = ((uint64_t)(-prod) + 2048ULL) >> 12U;
        return (mag > (uint64_t)INT32_MAX) ? INT32_MIN : -(int32_t)mag;
    }
}

static int32_t i9100_clamp_i32(int64_t v) {
    if (v > (int64_t)INT32_MAX) {
        return INT32_MAX;
    }
    if (v < (int64_t)INT32_MIN) {
        return INT32_MIN;
    }
    return (int32_t)v;
}

static int16_t i9100_clamp_i16(int32_t v) {
    if (v > (int32_t)INT16_MAX) {
        return INT16_MAX;
    }
    if (v < (int32_t)INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)v;
}

static uint32_t i9100_abs_u32(int32_t v) {
    if (v >= 0) {
        return (uint32_t)v;
    }
    return (uint32_t)(0U - (uint32_t)v);
}

static int16_t i9100_le16_to_i16(uint8_t lo, uint8_t hi) {
    uint16_t u = (uint16_t)((uint16_t)lo | (uint16_t)((uint16_t)hi << 8U));
    return (int16_t)u;
}

bool i9100_axis_map_is_valid(const i9100_axis_map_t *map) {
    uint8_t seen_mask = 0U;
    size_t i;

    if (map == NULL) {
        return false;
    }

    for (i = 0U; i < 3U; ++i) {
        if (map->src_axis[i] > 2U) {
            return false;
        }
        if ((map->sign[i] != 1) && (map->sign[i] != -1)) {
            return false;
        }
        seen_mask |= (uint8_t)(1U << map->src_axis[i]);
    }

    return (seen_mask == 0x07U);
}

static void i9100_apply_axis_map_i32(const i9100_axis_map_t *map,
                                     const int32_t in_xyz[3],
                                     int32_t out_xyz[3]) {
    size_t i;
    for (i = 0U; i < 3U; ++i) {
        int64_t val = (int64_t)in_xyz[map->src_axis[i]];
        if (map->sign[i] < 0) {
            val = -val;
        }
        out_xyz[i] = i9100_clamp_i32(val);
    }
}

/* --------------------------------------------------------------------------
 * K3DH (LIS3DH) 3-Axis Accelerometer
 * -------------------------------------------------------------------------- */

/*
 * Fixed-point scale factors in Q12 for converting 12-bit LIS3DH counts to
 * Q16.16 g units:
 *   scale_q12 = round(mg_per_lsb * 65536 * 4096 / 1000)
 *   FS_2G  (1 mg/LSB):  268436  -> (1000 * 268436) >> 12 = 65536 (1.0000g)
 *   FS_4G  (2 mg/LSB):  536871  -> (500  * 536871) >> 12 = 65536
 *   FS_8G  (4 mg/LSB): 1073742  -> (250  * 1073742) >> 12 = 65536
 *   FS_16G (12 mg/LSB): 3221225 -> (1000 * 3221225) >> 12 = 786431 (~12.0g)
 */
static const int32_t k_k3dh_scale_q12[4] = {
    268436,
    536871,
    1073742,
    3221225
};

void i9100_k3dh_default_config(i9100_k3dh_config_t *cfg) {
    if (cfg == NULL) {
        return;
    }

    cfg->full_scale = I9100_K3DH_FS_2G;
    /*
     * GT-I9100 (U1 board) K3DH mounting -> iOS CoreMotion portrait frame:
     *   CoreMotion +X = -chip_Y (right edge of screen)
     *   CoreMotion +Y = -chip_X (top edge of screen)
     *   CoreMotion +Z = -chip_Z (out of display toward user)
     */
    cfg->axis_map.src_axis[0] = 1U;
    cfg->axis_map.src_axis[1] = 0U;
    cfg->axis_map.src_axis[2] = 2U;
    cfg->axis_map.sign[0] = -1;
    cfg->axis_map.sign[1] = -1;
    cfg->axis_map.sign[2] = -1;

    cfg->deadzone_q16 = 655;       /* ~0.01g jitter deadzone */
    cfg->ema_shift = 2U;           /* alpha = 0.25 (1 >> 2) */
    cfg->orient_enter_q16 = 45875; /* ~0.70g enter threshold */
    cfg->orient_exit_q16 = 29491;  /* ~0.45g stay threshold */
    cfg->orient_debounce = 3U;     /* 3 consecutive samples */
}

i9100_sensor_status_t i9100_k3dh_init(i9100_k3dh_state_t *state,
                                      const i9100_k3dh_config_t *cfg) {
    if ((state == NULL) || (cfg == NULL)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if ((uint32_t)cfg->full_scale > (uint32_t)I9100_K3DH_FS_16G) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if (!i9100_axis_map_is_valid(&cfg->axis_map)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if ((cfg->deadzone_q16 < 0) || (cfg->ema_shift > 7U)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if ((cfg->orient_enter_q16 <= 0) ||
        (cfg->orient_exit_q16 <= 0) ||
        (cfg->orient_exit_q16 >= cfg->orient_enter_q16) ||
        (cfg->orient_debounce == 0U)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    state->cfg = *cfg;
    state->filtered_g.x = 0;
    state->filtered_g.y = 0;
    state->filtered_g.z = 0;
    state->initialized = false;
    state->orientation = I9100_ORIENT_UNKNOWN;
    state->pending_orientation = I9100_ORIENT_UNKNOWN;
    state->pending_count = 0U;
    return I9100_SENSOR_OK;
}

i9100_sensor_status_t i9100_k3dh_decode_raw12(const uint8_t raw6[6],
                                              i9100_vec3_i16_t *out_raw12) {
    int16_t raw16_x;
    int16_t raw16_y;
    int16_t raw16_z;

    if ((raw6 == NULL) || (out_raw12 == NULL)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    /* LIS3DH OUT_X_L..OUT_Z_H: 12-bit signed left-justified in 16-bit LE */
    raw16_x = i9100_le16_to_i16(raw6[0], raw6[1]);
    raw16_y = i9100_le16_to_i16(raw6[2], raw6[3]);
    raw16_z = i9100_le16_to_i16(raw6[4], raw6[5]);

    out_raw12->x = (int16_t)i9100_asr32((int32_t)raw16_x, 4U);
    out_raw12->y = (int16_t)i9100_asr32((int32_t)raw16_y, 4U);
    out_raw12->z = (int16_t)i9100_asr32((int32_t)raw16_z, 4U);
    return I9100_SENSOR_OK;
}

static int32_t i9100_apply_deadzone(int32_t val_q16, int32_t deadzone_q16) {
    if (i9100_abs_u32(val_q16) < (uint32_t)deadzone_q16) {
        return 0;
    }
    return val_q16;
}

static int32_t i9100_ema_step(int32_t prev_q16, int32_t sample_q16, uint8_t shift) {
    int64_t delta;
    int64_t step;

    if (shift == 0U) {
        return sample_q16;
    }

    delta = (int64_t)sample_q16 - (int64_t)prev_q16;
    step = i9100_asr64(delta, shift);
    /* Prevent stalling 1 LSB away from target when |delta| < (1 << shift) */
    if ((step == 0) && (delta != 0)) {
        step = (delta > 0) ? 1 : -1;
    }
    return i9100_clamp_i32((int64_t)prev_q16 + step);
}

static bool i9100_orient_holds_exit(i9100_orientation_t orient,
                                    const i9100_vec3_q16_t *g,
                                    int32_t exit_q16) {
    switch (orient) {
        case I9100_ORIENT_PORTRAIT:
            return (g->y <= -exit_q16);
        case I9100_ORIENT_PORTRAIT_UPSIDE_DOWN:
            return (g->y >= exit_q16);
        case I9100_ORIENT_LANDSCAPE_LEFT:
            return (g->x <= -exit_q16);
        case I9100_ORIENT_LANDSCAPE_RIGHT:
            return (g->x >= exit_q16);
        case I9100_ORIENT_FACE_UP:
            return (g->z <= -exit_q16);
        case I9100_ORIENT_FACE_DOWN:
            return (g->z >= exit_q16);
        case I9100_ORIENT_UNKNOWN:
        default:
            return false;
    }
}

static i9100_orientation_t i9100_orient_candidate(const i9100_vec3_q16_t *g,
                                                  int32_t enter_q16) {
    uint32_t ax = i9100_abs_u32(g->x);
    uint32_t ay = i9100_abs_u32(g->y);
    uint32_t az = i9100_abs_u32(g->z);
    uint32_t thr = (uint32_t)enter_q16;

    if ((ay >= ax) && (ay >= az) && (ay >= thr)) {
        return (g->y < 0) ? I9100_ORIENT_PORTRAIT : I9100_ORIENT_PORTRAIT_UPSIDE_DOWN;
    }
    if ((ax >= ay) && (ax >= az) && (ax >= thr)) {
        return (g->x < 0) ? I9100_ORIENT_LANDSCAPE_LEFT : I9100_ORIENT_LANDSCAPE_RIGHT;
    }
    if ((az >= ax) && (az >= ay) && (az >= thr)) {
        return (g->z < 0) ? I9100_ORIENT_FACE_UP : I9100_ORIENT_FACE_DOWN;
    }
    return I9100_ORIENT_UNKNOWN;
}

static void i9100_update_orientation(i9100_k3dh_state_t *state) {
    i9100_orientation_t cand =
        i9100_orient_candidate(&state->filtered_g, state->cfg.orient_enter_q16);

    if ((cand == I9100_ORIENT_UNKNOWN) || (cand == state->orientation)) {
        state->pending_orientation = I9100_ORIENT_UNKNOWN;
        state->pending_count = 0U;
        return;
    }

    /*
     * Hysteresis guard: if the current orientation is still strongly active
     * above orient_exit_q16, do not begin transitioning to another axis.
     */
    if ((state->orientation != I9100_ORIENT_UNKNOWN) &&
        i9100_orient_holds_exit(state->orientation,
                                &state->filtered_g,
                                state->cfg.orient_exit_q16)) {
        state->pending_orientation = I9100_ORIENT_UNKNOWN;
        state->pending_count = 0U;
        return;
    }

    if (state->pending_orientation == cand) {
        if (state->pending_count < 255U) {
            state->pending_count++;
        }
    } else {
        state->pending_orientation = cand;
        state->pending_count = 1U;
    }

    if (state->pending_count >= state->cfg.orient_debounce) {
        state->orientation = cand;
        state->pending_orientation = I9100_ORIENT_UNKNOWN;
        state->pending_count = 0U;
    }
}

i9100_sensor_status_t i9100_k3dh_process_sample(i9100_k3dh_state_t *state,
                                                const uint8_t raw6[6],
                                                i9100_vec3_q16_t *out_g,
                                                i9100_orientation_t *out_orient) {
    i9100_vec3_i16_t raw12;
    int32_t chip_q16[3];
    int32_t mapped_q16[3];
    int32_t scale_q12;
    i9100_sensor_status_t st;

    if ((state == NULL) || (raw6 == NULL)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if ((uint32_t)state->cfg.full_scale > (uint32_t)I9100_K3DH_FS_16G) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    st = i9100_k3dh_decode_raw12(raw6, &raw12);
    if (st != I9100_SENSOR_OK) {
        return st;
    }

    scale_q12 = k_k3dh_scale_q12[state->cfg.full_scale];
    chip_q16[0] = i9100_scale_q12_round(raw12.x, scale_q12);
    chip_q16[1] = i9100_scale_q12_round(raw12.y, scale_q12);
    chip_q16[2] = i9100_scale_q12_round(raw12.z, scale_q12);

    i9100_apply_axis_map_i32(&state->cfg.axis_map, chip_q16, mapped_q16);

    mapped_q16[0] = i9100_apply_deadzone(mapped_q16[0], state->cfg.deadzone_q16);
    mapped_q16[1] = i9100_apply_deadzone(mapped_q16[1], state->cfg.deadzone_q16);
    mapped_q16[2] = i9100_apply_deadzone(mapped_q16[2], state->cfg.deadzone_q16);

    if (!state->initialized) {
        state->filtered_g.x = mapped_q16[0];
        state->filtered_g.y = mapped_q16[1];
        state->filtered_g.z = mapped_q16[2];
        state->initialized = true;
    } else {
        state->filtered_g.x = i9100_ema_step(state->filtered_g.x,
                                             mapped_q16[0],
                                             state->cfg.ema_shift);
        state->filtered_g.y = i9100_ema_step(state->filtered_g.y,
                                             mapped_q16[1],
                                             state->cfg.ema_shift);
        state->filtered_g.z = i9100_ema_step(state->filtered_g.z,
                                             mapped_q16[2],
                                             state->cfg.ema_shift);
    }

    i9100_update_orientation(state);

    if (out_g != NULL) {
        *out_g = state->filtered_g;
    }
    if (out_orient != NULL) {
        *out_orient = state->orientation;
    }
    return I9100_SENSOR_OK;
}

/* --------------------------------------------------------------------------
 * AK8975 3-Axis Magnetometer
 * -------------------------------------------------------------------------- */

/* 0.3 uT per LSB in Q16.16 = round(0.3 * 65536) = 19661 */
#define I9100_AK8975_UT_PER_LSB_Q16 ((int64_t)19661)

void i9100_ak8975_default_config(i9100_ak8975_config_t *cfg,
                                 uint8_t asax,
                                 uint8_t asay,
                                 uint8_t asaz) {
    if (cfg == NULL) {
        return;
    }

    cfg->asa[0] = asax;
    cfg->asa[1] = asay;
    cfg->asa[2] = asaz;

    /*
     * GT-I9100 AK8975 board mounting -> iOS CoreMotion magnetic frame:
     *   +X = -chip_Y, +Y = +chip_X, +Z = +chip_Z
     */
    cfg->axis_map.src_axis[0] = 1U;
    cfg->axis_map.src_axis[1] = 0U;
    cfg->axis_map.src_axis[2] = 2U;
    cfg->axis_map.sign[0] = -1;
    cfg->axis_map.sign[1] = 1;
    cfg->axis_map.sign[2] = 1;
}

int32_t i9100_ak8975_apply_asa(int16_t raw, uint8_t asa) {
    int32_t factor = (int32_t)asa + 128;
    int32_t prod = (int32_t)raw * factor;
    return i9100_asr32(prod, 8U);
}

i9100_sensor_status_t i9100_ak8975_decode_frame(const i9100_ak8975_config_t *cfg,
                                                const uint8_t frame8[8],
                                                i9100_ak8975_sample_t *out_sample) {
    uint8_t st1;
    uint8_t st2;
    int16_t raw_x;
    int16_t raw_y;
    int16_t raw_z;
    int32_t adj_chip[3];
    int32_t mapped[3];

    if ((cfg == NULL) || (frame8 == NULL) || (out_sample == NULL)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if (!i9100_axis_map_is_valid(&cfg->axis_map)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    st1 = frame8[0];
    st2 = frame8[7];

    if ((st1 & I9100_AK8975_ST1_DRDY) == 0U) {
        return I9100_SENSOR_ERR_NOT_READY;
    }
    if ((st2 & I9100_AK8975_ST2_HOFL) != 0U) {
        return I9100_SENSOR_ERR_OVERFLOW;
    }
    if ((st2 & I9100_AK8975_ST2_DERR) != 0U) {
        return I9100_SENSOR_ERR_DATA_ERROR;
    }

    raw_x = i9100_le16_to_i16(frame8[1], frame8[2]);
    raw_y = i9100_le16_to_i16(frame8[3], frame8[4]);
    raw_z = i9100_le16_to_i16(frame8[5], frame8[6]);

    out_sample->raw_counts.x = raw_x;
    out_sample->raw_counts.y = raw_y;
    out_sample->raw_counts.z = raw_z;

    adj_chip[0] = i9100_ak8975_apply_asa(raw_x, cfg->asa[0]);
    adj_chip[1] = i9100_ak8975_apply_asa(raw_y, cfg->asa[1]);
    adj_chip[2] = i9100_ak8975_apply_asa(raw_z, cfg->asa[2]);

    i9100_apply_axis_map_i32(&cfg->axis_map, adj_chip, mapped);

    out_sample->adj_counts.x = i9100_clamp_i16(mapped[0]);
    out_sample->adj_counts.y = i9100_clamp_i16(mapped[1]);
    out_sample->adj_counts.z = i9100_clamp_i16(mapped[2]);

    out_sample->ut_q16.x = i9100_clamp_i32((int64_t)mapped[0] * I9100_AK8975_UT_PER_LSB_Q16);
    out_sample->ut_q16.y = i9100_clamp_i32((int64_t)mapped[1] * I9100_AK8975_UT_PER_LSB_Q16);
    out_sample->ut_q16.z = i9100_clamp_i32((int64_t)mapped[2] * I9100_AK8975_UT_PER_LSB_Q16);
    return I9100_SENSOR_OK;
}

/* --------------------------------------------------------------------------
 * CM3663 Proximity + Ambient Light Sensor (ALS)
 * -------------------------------------------------------------------------- */

void i9100_cm3663_prox_default_config(i9100_cm3663_prox_config_t *cfg) {
    if (cfg == NULL) {
        return;
    }

    /* GT-I9100 CM3663 PS_DATA defaults tuned for Phone call ear detection */
    cfg->near_threshold = 12U;
    cfg->far_threshold = 6U;
    cfg->near_debounce = 2U;
    cfg->far_debounce = 3U;
}

i9100_sensor_status_t i9100_cm3663_prox_init(i9100_cm3663_prox_t *prox,
                                             const i9100_cm3663_prox_config_t *cfg) {
    if ((prox == NULL) || (cfg == NULL)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }
    if ((cfg->far_threshold >= cfg->near_threshold) ||
        (cfg->near_debounce == 0U) ||
        (cfg->far_debounce == 0U)) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    prox->cfg = *cfg;
    prox->state = I9100_PROX_FAR;
    prox->debounce_count = 0U;
    prox->last_ps_data = 0U;
    return I9100_SENSOR_OK;
}

i9100_sensor_status_t i9100_cm3663_prox_update(i9100_cm3663_prox_t *prox,
                                               uint8_t ps_data,
                                               i9100_prox_state_t *out_state,
                                               bool *out_changed) {
    bool changed = false;

    if (prox == NULL) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    prox->last_ps_data = ps_data;

    if (prox->state == I9100_PROX_FAR) {
        if (ps_data >= prox->cfg.near_threshold) {
            if (prox->debounce_count < 255U) {
                prox->debounce_count++;
            }
            if (prox->debounce_count >= prox->cfg.near_debounce) {
                prox->state = I9100_PROX_NEAR;
                prox->debounce_count = 0U;
                changed = true;
            }
        } else {
            /* Below near threshold (including hysteresis band): cancel debounce */
            prox->debounce_count = 0U;
        }
    } else {
        if (ps_data <= prox->cfg.far_threshold) {
            if (prox->debounce_count < 255U) {
                prox->debounce_count++;
            }
            if (prox->debounce_count >= prox->cfg.far_debounce) {
                prox->state = I9100_PROX_FAR;
                prox->debounce_count = 0U;
                changed = true;
            }
        } else {
            /* Above far threshold (including hysteresis band): stay NEAR */
            prox->debounce_count = 0U;
        }
    }

    if (out_state != NULL) {
        *out_state = prox->state;
    }
    if (out_changed != NULL) {
        *out_changed = changed;
    }
    return I9100_SENSOR_OK;
}

/*
 * 16-bit CM3663 ALS raw -> Lux & iOS backlight hint lookup table.
 * Strictly monotonic max_raw, covering 0..65535 with zero runtime division.
 */
static const i9100_als_bucket_t k_cm3663_als_buckets[12] = {
    {     0U,     0U,  24U }, /* Pitch dark */
    {    15U,     5U,  36U }, /* Dim night room */
    {    45U,    15U,  52U }, /* Low indoor */
    {   120U,    50U,  74U }, /* Living room */
    {   320U,   150U, 102U }, /* Standard indoor */
    {   750U,   350U, 132U }, /* Bright office */
    {  1600U,   750U, 160U }, /* Window daylight */
    {  3500U,  1500U, 188U }, /* Overcast outdoor */
    {  7500U,  3500U, 212U }, /* Bright outdoor */
    { 16000U,  7500U, 232U }, /* Direct shade */
    { 35000U, 15000U, 246U }, /* Sunlight */
    { 65535U, 30000U, 255U }  /* Peak direct sun */
};

size_t i9100_cm3663_als_bucket_count(void) {
    return (size_t)12U;
}

const i9100_als_bucket_t *i9100_cm3663_als_bucket_table(void) {
    return k_cm3663_als_buckets;
}

i9100_sensor_status_t i9100_cm3663_als_to_lux(uint16_t raw_als,
                                              uint32_t *out_lux,
                                              uint8_t *out_bucket_idx,
                                              uint8_t *out_backlight_hint) {
    size_t i;

    if (out_lux == NULL) {
        return I9100_SENSOR_ERR_INVALID_ARG;
    }

    for (i = 0U; i < 12U; ++i) {
        if (raw_als <= k_cm3663_als_buckets[i].max_raw) {
            *out_lux = k_cm3663_als_buckets[i].lux;
            if (out_bucket_idx != NULL) {
                *out_bucket_idx = (uint8_t)i;
            }
            if (out_backlight_hint != NULL) {
                *out_backlight_hint = k_cm3663_als_buckets[i].backlight_hint;
            }
            return I9100_SENSOR_OK;
        }
    }

    /* Unreachable because final entry has max_raw == 65535 */
    *out_lux = k_cm3663_als_buckets[11].lux;
    if (out_bucket_idx != NULL) {
        *out_bucket_idx = 11U;
    }
    if (out_backlight_hint != NULL) {
        *out_backlight_hint = k_cm3663_als_buckets[11].backlight_hint;
    }
    return I9100_SENSOR_OK;
}
