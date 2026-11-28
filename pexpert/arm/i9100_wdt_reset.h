#ifndef I9100_WDT_RESET_H
#define I9100_WDT_RESET_H

#include <stdint.h>

/* Opt-in reset-route qualification, not a charging supervisor. Samsung U1's
 * sec_watchdog.c uses PCLK/256/128 and WTCON=0xff39. Reload6400 is about2.1s
 * at100MHz. No MCT, delay, allocation, IRQ handler or firmware call is used.
 * Exynos4210 needs no4212/Exynos5 automatic-reset mask writes. */
#ifndef I9100_WDT_READ
#define I9100_WDT_READ(base, off) \
    (*(volatile uint32_t *)((uintptr_t)(base) + (off)))
#endif
#ifndef I9100_WDT_WRITE
#define I9100_WDT_WRITE(base, off, value) \
    (*(volatile uint32_t *)((uintptr_t)(base) + (off)) = (value))
#endif
#ifndef I9100_WDT_BARRIER
#define I9100_WDT_BARRIER() __asm__ volatile("dsb sy" ::: "memory")
#endif

enum {
    I9100_WDT_RELOAD = 6400U,
    I9100_WDT_CONTROL = 0xff39U,
    I9100_WDT_GATE = 1U << 14,
    I9100_WDT_PENDING_STAGE = 0x0d70U,
    I9100_WDT_ARMED_STAGE = 0x0d71U,
    I9100_WDT_FAILED_STAGE = 0x0d72U,
    I9100_WDT_NO_RESET_STAGE = 0x0d73U
};

/* Caller completed its reset prerequisites and masks interrupts. OS callers
 * arrive after BSD shutdown; the serial test retains its existing ACK grace.
 * Nonzero means
 * qualification failed: disable this new timer before the ordinary reset
 * fallback. The separate retained PMU stage distinguishes that fallback. */
static unsigned i9100_wdt_download_arm(uintptr_t pmu, uintptr_t cmu,
                                      uintptr_t wdt, volatile uint32_t observed[3])
{
    uint32_t gate, control, reload, count;
    unsigned failure;
    if (observed) observed[0]=observed[1]=observed[2]=0;
    if (!pmu || !cmu || !wdt) return 1U;
    /* An inherited expired watchdog can assert as soon as its clock opens.
     * Establish the known Download route before that first clock edge. */
    I9100_WDT_WRITE(pmu, 0x808U, 0x12345678U);
    I9100_WDT_WRITE(pmu, 0x80cU, 0x12345671U);
    I9100_WDT_BARRIER();
    gate = I9100_WDT_READ(cmu, 0xc960U);
    I9100_WDT_WRITE(cmu, 0xc960U, gate | I9100_WDT_GATE);
    I9100_WDT_BARRIER();
    if (!(I9100_WDT_READ(cmu, 0xc960U) & I9100_WDT_GATE)) return 2U;

    control = I9100_WDT_READ(wdt, 0U);
    I9100_WDT_WRITE(wdt, 0U, control & ~0x25U);
    I9100_WDT_BARRIER();
    I9100_WDT_WRITE(wdt, 4U, I9100_WDT_RELOAD);
    I9100_WDT_WRITE(wdt, 8U, I9100_WDT_RELOAD);
    I9100_WDT_WRITE(wdt, 0U, I9100_WDT_CONTROL);
    I9100_WDT_BARRIER();
    control = I9100_WDT_READ(wdt, 0U);
    reload = I9100_WDT_READ(wdt, 4U);
    count = I9100_WDT_READ(wdt, 8U);
    failure = control != I9100_WDT_CONTROL ? 3U :
        reload != I9100_WDT_RELOAD ? 4U :
        (!count || count > I9100_WDT_RELOAD) ? 5U : 0U;
    if (!failure) {
        uint32_t next=count;
        unsigned polls;
        /* A readback equal to WTCNT is not a running-clock proof. Use a
         * bounded independent register loop, never MCT or a fake delay. */
        for (polls=0;polls<1048576U;polls++) {
            next=I9100_WDT_READ(wdt,8U);
            if (next!=count) break;
        }
        if (observed) {
            observed[0]=count;observed[1]=next;
            observed[2]=polls<1048576U ? polls+1U : polls;
        }
        failure=next==count ? 6U : (!next || next>count) ? 7U : 0U;
    }
    if (failure) {
        I9100_WDT_WRITE(wdt, 0U, I9100_WDT_CONTROL & ~0x25U);
        I9100_WDT_BARRIER();
    }
    return failure;
}

/* Healthy hardware resets before this returns. Keep this diagnostic awake:
 * its first route test must not depend on a WFI wakeup or a moving MCT.
 * A stopped counter or three further counter transitions after expiry are
 * an explicit failure, not proof of a hardware reset. The caller records
 * that failure and takes the already verified software-reset fallback. */
static unsigned i9100_wdt_wait_reset(uintptr_t wdt)
{
    uint32_t last=I9100_WDT_READ(wdt,8U);
    unsigned steady=0,expired=0,after_expiry=0;
    if (last>I9100_WDT_RELOAD) return 3U;
    for (;;) {
        uint32_t next=I9100_WDT_READ(wdt,8U);
        if (next>I9100_WDT_RELOAD) return 3U;
        if (next==last) {
            if (++steady>=1048576U) return 2U;
            continue;
        }
        steady=0;
        if (!next || next>last) expired=1;
        if (expired && ++after_expiry>=3U) return 1U;
        last=next;
    }
}

#endif
