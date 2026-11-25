#ifndef I9100_NOTES_KEYBOARD_WIDTH_H
#define I9100_NOTES_KEYBOARD_WIDTH_H
/* Called only after the exact Notes startup/layout transaction succeeds.
 * Original portrait iPhone literals feed defaultSize, traits-size and the
 * non-dynamic currentPortraitWidth fallback. Keep heights/iPad/landscape.
 * COW belongs to this single-threaded Notes map; shared cache stays intact. */
volatile uint32_t i9100_notes_keyboard_width_diag[12]={1};
static const uint32_t i9100_notes_keyboard_width_sites[3]={
 0x32fa98f8U,0x3302f748U,0x3303b6ccU};
static int i9100_notes_keyboard_width_prepare(proc_t p,uint32_t slide)
{
 volatile uint32_t *d=i9100_notes_keyboard_width_diag;
 uint32_t saved[3],sites[3],changed=0;
 vm_map_t map=current_map();int error=0;
 if(!p || current_task()!=p->task || get_task_numacts(p->task)!=1 ||
    ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
    get_preemption_level()!=0 || (slide&4095U) || slide>0x0375b000U)return 0;
 d[1]=1;d[2]=p->p_pid;d[3]=(uint32_t)(uintptr_t)p->task;
 d[4]=p->p_idversion;d[5]=slide;d[6]=d[7]=d[8]=d[9]=d[10]=d[11]=0;
 for(unsigned n=0;n<3;n++){
  sites[n]=i9100_notes_keyboard_width_sites[n]+slide;
  if(copyin(sites[n],&saved[n],4) || saved[n]!=0x43a00000U){
   d[6]=1;d[7]=n;d[1]=3;return 0;
  }
 }
 for(unsigned n=0;n<3;n++){
  uint32_t page=sites[n]&~4095U,value=0x43b40000U; /* 320 -> 360 */
  kern_return_t kr=vm_map_protect(map,page,page+4096,
   VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
  if(kr!=KERN_SUCCESS){d[6]=2;d[7]=n;d[8]=kr;goto restore;}
  changed|=1U<<n; /* copyout failure may have partially written */
  if(copyout(&value,sites[n],4)){d[6]=3;d[7]=n;goto restore;}
  flush_dcache(sites[n],4,FALSE);invalidate_icache(sites[n],4,FALSE);
  kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
  if(kr!=KERN_SUCCESS){d[6]=4;d[7]=n;d[8]=kr;goto restore;}
 }
 d[9]=7;OSMemoryBarrier();d[1]=2;return 0;
restore:
 for(unsigned n=0;n<3;n++)if(changed&(1U<<n)){
  uint32_t page=sites[n]&~4095U;
  kern_return_t kr=vm_map_protect(map,page,page+4096,
   VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
  if(kr==KERN_SUCCESS)kr=copyout(&saved[n],sites[n],4);
  if(kr==KERN_SUCCESS)changed&=~(1U<<n);
  else{d[10]=kr;error=EIO;}
  flush_dcache(sites[n],4,FALSE);invalidate_icache(sites[n],4,FALSE);
  kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
  if(kr!=KERN_SUCCESS){d[10]=kr;error=EIO;}
 }
 d[11]=changed;OSMemoryBarrier();d[1]=3;return error;
}
#endif
