#ifndef I9100_VA_MAP_OBSERVATION_H
#define I9100_VA_MAP_OBSERVATION_H
/* Observe the exact original plugin's mmap header before dyld publishes its
 * image list. No code writes, registration, thread suspension or API changes. */
volatile uint32_t i9100_va_map_observation[4+8*16]={1,8,16,0};
static volatile UInt32 i9100_va_map_observation_guard;
static void i9100_va_map_note(proc_t p,unsigned code,const struct mmap_args *a,
    unsigned argument_error,int error,uint32_t result,const arm_saved_state_t *s)
{
 static const uint8_t media_uuid[16]={0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,
  0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68};
 static const uint8_t plugin_uuid[16]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,
  0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};
 int enabled=0;
 if(!p || code!=197 || argument_error || error || !a || !s ||
    strcmp(p->p_comm,"mediaserverd") || memcmp(p->p_uuid,media_uuid,16) ||
    current_task()!=p->task || ml_at_interrupt_context() ||
    !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
    !PE_parse_boot_argn("i9100xpcdiag",&enabled,4) || enabled!=1 ||
    (s->cpsr&31)!=16 || a->pos!=0 || a->len<4096 ||
    !(a->prot&VM_PROT_READ) || a->fd<0 || result<4096 ||
    (result&4095) || result>0x3ffff000U)return;
 uint32_t mh[7],lc[2];uint8_t uuid[16];
 if(copyin(result,mh,28) || mh[0]!=0xfeedface || mh[1]!=12 || mh[3]!=8 ||
    !mh[4] || mh[4]>64 || mh[5]<24 || mh[5]>4096-28)return;
 unsigned at=result+28,end=at+mh[5],matched=0;
 for(unsigned n=0;n<mh[4];n++){
  if(at>end-8 || copyin(at,lc,8) || lc[1]<8 || lc[1]>end-at)return;
  if(lc[0]==27){
   if(lc[1]!=24 || copyin(at+8,uuid,16) || memcmp(uuid,plugin_uuid,16))return;
   matched=1;break;
  }
  at+=lc[1];
 }
 if(!matched || !OSCompareAndSwap(0,1,&i9100_va_map_observation_guard))return;
 unsigned count=i9100_va_map_observation[3];if(count>=8)goto done;
 volatile uint32_t *r=&i9100_va_map_observation[4+count*16];
 r[1]=p->p_pid;r[2]=p->p_idversion;r[3]=(uint32_t)(uintptr_t)p->task;
 r[4]=(uint32_t)(uintptr_t)current_thread();r[5]=result;r[6]=(uint32_t)a->addr;
 r[7]=(uint32_t)a->len;r[8]=a->prot;r[9]=a->flags;r[10]=a->fd;
 r[11]=get_task_numacts(p->task);r[12]=s->pc;r[13]=s->lr;r[14]=mh[4];r[15]=1;
 OSMemoryBarrier();r[0]=count+1;i9100_va_map_observation[3]=count+1;
done:OSMemoryBarrier();i9100_va_map_observation_guard=0;
}
#endif
