#include <mach/mach_types.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/queue.h>
#include <arm/machine_routines.h>
#include <libsa/string.h>
#include <libkern/OSAtomic.h>
#include <pexpert/pexpert.h>
#include "../../pexpert/arm/i9100_irq_snapshot.h"
#include "../../pexpert/arm/i9100_media_threads.h"
#if BOARD_CONFIG_EXYNOS4210_I9100
extern unsigned int real_ncpus;
extern int proc_selfpid(void);
extern volatile uint32_t i9100_audio_property_runtime[4];
extern volatile uint32_t i9100_audio_property_lock_history[1+8*12];
volatile uint32_t i9100_media_threads[16+16*72];
volatile uint32_t i9100_media_identity[8+16*8];
volatile uint32_t i9100_audio_owner_diag[4+8*96];
volatile uint32_t i9100_audio_owner_stack[16+64+I9100_AUDIO_OWNER_STACK_PREFIX/4];
static volatile UInt32 i9100_audio_owner_stack_once;
volatile uint32_t i9100_media_dispatch_diag[16+64];
static volatile UInt32 i9100_media_threads_once;
static void i9100_media_dispatch_note(unsigned pid,unsigned slide)
{
    /* CMSessionCreate loads its dispatch queue from this exact original
     * iOS6 PC-relative slot before dispatch_sync. Preserve the dying task's
     * own bytes, not the queue pointer from a later generation. */
    volatile uint32_t *d=i9100_media_dispatch_diag;
    d[1]=1;d[2]=pid;d[3]=(unsigned)(uintptr_t)current_task();d[4]=slide;
    d[5]=0x39494dd0U+slide;d[6]=UINT32_MAX;d[8]=UINT32_MAX;
    if(slide<0x40000000U-0x39494dd4U){
        uint32_t queue=0;d[6]=copyin((user_addr_t)d[5],&queue,4);d[7]=queue;
        if(!d[6] && queue>=4096U && queue<=0x3fffff00U){
            d[8]=copyin((user_addr_t)queue,(void *)&d[16],256);
            if(!d[8])d[9]=256;
        }
    }
    OSMemoryBarrier();d[0]=1;
}
void i9100_media_threads_note(unsigned pid,unsigned slide)
{
    task_t task=current_task();int enabled=0;
    /* The only caller has already verified the CoreMedia self-kill PC/LR.
     * This own-task observation also needs to work with the repair OFF. */
    if(!pid || pid!=(unsigned)proc_selfpid() || !task || task==kernel_task || real_ncpus!=1 ||
       ml_at_interrupt_context() || !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
       !PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1 ||
       (slide&4095U) || slide>=0x40000000U-0x392cc840U)return;
    int repaired=0;PE_parse_boot_argn("i9100audiolock",&repaired,sizeof(repaired));
    if(repaired==1 && !i9100_audio_select_task(pid,(unsigned)(uintptr_t)task))return;
    if(!OSCompareAndSwap(0U,1U,&i9100_media_threads_once))return;
    volatile uint32_t *out=i9100_media_threads;
    volatile uint32_t *identity=i9100_media_identity;
    identity[1]=1;identity[2]=pid;identity[3]=(unsigned)(uintptr_t)task;
    identity[5]=I9100_MEDIA_THREADS_CAP;identity[6]=I9100_MEDIA_IDENTITY_STRIDE;
    out[1]=2;out[2]=pid;out[3]=(unsigned)(uintptr_t)task;out[6]=slide;out[13]=repaired==1;
    unsigned count=0,mask;I9100_SNAPSHOT_MASK_GET(mask);out[7]=mask;
    /* No referenced object pointer escapes the raw exclusion. Saved scalar
     * values are evidence only; copyin later uses this still-current task. */
    queue_entry_t entry=NULL;
    if(!i9100_irq_snapshot_read(&task->threads.next,&entry,sizeof(entry)))out[5]=1;
    while(entry && !queue_end(&task->threads,entry) && count<I9100_MEDIA_THREADS_CAP){
        thread_t thread=(thread_t)entry;
        queue_entry_t next=NULL;task_t owner=NULL;arm_saved_state_t *uss=NULL,registers;
        uint64_t tid=0;unsigned state=0;struct uthread *uth=NULL;
        unsigned error=0;
        if(!i9100_irq_snapshot_read(&thread->task_threads.next,&next,sizeof(next)) ||
           !i9100_irq_snapshot_read(&thread->task,&owner,sizeof(owner)) || owner!=task ||
           !i9100_irq_snapshot_read(&thread->thread_id,&tid,sizeof(tid)) ||
           !i9100_irq_snapshot_read(&thread->state,&state,sizeof(state)) ||
           !i9100_irq_snapshot_read(&thread->machine.uss,&uss,sizeof(uss)) || !uss ||
           !i9100_irq_snapshot_read(uss,&registers,sizeof(registers)))error=1;
        volatile uint32_t *r=&out[16+count*I9100_MEDIA_THREADS_STRIDE];
        volatile uint32_t *id=&identity[8+count*I9100_MEDIA_IDENTITY_STRIDE];
        id[3]=id[5]=id[7]=UINT32_MAX;
        r[1]=(unsigned)(uintptr_t)thread;r[2]=(uint32_t)tid;r[3]=(uint32_t)(tid>>32);r[4]=state;r[5]=error;
        if(!error){
            uint64_t tls=0;
            if(i9100_irq_snapshot_read(&thread->machine.cthread_self,&tls,sizeof(tls))){
                id[1]=(uint32_t)tls;id[2]=(uint32_t)(tls>>32);id[3]=0;
            }
            memcpy((void *)&r[6],registers.r,13*4);r[19]=registers.sp;r[20]=registers.lr;r[21]=registers.pc;r[22]=registers.cpsr;
            if(i9100_irq_snapshot_read(&thread->uthread,&uth,sizeof(uth)) && uth &&
               i9100_irq_snapshot_read(uth,(void *)&r[60],24))r[66]=1;
        }
        OSMemoryBarrier();r[0]=count+1;count++;
        if(!next || next==entry){out[5]=2;break;}
        entry=next;
    }
    out[4]=count;if(entry && !queue_end(&task->threads,entry) && count==I9100_MEDIA_THREADS_CAP)out[5]=3;
    I9100_SNAPSHOT_MASK_SET(mask);
    for(unsigned n=0;n<count;n++){
        volatile uint32_t *r=&out[16+n*I9100_MEDIA_THREADS_STRIDE];
        volatile uint32_t *id=&identity[8+n*I9100_MEDIA_IDENTITY_STRIDE];
        /* No thread dereference beyond exclusion. Own-map reads can fault,
         * so these later bytes are sequential evidence, not atomic state. */
        uint32_t tls=id[1]&~3U;
        if(!id[3] && !id[2] && tls>=4096U && tls<=0x3ffffffcU)
            id[5]=copyin((user_addr_t)tls,(void *)&id[4],4);
        if(!r[5] && (r[22]&31U)==16U && (r[18]==301U || r[18]==302U) &&
           r[6]>=4100U && r[6]<=0x3fffffd0U && !(r[6]&3U))
            id[7]=copyin((user_addr_t)(r[6]-4U),(void *)&id[6],4);
        OSMemoryBarrier();id[0]=n+1;
        if(r[5] || (r[22]&0x1fU)!=0x10U)continue;
        /* Preserve the exact saved PC's original bytes while this task is
         * alive. A low address without its own image map must not be named
         * from another generation's ASLR layout. No user read under masks. */
        uint32_t pc=r[21]&~1U;
        r[67]=(pc>=4096U && pc<=0x3ffffff0U)?
            copyin((user_addr_t)pc,(void *)&r[68],16):UINT32_MAX;
        if((r[18]==301U || r[18]==302U) && r[6]>=4096 && r[6]<=0x3fffffd0U)
            r[24]=copyin((user_addr_t)r[6],(void *)&r[28],48);
        else r[24]=UINT32_MAX;
        uint32_t frame=r[13];unsigned sp=r[19];
        for(unsigned k=0;k<6;k++){
            uint32_t pair[2];
            if((frame&3U) || frame<sp || frame>0x3ffffff8U || frame-sp>131072U){r[25]=1;break;}
            if(copyin((user_addr_t)frame,pair,8)){r[25]=2;break;}
            r[40+k*3]=frame;r[41+k*3]=pair[0];r[42+k*3]=pair[1];r[23]=k+1;
            if(pair[0]<=frame)break;frame=pair[0];
        }
    }
    unsigned runtime=repaired==1?i9100_audio_observation_target[5]:i9100_audio_property_runtime[3];
    unsigned matches=repaired==1?(i9100_audio_observation_target[2]==pid &&
        i9100_audio_observation_target[3]==(unsigned)(uintptr_t)task):
        (i9100_audio_property_runtime[1]==pid && i9100_audio_property_runtime[2]==(unsigned)(uintptr_t)task);
    out[8]=runtime;out[9]=UINT32_MAX;
    if(matches &&
       runtime>=4096 && runtime<=0x3fffffc0U){
        uint32_t words[16];out[9]=copyin((user_addr_t)runtime,words,sizeof(words));
        if(!out[9]){out[10]=words[0];out[11]=words[1];out[12]=words[7];}
    }else out[9]=UINT32_MAX;
    i9100_media_dispatch_note(pid,slide);
    identity[4]=count;OSMemoryBarrier();identity[0]=1;
    OSMemoryBarrier();out[0]=1;
}

/* Resolve the mutex owner at the wait itself, rather than at a later kill.
 * The first-kill peer list and the first wait may describe different times.
 * Only copied scalars survive the raw exclusion; all own-task user reads
 * follow mask restoration. Never retain/dereference a sampled thread later. */
static void i9100_audio_owner_stack_note(unsigned sequence,unsigned pid,
    unsigned owner_low,unsigned owner_high,unsigned sp,unsigned frame,const uint32_t pair[2])
{
    /* This cache return site calls the witnessed VirtualAudio setter wrapper.
     * Retain raw local bytes, not a guessed boolean: its own image mapping
     * and prologue still need to agree before the host interprets the guard.
     * Called only from the restored-mask own-task walk below. */
    unsigned slide=i9100_audio_observation_target[4];
    if(pair[1]!=0x30e52055U+slide || frame<4096U+248U || frame>0x3ffffff8U ||
       (frame&3U) || !OSCompareAndSwap(0U,1U,&i9100_audio_owner_stack_once))return;
    volatile uint32_t *d=i9100_audio_owner_stack;
    d[1]=2;d[2]=pid;d[3]=(unsigned)(uintptr_t)current_task();d[4]=sequence;
    d[5]=owner_low;d[6]=owner_high;d[7]=frame;d[8]=frame-248U;
    d[10]=256;d[11]=pair[0];d[12]=pair[1];d[13]=slide;
    d[9]=copyin((user_addr_t)d[8],(void *)&d[16],256);
    if(!d[9])d[14]=d[78]==pair[0] && d[79]==pair[1];
    d[15]=UINT32_MAX;
    if(d[14] && sp>=4096 && sp<=d[8] && d[8]-sp>=I9100_AUDIO_OWNER_STACK_PREFIX){
        unsigned start=d[8]-I9100_AUDIO_OWNER_STACK_PREFIX;
        d[15]=copyin((user_addr_t)start,(void *)&d[80],I9100_AUDIO_OWNER_STACK_PREFIX);
        if(!d[15]){
            uint32_t anchor[2];
            d[15]=copyin((user_addr_t)frame,anchor,sizeof(anchor));
            if(!d[15] && (anchor[0]!=pair[0] || anchor[1]!=pair[1]))d[15]=UINT32_MAX;
        }
    }
    OSMemoryBarrier();d[0]=1;
}
void i9100_audio_owner_note(unsigned sequence,unsigned pid,unsigned code,
    unsigned mutex,unsigned owner_low,unsigned owner_high)
{
    task_t task=current_task();
    if(sequence<1 || sequence>I9100_AUDIO_OWNER_CAP || !pid || !task || task==kernel_task ||
       real_ncpus!=1 || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
       get_preemption_level()!=0 || !owner_low || (owner_low==UINT32_MAX && owner_high==UINT32_MAX) ||
       i9100_audio_observation_target[1]!=2 || i9100_audio_observation_target[2]!=pid ||
       i9100_audio_observation_target[3]!=(unsigned)(uintptr_t)task)return;
    volatile uint32_t *r=&i9100_audio_owner_diag[4+(sequence-1)*I9100_AUDIO_OWNER_STRIDE];
    r[1]=pid;r[2]=(unsigned)(uintptr_t)task;r[3]=mutex;r[4]=code;
    r[5]=owner_low;r[6]=owner_high;r[9]=2;r[12]=UINT32_MAX;r[13]=2;
    unsigned mask;I9100_SNAPSHOT_MASK_GET(mask);r[14]=mask;
    queue_entry_t entry=NULL;
    if(!i9100_irq_snapshot_read(&task->threads.next,&entry,sizeof(entry)))r[9]=3;
    for(unsigned n=0;entry && !queue_end(&task->threads,entry) && n<64;n++){
        thread_t thread=(thread_t)entry;queue_entry_t next=NULL;task_t owner=NULL;
        uint64_t tid=0;arm_saved_state_t *uss=NULL,registers;unsigned state=0;
        r[15]=n+1;
        if(!i9100_irq_snapshot_read(&thread->task_threads.next,&next,sizeof(next)) ||
           !i9100_irq_snapshot_read(&thread->task,&owner,sizeof(owner)) || owner!=task ||
           !i9100_irq_snapshot_read(&thread->thread_id,&tid,sizeof(tid))){r[9]=3;break;}
        if((uint32_t)tid==owner_low && (uint32_t)(tid>>32)==owner_high){
            r[7]=(unsigned)(uintptr_t)thread;
            if(i9100_irq_snapshot_read(&thread->state,&state,sizeof(state)) &&
               i9100_irq_snapshot_read(&thread->machine.uss,&uss,sizeof(uss)) && uss &&
               i9100_irq_snapshot_read(uss,&registers,sizeof(registers))){
                r[8]=state;r[9]=0;memcpy((void *)&r[16],registers.r,13*4);
                r[29]=registers.sp;r[30]=registers.lr;r[31]=registers.pc;r[32]=registers.cpsr;
            }else r[9]=3;
            break;
        }
        if(!next || next==entry){r[9]=3;break;}entry=next;
    }
    I9100_SNAPSHOT_MASK_SET(mask);
    if(!r[9] && (r[32]&31U)==16U){
        if((r[28]==301U || r[28]==302U) && r[16]>=4096U && r[16]<=0x3fffffd0U)
            r[12]=copyin((user_addr_t)r[16],(void *)&r[34],48);
        uint32_t frame=r[23];unsigned sp=r[29];
        for(unsigned n=0;n<I9100_AUDIO_OWNER_FRAMES;n++){
            uint32_t pair[2];
            if((frame&3U) || frame<sp || frame>0x3ffffff8U || frame-sp>131072U){r[11]=1;break;}
            if(copyin((user_addr_t)frame,pair,8)){r[11]=2;break;}
            i9100_audio_owner_stack_note(sequence,pid,owner_low,owner_high,sp,frame,pair);
            r[46+n*3]=frame;r[47+n*3]=pair[0];r[48+n*3]=pair[1];r[10]=n+1;
            if(pair[0]<=frame)break;frame=pair[0];
        }
    }
    I9100_SNAPSHOT_MASK_GET(mask);
    i9100_audio_owner_diag[1]=2;i9100_audio_owner_diag[2]=I9100_AUDIO_OWNER_CAP;
    i9100_audio_owner_diag[3]=I9100_AUDIO_OWNER_STRIDE;
    OSMemoryBarrier();r[0]=sequence;
    if(i9100_audio_owner_diag[0]<sequence)i9100_audio_owner_diag[0]=sequence;
    I9100_SNAPSHOT_MASK_SET(mask);
}
#endif
