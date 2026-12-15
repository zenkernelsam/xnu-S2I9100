#ifndef I9100_SETUP_NATIVE_LAYOUT_H
#define I9100_SETUP_NATIVE_LAYOUT_H
#include <libkern/OSAtomic.h>

/* Platform preference for original iOS6 applications on the S2's native panel.
 * Change the launch input before it reaches UIKit, not UIKit flags/geometry.
 * Index: schema, matched, classic entries, changed, missing, already native,
 * other value, invalid workspace, duplicate keys, classic_patched,
 * classic_already, classic_sig_mismatch, classic_err. Default is disabled. */
#ifdef I9100_SETUP_NATIVE_LAYOUT_EXTERN
extern volatile uint32_t i9100_setup_native_layout_diag[16];
#else
volatile uint32_t i9100_setup_native_layout_diag[16]={1};
#endif
static void i9100_setup_native_count(unsigned field)
{
    volatile UInt32 *value=&i9100_setup_native_layout_diag[field];
    UInt32 old;
    do { old=*value; if(old==UINT32_MAX)return; }
    while(!OSCompareAndSwap(old,old+1,value));
}
static int i9100_setup_native_canvas_ok(void)
{
    int canvas=0,c320=0;
    if(PE_parse_boot_argn("i9100uicanvas",&canvas,4) &&
       (canvas==360 || canvas==720 || canvas==640 || canvas==320))return 1;
    if(PE_parse_boot_argn("i9100canvas320",&c320,4) && c320==1)return 1;
    return 0;
}
/* Wave 35A-1: Pure verification/patch logic for UIKit -[UIApplication _isClassic]
 * at 0x32f427dc + slide (Thumb-2 original prologue -> movs r0, #0; bx lr).
 * Returns: 1=patched, 2=already_patched, -1=sig_mismatch, -2=io_error. */
struct i9100_classic_patch_io {
    void *cookie;
    int (*read)(void *,uint32_t,void *,unsigned);
    int (*write4)(void *,uint32_t,const void *);
};
static int i9100_classic_patch_verify_and_apply(uint32_t site,
    const struct i9100_classic_patch_io *io)
{
    static const uint8_t expected[8]={0x4d,0xf2,0xec,0x31,0xc0,0xf2,0x8a,0x61};
    static const uint16_t patch_insns[2]={0x2000U,0x4770U}; /* movs r0, #0; bx lr */
    uint8_t cur[8];
    if(!io || !io->read || !io->write4 || site<4096U || site>0x3ffffff8U || (site&1U))
        return -2;
    if(io->read(io->cookie,site,cur,sizeof(cur)))return -2;
    if(!memcmp(cur,patch_insns,sizeof(patch_insns)))return 2;
    if(memcmp(cur,expected,sizeof(expected)))return -1;
    if(io->write4(io->cookie,site,patch_insns))return -2;
    return 1;
}
#ifndef I9100_SETUP_NATIVE_CLASSIC_PATCH
static void i9100_setup_native_layout(struct image_params *imgp,
    const uint8_t *uuid,unsigned pointer_size)
{
    struct i9100_native_layout_entry {
        const char *name;
        uint8_t name_len;
        uint8_t require_360;
        uint8_t uuid[16];
    };
    /* Dual-factor allowlist (basename + exact 16B Mach-O LC_UUID).
     * SpringBoard is strictly excluded. Non-Setup apps require 360x600 canvas.
     * Wave 12 (post-Wave 11 live F3/F4): Calculator (left-shifted 320pt keypad)
     * removed until a dedicated keypad layout patch exists.
     * Wave 15: MobileCal restored alongside i9100_cal_artwork.h (F3 bar fix).
     * Wave 17 (Stage 17C-1): MobileSafari and Contacts~iphone added at 360pt. */
    static const struct i9100_native_layout_entry allowlist[]={
        {"Setup",5,0,{0x58,0x0d,0xfd,0x1e,0xdb,0xd5,0x3d,0x33,
                      0x84,0x4b,0xca,0x66,0x35,0xc0,0xb3,0xcd}},
        {"Preferences",11,1,{0x6e,0x85,0xe1,0x69,0x5d,0xae,0x3b,0x05,
                             0xaf,0x77,0xdd,0x6d,0x68,0xc0,0x88,0x99}},
        {"MobileNotes",11,1,{0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,
                             0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d}},
        {"MobileCal",9,1,{0xa6,0x2f,0xb3,0xb9,0x7a,0xd5,0x38,0x46,
                          0x85,0xd1,0xc4,0x52,0x09,0x42,0x09,0x8e}},
        {"MobileSafari",12,1,{0xf8,0x7c,0xb6,0x7c,0xb8,0xce,0x3a,0xb7,
                              0x88,0xa6,0x11,0x10,0xa5,0xfe,0x90,0x92}},
        {"Contacts~iphone",15,1,{0x9c,0xfe,0x62,0x0f,0xf0,0xf0,0x35,0x34,
                                 0xa3,0x89,0xe5,0xde,0xb2,0x86,0x68,0x00}},
    };
    int enabled=0,abi=0;
    if(!imgp || !uuid || pointer_size!=4 ||
       !PE_parse_boot_argn("i9100setupnative",&enabled,4) || (enabled!=1 && enabled!=2) ||
       !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6 ||
       !imgp->ip_ndp || !imgp->ip_ndp->ni_cnd.cn_nameptr)return;

    const struct componentname *component=&imgp->ip_ndp->ni_cnd;
    if(enabled==1){
        const struct i9100_native_layout_entry *matched=NULL;
        for(unsigned i=0;i<sizeof(allowlist)/sizeof(allowlist[0]);i++){
            if(component->cn_namelen==allowlist[i].name_len &&
               !memcmp(component->cn_nameptr,allowlist[i].name,allowlist[i].name_len) &&
               !memcmp(uuid,allowlist[i].uuid,sizeof(allowlist[i].uuid))){
                matched=&allowlist[i];break;
            }
        }
        if(!matched)return;
        if(matched->require_360){
            if(!i9100_setup_native_canvas_ok())return;
        }
    } else {
        static const struct {
            const char *name;
            uint8_t name_len;
        } denylist[]={
            {"SpringBoard",11},
            {"backboardd",10},
            {"Calculator",10},
            {"MobilePhone",11},
            {"MobilePhone~iphone",18},
            {"MobileNotes",11},
            {"Reminders",9},
        };
        if(!i9100_setup_native_canvas_ok())return;
        for(unsigned i=0;i<sizeof(denylist)/sizeof(denylist[0]);i++){
            if(component->cn_namelen==denylist[i].name_len &&
               !memcmp(component->cn_nameptr,denylist[i].name,denylist[i].name_len))return;
        }
    }
    i9100_setup_native_count(1);
    if(!imgp->ip_strings || !imgp->ip_endargv || !imgp->ip_endenvv || !imgp->ip_strendp ||
       imgp->ip_envc<0 || imgp->ip_envc>256 ||
       imgp->ip_endargv<imgp->ip_strings || imgp->ip_endenvv<imgp->ip_endargv ||
       imgp->ip_endenvv>imgp->ip_strendp){i9100_setup_native_count(7);return;}
    char *cursor=imgp->ip_endargv,*end=imgp->ip_endenvv,*entry=NULL;
    unsigned count=0;size_t entry_length=0;
    /* Validate the entire vector before editing any byte. Duplicate keys or
     * malformed input keep the original process environment unchanged. */
    for(int n=0;n<imgp->ip_envc;n++){
        if(cursor>=end){i9100_setup_native_count(7);return;}
        char *zero=cursor;
        while(zero<end && *zero)zero++;
        if(zero==end){i9100_setup_native_count(7);return;}
        size_t length=(size_t)(zero-cursor);
        if(length>=8 && !memcmp(cursor,"CLASSIC=",8)){
            count++;entry=cursor;entry_length=length;i9100_setup_native_count(2);
        }
        cursor=zero+1;
    }
    if(count>1){i9100_setup_native_count(8);return;}
    if(!count){i9100_setup_native_count(4);return;}
    if(entry_length==9 && entry[8]=='0'){i9100_setup_native_count(5);return;}
    if(entry_length!=9 || entry[8]!='1'){i9100_setup_native_count(6);return;}
    entry[8]='0';i9100_setup_native_count(3);
}
#else
/* Per-task COW 4-byte patch of UIKit -[UIApplication _isClassic] (0x32f427dc + slide)
 * to `movs r0, #0; bx lr` (0x2000 0x4770) for all non-SpringBoard/backboardd apps
 * when i9100setupnative >= 2. Verifies UIKit Mach-O UUID and 8-byte original prologue. */
static int i9100_classic_match_uikit_uuid(uint32_t base)
{
    static const uint8_t uikit_uuid[16]={
        0xad,0x8b,0x3a,0xd2,0x3f,0x41,0x31,0x87,
        0xa1,0x78,0x17,0x9d,0xb3,0x9c,0xfa,0x6b};
    uint32_t mh[7],lc[2];uint8_t image_uuid[16];
    if(base<4096U || (base&4095U) || base>0x40000000U-0x4000U ||
       copyin(base,mh,28) || mh[0]!=0xfeedfaceU || mh[1]!=12 || mh[3]!=6 ||
       mh[4]>256 || mh[5]<24 || mh[5]>32768)return 0;
    unsigned at=base+28,end=at+mh[5];
    for(unsigned n=0;n<mh[4];n++){
        if(at>end-8 || copyin(at,lc,8) || lc[1]<8 || lc[1]>end-at)return 0;
        if(lc[0]==27 && lc[1]==24){
            if(copyin(at+8,image_uuid,16) || memcmp(image_uuid,uikit_uuid,16))return 0;
            return 1;
        }
        at+=lc[1];
    }
    return 0;
}
static int i9100_classic_kread(void *cookie,uint32_t addr,void *out,unsigned bytes)
{(void)cookie;return copyin((user_addr_t)addr,out,bytes);}
static int i9100_classic_kwrite4(void *cookie,uint32_t site,const void *in)
{
    vm_map_t map=(vm_map_t)cookie;
    uint32_t page=site&~4095U;
    kern_return_t kr=vm_map_protect(map,page,page+4096U,
        VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
    if(kr!=KERN_SUCCESS)return -1;
    int cerr=copyout(in,(user_addr_t)site,4);
    flush_dcache(site,4,FALSE);invalidate_icache(site,4,FALSE);
    kern_return_t kr2=vm_map_protect(map,page,page+4096U,
        VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
    return (cerr || kr2!=KERN_SUCCESS)?-1:0;
}
static int i9100_setup_native_disable_classic_prepare(proc_t p,unsigned pc,unsigned cpsr)
{
    int enabled=0,abi=0;
    if(!p || !p->task || (cpsr&31U)!=16 || pc<4096 || pc>=0x40000000U ||
       current_task()!=p->task || current_map()!=get_task_map(p->task) ||
       get_task_numacts(p->task)!=1 || ml_at_interrupt_context() ||
       !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
       !PE_parse_boot_argn("i9100setupnative",&enabled,4) || enabled<2 ||
       !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6 ||
       !i9100_setup_native_canvas_ok())return 0;
    if(!strcmp(p->p_comm,"SpringBoard") || !strcmp(p->p_comm,"backboardd") ||
       !strcmp(p->p_comm,"Calculator") || !strcmp(p->p_comm,"MobilePhone") ||
       !strcmp(p->p_comm,"MobileNotes") || !strcmp(p->p_comm,"Reminders"))return 0;
    task_dyld_info_data_t info={0};mach_msg_type_number_t count=TASK_DYLD_INFO_COUNT;
    uint32_t dyld[21];
    if(task_info(current_task(),TASK_DYLD_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS ||
       count!=TASK_DYLD_INFO_COUNT || info.all_image_info_format!=TASK_DYLD_ALL_IMAGE_INFO_32 ||
       info.all_image_info_addr<4096 || info.all_image_info_addr>0x3fffffacU ||
       info.all_image_info_size<84 || copyin(info.all_image_info_addr,dyld,84) ||
       dyld[0]<12 || dyld[0]>15 || (dyld[20]&4095U) || dyld[20]>0x0375b000U)return 0;
    uint32_t slide=dyld[20];
    if(!i9100_classic_match_uikit_uuid(0x32f2f000U+slide))return 0;
    const struct i9100_classic_patch_io io={current_map(),i9100_classic_kread,i9100_classic_kwrite4};
    int rc=i9100_classic_patch_verify_and_apply(0x32f427dcU+slide,&io);
    if(rc==1)i9100_setup_native_count(9);
    else if(rc==2)i9100_setup_native_count(10);
    else if(rc==-1)i9100_setup_native_count(11);
    else i9100_setup_native_count(12);
    return 0;
}
/* Wave 125E: Install the verified UIKit UIKBShape 320->360pt native geometry
 * helper (0x331ef448 & 0x33030af0) into SpringBoard (Spotlight) and all native
 * 360pt GUI apps so both UIKBKeyplaneView static key atlas and dynamic keys
 * render & hit-test at full 360pt (720px) width without touching UIView.transform. */
static void i9100_global_keyboard_shape_apply(uint32_t slide)
{
    const uint32_t sites[2]={0x331ef448U+slide,0x33030af0U+slide};
    static const uint8_t expected[2][8]={
        {0x20,0x46,0xbd,0xe8,0x00,0x0d,0xf0,0xbd},
        {0x02,0xb0,0xbd,0xe8,0x00,0x0d,0xf0,0xbd}
    };
    uint8_t original[2][8],geometry_code[326];
    vm_map_t map=current_map();vm_map_offset_t address=4096;
    for(unsigned role=0;role<2;role++){
        if(copyin(sites[role],original[role],8) ||
           memcmp(original[role],expected[role],8))return;
    }
    kern_return_t kr=vm_map_enter(map,&address,4096,0,VM_FLAGS_ANYWHERE,
        VM_OBJECT_NULL,0,FALSE,VM_PROT_READ|VM_PROT_WRITE,VM_PROT_ALL,VM_INHERIT_COPY);
    if(kr!=KERN_SUCCESS)return;
    if(address<4096 || address>0x3ffff000U){
        vm_map_remove(map,address,address+4096,0);
        return;
    }
    i9100_notes_keyboard_geometry_code(geometry_code);
    if(copyout(i9100_notes_keyboard_shape_code,address,sizeof(i9100_notes_keyboard_shape_code)) ||
       copyout(geometry_code,address+512U,sizeof(geometry_code))){
        vm_map_remove(map,address,address+4096,0);
        return;
    }
    flush_dcache(address,512U+sizeof(geometry_code),FALSE);
    invalidate_icache(address,512U+sizeof(geometry_code),FALSE);
    kr=vm_map_protect(map,address,address+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
    if(kr!=KERN_SUCCESS){
        vm_map_remove(map,address,address+4096,0);
        return;
    }
    unsigned touched=0;
    for(unsigned role=0;role<2;role++){
        uint32_t site=sites[role],page=site&~4095U;
        kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
        if(kr!=KERN_SUCCESS)goto rollback;
        uint32_t branch[2]={0xf000f8dfU,(uint32_t)address+512U*role+1U};
        touched|=1U<<role;
        if(copyout(branch,site,8))goto rollback;
        flush_dcache(site,8,FALSE);invalidate_icache(site,8,FALSE);
        kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
        if(kr!=KERN_SUCCESS)goto rollback;
    }
    i9100_setup_native_count(14);
    return;
rollback:
    for(unsigned role=0;role<2;role++){
        if(!(touched&(1U<<role)))continue;
        uint32_t site=sites[role],page=site&~4095U;
        if(vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE)==KERN_SUCCESS){
            (void)copyout(original[role],site,8);
            flush_dcache(site,8,FALSE);invalidate_icache(site,8,FALSE);
            (void)vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
        }
    }
    vm_map_remove(map,address,address+4096,0);
}
/* Wave 125B + 125D: Global 360pt (720px) full-width portrait soft keyboard for
 * SpringBoard (Spotlight) and all native 360pt GUI apps on i9100uicanvas=360/720.
 * Patches the 3 verified UIKit float literals (320.0f -> 360.0f) and installs the
 * verified affine transform helper (sx=1.125, tx=20) so keys fill the full width. */
static int i9100_global_keyboard_width_prepare(proc_t p,unsigned pc,unsigned cpsr)
{
    static const uint32_t kb_sites[3]={0x32fa98f8U,0x3302f748U,0x3303b6ccU};
    int canvas=0,abi=0;
    if(!p || !p->task || (cpsr&31U)!=16 || pc<4096 || pc>=0x40000000U ||
       current_task()!=p->task || current_map()!=get_task_map(p->task) ||
       get_task_numacts(p->task)!=1 || ml_at_interrupt_context() ||
       !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
       !PE_parse_boot_argn("i9100uicanvas",&canvas,4) || (canvas!=360 && canvas!=720) ||
       !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6)return 0;
    if(!strcmp(p->p_comm,"backboardd") || !strcmp(p->p_comm,"launchd") ||
       !strcmp(p->p_comm,"mediaserverd") || !strcmp(p->p_comm,"Calculator") ||
       !strcmp(p->p_comm,"MobilePhone") || !strcmp(p->p_comm,"MobileNotes") ||
       !strcmp(p->p_comm,"Reminders"))return 0;
    task_dyld_info_data_t info={0};mach_msg_type_number_t count=TASK_DYLD_INFO_COUNT;
    uint32_t dyld[21];
    if(task_info(current_task(),TASK_DYLD_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS ||
       count!=TASK_DYLD_INFO_COUNT || info.all_image_info_format!=TASK_DYLD_ALL_IMAGE_INFO_32 ||
       info.all_image_info_addr<4096 || info.all_image_info_addr>0x3fffffacU ||
       info.all_image_info_size<84 || copyin(info.all_image_info_addr,dyld,84) ||
       dyld[0]<12 || dyld[0]>15 || (dyld[20]&4095U) || dyld[20]>0x0375b000U)return 0;
    uint32_t slide=dyld[20];
    if(!i9100_classic_match_uikit_uuid(0x32f2f000U+slide))return 0;
    uint32_t cur[3],sites[3];unsigned already=0;
    for(unsigned n=0;n<3;n++){
        sites[n]=kb_sites[n]+slide;
        if(copyin(sites[n],&cur[n],4))return 0;
        if(cur[n]==0x43b40000U)already++;
        else if(cur[n]!=0x43a00000U)return 0;
    }
    if(already<3){
        const uint32_t val360=0x43b40000U,val320=0x43a00000U;
        unsigned touched=0;
        for(unsigned n=0;n<3;n++){
            if(cur[n]==val360)continue;
            if(i9100_classic_kwrite4(current_map(),sites[n],&val360)){
                for(unsigned r=0;r<3;r++)if(touched&(1U<<r))
                    (void)i9100_classic_kwrite4(current_map(),sites[r],&val320);
                return 0;
            }
            touched|=1U<<n;
        }
        i9100_setup_native_count(13);
    }
    i9100_global_keyboard_shape_apply(slide);
    return 0;
}
#endif
#endif
