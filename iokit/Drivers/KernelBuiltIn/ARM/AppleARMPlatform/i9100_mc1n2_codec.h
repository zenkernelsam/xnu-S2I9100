#ifndef I9100_MC1N2_CODEC_H
#define I9100_MC1N2_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * GT-I9100 Yamaha MC1N2 Audio CODEC Offline Routing & Anti-Pop Engine
 * Pure C99 -ffreestanding: no libc, no XNU headers, no VFP, no runtime div/mod.
 */

#define I9100_MC1N2_I2C_ADDR            ((uint8_t)0x3AU)

/* MC1N2 Logical Register Map (GT-I9100 Audio Bring-Up Contract) */
#define I9100_MC1N2_REG_IF_SEL          ((uint8_t)0x00U)
#define I9100_MC1N2_REG_POWER_D         ((uint8_t)0x01U)
#define I9100_MC1N2_REG_POWER_A         ((uint8_t)0x02U)
#define I9100_MC1N2_REG_CLK_SEL         ((uint8_t)0x04U)
#define I9100_MC1N2_REG_SP_VOL_L        ((uint8_t)0x10U)
#define I9100_MC1N2_REG_SP_VOL_R        ((uint8_t)0x11U)
#define I9100_MC1N2_REG_RCV_VOL         ((uint8_t)0x12U)
#define I9100_MC1N2_REG_HP_VOL_L        ((uint8_t)0x13U)
#define I9100_MC1N2_REG_HP_VOL_R        ((uint8_t)0x14U)
#define I9100_MC1N2_REG_DAC_VOL_L       ((uint8_t)0x18U)
#define I9100_MC1N2_REG_DAC_VOL_R       ((uint8_t)0x19U)
#define I9100_MC1N2_REG_PATH_MIX_SP     ((uint8_t)0x20U)
#define I9100_MC1N2_REG_PATH_MIX_RCV    ((uint8_t)0x21U)
#define I9100_MC1N2_REG_PATH_MIX_HP     ((uint8_t)0x22U)
#define I9100_MC1N2_REG_ANALOG_MUTE     ((uint8_t)0x28U)
#define I9100_MC1N2_REG_DIGITAL_MUTE    ((uint8_t)0x29U)
#define I9100_MC1N2_REG_AMP_PWR         ((uint8_t)0x2AU)

/* Mute & Power Bitmasks */
#define I9100_MC1N2_ANALOG_MUTE_ALL     ((uint8_t)0x07U) /* SP | RCV | HP muted */
#define I9100_MC1N2_ANALOG_UNMUTE_SP    ((uint8_t)0x06U) /* RCV | HP muted, SP live */
#define I9100_MC1N2_ANALOG_UNMUTE_RCV   ((uint8_t)0x05U) /* SP | HP muted, RCV live */
#define I9100_MC1N2_ANALOG_UNMUTE_HP    ((uint8_t)0x03U) /* SP | RCV muted, HP live */
#define I9100_MC1N2_DIGITAL_MUTE_ON     ((uint8_t)0x03U) /* DAC L+R muted */
#define I9100_MC1N2_DIGITAL_MUTE_OFF    ((uint8_t)0x00U) /* DAC L+R unmuted */

#define I9100_MC1N2_AMP_PWR_OFF         ((uint8_t)0x00U)
#define I9100_MC1N2_AMP_PWR_VREF        ((uint8_t)0x80U)
#define I9100_MC1N2_AMP_PWR_SP          ((uint8_t)0x81U) /* VREF | SP1/SP2 */
#define I9100_MC1N2_AMP_PWR_RCV         ((uint8_t)0x82U) /* VREF | RCV */
#define I9100_MC1N2_AMP_PWR_HP          ((uint8_t)0x84U) /* VREF | HP_L/HP_R */

/* Gain limits in integer dB */
#define I9100_MC1N2_MIN_DB              ((int8_t)-64)
#define I9100_MC1N2_MAX_DB              ((int8_t)6)
#define I9100_MC1N2_SPEAKER_MAX_DB      ((int8_t)4)  /* Protect GT-I9100 SP1/SP2 */
#define I9100_MC1N2_RECEIVER_MAX_DB     ((int8_t)0)  /* Earpiece safety cap */
#define I9100_MC1N2_HEADPHONE_MAX_DB    ((int8_t)0)  /* Hearing safety cap */
#define I9100_MC1N2_VOL_REG_MUTE        ((uint8_t)0x00U)

typedef enum {
    I9100_MC1N2_OK = 0,
    I9100_MC1N2_ERR_INVALID_ARG = -1,
    I9100_MC1N2_ERR_I2C_WRITE = -2,
    I9100_MC1N2_ERR_POP_ORDER = -3,
    I9100_MC1N2_ERR_NOT_INIT = -4
} i9100_mc1n2_status_t;

typedef enum {
    I9100_MC1N2_ROUTE_MUTE_OFF  = 0,
    I9100_MC1N2_ROUTE_SPEAKER   = 1, /* SP1 / SP2 */
    I9100_MC1N2_ROUTE_RECEIVER  = 2, /* RCV */
    I9100_MC1N2_ROUTE_HEADPHONE = 3, /* HP_L / HP_R */
    I9100_MC1N2_ROUTE_COUNT     = 4
} i9100_mc1n2_route_t;

typedef enum {
    I9100_MC1N2_PHASE_MUTE      = 0,
    I9100_MC1N2_PHASE_PWR_DOWN  = 1,
    I9100_MC1N2_PHASE_ROUTE_CFG = 2,
    I9100_MC1N2_PHASE_PWR_UP    = 3,
    I9100_MC1N2_PHASE_UNMUTE    = 4
} i9100_mc1n2_phase_t;

typedef struct {
    uint8_t  reg;
    uint8_t  val;
    uint16_t delay_us; /* Post-write settle time in microseconds */
    uint8_t  phase;    /* i9100_mc1n2_phase_t */
} i9100_mc1n2_reg_op_t;

/* Mockable I2C & delay callbacks for XNU I2C integration or offline harness */
typedef int32_t (*i9100_mc1n2_i2c_write_fn)(void *ctx,
                                            uint8_t i2c_addr,
                                            uint8_t reg,
                                            uint8_t val);
typedef void (*i9100_mc1n2_delay_us_fn)(void *ctx, uint32_t us);

typedef struct {
    i9100_mc1n2_i2c_write_fn i2c_write;
    i9100_mc1n2_delay_us_fn  delay_us;
    void                    *ctx;
    uint8_t                  i2c_addr;
    i9100_mc1n2_route_t      current_route;
    int8_t                   volume_db;
    bool                     muted;
    bool                     initialized;
    bool                     faulted;
    uint32_t                 transitions;
    uint32_t                 rollbacks;
} i9100_mc1n2_codec_t;

i9100_mc1n2_status_t i9100_mc1n2_init(i9100_mc1n2_codec_t *codec,
                                      i9100_mc1n2_i2c_write_fn i2c_write,
                                      i9100_mc1n2_delay_us_fn delay_us,
                                      void *ctx);

const i9100_mc1n2_reg_op_t *i9100_mc1n2_get_route_table(i9100_mc1n2_route_t route,
                                                        size_t *out_count);

/*
 * Strict anti-pop ordering validator:
 * - Sequence must begin with MUTE phase (digital + analog mute asserted)
 * - Phases must be monotonically non-decreasing (MUTE -> PWR_DOWN -> ROUTE_CFG -> PWR_UP -> UNMUTE)
 * - No PWR_DOWN, ROUTE_CFG, or PWR_UP may occur after UNMUTE
 * - If UNMUTE is present, a prior PWR_UP step with non-zero settle delay_us is required
 */
i9100_mc1n2_status_t i9100_mc1n2_validate_sequence(const i9100_mc1n2_reg_op_t *ops,
                                                   size_t count,
                                                   bool expect_unmute);

int8_t i9100_mc1n2_clamp_route_db(i9100_mc1n2_route_t route, int8_t requested_db);
uint8_t i9100_mc1n2_db_to_reg(int8_t db);

i9100_mc1n2_status_t i9100_mc1n2_set_route(i9100_mc1n2_codec_t *codec,
                                           i9100_mc1n2_route_t target_route);
i9100_mc1n2_status_t i9100_mc1n2_set_volume_db(i9100_mc1n2_codec_t *codec,
                                               int8_t requested_db);
i9100_mc1n2_status_t i9100_mc1n2_set_mute(i9100_mc1n2_codec_t *codec,
                                          bool mute);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MC1N2_CODEC_H */
