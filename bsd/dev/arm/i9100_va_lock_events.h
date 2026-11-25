#ifndef I9100_VA_LOCK_EVENTS_H
#define I9100_VA_LOCK_EVENTS_H
#include "i9100_va_file_events.h"
static uint32_t i9100_va_locate(void);
/* Own single-threaded original plugin code only. Observe normal successful
 * base Lock, TryLock and normal Unlock before publishing/clearing the C++ owner.
 * Original instructions, result and synchronization remain unchanged. */
volatile uint32_t i9100_va_events_install[16]={1};
volatile uint32_t i9100_va_lock_events[4+64*64];
static volatile UInt32 i9100_va_events_guard;
static const uint8_t i9100_va_event_prefix[72]={
 0x2d,0xe9,0xff,0x5f,0xef,0xf3,0x00,0x8c,0x82,0xb0,0xcd,0xf8,0x00,0xc0,
 0x2d,0xed,0x20,0x0b,0x6d,0xed,0x20,0x0b,0x82,0xb0,0xf1,0xee,0x10,0xca,
 0xcd,0xf8,0x00,0xc0,0x01,0x20,0x4f,0xf0,0x14,0x0c,0x80,0xdf,0xdd,0xf8,
 0x00,0xc0,0xe1,0xee,0x10,0xca,0x02,0xb0,0xfd,0xec,0x20,0x0b,0xbd,0xec,
 0x20,0x0b,0xdd,0xf8,0x00,0xc0,0x02,0xb0,0x8c,0xf3,0x00,0x8c,0xbd,0xe8,
 0xff,0x5f};
static int i9100_va_event_branch(uint32_t site,uint32_t target,uint32_t *out)
{
 int32_t delta=(int32_t)(target-site-4U);
 if((delta&1) || delta<-(1<<24) || delta>=(1<<24))return 0;
 uint32_t bits=(uint32_t)delta,s=(bits>>24)&1,i1=(bits>>23)&1,i2=(bits>>22)&1;
 uint16_t lo=(uint16_t)(0xf000U|(s<<10)|((bits>>12)&0x3ffU));
 uint16_t hi=(uint16_t)(0x9000U|((! (i1^s))<<13)|((! (i2^s))<<11)|((bits>>1)&0x7ffU));
 *out=lo|((uint32_t)hi<<16);return 1;
}
static void i9100_va_events_prepare(proc_t p,uint32_t image)
{
 volatile uint32_t *d=i9100_va_events_install;
 unsigned threads=get_task_numacts(p->task);
 if(d[12]!=UINT32_MAX)d[12]++;
 d[13]=threads;if(!d[14])d[14]=threads;
 if(d[1]==2 || threads!=1 ||
    current_task()!=p->task || current_map()!=get_task_map(p->task))return;
 if(d[1]==3 && d[2]==(uint32_t)p->p_pid && d[3]==(uint32_t)(uintptr_t)p->task)return;
 uint32_t sites[3]={image+0x1354U,image+0x1432U,image+0x3baf2U};
 uint32_t pages[2]={sites[0]&~4095U,sites[2]&~4095U};
 static const unsigned lengths[3]={4,8,8};
 static const uint8_t expected[3][8]={
  {0x01,0x20,0xa5,0x60,0xf0,0xbd,0x04,0x20},
  {0x00,0x20,0xa0,0x60,0x04,0xf1,0x0c,0x00},
  {0x01,0x20,0xc5,0xf8,0x08,0x80,0x20,0x70}};
 uint8_t original[3][8],code[384]={0};vm_map_t map=current_map();
 /* The original image reserves through __LINKEDIT end at +0x24d000.
  * Keep generated code beyond all later MAP_FIXED segment mappings. */
 vm_map_offset_t address=image+0x24d000U;unsigned touched=0,allocated=0,writable=0;
 d[1]=1;d[2]=p->p_pid;d[3]=(uint32_t)(uintptr_t)p->task;d[4]=p->p_idversion;d[5]=image;
 for(unsigned n=6;n<16;n++)d[n]=0;
 for(unsigned n=0;n<3;n++)if(copyin(sites[n],original[n],8) || memcmp(original[n],expected[n],8)){
  d[6]=1;goto failed;
 }
 kern_return_t kr=vm_map_enter(map,&address,4096,0,VM_FLAGS_ANYWHERE,
  VM_OBJECT_NULL,0,FALSE,VM_PROT_READ|VM_PROT_WRITE,VM_PROT_ALL,VM_INHERIT_COPY);
 d[7]=kr;if(kr!=KERN_SUCCESS){d[6]=2;goto failed;}allocated=1;
 if(address<image+0x24d000U || address>0x3ffff000U){d[6]=2;goto failed;}
 for(unsigned n=0;n<3;n++){
  memcpy(code+n*128,i9100_va_event_prefix,72);code[n*128+32]=n+1;
  if(!n)memcpy(code+72,original[0],6);
  else{
   memcpy(code+n*128+72,original[n],8);
   uint32_t tail[2]={0xf000f8dfU,n==1?image+0x143bU:image+0x3bafbU};
   memcpy(code+n*128+80,tail,8);
  }
 }
 d[8]=(uint32_t)address;
 uint32_t lock_branch;
 if(!i9100_va_event_branch(sites[0],(uint32_t)address,&lock_branch)){d[6]=8;goto failed;}
 if(copyout(code,address,sizeof(code))){d[6]=3;goto failed;}
 flush_dcache(address,sizeof(code),FALSE);invalidate_icache(address,sizeof(code),FALSE);
 kr=vm_map_protect(map,address,address+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
 d[7]=kr;if(kr!=KERN_SUCCESS){d[6]=4;goto failed;}
 /* Both pages must be writable before any original instruction changes.
  * Track each successful protection separately so a later failure restores
  * the first page as well as any partially written instructions. */
 for(unsigned n=0;n<2;n++){
  kr=vm_map_protect(map,pages[n],pages[n]+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
  d[7]=kr;if(kr!=KERN_SUCCESS){d[6]=5;goto restore;}writable|=1U<<n;
 }
 for(unsigned n=0;n<3;n++){
  uint32_t branch[2]={n?0xf002f8dfU:0xf000f8dfU,(uint32_t)address+n*128+1U};
  touched|=1U<<n;
  if(copyout(n?(const void *)branch:(const void *)&lock_branch,sites[n],lengths[n])){d[6]=6;goto restore;}
  flush_dcache(sites[n],lengths[n],FALSE);invalidate_icache(sites[n],lengths[n],FALSE);
 }
 for(unsigned n=0;n<2;n++){
  kr=vm_map_protect(map,pages[n],pages[n]+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
  d[7]=kr;if(kr!=KERN_SUCCESS){d[6]=7;goto restore;}
 }
 d[9]=7;OSMemoryBarrier();d[1]=2;return;
restore:
 for(unsigned page=0;page<2;page++)if(writable&(1U<<page)){
  unsigned on_page=page?4U:3U;
  if(touched&on_page){
   kr=vm_map_protect(map,pages[page],pages[page]+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
   if(kr==KERN_SUCCESS){
    for(unsigned n=0;n<3;n++)if((touched&on_page)&(1U<<n)){
     int error=copyout(original[n],sites[n],lengths[n]);
     if(!error)touched&=~(1U<<n);else d[10]=error;
     flush_dcache(sites[n],lengths[n],FALSE);invalidate_icache(sites[n],lengths[n],FALSE);
    }
   }else d[10]=kr;
  }
  kr=vm_map_protect(map,pages[page],pages[page]+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
  if(kr!=KERN_SUCCESS)d[10]=kr;
 }
failed:
 if(allocated && !touched)vm_map_remove(map,address,address+4096,0);
 d[11]=touched;OSMemoryBarrier();d[1]=3;
 /* Never return to partially restored executable code. */
 if(d[10] || touched)psignal(p,SIGKILL);
}
static void i9100_va_event_note(proc_t p,unsigned code,const arm_saved_state_t *s)
{
 volatile uint32_t *d=i9100_va_events_install;
 /* File-backed events are already immutable when mapped. Admission reads
  * their exact bytes; it never installs code in this multi-threaded task. */
 if(p && code==20 && d[1]!=2 && s->r[0]>=1 && s->r[0]<=6 &&
    p->task==current_task() && (s->cpsr&31U)==16 &&
    !ml_at_interrupt_context() && ml_get_interrupts_enabled() && get_preemption_level()==0){
  static const uint8_t media_uuid[16]={0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,
   0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68};
  int requested=0;
  if(!strcmp(p->p_comm,"mediaserverd") && !memcmp(p->p_uuid,media_uuid,16) &&
     PE_parse_boot_argn("i9100vafileevents",&requested,4) && requested==1){
   /* MH_BUNDLE initialization may precede dyld's public image list. The
    * exact event PC fixes the candidate; validate header/UUID and every
    * immutable instruction below before admitting this current task. */
   uint32_t displacement=0x900U+(s->r[0]-1U)*128U+40U;
   uint32_t image=s->pc>=displacement?s->pc-displacement:0;
   uint32_t mh[7],cmd[2];unsigned uuid_match=0;
   static const uint8_t plugin_uuid[16]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,
    0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};
   if(image>=4096 && image<=0x2fffffffU-I9100_VA_OBJECT && !(image&4095U) &&
      !copyin(image,mh,sizeof(mh)) && mh[0]==0xfeedfaceU && mh[1]==12 && mh[3]==8 &&
      mh[4] && mh[4]<=64 && mh[5]>=24 && mh[5]<=4096-28){
    uint32_t at=image+28U,end=at+mh[5];
    for(unsigned n=0;n<mh[4] && at<=end-8;n++){
     if(copyin(at,cmd,8) || cmd[1]<8 || cmd[1]>end-at)break;
     if(cmd[0]==27 && cmd[1]==24){
      uint8_t uuid[16];
      uuid_match=!copyin(at+8,uuid,16) && !memcmp(uuid,plugin_uuid,16);break;
     }
     at+=cmd[1];
    }
   }
   if(uuid_match){
    uint8_t original_code[1024],branches[8][4];
    if(!copyin(image+0x900U,original_code,1024) &&
       !memcmp(original_code,i9100_va_file_event_code,1024) &&
       !copyin(image+0x1354U,branches[0],4) &&
       !copyin(image+0x1432U,branches[1],4) &&
       !copyin(image+0x3baf2U,branches[2],4) &&
       !copyin(image+0x5b324U,branches[3],4) &&
       !copyin(image+0x5b64aU,branches[4],4) &&
       !copyin(image+0x5b67eU,branches[5],4) &&
       !copyin(image+0x5b340U,branches[6],4) &&
       !copyin(image+0x5b444U,branches[7],4) &&
       !memcmp(branches[0],i9100_va_file_branch0,4) &&
       !memcmp(branches[1],i9100_va_file_branch1,4) &&
       !memcmp(branches[2],i9100_va_file_branch2,4) &&
       !memcmp(branches[3],i9100_va_file_branch3,4) &&
       !memcmp(branches[4],i9100_va_file_branch4,4) &&
       !memcmp(branches[5],i9100_va_file_branch5,4) &&
       !memcmp(branches[6],i9100_va_file_branch6,4) &&
       !memcmp(branches[7],i9100_va_file_branch7,4) &&
       OSCompareAndSwap(0,1,&i9100_va_events_guard)){
     /* A second event may finish copyin after the first event admitted
      * another process. Retain the first identity under the same guard. */
     if(d[1]!=2){
      d[1]=1;d[2]=p->p_pid;d[3]=(uint32_t)(uintptr_t)p->task;
      d[4]=p->p_idversion;d[5]=image;d[8]=image+0x900U;
      d[9]=63;d[15]=1;OSMemoryBarrier();d[1]=2;
     }
     OSMemoryBarrier();i9100_va_events_guard=0;
    }
   }
  }
 }
 if(!p || code!=20 || d[1]!=2 || p->task!=current_task() ||
    d[2]!=(uint32_t)p->p_pid || d[3]!=(uint32_t)(uintptr_t)p->task ||
    d[4]!=(uint32_t)p->p_idversion || (s->cpsr&31U)!=16 ||
    s->r[0]<1 || s->r[0]>(d[15]?6U:3U) || s->pc!=d[8]+(s->r[0]-1)*128U+40U ||
    ml_at_interrupt_context() || !ml_get_interrupts_enabled() || get_preemption_level()!=0)return;
 uint32_t regs[14];
 if(s->sp<4096 || s->sp>0x3ffffe80U ||
    copyin(s->sp+272U,regs,sizeof(regs)))return;
 unsigned phase=s->r[0];
 uint32_t object_address=phase>=4?d[5]+I9100_VA_OBJECT:regs[phase==3?5:4];
 if(object_address!=d[5]+I9100_VA_OBJECT)return;
 uint32_t object[16];if(copyin(object_address,object,sizeof(object)))return;
 unsigned object_valid=object[0]==d[5]+I9100_VA_VTABLE && object[3]==0x4d555458U;
 if(!object_valid && phase<4)return;
 if(!OSCompareAndSwap(0,1,&i9100_va_events_guard))return;
 unsigned n=i9100_va_lock_events[0];if(n>=64)goto done;
 volatile uint32_t *r=&i9100_va_lock_events[4+n*64];
 r[1]=s->r[0];r[2]=p->p_pid;r[3]=(uint32_t)(uintptr_t)p->task;
 r[4]=(uint32_t)(uintptr_t)current_thread();r[5]=s->sp+328U;
 r[6]=object_address;r[7]=regs[0];
 r[8]=phase>=4?object[2]:regs[phase==3?8:5];r[9]=object[2];
 r[10]=object[11];r[11]=object[12];r[12]=regs[7];r[13]=regs[13];r[14]=0;
 r[15]=object_valid?1U:2U; /* phase4/5 raw boundary; not a qualified mutex */
 uint32_t fp=regs[7];
 for(unsigned i=0;i<16;i++){
  uint32_t pair[2];
  if((fp&3) || fp<r[5] || fp>0x3ffffff8U || fp-r[5]>131072 ||
     copyin(fp,pair,8))break;
  r[16+i*3]=fp;r[17+i*3]=pair[0];r[18+i*3]=pair[1];r[14]=i+1;
  if(pair[0]<=fp)break;fp=pair[0];
 }
 OSMemoryBarrier();r[0]=n+1;i9100_va_lock_events[0]=n+1;
done:OSMemoryBarrier();i9100_va_events_guard=0;
}
#endif
