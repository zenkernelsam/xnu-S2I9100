#ifndef I9100_ICON_ASSETS_H
#define I9100_ICON_ASSETS_H

/* The original iOS6 default-icon path tries scale-1 names. This rootfs
 * contains only @2x assets for bundles without an explicit icon file list.
 * Select their resource scale without changing the display's point scale. */
volatile uint32_t i9100_icon_assets_diag[2][12];
static void i9100_icon_assets_prepare(proc_t p,unsigned syscall,const arm_saved_state_t *state)
{
    static const uint8_t process_uuid[2][16]={
        {0x56,0x62,0x68,0xcf,0x71,0x7b,0x33,0x5e,0x98,0xdd,0xba,0x10,0xca,0x93,0x15,0xab},
        {0xbd,0x1d,0x77,0xd1,0x54,0xef,0x3d,0xff,0xbb,0x53,0xd8,0x93,0x37,0xc8,0xa0,0x8f}};
    static const uint8_t icon_uuid[16]={0x36,0x28,0x6c,0x22,0xba,0xc9,0x3c,0x6f,
        0xa6,0x8c,0xa9,0xfe,0x3d,0x73,0x91,0x85};
    static const uint32_t sites[2]={0x354ddf2aU,0x354ddf4eU};
    static const uint8_t original[2][8]={
        {0xb9,0x68,0x82,0x46,0x00,0x91,0x42,0xf2},
        {0xb8,0x68,0x5b,0x46,0x58,0xf8,0x04,0x1c}};
    static const uint16_t replacement[2]={0x2102U,0x2002U};
    int canvas=0,abi=0;
    if(syscall!=372 || !p || !p->task || (state->cpsr&31U)!=16U ||
       ml_at_interrupt_context() || !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
       get_task_numacts(p->task)!=1 ||
       !PE_parse_boot_argn("i9100uicanvas",&canvas,4) || canvas!=360 ||
       !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6)return;
    unsigned role;
    if(!strcmp(p->p_comm,"lsd"))role=0;
    else if(!strcmp(p->p_comm,"SpringBoard"))role=1;
    else return;
    if(memcmp(p->p_uuid,process_uuid[role],16))return;
    volatile uint32_t *diag=i9100_icon_assets_diag[role];
    unsigned status=diag[0];
    if(status==1 || (diag[1]==(uint32_t)p->p_pid && diag[2]==(uint32_t)(uintptr_t)p->task))return;
    uint32_t slide=(state->pc&~1U)-0x392cdc34U;
    if((slide&4095U) || slide>0x40000000U-0x3c8a5000U)return;
    uint32_t base=0x354da000U+slide,header[7],cmd[2];
    if(copyin(base,header,sizeof(header)) || header[0]!=0xfeedfaceU || header[1]!=12 ||
       header[4]>64 || header[5]<24 || header[5]>4096-28)return;
    uint32_t at=base+28,end=at+header[5];unsigned matched=0;
    for(unsigned n=0;n<header[4] && at<=end-8;n++){
        if(copyin(at,cmd,sizeof(cmd)) || cmd[1]<8 || cmd[1]>end-at)return;
        if(cmd[0]==27 && cmd[1]==24){
            uint8_t uuid[16];
            if(copyin(at+8,uuid,16) || memcmp(uuid,icon_uuid,16))return;
            matched=1;break;
        }
        at+=cmd[1];
    }
    if(!matched)return;
    uint8_t bytes[2][8];
    for(unsigned n=0;n<2;n++)
        if(copyin(sites[n]+slide,bytes[n],8) || memcmp(bytes[n],original[n],8))return;
    if(!OSCompareAndSwap(status,1U,&diag[0]))return;
    diag[1]=p->p_pid;diag[2]=(uint32_t)(uintptr_t)p->task;diag[3]=slide;
    diag[4]=diag[5]=diag[6]=diag[7]=0;
    vm_map_t map=current_map();uint32_t page=(sites[0]+slide)&~4095U;
    kern_return_t result=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
    diag[4]=result;
    if(result!=KERN_SUCCESS)goto failed;
    unsigned touched=0;
    for(unsigned n=0;n<2;n++){
        touched=n+1;
        diag[5]=copyout(&replacement[n],sites[n]+slide,2);
        if(diag[5]){
            for(unsigned k=0;k<touched;k++)
                if(copyout(bytes[k],sites[k]+slide,2))diag[7]=1;
            break;
        }
    }
    flush_dcache(page,4096,FALSE);invalidate_icache(page,4096,FALSE);
    result=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
    diag[6]=result;
    if(!diag[5] && result==KERN_SUCCESS){OSMemoryBarrier();diag[0]=2;return;}
failed:
    OSMemoryBarrier();diag[0]=3;
    /* Partial code/protection failures cannot resume a modified executable. */
    if(diag[7] || diag[6])psignal(p,SIGKILL);
}
#endif
