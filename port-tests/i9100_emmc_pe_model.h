/* SPDX-License-Identifier: BSD-2-Clause
 * R131 host-only PE surface extension for the unified round-local SDK
 * mirror (_relay/rounds/R131/pe-sdk). Builds on the EXISTING
 * refcount/memory/map facade (emmc_model.h -> IOStorage.h) - the same
 * OSObject/IOService the real eMMC storage chain compiles against - and
 * adds only what the REAL composed AppleARMPE.cpp TU needs:
 * IOPlatformExpert/IODTPlatformExpert, getPlatform identity, panic,
 * strlcpy, the DT model key plane externs and the NVRAM forward type.
 * No second OSObject/IOService hierarchy is ever defined here.
 * Never included by the ARM/XNU compiler. */
#ifndef I9100_EMMC_PE_MODEL_H
#define I9100_EMMC_PE_MODEL_H
#include <IOKit/IOService.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* test-TU event sink shared with the PE proof: every observable
 * kernel-side effect records a tag in call order; IOLog lines are
 * stored verbatim. */
extern "C" void pe_host_event(const char *tag);
extern "C" void pe_host_logline(const char *text);
extern void populate_model_name(char *name);

class IORegistryPlane;
class IONVRAMController;

/* kernel panic must never fire on a correct boot path; if it does the
 * scenario process aborts and the checker reports the real failure. */
inline void pe_host_panic_impl(const char *fmt, ...) {
    char buf[256];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt ? fmt : "panic", ap);
    va_end(ap);
    pe_host_event("panic");
    pe_host_logline(buf);
    abort();
}
#define panic(...) pe_host_panic_impl(__VA_ARGS__)

/* libkern strlcpy mirror (host libc has no strlcpy). */
inline size_t strlcpy(char *dst, const char *src, size_t lim) {
    size_t n = strlen(src);
    if (lim) {
        size_t c = n < lim - 1 ? n : lim - 1;
        memcpy(dst, src, c);
        dst[c] = 0;
    }
    return n;
}

/* the platform identity singleton: IOService::getPlatform() is the
 * same static contract the real kernel provides; the platform expert
 * marks itself inside its own start, exactly like production. */
inline IOService *&pe_host_platform_slot() {
    static IOService *slot = nullptr;
    return slot;
}

#define kIOPlatformMapperPresentKey "IOPlatformMapperPresent"

class IOPlatformExpert : public IOService {
public:
    virtual bool init(OSDictionary *propTable = nullptr) override {
        return IOService::init(propTable);
    }
    virtual bool start(IOService *provider) override {
        IOService::getPlatformSlot() = this;
        return IOService::start(provider);
    }
    virtual bool getModelName(char *name, int maxLength) {
        if (!name || maxLength < 1) return false;
        strlcpy(name, "Power Macintosh", (size_t)maxLength);
        return true;
    }
};
class IODTPlatformExpert : public IOPlatformExpert {
public:
    virtual bool start(IOService *provider) override {
        return IOPlatformExpert::start(provider);
    }
};

#endif
