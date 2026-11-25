#ifndef I9100_VA_LOCK_TRACE_H
#define I9100_VA_LOCK_TRACE_H

/* Own-task samples of the original VirtualAudio singleton. Owner changes
 * are bracketed by syscalls. User-space changes between samples can be lost. */
#define I9100_VA_OBJECT 0x236b04U
#define I9100_VA_VTABLE 0x22b498U
#define I9100_VA_CAPACITY 32U
#define I9100_VA_FRAMES 24U
#define I9100_VA_STRIDE (16U+I9100_VA_FRAMES)
#define I9100_VA_SEARCH_LIMIT 2048U
#include "i9100_va_lock_events.h"
volatile uint32_t i9100_va_lock_trace[12+I9100_VA_CAPACITY*I9100_VA_STRIDE];
/* Independent earliest owner sample. Keep the existing trace ABI unchanged.
 * Native plugin frames retain surrounding stack storage before later waits
 * overwrite their guards. Sequential copyin only; no lock policy changes. */
#define I9100_VA_STACK_SLOTS 12U
#define I9100_VA_STACK_STRIDE 136U
volatile uint32_t i9100_va_first_stack[16+24*3+
 I9100_VA_STACK_SLOTS*I9100_VA_STACK_STRIDE];
static volatile UInt32 i9100_va_lock_guard;
static uint32_t i9100_va_search_pid, i9100_va_search_calls;

static uint32_t i9100_va_locate(void)
{
    static const char path[]="/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio";
    static const uint8_t uuid[]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,
        0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};
    task_dyld_info_data_t info={0};
    mach_msg_type_number_t count=TASK_DYLD_INFO_COUNT;
    uint32_t dyld[3];
    i9100_va_lock_trace[9]=1;
    if(task_info(current_task(),TASK_DYLD_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS ||
       count!=TASK_DYLD_INFO_COUNT || info.all_image_info_format!=TASK_DYLD_ALL_IMAGE_INFO_32 ||
       info.all_image_info_size<sizeof(dyld) || info.all_image_info_addr<4096 ||
       info.all_image_info_addr>0x3ffffff4U || copyin(info.all_image_info_addr,dyld,sizeof(dyld)) ||
       dyld[0]!=12 || !dyld[1] || dyld[1]>256 || dyld[2]<4096 ||
       dyld[2]>0x40000000U-dyld[1]*12U)return 0;
    i9100_va_lock_trace[9]=2;
    i9100_va_lock_trace[10]=dyld[1];
    for(unsigned index=0;index<dyld[1];index++){
        uint32_t image[3];
        if(copyin(dyld[2]+index*12U,image,sizeof(image)))return 0;
        if(image[0]<4096 || image[0]>0x2fffffffU-I9100_VA_OBJECT || (image[0]&4095U) ||
           image[1]<4096 || image[1]>0x40000000U-sizeof(path))continue;
        char actual[sizeof(path)];
        if(copyin(image[1],actual,sizeof(actual)) || memcmp(actual,path,sizeof(path)))continue;
        i9100_va_lock_trace[9]=3;
        uint32_t header[7];
        if(copyin(image[0],header,sizeof(header)) || header[0]!=0xfeedfaceU || header[1]!=12 ||
           header[4]>64 || header[5]<24 || header[5]>4096-28)return 0;
        uint32_t at=image[0]+28,end=at+header[5];
        for(unsigned n=0;n<header[4] && at<=end-8;n++){
            uint32_t cmd[2];
            if(copyin(at,cmd,sizeof(cmd)) || cmd[1]<8 || cmd[1]>end-at)return 0;
            if(cmd[0]==27 && cmd[1]==24){
                uint8_t actual_uuid[16];
                if(!copyin(at+8,actual_uuid,sizeof(actual_uuid)) && !memcmp(actual_uuid,uuid,sizeof(uuid))){
                    i9100_va_lock_trace[9]=4;
                    return image[0];
                }
                return 0;
            }
            at+=cmd[1];
        }
        return 0;
    }
    return 0;
}

static void i9100_va_note(proc_t process,unsigned code,const arm_saved_state_t *state)
{
    static const uint8_t media_uuid[]={0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,
        0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68};
    volatile uint32_t *trace=i9100_va_lock_trace;
    const uint32_t pid=process->p_pid, task=(uint32_t)(uintptr_t)process->task;
    int enabled=0;
    if(trace[0]>=I9100_VA_CAPACITY || trace[7]>=512 || !pid || pid>=256 ||
       !task || (state->cpsr&31U)!=16U || strcmp(process->p_comm,"mediaserverd") ||
       (trace[4] && (trace[4]!=pid || trace[5]!=task || trace[6]!=(uint32_t)process->p_idversion)) ||
       memcmp(process->p_uuid,media_uuid,sizeof(media_uuid)) ||
       ml_at_interrupt_context() || !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
       !PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1 ||
       !OSCompareAndSwap(0U,1U,&i9100_va_lock_guard))return;
    uint32_t image=trace[8];
    if(!image){
        if(i9100_va_search_pid!=pid){i9100_va_search_pid=pid;i9100_va_search_calls=0;}
        unsigned attempt=i9100_va_search_calls;
        if(attempt>=I9100_VA_SEARCH_LIMIT)goto done;
        i9100_va_search_calls=attempt+1;
        /* The plugin can be loaded between the first sample and sample64.
         * Inspect each bounded single-threaded startup checkpoint so its
         * original code can be patched before another thread exists. */
        if(attempt%64U && get_task_numacts(process->task)!=1)goto done;
        image=i9100_va_locate();
        if(!image)goto done;
    }
    i9100_va_events_prepare(process,image);
    uint32_t object[23];
    trace[7]++;
    if(copyin(image+I9100_VA_OBJECT,object,sizeof(object)) ||
       object[0]!=image+I9100_VA_VTABLE || object[3]!=0x4d555458U)goto done;
    unsigned count=trace[0];
    if(count){
        volatile uint32_t *prior=&trace[12+(count-1)*I9100_VA_STRIDE];
        if(prior[7]==object[2] && prior[8]==object[11] && prior[9]==object[12] &&
           prior[12]==object[21] && prior[13]==object[22])goto done;
    }
    trace[1]=2;trace[2]=I9100_VA_CAPACITY;trace[3]=I9100_VA_STRIDE;
    trace[4]=pid;trace[5]=task;trace[6]=process->p_idversion;trace[8]=image;
    volatile uint32_t *row=&trace[12+count*I9100_VA_STRIDE];
    row[1]=trace[7];row[2]=code;row[3]=(uint32_t)(uintptr_t)current_thread();
    row[4]=state->pc;row[5]=state->lr;row[6]=state->sp;
    row[7]=object[2];row[8]=object[11];row[9]=object[12];row[10]=object[7];row[11]=object[8];
    row[12]=object[21];row[13]=object[22];
    unsigned first=!count && !i9100_va_first_stack[0] && object[2] && object[11];
    volatile uint32_t *stack=i9100_va_first_stack;
    if(first){
        stack[1]=1;stack[2]=pid;stack[3]=task;stack[4]=process->p_idversion;
        stack[5]=image;stack[6]=trace[7];stack[7]=code;
        stack[8]=(uint32_t)(uintptr_t)current_thread();stack[9]=state->sp;
        stack[10]=object[2];stack[11]=object[11];stack[12]=object[12];
        stack[13]=0;stack[14]=0;stack[15]=0;
    }
    uint32_t frame=state->r[7],callee_pc=state->lr&~1U;
    for(unsigned n=0;n<I9100_VA_FRAMES;n++){
        uint32_t pair[2];
        if((frame&3U) || frame<state->sp || frame<4096 || frame>0x3ffffff8U ||
           frame-state->sp>131072U || copyin(frame,pair,sizeof(pair)))break;
        row[16+n]=pair[1];row[14]=n+1;
        if(first){
            stack[16+n*3]=frame;stack[17+n*3]=pair[0];stack[18+n*3]=pair[1];
            stack[13]=n+1;
            unsigned pc=pair[1]&~1U,slot=stack[14];
            /* The frame whose LR leaves the plugin still belongs to the
             * plugin if the younger frame returned inside it. Preserve
             * this bridge as well: it contains the outer HAL guard. */
            unsigned native=(pc>=image && pc<image+0x228000U) ||
                (callee_pc>=image && callee_pc<image+0x228000U);
            if(native && slot<I9100_VA_STACK_SLOTS){
                volatile uint32_t *saved=&stack[88+slot*I9100_VA_STACK_STRIDE];
                saved[0]=frame;saved[1]=pair[0];saved[2]=pair[1];
                saved[3]=0;saved[4]=UINT32_MAX;saved[5]=0;saved[6]=n;saved[7]=1;
                if(frame>=384U && frame-384U>=state->sp &&
                   frame<=0x3fffff80U){
                    saved[3]=frame-384U;
                    saved[4]=copyin(saved[3],(void *)&saved[8],512);
                    if(!saved[4])saved[5]=512;
                }
                stack[14]=slot+1;
            }
        }
        callee_pc=pair[1]&~1U;
        if(pair[0]<=frame)break;
        frame=pair[0];
    }
    OSMemoryBarrier();if(first)stack[0]=1;
    row[0]=count+1;trace[0]=count+1;
done:
    OSMemoryBarrier();i9100_va_lock_guard=0;
}
#endif
