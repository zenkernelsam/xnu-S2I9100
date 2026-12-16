/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_LOCKBAR_LAYOUT_H
#define I9100_LOCKBAR_LAYOUT_H
#include <stdint.h>
#include <string.h>

/* Stage 10M: Three-site coordinated lockbar layout staged patch for GT-I9100
 * on the 360x600 canvas (i9100uicanvas=360 && i9100hidabi=6 && i9100lockbar=1).
 * Eliminates the measured -1pt overlap between well [40,22,232,52] (end 272)
 * and camera [271,22,30,52] while keeping 320pt and iPad (256.0) untouched:
 *   - Site 1 (TelephonyUI TPBottomLockBar.defaultWellWidth @ 0x367fb298):
 *     Preserves self across UIDevice idiom check; Pad -> 256.0; nil/<=320 ->
 *     280.0; >320 -> barWidth - 40.0 (360 -> 320.0).
 *   - Site 2 (SpringBoard SBAwayView._updateLockBarLabelByClearingFirst: @
 *     0x0005c7d0): Calls [lockBar defaultWellWidth] - 48.0 (320 -> 232.0,
 *     360 -> 272.0) before setKnobWellWidth:, preserving call order.
 *   - Site 3 (SpringBoard SBAwayLockBar.setShowsCameraGrabber: @ 0x000e072e):
 *     Runs AFTER [self bounds] fills [sp+0x10]; when fp!=0 && barWidth>320,
 *     writes cameraX = barWidth - cameraWidth - 19.0 (360 -> 311.0) to
 *     [sp+0x20], then replays the 3 original VFP/NEON instructions (12B).
 * Strict verification: checks both SpringBoard and TelephonyUI LC_UUIDs and
 * exact original machine code at all 3 sites; atomic rollback on any failure;
 * zero static subclass ivar offsets (respects +36 runtime ivar shift); zero
 * kernel-mode Objective-C calls. */

#define I9100_LOCKBAR_SITE1_OFF 0x000U
#define I9100_LOCKBAR_SITE2_OFF 0x100U
#define I9100_LOCKBAR_SITE3_OFF 0x200U

static const uint8_t i9100_lockbar_sb_uuid[16]={
 0xbd,0x1d,0x77,0xd1,0x54,0xef,0x3d,0xff,0xbb,0x53,0xd8,0x93,0x37,0xc8,0xa0,0x8f};
static const uint8_t i9100_lockbar_tui_uuid[16]={
 0xf4,0x94,0x4c,0x45,0xb7,0x90,0x38,0x2e,0xa4,0x4b,0x08,0xf0,0x88,0xb2,0x7d,0x6f};

static const uint8_t i9100_lockbar_orig1[8]={
 0x80,0xb5,0x41,0xf2,0x6c,0x01,0x6f,0x46};
static const uint8_t i9100_lockbar_orig2[8]={
 0x01,0x68,0x28,0x46,0xb7,0xf1,0x26,0xeb};
static const uint8_t i9100_lockbar_orig3[12]={
 0x9d,0xed,0x0b,0x1a,0xc6,0xef,0x10,0x0f,0x60,0xef,0x01,0x1d};

static inline void i9100_lockbar_put32(uint8_t *buf,unsigned off,uint32_t v)
{
 memcpy(buf+off,&v,4);
}

static inline void i9100_lockbar_layout_build_page(uint8_t *page,
    uint32_t sb_slide,uint32_t dyld_slide)
{
    static const uint8_t site1[136]={
        0xb0,0xb5,0x6f,0x46,0x84,0xb0,0x04,0x46,0x15,0x48,0x00,0x68,0x15,0x49,0x09,0x68,
        0x17,0x4b,0x98,0x47,0x14,0x49,0x09,0x68,0x15,0x4b,0x98,0x47,0x01,0x28,0x19,0xd0,
        0x00,0x2c,0x19,0xd0,0x68,0x46,0x21,0x46,0x10,0x4a,0x12,0x68,0x11,0x4b,0x98,0x47,
        0x9d,0xed,0x02,0x0a,0x10,0x48,0x00,0xee,0x90,0x0a,0xb4,0xee,0x60,0x0a,0xf1,0xee,
        0x10,0xfa,0x09,0xdd,0x0d,0x48,0x00,0xee,0x90,0x0a,0x30,0xee,0x60,0x0a,0x10,0xee,
        0x10,0x0a,0x02,0xe0,0x0a,0x48,0x00,0xe0,0x0a,0x48,0x04,0xb0,0xb0,0xbd,0x00,0xbf,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    };
    static const uint8_t site2[72]={
        0xd0,0xb5,0x04,0x46,0x00,0x2d,0x0d,0xd0,0x28,0x46,0x0c,0x49,0x09,0x68,0x0c,0x4b,
        0x98,0x47,0x00,0xee,0x10,0x0a,0x0b,0x48,0x00,0xee,0x90,0x0a,0x30,0xee,0x60,0x0a,
        0x10,0xee,0x10,0x2a,0x21,0x68,0x28,0x46,0x05,0x4b,0x98,0x47,0xdd,0xf8,0x0c,0xe0,
        0xd0,0xbc,0x01,0xb0,0xdf,0xf8,0x00,0xf0,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    };
    static const uint8_t site3[80]={
        0x03,0xb4,0xbb,0xf1,0x00,0x0f,0x14,0xd0,0x9d,0xed,0x08,0x1a,0x0e,0x48,0x01,0xee,
        0x90,0x0a,0xb4,0xee,0x61,0x1a,0xf1,0xee,0x10,0xfa,0x0a,0xdd,0xdd,0xed,0x0c,0x1a,
        0x31,0xee,0x61,0x1a,0x09,0x48,0x01,0xee,0x90,0x0a,0x31,0xee,0x61,0x1a,0x8d,0xed,
        0x0a,0x1a,0x03,0xbc,0x9d,0xed,0x0b,0x1a,0xc6,0xef,0x10,0x0f,0x60,0xef,0x01,0x1d,
        0xdf,0xf8,0x00,0xf0,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    };
    memset(page,0,4096);
    /* Site 1: TPBottomLockBar.defaultWellWidth */
    uint8_t *p1=page+I9100_LOCKBAR_SITE1_OFF;
    memcpy(p1,site1,sizeof(site1));
    i9100_lockbar_put32(p1,96,0x3a98ca7cU+dyld_slide);   /* UIDevice class slot */
    i9100_lockbar_put32(p1,100,0x3a98c31cU+dyld_slide);  /* @selector(currentDevice) */
    i9100_lockbar_put32(p1,104,0x3a98c320U+dyld_slide);  /* @selector(userInterfaceIdiom) */
    i9100_lockbar_put32(p1,108,0x3a98c244U+dyld_slide);  /* @selector(bounds) */
    i9100_lockbar_put32(p1,112,0x3680ac28U+dyld_slide);  /* TelephonyUI objc_msgSend stub */
    i9100_lockbar_put32(p1,116,0x3680ac58U+dyld_slide);  /* TelephonyUI objc_msgSend_stret stub */
    i9100_lockbar_put32(p1,120,0x43a00000U);             /* 320.0f */
    i9100_lockbar_put32(p1,124,0x42200000U);             /* 40.0f */
    i9100_lockbar_put32(p1,128,0x43800000U);             /* 256.0f (Pad) */
    i9100_lockbar_put32(p1,132,0x438c0000U);             /* 280.0f (Phone 320pt) */

    /* Site 2: SBAwayView._updateLockBarLabelByClearingFirst: @ 0x0005c7d0 */
    uint8_t *p2=page+I9100_LOCKBAR_SITE2_OFF;
    memcpy(p2,site2,sizeof(site2));
    i9100_lockbar_put32(p2,56,(0x0005c7d8U+sb_slide)|1U);/* Thumb return address */
    i9100_lockbar_put32(p2,60,0x3a98c544U+dyld_slide);   /* @selector(defaultWellWidth) */
    i9100_lockbar_put32(p2,64,0x00213e24U+sb_slide);     /* SpringBoard objc_msgSend stub */
    i9100_lockbar_put32(p2,68,0x42400000U);              /* 48.0f */

    /* Site 3: SBAwayLockBar.setShowsCameraGrabber: @ 0x000e072e */
    uint8_t *p3=page+I9100_LOCKBAR_SITE3_OFF;
    memcpy(p3,site3,sizeof(site3));
    i9100_lockbar_put32(p3,68,(0x000e073aU+sb_slide)|1U);/* Thumb return address */
    i9100_lockbar_put32(p3,72,0x43a00000U);              /* 320.0f */
    i9100_lockbar_put32(p3,76,0x41980000U);              /* 19.0f */
}

#ifdef KERNEL
#include <vm/vm_map.h>
#include <machine/machine_routines.h>
#include <libkern/OSAtomic.h>
#include <mach/task.h>

/* Diagnostic counters: [0]=schema(1), [1]=state(0=idle,1=installing,2=ok,3=failed),
 * [2]=pid, [3]=header, [4]=trampoline, [5]=dyld_slide, [6]=sb_slide,
 * [7]=kern_return, [8]=fail_step, [9]=rollback_err, [10]=installed_count,
 * [11]=tui_header, [12]=dyld_image_count, [13]=tui_locate_mode, [14]=sb_uuid_ok,
 * [15]=nc_linen_patch_mask (bit0=0x136bbc, bit1=0x136f80, bit2=0x10ff22). */
volatile uint32_t i9100_lockbar_layout_diag[16]={1};
static uint32_t i9100_lockbar_pending[4];
static volatile UInt32 i9100_lockbar_guard;

static int i9100_lockbar_enabled(void)
{
    int canvas=0,abi=0,lockbar=1;
    (void)PE_parse_boot_argn("i9100lockbar",&lockbar,4);
    return PE_parse_boot_argn("i9100uicanvas",&canvas,4) &&
           (canvas==360 || canvas==720) &&
           PE_parse_boot_argn("i9100hidabi",&abi,4) && abi==6 &&
           lockbar==1;
}

static int i9100_lockbar_is_springboard(proc_t p)
{
    return p && !strcmp(p->p_comm,"SpringBoard") &&
           !memcmp(p->p_uuid,i9100_lockbar_sb_uuid,16);
}

static int i9100_lockbar_check_uuid(unsigned header,const uint8_t expected[16])
{
    uint32_t mh[7],lc[2];uint8_t uuid[16];
    if(copyin(header,mh,28) || mh[0]!=0xfeedfaceU || mh[1]!=12 ||
       mh[4]>128 || mh[5]<24 || mh[5]>0x4000)return 0;
    unsigned at=header+28,end=at+mh[5];
    for(unsigned n=0;n<mh[4];n++){
        if(at>end-8 || copyin(at,lc,8) || lc[1]<8 || lc[1]>end-at)return 0;
        if(lc[0]==27)return lc[1]==24 && !copyin(at+8,uuid,16) && !memcmp(uuid,expected,16);
        at+=lc[1];
    }
    return 0;
}

static unsigned i9100_lockbar_locate_tui(const uint32_t dyld[21],
    unsigned dyld_slide,volatile uint32_t *d)
{
    static const char tui_path[]="/System/Library/PrivateFrameworks/TelephonyUI.framework/TelephonyUI";
    unsigned guess=0x367f4000U+dyld_slide;
    d[11]=0;d[12]=dyld[1];d[13]=0;
    if(i9100_lockbar_check_uuid(guess,i9100_lockbar_tui_uuid)){
        d[11]=guess;d[13]=1;return guess;
    }
    if(!dyld[1] || dyld[1]>1024 || dyld[2]<4096 || dyld[2]>0x40000000U-dyld[1]*12U){
        d[13]=3;return 0;
    }
    for(unsigned idx=0;idx<dyld[1];idx++){
        uint32_t img[3];
        if(copyin(dyld[2]+idx*12U,img,sizeof(img))){d[13]=4;return 0;}
        if(img[0]<4096 || img[0]>0x3ff00000U || (img[0]&4095U) ||
           img[1]<4096 || img[1]>0x40000000U-sizeof(tui_path))continue;
        char actual[sizeof(tui_path)];
        if(copyin(img[1],actual,sizeof(actual)) || memcmp(actual,tui_path,sizeof(tui_path)))continue;
        d[11]=img[0];
        if(i9100_lockbar_check_uuid(img[0],i9100_lockbar_tui_uuid)){d[13]=2;return img[0];}
        d[13]=5;return 0;
    }
    d[13]=6;return 0;
}

static void i9100_lockbar_layout_record(proc_t p,user_addr_t header)
{
    if(!i9100_lockbar_is_springboard(p) || !i9100_lockbar_enabled() ||
       !p->task || header<4096 || header>0x3ff00000U || (header&4095U))return;
    if(!OSCompareAndSwap(0,1,&i9100_lockbar_guard))return;
    i9100_lockbar_pending[0]=(uint32_t)p->p_pid;
    i9100_lockbar_pending[1]=(uint32_t)(uintptr_t)p->task;
    i9100_lockbar_pending[2]=(uint32_t)header;
    i9100_lockbar_pending[3]=(uint32_t)p->p_idversion;
    OSMemoryBarrier();
    i9100_lockbar_guard=0;
}

/* Wave 128H P1: Bypass _SBModifiedFullscreenImageNameForName(@"BulletinListLinen" /
 * @"FolderSwitcherBG") on 600pt GT-I9100 canvas so stock @2x linen assets load
 * instead of failing on missing -600h@2x.png. Strictly verified, non-fatal. */
static void i9100_nc_linen_patch_sites(vm_map_t map,unsigned sb_slide,volatile uint32_t *d)
{
    static const unsigned vas[3]={0x00136bbcU,0x00136f80U,0x0010ff22U};
    static const uint8_t orig[3][4]={
        {0xdd,0xf0,0xac,0xe8}, /* +[SBBulletinListView linen]: blx 0x213d18 */
        {0xdc,0xf0,0xca,0xee}, /* -[SBBulletinListView initWithFrame:delegate:]: blx 0x213d18 */
        {0x03,0xf1,0xfa,0xee}  /* +[SBLinenView _generateStripsIfNecessary]: blx 0x213d18 */
    };
    static const uint8_t nop4[4]={0x00,0xbf,0x00,0xbf}; /* nop; nop */
    unsigned mask=0;
    for(unsigned i=0;i<3;i++){
        unsigned va=vas[i]+sb_slide;
        unsigned pg=va&~4095U;
        uint8_t cur[4];
        if(copyin(va,cur,4) || memcmp(cur,orig[i],4))continue;
        if(vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE)!=KERN_SUCCESS)
            continue;
        int werr=copyout(nop4,va,4);
        flush_dcache(va,4,FALSE);
        invalidate_icache(va,4,FALSE);
        kern_return_t rkr=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
        if(!werr && rkr==KERN_SUCCESS)mask|=(1U<<i);
    }
    d[15]=mask;
}

int i9100_lockbar_layout_bootstrap(proc_t p,unsigned pc,unsigned cpsr)
{
    if(!i9100_lockbar_is_springboard(p) || !i9100_lockbar_enabled() ||
       !p->task || current_task()!=p->task || current_map()!=get_task_map(p->task) ||
       get_task_numacts(p->task)!=1 || ml_at_interrupt_context() ||
       !ml_get_interrupts_enabled() || get_preemption_level()!=0)return 0;
    if(!OSCompareAndSwap(0,1,&i9100_lockbar_guard))return 0;
    if(i9100_lockbar_pending[0]!=(uint32_t)p->p_pid ||
       i9100_lockbar_pending[1]!=(uint32_t)(uintptr_t)p->task ||
       i9100_lockbar_pending[3]!=(uint32_t)p->p_idversion){
        i9100_lockbar_guard=0;return 0;
    }
    unsigned header=i9100_lockbar_pending[2];
    memset(i9100_lockbar_pending,0,sizeof(i9100_lockbar_pending));
    volatile uint32_t *d=i9100_lockbar_layout_diag;
    d[1]=1;d[2]=(uint32_t)p->p_pid;d[3]=header;d[7]=d[8]=d[9]=d[11]=d[12]=d[13]=d[14]=d[15]=0;
    vm_map_t map=current_map();
    vm_map_offset_t address=4096;
    uint32_t dyld[21];
    task_dyld_info_data_t info={0};
    mach_msg_type_number_t count=TASK_DYLD_INFO_COUNT;
    int allocated=0,error=0;
    unsigned touched=0;
    unsigned sites[3]={0,0,0},sizes[3]={8,8,12};
    uint8_t original[3][12];
    uint8_t *tramp=NULL;
    if(pc<4096 || pc>=0x40000000U || (cpsr&31U)!=16 || header<0x1000U){d[8]=1;goto failed;}
    if(task_info(current_task(),TASK_DYLD_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS ||
       count!=TASK_DYLD_INFO_COUNT || info.all_image_info_format!=TASK_DYLD_ALL_IMAGE_INFO_32 ||
       info.all_image_info_addr<4096 || info.all_image_info_addr>0x3fffffacU ||
       info.all_image_info_size<84 || copyin(info.all_image_info_addr,dyld,84) ||
       dyld[0]<12 || dyld[0]>15){d[8]=2;goto failed;}
    unsigned dyld_slide=dyld[20];
    unsigned sb_slide=header-0x1000U;
    if((dyld_slide&4095U) || dyld_slide>0x0375b000U || (sb_slide&4095U)){d[8]=3;goto failed;}
    d[5]=dyld_slide;d[6]=sb_slide;
    if(!i9100_lockbar_check_uuid(header,i9100_lockbar_sb_uuid)){d[8]=4;goto failed;}
    d[14]=1;
    unsigned tui_header=i9100_lockbar_locate_tui(dyld,dyld_slide,d);
    if(!tui_header){d[8]=4;goto failed;}
    sites[0]=0x367fb298U+dyld_slide;
    sites[1]=0x0005c7d0U+sb_slide;
    sites[2]=0x000e072eU+sb_slide;
    if(copyin(sites[0],original[0],8) || memcmp(original[0],i9100_lockbar_orig1,8) ||
       copyin(sites[1],original[1],8) || memcmp(original[1],i9100_lockbar_orig2,8) ||
       copyin(sites[2],original[2],12) || memcmp(original[2],i9100_lockbar_orig3,12)){
        d[8]=5;goto failed;
    }
    kern_return_t kr=vm_map_enter(map,&address,4096,0,VM_FLAGS_ANYWHERE,VM_OBJECT_NULL,0,FALSE,
        VM_PROT_READ|VM_PROT_WRITE,VM_PROT_ALL,VM_INHERIT_COPY);
    d[7]=kr;
    if(kr!=KERN_SUCCESS || address<4096 || address>0x3ffff000U){d[8]=6;goto failed;}
    allocated=1;d[4]=(uint32_t)address;
    tramp=(uint8_t *)kalloc(4096);
    if(!tramp){d[8]=7;goto failed;}
    i9100_lockbar_layout_build_page(tramp,sb_slide,dyld_slide);
    if(copyout(tramp,address,4096)){d[8]=8;goto failed;}
    kfree(tramp,4096);tramp=NULL;
    flush_dcache(address,4096,FALSE);invalidate_icache(address,4096,FALSE);
    kr=vm_map_protect(map,address,address+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
    d[7]=kr;if(kr!=KERN_SUCCESS){d[8]=9;goto failed;}
    for(unsigned n=0;n<3;n++){
        unsigned pg=sites[n]&~4095U;
        kr=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
        d[7]=kr;if(kr!=KERN_SUCCESS){d[8]=10+n;goto failed;}
        uint8_t branch[12];
        if(n<2){
            uint32_t b2[2]={0xf000f8dfU,(uint32_t)address+(n?I9100_LOCKBAR_SITE2_OFF:I9100_LOCKBAR_SITE1_OFF)+1U};
            memcpy(branch,b2,8);
        }else{
            /* Site 3 (0xe072e) is 2-byte aligned: pad 2B NOP so LDR.W PC,[PC,#0] sits at 4-byte aligned 0xe0730. */
            uint16_t nop=0xbf00U;
            uint32_t b2[2]={0xf000f8dfU,(uint32_t)address+I9100_LOCKBAR_SITE3_OFF+1U};
            memcpy(branch,&nop,2);memcpy(branch+2,b2,8);memcpy(branch+10,&nop,2);
        }
        touched|=1U<<n;
        if(copyout(branch,sites[n],sizes[n])){d[8]=13+n;goto failed;}
        flush_dcache(sites[n],sizes[n],FALSE);invalidate_icache(sites[n],sizes[n],FALSE);
        kr=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
        d[7]=kr;if(kr!=KERN_SUCCESS){d[8]=16+n;goto failed;}
    }
    i9100_nc_linen_patch_sites(map,sb_slide,d);
    i9100_ui_density_sync_current();
    d[10]++;OSMemoryBarrier();d[1]=2;i9100_lockbar_guard=0;return 0;
failed:
    if(tramp)kfree(tramp,4096);
    for(unsigned n=0;n<3;n++)if(touched&(1U<<n)){
        unsigned pg=sites[n]&~4095U;
        kern_return_t restore=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
        if(restore==KERN_SUCCESS)restore=copyout(original[n],sites[n],sizes[n]);
        if(restore==KERN_SUCCESS)touched&=~(1U<<n);
        flush_dcache(sites[n],sizes[n],FALSE);invalidate_icache(sites[n],sizes[n],FALSE);
        kern_return_t prot=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
        if(restore!=KERN_SUCCESS || prot!=KERN_SUCCESS){d[9]=restore?restore:prot;error=EIO;}
    }
    i9100_ui_density_sync_current();
    if(allocated && !touched)vm_map_remove(map,address,address+4096,0);
    OSMemoryBarrier();d[1]=3;i9100_lockbar_guard=0;return error;
}
#endif /* KERNEL */
#endif
