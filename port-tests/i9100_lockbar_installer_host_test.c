/* Host shim harness for the Stage 10M kernel-mode lockbar installer.
 * Compiles the real #ifdef KERNEL section of i9100_lockbar_layout.h over a
 * sparse fake user-memory model and exercises: happy path, UUID rejection,
 * original-bytes rejection, and partial-failure atomic rollback. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ------------------------------------------------------------- shim types */
typedef int kern_return_t;
typedef uint32_t vm_map_offset_t;
typedef uint32_t user_addr_t;
typedef uint32_t UInt32;
typedef int vm_prot_t;
typedef unsigned int mach_msg_type_number_t;
typedef void *vm_map_t;
typedef void *vm_object_t;
typedef int boolean_t;
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 8
#define VM_PROT_ALL (VM_PROT_READ|VM_PROT_WRITE|VM_PROT_EXECUTE)
#define VM_INHERIT_COPY 0
#define VM_FLAGS_ANYWHERE 1
#define VM_OBJECT_NULL ((void*)0)
#define KERN_SUCCESS 0
#define EIO 5
#define TASK_DYLD_INFO 17
#define TASK_DYLD_INFO_COUNT 21
#define TASK_DYLD_ALL_IMAGE_INFO_32 1
typedef int task_info_flavor_t;
typedef uint32_t *task_info_t;
typedef struct {
    uint32_t all_image_info_addr;
    uint32_t all_image_info_size;
    uint32_t all_image_info_format;
    uint32_t pad[18];
} task_dyld_info_data_t;
#define FALSE 0
#define TRUE 1

/* ------------------------------------------------------- sparse user memory */
typedef struct page {
    uint32_t base;
    uint8_t bytes[4096];
    int used;
} page_t;
#define MAXPAGES 64
static page_t pages[MAXPAGES];

static page_t *page_for(uint32_t addr, int create)
{
    uint32_t base = addr & ~4095U;
    for (int i = 0; i < MAXPAGES; i++)
        if (pages[i].used && pages[i].base == base) return &pages[i];
    if (!create) return NULL;
    for (int i = 0; i < MAXPAGES; i++)
        if (!pages[i].used) {
            pages[i].used = 1;
            pages[i].base = base;
            memset(pages[i].bytes, 0, 4096);
            return &pages[i];
    }
    fprintf(stderr, "out of fake pages\n");
    exit(3);
}

static void mem_reset(void)
{
    memset(pages, 0, sizeof(pages));
}

/* fault-injection controls: negative = never fail */
static long copyout_call_count, copyout_fail_at = -1;
static long protect_call_count, protect_fail_at = -1;
static long copyin_call_count, copyin_fail_at = -1;
static int mem_write_denied_pages[8], mem_write_denied_count;

int copyin(user_addr_t uaddr, void *kaddr, size_t len)
{
    copyin_call_count++;
    if (copyin_call_count == copyin_fail_at) return 1;
    for (size_t n = 0; n < len; n++) {
        page_t *p = page_for(uaddr + n, 0);
        if (!p) return 1;
        ((uint8_t *)kaddr)[n] = p->bytes[(uaddr + n) & 4095U];
    }
    return 0;
}

int copyout(const void *kaddr, user_addr_t uaddr, size_t len)
{
    copyout_call_count++;
    if (copyout_call_count == copyout_fail_at) return 1;
    for (size_t n = 0; n < len; n++) {
        uint32_t pg = (uaddr + n) & ~4095U;
        int denied = 0;
        for (int d = 0; d < mem_write_denied_count; d++)
            if ((uint32_t)mem_write_denied_pages[d] == pg) denied = 1;
        if (denied) return 1;
        page_t *p = page_for(uaddr + n, 1);
        p->bytes[(uaddr + n) & 4095U] = ((const uint8_t *)kaddr)[n];
    }
    return 0;
}

static void uwrite(uint32_t addr, const void *src, size_t len)
{
    for (size_t n = 0; n < len; n++) {
        page_t *p = page_for(addr + n, 1);
        p->bytes[(addr + n) & 4095U] = ((const uint8_t *)src)[n];
    }
}

static void uread(uint32_t addr, void *dst, size_t len)
{
    for (size_t n = 0; n < len; n++) {
        page_t *p = page_for(addr + n, 0);
        ((uint8_t *)dst)[n] = p ? p->bytes[(addr + n) & 4095U] : 0;
    }
}

/* ------------------------------------------------------------- kernel svc */
static uint32_t fake_tramp_page = 0x30000000;
static int tramp_allocated;
static int tramp_removed;

kern_return_t vm_map_enter(vm_map_t map, vm_map_offset_t *address, uint32_t size,
    uint32_t mask, int flags, vm_object_t obj, uint32_t off, boolean_t copy,
    vm_prot_t cur, vm_prot_t max, int inherit)
{
    (void)map; (void)size; (void)mask; (void)flags; (void)obj; (void)off;
    (void)copy; (void)cur; (void)max; (void)inherit;
    *address = fake_tramp_page;
    tramp_allocated = 1;
    return KERN_SUCCESS;
}

kern_return_t vm_map_protect(vm_map_t map, uint32_t start, uint32_t end,
    vm_prot_t prot, boolean_t setmax)
{
    (void)map; (void)start; (void)end; (void)prot; (void)setmax;
    protect_call_count++;
    if (protect_call_count == protect_fail_at) return 14;
    return KERN_SUCCESS;
}

void vm_map_remove(vm_map_t map, uint32_t start, uint32_t end, uint32_t flags)
{
    (void)map; (void)start; (void)end; (void)flags;
    tramp_removed = 1;
}

void *kalloc(size_t sz) { return malloc(sz); }
void kfree(void *p, size_t sz) { (void)sz; free(p); }
void flush_dcache(uint32_t a, uint32_t l, boolean_t b) { (void)a; (void)l; (void)b; }
void invalidate_icache(uint32_t a, uint32_t l, boolean_t b) { (void)a; (void)l; (void)b; }

static int OSCompareAndSwap(uint32_t old, uint32_t newv, volatile UInt32 *addr)
{
    if (*addr == old) { *addr = newv; return 1; }
    return 0;
}
#define OSMemoryBarrier() do {} while (0)

/* boot args: enabled combination i9100uicanvas=360 i9100hidabi=6 i9100lockbar=1 */
int PE_parse_boot_argn(const char *name, void *value, int maxlen)
{
    int v = 0;
    if (!strcmp(name, "i9100uicanvas")) v = 360;
    else if (!strcmp(name, "i9100hidabi")) v = 6;
    else if (!strcmp(name, "i9100lockbar")) v = 1;
    else return 0;
    if (maxlen >= 4) memcpy(value, &v, 4);
    return 1;
}

typedef struct proc {
    char p_comm[32];
    uint8_t p_uuid[16];
    int p_pid;
    void *task;
    int p_idversion;
} *proc_t;
typedef void *task_t;

static proc_t current_proc_obj;
static int task_numacts = 1;
void *current_task(void) { return current_proc_obj ? current_proc_obj->task : 0; }
void *current_map(void) { return (void *)0x1a90001; }
void *get_task_map(void *task) { (void)task; return (void *)0x1a90001; }
unsigned get_task_numacts(void *task) { (void)task; return (unsigned)task_numacts; }
int ml_at_interrupt_context(void) { return 0; }
int ml_get_interrupts_enabled(void) { return 1; }
int get_preemption_level(void) { return 0; }

kern_return_t task_info(void *task, task_info_flavor_t flavor, task_info_t out,
    mach_msg_type_number_t *count)
{
    (void)task;
    if (flavor != TASK_DYLD_INFO) return 4;
    task_dyld_info_data_t *info = (task_dyld_info_data_t *)out;
    info->all_image_info_addr = 0x25000000;
    info->all_image_info_size = 84;
    info->all_image_info_format = TASK_DYLD_ALL_IMAGE_INFO_32;
    *count = TASK_DYLD_INFO_COUNT;
    return KERN_SUCCESS;
}

void i9100_ui_density_sync_current(void) {}

/* ------------------------------------------------------------ production */
#define KERNEL 1
#include "i9100_lockbar_layout.h"

/* ----------------------------------------------------------- test fixture */
static void put32le(uint8_t *at, uint32_t v) { memcpy(at, &v, 4); }

static void build_mach_header(uint32_t va, const uint8_t uuid[16])
{
    uint8_t hdr[28 + 24];
    memset(hdr, 0, sizeof(hdr));
    put32le(hdr + 0, 0xfeedfaceU);   /* magic */
    put32le(hdr + 4, 12);            /* cputype ARM */
    put32le(hdr + 16, 1);            /* ncmds */
    put32le(hdr + 20, 24);           /* sizeofcmds */
    put32le(hdr + 28, 27);           /* LC_UUID */
    put32le(hdr + 32, 24);           /* cmdsize */
    memcpy(hdr + 36, uuid, 16);
    uwrite(va, hdr, sizeof(hdr));
}

static uint8_t sb_uuid_good[16] = {
    0xbd, 0x1d, 0x77, 0xd1, 0x54, 0xef, 0x3d, 0xff,
    0xbb, 53, 0xd8, 93, 55, 200, 160, 143
};

static void install_fixture(void)
{
    memcpy(sb_uuid_good, i9100_lockbar_sb_uuid, 16);
    uint32_t header = 0x20000000;
    build_mach_header(header, i9100_lockbar_sb_uuid);
    build_mach_header(0x367f4000U, i9100_lockbar_tui_uuid);
    /* dyld all_image_info: version 14 at [0], slide 0 at [20] */
    uint8_t dyld[84];
    memset(dyld, 0, sizeof(dyld));
    put32le(dyld + 0, 14);
    put32le(dyld + 80, 0);
    uwrite(0x25000000, dyld, 84);
    /* original bytes at the three sites (sb_slide = header - 0x1000) */
    uint32_t sb_slide = header - 0x1000U;
    uwrite(0x367fb298U, i9100_lockbar_orig1, 8);
    uwrite(0x0005c7d0U + sb_slide, i9100_lockbar_orig2, 8);
    uwrite(0x000e072eU + sb_slide, i9100_lockbar_orig3, 12);
}

static struct proc sb_proc;
static void proc_fixture(void)
{
    memset(&sb_proc, 0, sizeof(sb_proc));
    strcpy(sb_proc.p_comm, "SpringBoard");
    memcpy(sb_proc.p_uuid, i9100_lockbar_sb_uuid, 16);
    sb_proc.p_pid = 4242;
    sb_proc.task = (void *)0x7a5b0001;
    sb_proc.p_idversion = 77;
    current_proc_obj = &sb_proc;
}

static int failures;
#define CHECK(name, cond) do { \
    if (cond) { printf("PASS %s\n", name); } \
    else { printf("FAIL %s\n", name); failures++; } \
} while (0)

static void reset_all(void)
{
    mem_reset();
    copyout_call_count = copyin_call_count = protect_call_count = 0;
    copyout_fail_at = copyin_fail_at = protect_fail_at = -1;
    mem_write_denied_count = 0;
    tramp_allocated = tramp_removed = 0;
    memset((void *)i9100_lockbar_layout_diag, 0, 16 * 4);
    *(volatile uint32_t *)i9100_lockbar_layout_diag = 1;
    proc_fixture();
    install_fixture();
}

int main(void)
{
    uint32_t header = 0x20000000;
    uint32_t sb_slide = header - 0x1000U;

    /* ---- scenario 1: happy path --------------------------------------- */
    reset_all();
    i9100_lockbar_layout_diag[2] = 0;
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    int rc = i9100_lockbar_layout_bootstrap(&sb_proc, 0x20001000, 16);
    CHECK("happy rc=0", rc == 0);
    CHECK("happy state ok", i9100_lockbar_layout_diag[1] == 2);
    CHECK("happy installed count", i9100_lockbar_layout_diag[10] == 1);
    uint8_t b1[8], b3[12];
    uread(0x367fb298U, b1, 8);
    uread(0x000e072eU + sb_slide, b3, 12);
    /* site1 branch: ldr.w pc,[pc,#0] then trampoline+1 */
    CHECK("happy site1 patched", b1[0] == 0xdf && b1[1] == 0xf8 && b1[2] == 0x00 && b1[3] == 0xf0);
    /* site3: 2B nop pad first */
    CHECK("happy site3 nop-pad", b3[0] == 0x00 && b3[1] == 0xbf);
    uint8_t tramp_probe[16];
    uread(fake_tramp_page, tramp_probe, 16);
    CHECK("happy trampoline present", tramp_probe[0] == 0xb0 && tramp_probe[1] == 0xb5);

    /* ---- scenario 2: TelephonyUI UUID mismatch ------------------------- */
    reset_all();
    uint8_t bad_uuid[16];
    memcpy(bad_uuid, i9100_lockbar_tui_uuid, 16);
    bad_uuid[0] ^= 0xff;
    build_mach_header(0x367f4000U, bad_uuid);  /* overwrite with bad uuid */
    uint8_t snap[8];
    uread(0x367fb298U, snap, 8);
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    rc = i9100_lockbar_layout_bootstrap(&sb_proc, 0x20001000, 16);
    CHECK("uuid-mismatch rejected", rc != 0 || i9100_lockbar_layout_diag[1] == 3);
    CHECK("uuid-mismatch failstep4", i9100_lockbar_layout_diag[8] == 4);
    uint8_t snap2[8];
    uread(0x367fb298U, snap2, 8);
    CHECK("uuid-mismatch memory untouched", !memcmp(snap, snap2, 8));
    CHECK("uuid-mismatch no trampoline", !tramp_allocated);

    /* ---- scenario 3: original bytes mismatch at site 2 ----------------- */
    reset_all();
    uint8_t wrong[8];
    memcpy(wrong, i9100_lockbar_orig2, 8);
    wrong[3] ^= 0x55;
    uwrite(0x0005c7d0U + sb_slide, wrong, 8);
    uread(0x367fb298U, snap, 8);
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    rc = i9100_lockbar_layout_bootstrap(&sb_proc, 0x20001000, 16);
    CHECK("origbytes-mismatch rejected", i9100_lockbar_layout_diag[1] == 3);
    CHECK("origbytes-mismatch failstep5", i9100_lockbar_layout_diag[8] == 5);
    uread(0x367fb298U, snap2, 8);
    CHECK("origbytes memory untouched", !memcmp(snap, snap2, 8));
    CHECK("origbytes no trampoline", !tramp_allocated);

    /* ---- scenario 4: partial failure rollback -------------------------- */
    reset_all();
    /* fail the copyout that patches site 2: copyout calls happen in order
     * trampoline-page(#1) then site1(#2), site2(#3), site3(#4) */
    copyout_fail_at = 3;
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    rc = i9100_lockbar_layout_bootstrap(&sb_proc, 0x20001000, 16);
    CHECK("partial rc!=0 path", i9100_lockbar_layout_diag[1] == 3);
    CHECK("partial failstep 14", i9100_lockbar_layout_diag[8] == 14);
    /* site1 must have been rolled back to the original bytes */
    uread(0x367fb298U, snap2, 8);
    CHECK("rollback site1 restored", !memcmp(snap2, i9100_lockbar_orig1, 8));
    /* trampoline allocation removed because everything was rolled back */
    CHECK("rollback trampoline removed", tramp_removed == 1);
    /* rollback error counter clean since restore succeeded */
    CHECK("rollback no error", i9100_lockbar_layout_diag[9] == 0);

    /* ---- scenario 5: wrong process rejected entirely ------------------- */
    reset_all();
    struct proc other = sb_proc;
    strcpy(other.p_comm, "backboardd");
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    rc = i9100_lockbar_layout_bootstrap(&other, 0x20001000, 16);
    CHECK("non-SpringBoard ignored", rc == 0 && i9100_lockbar_layout_diag[1] == 0);
    uread(0x367fb298U, snap2, 8);
    CHECK("non-SpringBoard memory untouched", !memcmp(snap2, i9100_lockbar_orig1, 8));

    /* ---- scenario 6: TUI header discovered via dyld infoArray ---------- */
    reset_all();
    /* Simulate live Wave 11 condition: 0x367f4000 is all zeros, while
     * TelephonyUI's real Mach-O header lives at 0x367f5000 in infoArray. */
    uint8_t zero_hdr[64];
    memset(zero_hdr, 0, sizeof(zero_hdr));
    uwrite(0x367f4000U, zero_hdr, sizeof(zero_hdr));
    build_mach_header(0x367f5000U, i9100_lockbar_tui_uuid);
    static const char tui_path[] = "/System/Library/PrivateFrameworks/TelephonyUI.framework/TelephonyUI";
    uwrite(0x26000000U, tui_path, sizeof(tui_path));
    uint8_t info_arr[24];
    memset(info_arr, 0, sizeof(info_arr));
    put32le(info_arr + 0, header);      /* entry 0: SpringBoard */
    put32le(info_arr + 4, 0x26000800U); /* some other path */
    uwrite(0x26000800U, "/Applications/SpringBoard.app/SpringBoard", 42);
    put32le(info_arr + 12, 0x367f5000U);/* entry 1: TelephonyUI */
    put32le(info_arr + 16, 0x26000000U);
    uwrite(0x25001000U, info_arr, sizeof(info_arr));
    uint8_t dyld_info[84];
    memset(dyld_info, 0, sizeof(dyld_info));
    put32le(dyld_info + 0, 14);         /* version */
    put32le(dyld_info + 4, 2);          /* infoArrayCount */
    put32le(dyld_info + 8, 0x25001000U);/* infoArray */
    put32le(dyld_info + 80, 0);         /* dyld_slide */
    uwrite(0x25000000U, dyld_info, sizeof(dyld_info));
    i9100_lockbar_pending[0] = (uint32_t)sb_proc.p_pid;
    i9100_lockbar_pending[1] = (uint32_t)(uintptr_t)sb_proc.task;
    i9100_lockbar_pending[2] = header;
    i9100_lockbar_pending[3] = (uint32_t)sb_proc.p_idversion;
    rc = i9100_lockbar_layout_bootstrap(&sb_proc, 0x20001000, 16);
    CHECK("infoArray rc=0", rc == 0);
    CHECK("infoArray state ok", i9100_lockbar_layout_diag[1] == 2);
    CHECK("infoArray tui_header recorded", i9100_lockbar_layout_diag[11] == 0x367f5000U);
    CHECK("infoArray mode=2", i9100_lockbar_layout_diag[13] == 2);
    CHECK("infoArray installed", i9100_lockbar_layout_diag[10] == 1);

    printf(failures ? "INSTALLER-FAIL %d\n" : "INSTALLER-PASS ALL\n", failures);
    return failures ? 1 : 0;
}
