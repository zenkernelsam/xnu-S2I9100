#ifndef I9100_SETUP_NATIVE_LAYOUT_H
#define I9100_SETUP_NATIVE_LAYOUT_H
#include <libkern/OSAtomic.h>

/* Platform preference for original iOS6 applications on the S2's native panel.
 * Change the launch input before it reaches UIKit, not UIKit flags/geometry.
 * Index: schema, matched, classic entries, changed, missing, already native,
 * other value, invalid workspace, duplicate keys. Default is disabled. */
volatile uint32_t i9100_setup_native_layout_diag[16]={1};
static void i9100_setup_native_count(unsigned field)
{
    volatile UInt32 *value=&i9100_setup_native_layout_diag[field];
    UInt32 old;
    do { old=*value; if(old==UINT32_MAX)return; }
    while(!OSCompareAndSwap(old,old+1,value));
}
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
     * SpringBoard is strictly excluded. Non-Setup apps require 360x600 canvas. */
    static const struct i9100_native_layout_entry allowlist[]={
        {"Setup",5,0,{0x58,0x0d,0xfd,0x1e,0xdb,0xd5,0x3d,0x33,
                      0x84,0x4b,0xca,0x66,0x35,0xc0,0xb3,0xcd}},
        {"Preferences",11,1,{0x6e,0x85,0xe1,0x69,0x5d,0xae,0x3b,0x05,
                             0xaf,0x77,0xdd,0x6d,0x68,0xc0,0x88,0x99}},
        {"MobileNotes",11,1,{0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,
                             0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d}},
        {"Calculator",10,1,{0x71,0xfc,0xdc,0x28,0x91,0xd4,0x3c,0x98,
                            0xb5,0xe6,0xcf,0x9c,0xce,0x04,0x76,0xd5}},
        {"MobileCal",9,1,{0xa6,0x2f,0xb3,0xb9,0x7a,0xd5,0x38,0x46,
                          0x85,0xd1,0xc4,0x52,0x09,0x42,0x09,0x8e}},
    };
    int enabled=0,abi=0;
    if(!imgp || !uuid || pointer_size!=4 ||
       !PE_parse_boot_argn("i9100setupnative",&enabled,4) || enabled!=1 ||
       !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6 ||
       !imgp->ip_ndp || !imgp->ip_ndp->ni_cnd.cn_nameptr)return;

    const struct componentname *component=&imgp->ip_ndp->ni_cnd;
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
        int canvas=0;
        if(!PE_parse_boot_argn("i9100uicanvas",&canvas,4) || canvas!=360)return;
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
#endif
