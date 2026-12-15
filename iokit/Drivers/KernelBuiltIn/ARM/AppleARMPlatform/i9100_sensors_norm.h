#ifndef I9100_SENSORS_NORM_H
#define I9100_SENSORS_NORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * GT-I9100 Wave 128+ Offline Sensor Decoder & Normalizer
 * Pure C99 -ffreestanding: no libc, no XNU headers, no VFP, no runtime div/mod.
 */

#define I9100_Q16_ONE                 ((int32_t)65536)
#define I9100_K3DH_I2C_ADDR           ((uint8_t)0x19U)
#define I9100_AK8975_I2C_ADDR         ((uint8_t)0x0CU)
#define I9100_CM3663_PS_I2C_ADDR      ((uint8_t)0x11U)

typedef enum {
    I9100_SENSOR_OK = 0,
    I9100_SENSOR_ERR_INVALID_ARG = -1,
    I9100_SENSOR_ERR_NOT_READY = -2,
    I9100_SENSOR_ERR_OVERFLOW = -3,
    I9100_SENSOR_ERR_DATA_ERROR = -4
} i9100_sensor_status_t;

/*
 * 3x3 axis permutation & sign remap.
 * out[i] = sign[i] * in[src_axis[i]], where src_axis[i] in {0, 1, 2} and
 * sign[i] in {-1, +1}.
 */
typedef struct {
    uint8_t src_axis[3];
    int8_t  sign[3];
} i9100_axis_map_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t z;
} i9100_vec3_q16_t;

typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} i9100_vec3_i16_t;

/* --------------------------------------------------------------------------
 * K3DH (LIS3DH) 3-Axis Accelerometer
 * -------------------------------------------------------------------------- */

typedef enum {
    I9100_K3DH_FS_2G  = 0, /* 1 mg per 12-bit LSB */
    I9100_K3DH_FS_4G  = 1, /* 2 mg per 12-bit LSB */
    I9100_K3DH_FS_8G  = 2, /* 4 mg per 12-bit LSB */
    I9100_K3DH_FS_16G = 3  /* 12 mg per 12-bit LSB */
} i9100_k3dh_fs_t;

typedef enum {
    I9100_ORIENT_UNKNOWN              = 0,
    I9100_ORIENT_PORTRAIT             = 1,
    I9100_ORIENT_PORTRAIT_UPSIDE_DOWN = 2,
    I9100_ORIENT_LANDSCAPE_LEFT       = 3,
    I9100_ORIENT_LANDSCAPE_RIGHT      = 4,
    I9100_ORIENT_FACE_UP              = 5,
    I9100_ORIENT_FACE_DOWN            = 6
} i9100_orientation_t;

typedef struct {
    i9100_k3dh_fs_t  full_scale;
    i9100_axis_map_t axis_map;
    int32_t          deadzone_q16;       /* Zero-snap threshold in Q16.16 g */
    uint8_t          ema_shift;          /* EMA alpha = 2^(-ema_shift), 0..7 */
    int32_t          orient_enter_q16;   /* Axis enter threshold (e.g. 0.70g) */
    int32_t          orient_exit_q16;    /* Axis stay threshold (e.g. 0.45g) */
    uint8_t          orient_debounce;    /* Consecutive samples required (>=1) */
} i9100_k3dh_config_t;

typedef struct {
    i9100_k3dh_config_t cfg;
    i9100_vec3_q16_t    filtered_g;
    bool                initialized;
    i9100_orientation_t orientation;
    i9100_orientation_t pending_orientation;
    uint8_t             pending_count;
} i9100_k3dh_state_t;

void i9100_k3dh_default_config(i9100_k3dh_config_t *cfg);
i9100_sensor_status_t i9100_k3dh_init(i9100_k3dh_state_t *state,
                                      const i9100_k3dh_config_t *cfg);
i9100_sensor_status_t i9100_k3dh_decode_raw12(const uint8_t raw6[6],
                                              i9100_vec3_i16_t *out_raw12);
i9100_sensor_status_t i9100_k3dh_process_sample(i9100_k3dh_state_t *state,
                                                const uint8_t raw6[6],
                                                i9100_vec3_q16_t *out_g,
                                                i9100_orientation_t *out_orient);

/* --------------------------------------------------------------------------
 * AK8975 3-Axis Magnetometer
 * -------------------------------------------------------------------------- */

#define I9100_AK8975_ST1_DRDY  ((uint8_t)0x01U)
#define I9100_AK8975_ST2_DERR  ((uint8_t)0x04U)
#define I9100_AK8975_ST2_HOFL  ((uint8_t)0x08U)

typedef struct {
    uint8_t          asa[3];     /* Fuse ROM ASAX, ASAY, ASAZ */
    i9100_axis_map_t axis_map;
} i9100_ak8975_config_t;

typedef struct {
    i9100_vec3_i16_t raw_counts; /* Unadjusted 13-bit signed chip counts */
    i9100_vec3_i16_t adj_counts; /* ASA-adjusted and remapped counts */
    i9100_vec3_q16_t ut_q16;     /* Microtesla in Q16.16 (0.3 uT per LSB) */
} i9100_ak8975_sample_t;

void i9100_ak8975_default_config(i9100_ak8975_config_t *cfg,
                                 uint8_t asax,
                                 uint8_t asay,
                                 uint8_t asaz);
int32_t i9100_ak8975_apply_asa(int16_t raw, uint8_t asa);
i9100_sensor_status_t i9100_ak8975_decode_frame(const i9100_ak8975_config_t *cfg,
                                                const uint8_t frame8[8],
                                                i9100_ak8975_sample_t *out_sample);

/* --------------------------------------------------------------------------
 * CM3663 Proximity + Ambient Light Sensor (ALS)
 * -------------------------------------------------------------------------- */

typedef enum {
    I9100_PROX_FAR  = 0,
    I9100_PROX_NEAR = 1
} i9100_prox_state_t;

typedef struct {
    uint8_t near_threshold; /* PS_DATA >= near_threshold -> candidate NEAR */
    uint8_t far_threshold;  /* PS_DATA <= far_threshold  -> candidate FAR  */
    uint8_t near_debounce;  /* Consecutive samples to enter NEAR (>=1) */
    uint8_t far_debounce;   /* Consecutive samples to return FAR (>=1) */
} i9100_cm3663_prox_config_t;

typedef struct {
    i9100_cm3663_prox_config_t cfg;
    i9100_prox_state_t         state;
    uint8_t                    debounce_count;
    uint8_t                    last_ps_data;
} i9100_cm3663_prox_t;

typedef struct {
    uint16_t max_raw;        /* Upper inclusive 16-bit ALS raw threshold */
    uint32_t lux;            /* Representative lux value for this bucket */
    uint8_t  backlight_hint; /* Suggested iOS backlight level 0..255 */
} i9100_als_bucket_t;

void i9100_cm3663_prox_default_config(i9100_cm3663_prox_config_t *cfg);
i9100_sensor_status_t i9100_cm3663_prox_init(i9100_cm3663_prox_t *prox,
                                             const i9100_cm3663_prox_config_t *cfg);
i9100_sensor_status_t i9100_cm3663_prox_update(i9100_cm3663_prox_t *prox,
                                               uint8_t ps_data,
                                               i9100_prox_state_t *out_state,
                                               bool *out_changed);

i9100_sensor_status_t i9100_cm3663_als_to_lux(uint16_t raw_als,
                                              uint32_t *out_lux,
                                              uint8_t *out_bucket_idx,
                                              uint8_t *out_backlight_hint);
size_t i9100_cm3663_als_bucket_count(void);
const i9100_als_bucket_t *i9100_cm3663_als_bucket_table(void);

/* Helper: validate an axis map permutation */
bool i9100_axis_map_is_valid(const i9100_axis_map_t *map);

#ifdef __cplusplus
}
#endif

#endif /* I9100_SENSORS_NORM_H */
