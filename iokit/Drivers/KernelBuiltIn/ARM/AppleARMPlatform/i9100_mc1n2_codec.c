#include "i9100_mc1n2_codec.h"

/*
 * Declarative anti-pop power-sequencing tables for GT-I9100 Yamaha MC1N2.
 * Every route transition strictly follows:
 *   PHASE_MUTE -> PHASE_PWR_DOWN -> PHASE_ROUTE_CFG -> PHASE_PWR_UP (settle) -> PHASE_UNMUTE
 */

static const i9100_mc1n2_reg_op_t k_route_mute_off[] = {
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_ON, 1000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_MUTE_ALL, 2000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_OFF,     5000U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_POWER_A,      0x00U,                          0U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_POWER_D,      0x00U,                          0U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_PATH_MIX_SP,  0x00U,                          0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_RCV, 0x00U,                          0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_HP,  0x00U,                          0U, I9100_MC1N2_PHASE_ROUTE_CFG }
};

static const i9100_mc1n2_reg_op_t k_route_speaker[] = {
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_ON,  1000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_MUTE_ALL,  2000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_VREF,     2000U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_POWER_D,      0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_POWER_A,      0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_RCV, 0x00U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_HP,  0x00U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_SP,  0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_SP,      15000U, I9100_MC1N2_PHASE_PWR_UP },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_UNMUTE_SP, 1000U, I9100_MC1N2_PHASE_UNMUTE },
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_OFF,    0U, I9100_MC1N2_PHASE_UNMUTE }
};

static const i9100_mc1n2_reg_op_t k_route_receiver[] = {
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_ON,   1000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_MUTE_ALL,   2000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_VREF,      2000U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_POWER_D,      0x03U,                            0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_POWER_A,      0x03U,                            0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_SP,  0x00U,                            0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_HP,  0x00U,                            0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_RCV, 0x01U,                            0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_RCV,      12000U, I9100_MC1N2_PHASE_PWR_UP },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_UNMUTE_RCV, 1000U, I9100_MC1N2_PHASE_UNMUTE },
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_OFF,     0U, I9100_MC1N2_PHASE_UNMUTE }
};

static const i9100_mc1n2_reg_op_t k_route_headphone[] = {
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_ON,  1000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_MUTE_ALL,  2000U, I9100_MC1N2_PHASE_MUTE },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_VREF,     2000U, I9100_MC1N2_PHASE_PWR_DOWN },
    { I9100_MC1N2_REG_POWER_D,      0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_POWER_A,      0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_SP,  0x00U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_RCV, 0x00U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_PATH_MIX_HP,  0x03U,                           0U, I9100_MC1N2_PHASE_ROUTE_CFG },
    { I9100_MC1N2_REG_AMP_PWR,      I9100_MC1N2_AMP_PWR_HP,      20000U, I9100_MC1N2_PHASE_PWR_UP },
    { I9100_MC1N2_REG_ANALOG_MUTE,  I9100_MC1N2_ANALOG_UNMUTE_HP, 1000U, I9100_MC1N2_PHASE_UNMUTE },
    { I9100_MC1N2_REG_DIGITAL_MUTE, I9100_MC1N2_DIGITAL_MUTE_OFF,    0U, I9100_MC1N2_PHASE_UNMUTE }
};

/*
 * Integer dB [-64 .. +6] -> Yamaha MC1N2 volume register code LUT.
 * 0x00 = mute (-64 dB), 0.5 dB hardware step => +2 codes per 1 dB,
 * 0x80 = 0 dB, 0x8C = +6 dB. Zero runtime division.
 */
static const uint8_t k_mc1n2_db_to_reg_lut[71] = {
    0x00U, 0x02U, 0x04U, 0x06U, 0x08U, 0x0AU, 0x0CU, 0x0EU,
    0x10U, 0x12U, 0x14U, 0x16U, 0x18U, 0x1AU, 0x1CU, 0x1EU,
    0x20U, 0x22U, 0x24U, 0x26U, 0x28U, 0x2AU, 0x2CU, 0x2EU,
    0x30U, 0x32U, 0x34U, 0x36U, 0x38U, 0x3AU, 0x3CU, 0x3EU,
    0x40U, 0x42U, 0x44U, 0x46U, 0x48U, 0x4AU, 0x4CU, 0x4EU,
    0x50U, 0x52U, 0x54U, 0x56U, 0x58U, 0x5AU, 0x5CU, 0x5EU,
    0x60U, 0x62U, 0x64U, 0x66U, 0x68U, 0x6AU, 0x6CU, 0x6EU,
    0x70U, 0x72U, 0x74U, 0x76U, 0x78U, 0x7AU, 0x7CU, 0x7EU,
    0x80U, 0x82U, 0x84U, 0x86U, 0x88U, 0x8AU, 0x8CU
};

static int32_t i9100_mc1n2_write_reg(i9100_mc1n2_codec_t *codec,
                                     uint8_t reg,
                                     uint8_t val,
                                     uint16_t delay_us) {
    int32_t rc = codec->i2c_write(codec->ctx, codec->i2c_addr, reg, val);
    if (rc != 0) {
        return rc;
    }
    if ((delay_us > 0U) && (codec->delay_us != NULL)) {
        codec->delay_us(codec->ctx, (uint32_t)delay_us);
    }
    return 0;
}

static void i9100_mc1n2_emergency_mute(i9100_mc1n2_codec_t *codec) {
    /* Best-effort pop suppression on I2C fault: mute digital, mute analog, power down amps */
    (void)codec->i2c_write(codec->ctx,
                           codec->i2c_addr,
                           I9100_MC1N2_REG_DIGITAL_MUTE,
                           I9100_MC1N2_DIGITAL_MUTE_ON);
    (void)codec->i2c_write(codec->ctx,
                           codec->i2c_addr,
                           I9100_MC1N2_REG_ANALOG_MUTE,
                           I9100_MC1N2_ANALOG_MUTE_ALL);
    (void)codec->i2c_write(codec->ctx,
                           codec->i2c_addr,
                           I9100_MC1N2_REG_AMP_PWR,
                           I9100_MC1N2_AMP_PWR_OFF);
}

static int32_t i9100_mc1n2_program_route_volume(i9100_mc1n2_codec_t *codec,
                                                i9100_mc1n2_route_t route,
                                                int8_t db) {
    int8_t clamped = i9100_mc1n2_clamp_route_db(route, db);
    uint8_t code = i9100_mc1n2_db_to_reg(clamped);
    int32_t rc = 0;

    switch (route) {
        case I9100_MC1N2_ROUTE_SPEAKER:
            rc = i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_SP_VOL_L, code, 0U);
            if (rc == 0) {
                rc = i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_SP_VOL_R, code, 0U);
            }
            break;
        case I9100_MC1N2_ROUTE_RECEIVER:
            rc = i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_RCV_VOL, code, 0U);
            break;
        case I9100_MC1N2_ROUTE_HEADPHONE:
            rc = i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_HP_VOL_L, code, 0U);
            if (rc == 0) {
                rc = i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_HP_VOL_R, code, 0U);
            }
            break;
        case I9100_MC1N2_ROUTE_MUTE_OFF:
        case I9100_MC1N2_ROUTE_COUNT:
        default:
            rc = 0;
            break;
    }
    return rc;
}

i9100_mc1n2_status_t i9100_mc1n2_init(i9100_mc1n2_codec_t *codec,
                                      i9100_mc1n2_i2c_write_fn i2c_write,
                                      i9100_mc1n2_delay_us_fn delay_us,
                                      void *ctx) {
    if ((codec == NULL) || (i2c_write == NULL)) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }

    codec->i2c_write = i2c_write;
    codec->delay_us = delay_us;
    codec->ctx = ctx;
    codec->i2c_addr = I9100_MC1N2_I2C_ADDR;
    codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
    codec->volume_db = (int8_t)-12; /* Conservative -12 dB boot default */
    codec->muted = true;
    codec->initialized = true;
    codec->faulted = false;
    codec->transitions = 0U;
    codec->rollbacks = 0U;
    return I9100_MC1N2_OK;
}

const i9100_mc1n2_reg_op_t *i9100_mc1n2_get_route_table(i9100_mc1n2_route_t route,
                                                        size_t *out_count) {
    if (out_count == NULL) {
        return NULL;
    }

    switch (route) {
        case I9100_MC1N2_ROUTE_MUTE_OFF:
            *out_count = (size_t)8U;
            return k_route_mute_off;
        case I9100_MC1N2_ROUTE_SPEAKER:
            *out_count = (size_t)11U;
            return k_route_speaker;
        case I9100_MC1N2_ROUTE_RECEIVER:
            *out_count = (size_t)11U;
            return k_route_receiver;
        case I9100_MC1N2_ROUTE_HEADPHONE:
            *out_count = (size_t)11U;
            return k_route_headphone;
        case I9100_MC1N2_ROUTE_COUNT:
        default:
            *out_count = 0U;
            return NULL;
    }
}

i9100_mc1n2_status_t i9100_mc1n2_validate_sequence(const i9100_mc1n2_reg_op_t *ops,
                                                   size_t count,
                                                   bool expect_unmute) {
    size_t i;
    uint8_t max_phase = (uint8_t)I9100_MC1N2_PHASE_MUTE;
    bool saw_dig_mute = false;
    bool saw_ana_mute = false;
    bool saw_pwr_up_settle = false;
    bool saw_unmute = false;

    if ((ops == NULL) || (count == 0U)) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }

    /* Must start in MUTE phase before any power or route change */
    if (ops[0].phase != (uint8_t)I9100_MC1N2_PHASE_MUTE) {
        return I9100_MC1N2_ERR_POP_ORDER;
    }

    for (i = 0U; i < count; ++i) {
        uint8_t ph = ops[i].phase;

        if (ph > (uint8_t)I9100_MC1N2_PHASE_UNMUTE) {
            return I9100_MC1N2_ERR_POP_ORDER;
        }
        /* Phases must be strictly non-decreasing */
        if (ph < max_phase) {
            return I9100_MC1N2_ERR_POP_ORDER;
        }
        max_phase = ph;

        if (ph == (uint8_t)I9100_MC1N2_PHASE_MUTE) {
            if ((ops[i].reg == I9100_MC1N2_REG_DIGITAL_MUTE) &&
                (ops[i].val == I9100_MC1N2_DIGITAL_MUTE_ON)) {
                saw_dig_mute = true;
            }
            if ((ops[i].reg == I9100_MC1N2_REG_ANALOG_MUTE) &&
                (ops[i].val == I9100_MC1N2_ANALOG_MUTE_ALL)) {
                saw_ana_mute = true;
            }
        } else {
            /* Both digital and analog mute must be asserted before leaving MUTE phase */
            if ((!saw_dig_mute) || (!saw_ana_mute)) {
                return I9100_MC1N2_ERR_POP_ORDER;
            }
        }

        if ((ph == (uint8_t)I9100_MC1N2_PHASE_PWR_UP) && (ops[i].delay_us > 0U)) {
            saw_pwr_up_settle = true;
        }

        if (ph == (uint8_t)I9100_MC1N2_PHASE_UNMUTE) {
            if (!saw_pwr_up_settle) {
                return I9100_MC1N2_ERR_POP_ORDER;
            }
            saw_unmute = true;
        }
    }

    if ((!saw_dig_mute) || (!saw_ana_mute)) {
        return I9100_MC1N2_ERR_POP_ORDER;
    }
    if (expect_unmute && (!saw_unmute)) {
        return I9100_MC1N2_ERR_POP_ORDER;
    }
    if ((!expect_unmute) && saw_unmute) {
        return I9100_MC1N2_ERR_POP_ORDER;
    }

    return I9100_MC1N2_OK;
}

int8_t i9100_mc1n2_clamp_route_db(i9100_mc1n2_route_t route, int8_t requested_db) {
    int8_t max_db = I9100_MC1N2_MAX_DB;

    switch (route) {
        case I9100_MC1N2_ROUTE_MUTE_OFF:
            return I9100_MC1N2_MIN_DB;
        case I9100_MC1N2_ROUTE_SPEAKER:
            max_db = I9100_MC1N2_SPEAKER_MAX_DB;
            break;
        case I9100_MC1N2_ROUTE_RECEIVER:
            max_db = I9100_MC1N2_RECEIVER_MAX_DB;
            break;
        case I9100_MC1N2_ROUTE_HEADPHONE:
            max_db = I9100_MC1N2_HEADPHONE_MAX_DB;
            break;
        case I9100_MC1N2_ROUTE_COUNT:
        default:
            return I9100_MC1N2_MIN_DB;
    }

    if (requested_db < I9100_MC1N2_MIN_DB) {
        return I9100_MC1N2_MIN_DB;
    }
    if (requested_db > max_db) {
        return max_db;
    }
    return requested_db;
}

uint8_t i9100_mc1n2_db_to_reg(int8_t db) {
    int32_t idx;

    if (db <= I9100_MC1N2_MIN_DB) {
        return I9100_MC1N2_VOL_REG_MUTE;
    }
    if (db >= I9100_MC1N2_MAX_DB) {
        return k_mc1n2_db_to_reg_lut[70];
    }
    idx = (int32_t)db + 64;
    return k_mc1n2_db_to_reg_lut[(size_t)idx];
}

i9100_mc1n2_status_t i9100_mc1n2_set_route(i9100_mc1n2_codec_t *codec,
                                           i9100_mc1n2_route_t target_route) {
    const i9100_mc1n2_reg_op_t *ops;
    size_t count = 0U;
    size_t i;
    bool expect_unmute;
    bool vol_programmed = false;
    i9100_mc1n2_status_t vst;

    if (codec == NULL) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }
    if (!codec->initialized) {
        return I9100_MC1N2_ERR_NOT_INIT;
    }

    ops = i9100_mc1n2_get_route_table(target_route, &count);
    if ((ops == NULL) || (count == 0U)) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }

    expect_unmute = (target_route != I9100_MC1N2_ROUTE_MUTE_OFF);
    vst = i9100_mc1n2_validate_sequence(ops, count, expect_unmute);
    if (vst != I9100_MC1N2_OK) {
        return vst;
    }

    for (i = 0U; i < count; ++i) {
        /* Program clamped target route gain while still muted, right before UNMUTE */
        if ((!vol_programmed) &&
            (ops[i].phase == (uint8_t)I9100_MC1N2_PHASE_UNMUTE)) {
            if (i9100_mc1n2_program_route_volume(codec,
                                                 target_route,
                                                 codec->volume_db) != 0) {
                i9100_mc1n2_emergency_mute(codec);
                codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
                codec->muted = true;
                codec->faulted = true;
                codec->rollbacks++;
                return I9100_MC1N2_ERR_I2C_WRITE;
            }
            vol_programmed = true;
        }

        if (i9100_mc1n2_write_reg(codec, ops[i].reg, ops[i].val, ops[i].delay_us) != 0) {
            i9100_mc1n2_emergency_mute(codec);
            codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
            codec->muted = true;
            codec->faulted = true;
            codec->rollbacks++;
            return I9100_MC1N2_ERR_I2C_WRITE;
        }
    }

    codec->current_route = target_route;
    codec->muted = !expect_unmute;
    codec->faulted = false;
    codec->transitions++;
    return I9100_MC1N2_OK;
}

i9100_mc1n2_status_t i9100_mc1n2_set_volume_db(i9100_mc1n2_codec_t *codec,
                                               int8_t requested_db) {
    int8_t clamped;

    if (codec == NULL) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }
    if (!codec->initialized) {
        return I9100_MC1N2_ERR_NOT_INIT;
    }

    clamped = i9100_mc1n2_clamp_route_db(codec->current_route, requested_db);

    if (codec->current_route != I9100_MC1N2_ROUTE_MUTE_OFF) {
        if (i9100_mc1n2_program_route_volume(codec, codec->current_route, clamped) != 0) {
            i9100_mc1n2_emergency_mute(codec);
            codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
            codec->muted = true;
            codec->faulted = true;
            codec->rollbacks++;
            return I9100_MC1N2_ERR_I2C_WRITE;
        }
        codec->volume_db = clamped;
    } else {
        /* Store clamped global dB so next route activation picks it up safely */
        if (requested_db < I9100_MC1N2_MIN_DB) {
            codec->volume_db = I9100_MC1N2_MIN_DB;
        } else if (requested_db > I9100_MC1N2_MAX_DB) {
            codec->volume_db = I9100_MC1N2_MAX_DB;
        } else {
            codec->volume_db = requested_db;
        }
    }

    return I9100_MC1N2_OK;
}

i9100_mc1n2_status_t i9100_mc1n2_set_mute(i9100_mc1n2_codec_t *codec, bool mute) {
    uint8_t ana_val;

    if (codec == NULL) {
        return I9100_MC1N2_ERR_INVALID_ARG;
    }
    if (!codec->initialized) {
        return I9100_MC1N2_ERR_NOT_INIT;
    }

    if (mute || (codec->current_route == I9100_MC1N2_ROUTE_MUTE_OFF)) {
        if (i9100_mc1n2_write_reg(codec,
                                  I9100_MC1N2_REG_DIGITAL_MUTE,
                                  I9100_MC1N2_DIGITAL_MUTE_ON,
                                  1000U) != 0) {
            i9100_mc1n2_emergency_mute(codec);
            codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
            codec->muted = true;
            codec->faulted = true;
            codec->rollbacks++;
            return I9100_MC1N2_ERR_I2C_WRITE;
        }
        if (i9100_mc1n2_write_reg(codec,
                                  I9100_MC1N2_REG_ANALOG_MUTE,
                                  I9100_MC1N2_ANALOG_MUTE_ALL,
                                  1000U) != 0) {
            i9100_mc1n2_emergency_mute(codec);
            codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
            codec->muted = true;
            codec->faulted = true;
            codec->rollbacks++;
            return I9100_MC1N2_ERR_I2C_WRITE;
        }
        codec->muted = true;
        return I9100_MC1N2_OK;
    }

    switch (codec->current_route) {
        case I9100_MC1N2_ROUTE_SPEAKER:
            ana_val = I9100_MC1N2_ANALOG_UNMUTE_SP;
            break;
        case I9100_MC1N2_ROUTE_RECEIVER:
            ana_val = I9100_MC1N2_ANALOG_UNMUTE_RCV;
            break;
        case I9100_MC1N2_ROUTE_HEADPHONE:
            ana_val = I9100_MC1N2_ANALOG_UNMUTE_HP;
            break;
        case I9100_MC1N2_ROUTE_MUTE_OFF:
        case I9100_MC1N2_ROUTE_COUNT:
        default:
            return I9100_MC1N2_ERR_INVALID_ARG;
    }

    if (i9100_mc1n2_write_reg(codec, I9100_MC1N2_REG_ANALOG_MUTE, ana_val, 1000U) != 0) {
        i9100_mc1n2_emergency_mute(codec);
        codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
        codec->muted = true;
        codec->faulted = true;
        codec->rollbacks++;
        return I9100_MC1N2_ERR_I2C_WRITE;
    }
    if (i9100_mc1n2_write_reg(codec,
                              I9100_MC1N2_REG_DIGITAL_MUTE,
                              I9100_MC1N2_DIGITAL_MUTE_OFF,
                              0U) != 0) {
        i9100_mc1n2_emergency_mute(codec);
        codec->current_route = I9100_MC1N2_ROUTE_MUTE_OFF;
        codec->muted = true;
        codec->faulted = true;
        codec->rollbacks++;
        return I9100_MC1N2_ERR_I2C_WRITE;
    }

    codec->muted = false;
    return I9100_MC1N2_OK;
}
