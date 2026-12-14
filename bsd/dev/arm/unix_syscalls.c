/* HTC HD2 integration/publication changes: Garysss123, 2026-10-04. Original license notices are preserved. */
#if defined(BOARD_CONFIG_QSD8250_LEO)
#include "leo_user_frontier.h"
#endif
/*
 * Copyright (c) 2000 Apple Computer, Inc. All rights reserved.
 *
 * @APPLE_OSREFERENCE_LICENSE_HEADER_START@
 *
 * This file contains Original Code and/or Modifications of Original Code
 * as defined in and that are subject to the Apple Public Source License
 * Version 2.0 (the 'License'). You may not use this file except in
 * compliance with the License. The rights granted to you under the License
 * may not be used to create, or enable the creation or redistribution of,
 * unlawful or unlicensed copies of an Apple operating system, or to
 * circumvent, violate, or enable the circumvention or violation of, any
 * terms of an Apple operating system software license agreement.
 *
 * Please obtain a copy of the License at
 * http://www.opensource.apple.com/apsl/ and read it before using this file.
 *
 * The Original Code and all software distributed under the License are
 * distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
 * EXPRESS OR IMPLIED, AND APPLE HEREBY DISCLAIMS ALL SUCH WARRANTIES,
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR NON-INFRINGEMENT.
 * Please see the License for the specific language governing rights and
 * limitations under the License.
 *
 * @APPLE_OSREFERENCE_LICENSE_HEADER_END@
 */
/*
 * Copyright 2013, winocm. <winocm@icloud.com>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 *   Redistributions of source code must retain the above copyright notice, this
 *   list of conditions and the following disclaimer.
 *
 *   Redistributions in binary form must reproduce the above copyright notice, this
 *   list of conditions and the following disclaimer in the documentation and/or
 *   other materials provided with the distribution.
 *
 *   If you are going to use this software in any form that does not involve
 *   releasing the source to this project or improving it, let me know beforehand.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
 * ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * BSD system calls for ARM.
 */

#include <mach/mach_types.h>
#include <mach/exception.h>

#include <kern/task.h>
#include <kern/thread.h>
#include <kern/assert.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/debug.h>

#include <sys/systm.h>
#include <sys/param.h>
#include <sys/proc_internal.h>
#include <sys/user.h>
#include <sys/sysproto.h>
#include <sys/sysent.h>
#include <sys/ucontext.h>
#include <sys/wait.h>
#include <mach/thread_act.h>    /* for thread_abort_safely */
#include <mach/thread_status.h>

#include <arm/machine_routines.h>
#if BOARD_CONFIG_EXYNOS4210_I9100
extern int i9100_quiet_charge_bootstrap(proc_t);
extern int i9100_hid_execution_bootstrap(proc_t,unsigned,unsigned);
extern void i9100_hid_execution_resume(proc_t,unsigned *,unsigned *);
extern void i9100_hid_execution_note(proc_t,unsigned,unsigned,unsigned);
extern int i9100_ui_sounds_unavailable_bootstrap(proc_t,unsigned,unsigned);
extern void i9100_ui_sounds_unavailable_note(proc_t,unsigned,unsigned);
extern int i9100_slab_publication_bootstrap(proc_t,unsigned,unsigned);
extern void i9100_slab_publication_note(proc_t,unsigned,unsigned);
extern int i9100_ui_execution_bootstrap(proc_t,unsigned,unsigned);
extern void i9100_ui_execution_note(proc_t,unsigned,unsigned,unsigned);
extern int i9100_ui_density_bootstrap(proc_t,unsigned,unsigned);
extern int i9100_ui_density_region_completed(proc_t,unsigned,unsigned,unsigned,uint64_t);
extern void i9100_ui_density_note(proc_t,unsigned,unsigned,unsigned);
extern int i9100_lockbar_layout_bootstrap(proc_t,unsigned,unsigned);
extern int i9100_setup_dev_finish_bootstrap(proc_t);
#endif

#include <sys/kdebug.h>
#include <sys/sdt.h>

#include <security/audit/audit.h>

#include <mach/branch_predicates.h>
#include <arm/ios7_compat.h>
#if IOS7_COMPAT_PLATFORM
#include <sys/fcntl.h>
#endif

#if BOARD_CONFIG_ARMPBA8
#include <pexpert/pexpert.h>
#include <sys/syscall.h>
#include <sys/fcntl.h>
#include <libkern/OSAtomic.h>
#endif

/* dynamically generated at build time based on syscalls.master */
extern const char *syscallnames[];

#if BOARD_CONFIG_EXYNOS4210_I9100
#include <pexpert/pexpert.h>
#include <sys/syscall.h>
#include <libkern/OSAtomic.h>
#include "../../../pexpert/arm/i9100_mdns_observation.h"
#include "../../../pexpert/arm/i9100_ls_files.h"
#include "i9100_audio_property_lock.h"
#include "i9100_icon_assets.h"
#include "i9100_notes_background.h"
#include "i9100_cal_artwork.h"
#define I9100_SETUP_NATIVE_LAYOUT_EXTERN
#define I9100_SETUP_NATIVE_CLASSIC_PATCH
#include "i9100_setup_native_layout.h"
#include "i9100_switcher_fix.h"

volatile uint32_t i9100_notes_shape_events[2][3][11];
static volatile uint32_t i9100_notes_shape_event_guard;

static void
i9100_notes_shape_note(proc_t p, const arm_saved_state_t *state)
{
    volatile uint32_t *install = i9100_notes_keyboard_shape_diag;
    unsigned phase = state->r[0], role = state->r[1];
    uint32_t object = state->r[2];
    static const uint32_t resume_pc[2][2] = {{0x30, 0x114}, {0x23a, 0x31e}};

    if (!p || install[1] != 2 || install[2] != (uint32_t)p->p_pid ||
        install[3] != (uint32_t)(uintptr_t)p->task ||
        install[4] != (uint32_t)p->p_idversion || p->task != current_task() ||
        (state->cpsr & 63U) != 48U || role < 1 || role > 2 || phase < 1 || phase > 3 ||
        state->pc != install[8] + resume_pc[role - 1][phase != 1] ||
        object < 4096 || object > 0x3fffffc0U || (object & 3U) ||
        ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
        get_preemption_level() != 0)
        return;

    uint32_t isa, rectangles[8], task = install[3], version = install[4];
    if (copyin(object, &isa, sizeof(isa)) || isa != 0x397ea6dcU + install[5] ||
        copyin(object + 24U, rectangles, sizeof(rectangles)) ||
        !OSCompareAndSwap(0, 1, &i9100_notes_shape_event_guard))
        return;

    if (install[1] == 2 && install[3] == task && install[4] == version) {
        volatile uint32_t *entry = i9100_notes_shape_events[role - 1][phase - 1];
        if (entry[0] != version) {
            entry[0] = version;
            entry[1] = 0;
        }
        if (!entry[1] || ((rectangles[2] < 0x7f800000U) &&
                          (entry[5] >= 0x7f800000U || rectangles[2] > entry[5]))) {
            entry[2] = object;
            for (unsigned field = 0; field < 8; field++)
                entry[3 + field] = rectangles[field];
        }
        OSMemoryBarrier();
        entry[1]++;
    }
    OSMemoryBarrier();
    i9100_notes_shape_event_guard = 0;
}
#include "i9100_audio_target_select.h"
#include "i9100_audio_wait_diag.h"
#include "i9100_va_lock_trace.h"
#include "i9100_va_map_observation.h"
#include "i9100_early_process_diag.h"
#include "i9100_assets_observation.h"
static void i9100_ls_file_note(struct proc *p,unsigned code,void *arguments,
    unsigned argument_error,int error,uint32_t result,const arm_saved_state_t *state)
{
    if(argument_error || (strcmp(p->p_comm,"lsd") && strcmp(p->p_comm,"SpringBoard") &&
       strcmp(p->p_comm,"Preferences")) || ml_at_interrupt_context() ||
       !ml_get_interrupts_enabled() || get_preemption_level()!=0)return;
    int enabled=0;
    if(!PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1)return;
    user_addr_t path=0,path2=0;unsigned fd=UINT32_MAX,flags=0,mode=0,count=0,kind=0;
    switch(code){
    case SYS_open:case SYS_open_nocancel:{
        const struct open_args *a=arguments;path=a->path;flags=a->flags;mode=a->mode;kind=1;break;
    }
    case SYS_close:case SYS_close_nocancel:{
        const struct close_args *a=arguments;fd=a->fd;kind=2;break;
    }
    case SYS_write:case SYS_write_nocancel:case SYS_read:case SYS_read_nocancel:{
        const struct write_args *a=arguments;fd=a->fd;count=a->nbyte;break;
    }
    case SYS_mkdir:{const struct mkdir_args*a=arguments;path=a->path;mode=a->mode;break;}
    case SYS_unlink:path=((const struct unlink_args*)arguments)->path;break;
    case SYS_rename:{const struct rename_args*a=arguments;path=a->from;path2=a->to;break;}
    case SYS_stat64:path=((const struct stat64_args*)arguments)->path;break;
    case SYS_lstat64:path=((const struct lstat64_args*)arguments)->path;break;
    case SYS_getattrlist:path=((const struct getattrlist_args*)arguments)->path;break;
    case SYS_access:path=((const struct access_args*)arguments)->path;break;
    default:return;
    }
    char text[192]={0},other[192]={0};size_t copied=0;unsigned first_error=0,second_error=0;
    if(path){
        first_error=copyinstr(path,text,sizeof(text),&copied);text[191]=0;
        if(first_error && first_error!=ENAMETOOLONG)return;
        if(!i9100_ls_file_match(text) && (kind!=1 || error))return;
    }
    if(path2){second_error=copyinstr(path2,other,sizeof(other),&copied);other[191]=0;}
    i9100_ls_file_publish(p->p_pid,(unsigned)(uintptr_t)current_thread(),code,error,result,fd,
        flags,mode,count,path?text:0,path2?other:0,first_error,second_error,state->pc,state->lr,kind);
}
#define I9100_VM_OBSERVATION_IMPLEMENTATION 1
#include "../../../pexpert/arm/i9100_vm_observation.h"
static uint64_t i9100_backboard_vm_enter(struct proc *p, unsigned code,
    const void *arguments, unsigned nargs, unsigned argument_error,
    const arm_saved_state_t *state, unsigned indirect)
{
    if ((code!=SYS_mmap && code!=SYS_munmap && code!=SYS_mprotect && code!=SYS_madvise) ||
        strcmp(p->p_comm,"backboardd")) return 0;
    int enabled=0;
    if (!PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1) return 0;
    uint64_t address=0,length=0,position=0;unsigned protection=0,flags=0,fd=0;
    if (!argument_error) {
        if (code==SYS_mmap) {
            const struct mmap_args *a=arguments;
            address=a->addr;length=a->len;protection=a->prot;flags=a->flags;
            fd=a->fd;position=(uint64_t)a->pos;
        } else if (code==SYS_munmap) {
            const struct munmap_args *a=arguments;address=a->addr;length=a->len;
        } else if (code==SYS_mprotect) {
            const struct mprotect_args *a=arguments;
            address=a->addr;length=a->len;protection=a->prot;
        } else {
            const struct madvise_args *a=arguments;
            address=a->addr;length=a->len;flags=a->behav;
        }
    }
    uint32_t raw[7];for(unsigned n=0;n<7;n++)raw[n]=state->r[n+(indirect?1U:0U)];
    return i9100_vm_enter(p->p_pid,(unsigned)(uintptr_t)current_thread(),code,state->pc,state->lr,
        address,length,protection,flags,fd,position,argument_error,raw,nargs);
}

/* count +64 {pid,role,code,nargs,args[7],error,result,pc,lr,stage}. */
volatile uint32_t i9100_mdns_syscall_diag[1 + 64 * 16];
/* TCC's identity reads have independent capacity. Preserve original syscall
 * results and entry/marshalled arguments; never grant or rewrite access. */
volatile uint32_t i9100_tcc_identity_diag[1+64*20];
static void i9100_tcc_identity_note(struct proc *p, unsigned code,
    const uint32_t *args, unsigned count, int error, uint32_t result,
    const arm_saved_state_t *state)
{
    int enabled = 0;
    if (strcmp(p->p_comm, "tccd") ||
        (code != SYS_csops && code != SYS_csops_audittoken &&
         code != SYS_proc_info && code != SYS___mac_syscall) ||
        !PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) || enabled != 1) return;
    UInt32 slot = i9100_tcc_identity_diag[0];
    if (slot >= 64 || !OSCompareAndSwap(slot, slot + 1, &i9100_tcc_identity_diag[0])) return;
    volatile uint32_t *row = &i9100_tcc_identity_diag[1+slot*20];
    row[0] = p->p_pid; row[1] = code; row[2] = count;
    for (unsigned n = 0; n < 7; n++) row[3+n] = n < count ? args[n] : 0;
    row[10] = error; row[11] = result; row[12] = state->pc; row[13] = state->lr;
    row[14] = state->r[7];
    for (unsigned n = 0; n < 4; n++) row[16+n] = state->r[n];
    OSMemoryBarrier(); row[15] = 2;
}
/* count +8 {caller,stage,errno,result}; frozen launchd spawn observations. */
volatile uint32_t i9100_mdns_spawn_diag[1 + 8 * 4];
/* count +8 rows: pid,status,pc,lr,sp,fp,nframes,walk-error,frames[8],
 * error-pointer,copy-error,role,stage,text[128]. Read before exit takes locks. */
volatile uint32_t i9100_mdns_exit_user_diag[1 + 8 * 52];
/* AddressBook file operations only, original results and pathname. No file
 * contents or changes to syscall arguments. A rolling table survives retries. */
volatile uint32_t i9100_addressbook_file_diag[1+64*44];
static volatile UInt32 i9100_addressbook_file_guard;
static void i9100_addressbook_file_note(struct proc *p,unsigned code,void *args,
    int error,uint32_t result)
{
    user_addr_t path=0;uint32_t flags=0,mode=0;int enabled=0;
    switch(code){
    case SYS_open:{const struct open_args *a=args;path=a->path;flags=a->flags;mode=a->mode;break;}
    case SYS_open_nocancel:{const struct open_nocancel_args *a=args;path=a->path;flags=a->flags;mode=a->mode;break;}
    case SYS_stat64:path=((const struct stat64_args *)args)->path;break;
    case SYS_lstat64:path=((const struct lstat64_args *)args)->path;break;
    case SYS_access:path=((const struct access_args *)args)->path;break;
    case SYS_mkdir:path=((const struct mkdir_args *)args)->path;break;
    case SYS_unlink:path=((const struct unlink_args *)args)->path;break;
    case SYS_rename:path=((const struct rename_args *)args)->from;break;
    default:return;
    }
    if(!path || !PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1)return;
    char text[128]={0};size_t copied=0;
    int copy_error=copyinstr(path,text,sizeof(text),&copied);text[127]=0;
    if(copy_error && copy_error!=ENAMETOOLONG)return;
    if(!strncmp(text,"/System/",8))return; /* Shared-cache framework probes are unrelated to the data store. */
    unsigned matched=0;
    for(unsigned i=0;i+11U<=sizeof(text) && text[i];i++)
        if(!strncmp(text+i,"AddressBook",11) || !strncmp(text+i,"/Library/TCC/",13)){matched=1;break;}
    if(!matched)return;
    if(!OSCompareAndSwap(0U,1U,&i9100_addressbook_file_guard))return;
    uint32_t sequence=i9100_addressbook_file_diag[0]+1U;
    volatile uint32_t *row=&i9100_addressbook_file_diag[1+((sequence-1U)&63U)*44];
    row[0]=0;row[1]=p->p_pid;row[2]=code;row[3]=error;row[4]=result;
    row[5]=flags;row[6]=mode;row[7]=copy_error;
    memcpy((void *)&row[8],p->p_comm,16);memcpy((void *)&row[12],text,sizeof(text));
    OSMemoryBarrier();row[0]=sequence?sequence:1;i9100_addressbook_file_diag[0]=row[0];
    OSMemoryBarrier();i9100_addressbook_file_guard=0;
}

static unsigned i9100_mdns_trace_role(struct proc *p)
{
    int enabled = 0;
    unsigned role = i9100_mdns_observation_role(p->p_comm);
    return role && PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) &&
        enabled == 1 ? role : 0;
}

static void i9100_mdns_syscall_note(struct proc *p, unsigned role, unsigned code,
    const uint32_t *args, unsigned count, int error, uint32_t result,
    uint32_t pc, uint32_t lr, unsigned stage)
{
    if (!role || (!error && code != 1 && code != 97 && code != 104 &&
        code != 105 && code != 106 && code != 135 && code != 362 &&
        code != 363 && code != 369 && code != 443)) return;
    UInt32 slot = i9100_mdns_syscall_diag[0];
    if (slot >= 64 || !OSCompareAndSwap(slot, slot + 1,
        &i9100_mdns_syscall_diag[0])) return;
    volatile uint32_t *row = &i9100_mdns_syscall_diag[1 + slot * 16];
    row[0] = p->p_pid; row[1] = role; row[2] = code; row[3] = count;
    for (unsigned n = 0; n < 7; n++) row[4+n] = n < count ? args[n] : 0;
    row[11] = error; row[12] = result; row[13] = pc; row[14] = lr;
    OSMemoryBarrier(); row[15] = stage;
}

static void i9100_mdns_exit_user_note(struct proc *p, unsigned role,
    const arm_saved_state_t *state, unsigned status)
{
    if (!role || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
        (state->cpsr & 0x1fU) != 0x10U) return;
    UInt32 slot = i9100_mdns_exit_user_diag[0];
    if (slot >= 8 || !OSCompareAndSwap(slot, slot + 1,
        &i9100_mdns_exit_user_diag[0])) return;
    volatile uint32_t *row = &i9100_mdns_exit_user_diag[1 + slot * 52];
    row[0] = p->p_pid; row[1] = status; row[2] = state->pc; row[3] = state->lr;
    row[4] = state->sp; row[5] = state->r[7]; row[18] = role;
    unsigned fp = state->r[7];
    for (unsigned n = 0; n < 8; n++) {
        unsigned frame[2];
        if ((fp & 3U) || fp < state->sp || fp > 0x3ffffff8U ||
            fp - state->sp > 65536U) { row[7] = 1; break; }
        if (copyin((user_addr_t)fp, frame, sizeof(frame))) { row[7] = 2; break; }
        row[8+n] = frame[1]; row[6] = n+1;
        /* Exact 397.36 main errx return site and its verified local layout.
         * An unrelated exit never interprets its frame as an error pointer. */
        if (role == 1 && status == 71 && frame[1] >= 0x2f77U &&
            !((frame[1]-0x2f77U) & 4095U) && frame[0] >= state->sp+44U &&
            frame[0] > fp && frame[0]-state->sp <= 65536U && frame[0] < 0x40000000U) {
            unsigned pointer = 0; char text[128] = {0}; size_t copied = 0;
            int error = copyin((user_addr_t)frame[0]-44U, &pointer, sizeof(pointer));
            if (!error && pointer && pointer < 0x40000000U) {
                unsigned bound = 0x40000000U-pointer;
                if (bound > sizeof(text)-1U) bound = sizeof(text)-1U;
                error = copyinstr((user_addr_t)pointer, text, bound, &copied);
            } else if (!error) error = EFAULT;
            row[16] = pointer; row[17] = error;
            memcpy((void *)&row[20], text, sizeof(text));
        }
        if (frame[0] <= fp) break;
        fp = frame[0];
    }
    OSMemoryBarrier(); row[19] = 1;
}

/* Explicit i9100xpcdiag=1 only. No user buffers or queue state are read.
 * count, then256 records of13 uint32: pid,syscall,stage,nargs,args[7],
 * errno,result0. stage1=entered,2=returned, published last. */
volatile uint32_t i9100_workq_boundary_diag[1 + 256 * 13];
static unsigned int
i9100_workq_boundary_enter(struct proc *p, unsigned int code,
    const uint32_t *args, unsigned int count)
{
    int enabled = 0;
    UInt32 slot;
    volatile uint32_t *row;
    if ((strcmp(p->p_comm, "lsd") && strcmp(p->p_comm, "installd")) ||
        !PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) || enabled != 1)
        return 0;
    /* Thread-return and blocking kevent paths use continuations. Observe
     * registration, opening, support/thread requests and nonblocking
     * kevent change submission, whose normal returns are meaningful. */
    if (code != 366 && code != 367 &&
        !(code == 368 && count == 4 && (args[0] == 0x10 || args[0] == 0x20)) &&
        !(code == 369 && count == 7 && args[2] && !args[4]))
        return 0;
    slot = i9100_workq_boundary_diag[0];
    if (slot >= 256 || !OSCompareAndSwap(slot, slot + 1, &i9100_workq_boundary_diag[0])) return 0;
    row = &i9100_workq_boundary_diag[1 + slot * 13];
    row[0] = p->p_pid; row[1] = code; row[3] = count;
    for (unsigned i = 0; i < 7; i++) row[4+i] = i < count ? args[i] : 0;
    OSMemoryBarrier(); row[2] = 1;
    return slot + 1;
}

static void
i9100_workq_boundary_exit(unsigned int slot, int error, uint32_t result)
{
    volatile uint32_t *row;
    if (!slot || slot > 256) return;
    row = &i9100_workq_boundary_diag[1 + (slot - 1) * 13];
    row[11] = error; row[12] = result;
    OSMemoryBarrier(); row[2] = 2;
}

/* Read back after boot even if the early console ring has overflowed.
 * count, then eight {caller_pid, stage(1 enter/2 return), errno, value0}. */
volatile uint32_t i9100_dist_spawn_diag[33];
#endif

#if BOARD_CONFIG_ARMPBA8
extern volatile uint32_t ios7lab_preferences_mach_header;

__attribute__((noinline)) void
ios7lab_preferences_user_marker(struct proc *p, uint32_t mach_header)
{
	__asm__ volatile("" : : "r"(p), "r"(mach_header) : "memory");
}

/* Ordinary syslogd-only I/O observation, independent of old syscall tracing.
 * 32 atomically reserved calls produce at most64 lines. Never reads log data,
 * iovec entries, or user stat output, and never changes original arguments. */
static unsigned int
ios7lab_syslogd_io_enter(struct proc *p, unsigned int code, void *arguments)
{
    static volatile UInt32 call_count = 0;
    UInt32 old_count;
    int vmabi = 0, fd = -1, flags = 0, mode = 0, cmd = 0, whence = 0;
    int path_error = 0, count_is_iov = 0;
    unsigned long long count = 0, argument = 0;
    long long offset = 0;
    char pathname[256];
    const char *path = "<none>";
    user_addr_t user_path = 0;
    size_t copied = 0;
    boolean_t has_path = FALSE;
    boolean_t interested = code == SYS_open || code == SYS_open_nocancel ||
        code == SYS_write || code == SYS_write_nocancel ||
        code == SYS_writev || code == SYS_writev_nocancel ||
        code == SYS_close || code == SYS_close_nocancel ||
        code == SYS_fstat64 || code == SYS_fcntl ||
        code == SYS_fcntl_nocancel || code == SYS_lseek;
    if (!interested || strncmp(p->p_comm, "syslogd", sizeof(p->p_comm)) ||
        !PE_parse_boot_argn("ios7lab_vmabi", &vmabi, sizeof(vmabi)) || vmabi != 1)
        return 0;
    old_count = call_count;
    /* Drop a contended diagnostic instead of waiting in a syscall path. */
    if (old_count >= 32 || !OSCompareAndSwap(old_count, old_count + 1, &call_count))
        return 0;

    /* Inspect only already-marshaled kernel argument structures, using each
     * call's actual generated type. Original user pointers remain untouched. */
    switch (code) {
    case SYS_open: {
        const struct open_args *a = arguments;
        user_path = a->path; flags = a->flags; mode = a->mode; has_path = TRUE; break;
    }
    case SYS_open_nocancel: {
        const struct open_nocancel_args *a = arguments;
        user_path = a->path; flags = a->flags; mode = a->mode; has_path = TRUE; break;
    }
    case SYS_write: {
        const struct write_args *a = arguments;
        fd = a->fd; count = (unsigned long long)a->nbyte; break;
    }
    case SYS_write_nocancel: {
        const struct write_nocancel_args *a = arguments;
        fd = a->fd; count = (unsigned long long)a->nbyte; break;
    }
    case SYS_writev: {
        const struct writev_args *a = arguments;
        fd = a->fd; count = a->iovcnt; count_is_iov = 1; break;
    }
    case SYS_writev_nocancel: {
        const struct writev_nocancel_args *a = arguments;
        fd = a->fd; count = a->iovcnt; count_is_iov = 1; break;
    }
    case SYS_close: fd = ((const struct close_args *)arguments)->fd; break;
    case SYS_close_nocancel: fd = ((const struct close_nocancel_args *)arguments)->fd; break;
    case SYS_fstat64: fd = ((const struct fstat64_args *)arguments)->fd; break;
    case SYS_fcntl: {
        const struct fcntl_args *a = arguments;
        fd = a->fd; cmd = a->cmd; argument = (unsigned long long)a->arg; break;
    }
    case SYS_fcntl_nocancel: {
        const struct fcntl_nocancel_args *a = arguments;
        fd = a->fd; cmd = a->cmd; argument = (unsigned long long)a->arg; break;
    }
    case SYS_lseek: {
        const struct lseek_args *a = arguments;
        fd = a->fd; offset = (long long)a->offset; whence = a->whence; break;
    }
    }
    if (has_path) {
        pathname[0] = 0;
        path_error = copyinstr(user_path, pathname, sizeof(pathname), &copied);
        if (!path_error) {
            size_t i;
            for (i = 0; i < sizeof(pathname) && pathname[i]; ++i)
                if (pathname[i] == '\n' || pathname[i] == '\r') pathname[i] = '?';
            path = pathname;
        }
        else path = "<copyinstr-error>";
    }
    printf("IOS7LAB SYSLOGIO ENTER call=%u pid=%d code=%u name=%s fd=%d flags=%x mode=%o count=%llu iov-count=%d cmd=%d arg=%llx offset=%lld whence=%d path-copy-error=%d path-bytes=%u path=%s\n",
        (unsigned)old_count + 1, p->p_pid, code, syscallnames[code], fd, flags, mode,
        count, count_is_iov, cmd, argument, offset, whence, path_error, (unsigned)copied, path);
    return (unsigned)old_count + 1;
}


#endif

#if IOS7_COMPAT_PLATFORM
/* iOS6 and iOS7 ARM psynch stubs save16bytes and expose r0..r6 only.
 * Their remaining4 argument words stay at the caller stack+12, hence
 * saved userSP+28. Native register layout and generated structs already
 * agree: do not reorder sequence words or alter synchronization semantics. */
static int
ios7lab_psynch_stack_tail(uint32_t code, uint32_t userSP,
                         uint32_t *arguments, unsigned argumentWords)
{
    uint32_t tail[4];
    int error;
    if (code != 303 && code != 304 && code != 305) return 0;
    if (argumentWords != 11) return EINVAL;
    if ((userSP & 3U) || userSP > 0xffffffffU - 44U) return EFAULT;
    error = copyin((user_addr_t)(userSP + 28U), tail, sizeof(tail));
    if (error) return error;
    memcpy(arguments + 7, tail, sizeof(tail));
    return 0;
}

static boolean_t
arm_psynch_needs_stack_tail(uint32_t code, boolean_t indirect)
{
    if (indirect || (code != 303 && code != 304 && code != 305)) return FALSE;
#if BOARD_CONFIG_EXYNOS4210_I9100
    /* This is native ARM syscall argument marshalling, also required by
     * iOS6. The VM compatibility switch must not substitute r7..r10 for
     * the caller's flags/timeouts and change mutex/cvar semantics. */
    return TRUE;
#else
    return ios7_compat_vmabi_enabled();
#endif
}


/* Scoped legacy event-queue compatibility: a real kqueue and CLOEXEC,
 * intentionally without fd-guard enforcement, as in the accepted QEMU path. */
static int
ios7lab_guarded_kqueue(struct proc *p, user_addr_t guard_addr,
                      uint32_t guard_flags, int32_t *retval)
{
    uint64_t guard;
    int error, queue_fd, ignored = 0;
    struct fcntl_args fdflags;
    struct close_args closeargs;
    static unsigned int logs = 0;

    /* Original 2422 ABI requires GUARD_DUP and accepts only bits 0..3. */
    if (!(guard_flags & 2U) || (guard_flags & ~15U))
        return EINVAL;
    error = copyin(guard_addr, &guard, sizeof(guard));
    if (error)
        return error;
    if (!guard)
        return EINVAL;
    error = kqueue(p, NULL, retval);
    if (error)
        return error;
    queue_fd = *retval;
    bzero(&fdflags, sizeof(fdflags));
    fdflags.fd = queue_fd;
    fdflags.cmd = F_SETFD;
    fdflags.arg = FD_CLOEXEC;
    error = fcntl(p, &fdflags, &ignored);
    if (error) {
        bzero(&closeargs, sizeof(closeargs));
        closeargs.fd = queue_fd;
        (void)close(p, &closeargs, &ignored);
        *retval = 0;
        return error;
    }
    if (logs++ < 24)
        printf("IOS7LAB guarded_kqueue pid=%d fd=%d flags=%x real-queue cloexec guard-enforcement-bypassed\n",
               p->p_pid, queue_fd, guard_flags);
    return 0;
}
#endif

/*
 * Function:	unix_syscall
 *
 * Inputs:	regs	- pointer to arm save area
 *
 * Outputs:	none
 */
/* sy_narg is a count, never a last index. Limit the copy before any store;
 * return-value initialization must not alias live syscall arguments. */
static int arm_syscall_store_args(uint32_t *arguments, unsigned capacity,
    const uint32_t *registers, unsigned count, int indirect)
{
    unsigned first = indirect ? 1U : 0U;
    if (count > capacity || count > 12U-first) return EINVAL;
    for (unsigned i = 0; i < count; i++) arguments[i] = registers[i+first];
    return 0;
}

#if BOARD_CONFIG_EXYNOS4210_I9100
/* fleh_swi saves LR_svc as the next user PC. ERESTART is an internal BSD
 * request to repeat that instruction with the original argument registers;
 * it is neither a user error nor a reason to panic. ARM SVC is four bytes,
 * Thumb SVC two. The normal signal delivery path still runs on return. */
volatile uint32_t i9100_syscall_restart_diag[1+16*10];
static void i9100_arm_syscall_restart(arm_saved_state_t *state,unsigned code)
{
    unsigned before=state->pc,width=(state->cpsr&(1U<<5))?2U:4U;
    state->pc-=width;
    state->cpsr&=~(1U<<29);
    int enabled=0;
    if(!PE_parse_boot_argn("i9100xpcdiag",&enabled,sizeof(enabled)) || enabled!=1)return;
    unsigned count=i9100_syscall_restart_diag[0];
    if(count>=16 || !OSCompareAndSwap(count,count+1,&i9100_syscall_restart_diag[0]))return;
    volatile uint32_t *r=&i9100_syscall_restart_diag[1+count*10];
    r[1]=current_proc()->p_pid;r[2]=code;r[3]=before;r[4]=state->pc;
    r[5]=width;r[6]=state->cpsr;r[7]=state->r[0];r[8]=state->r[1];r[9]=state->r[12];
    OSMemoryBarrier();r[0]=count+1;
}
#endif

#if BOARD_CONFIG_EXYNOS4210_I9100
/* iOS6 also calls the descriptor-guard extensions above this kernel's
 * sysent table. Preserve descriptor operations; this bring-up port does
 * not enforce userland guard tokens (same policy as guarded_kqueue). */
static int i9100_fdguard_dispatch(struct proc *p, unsigned int code,
    const uint32_t *args, int32_t *retval)
{
    if (code == 441) {
        struct open_nocancel_args a;
        bzero(&a, sizeof(a));
        a.path = (user_addr_t)args[0]; a.flags = args[3]; a.mode = args[4];
        return open_nocancel(p, &a, retval);
    }
    if (code == 442) {
        struct close_nocancel_args a;
        bzero(&a, sizeof(a)); a.fd = args[0];
        return close_nocancel(p, &a, retval);
    }
    if (code == 443) return kqueue(p, NULL, retval);
    if (code == 444) return 0;
    return ENOSYS;
}
#endif

void unix_syscall(arm_saved_state_t * state)
{
    thread_t thread;
    void *vt;
    unsigned int code;
    struct sysent *callp;
    int error = 0;
    vm_offset_t params;
    struct proc *p;
    struct uthread *uthread;
    boolean_t args_in_uthread;
    boolean_t is_vfork;

    assert(state != NULL);
    thread = current_thread();
    uthread = get_bsdthread_info(thread);

    /*
     * Get the approriate proc; may be different from task's for vfork()
     */
    is_vfork = uthread->uu_flag & UT_VFORK;
    if (__improbable(is_vfork != 0))
        p = current_proc();
    else
        p = (struct proc *) get_bsdtask_info(current_task());

    /*
     * Verify that we are not being called from a task without a proc
     */
    if (__improbable(p == NULL)) {
        state->r[0] = EPERM;
        task_terminate_internal(current_task());
        thread_exception_return();
        /*
         * NOTREACHED
         */
    }

    /*
     * Current syscall number is in r12 on ARM
     */
    boolean_t shift_args = FALSE;

    state->cpsr &= ~(1 << 29);  /* C-bit IIRC, turn this into a Define */
    code = state->r[12];

    /*
     * Delayed binding of thread credential to process credential, if we
     * are not running with an explicitly set thread credential.
     */
    kauth_cred_uthread_update(uthread, p);

    callp = (code >= NUM_SYSENT) ? &sysent[63] : &sysent[code];
    if (__improbable(callp == sysent)) {
        /*
         * indirect system call... system call number
         * passed as 'arg0'
         */
        code = state->r[0];
        callp = (code >= NUM_SYSENT) ? &sysent[63] : &sysent[code];
        shift_args = TRUE;
    }

#if defined(BOARD_CONFIG_QSD8250_LEO)
    ios7leo_frontier_bsd_entry(state,code);
#endif
#if IOS7_COMPAT_PLATFORM
    boolean_t lab_guarded_queue = code == 443 && ios7_compat_vmabi_enabled();
#endif

    int arm_argument_error = arm_syscall_store_args(uthread->uu_arg,
        sizeof(uthread->uu_arg)/sizeof(uthread->uu_arg[0]), state->r,
        (unsigned)callp->sy_narg, shift_args);

#if IOS7_COMPAT_PLATFORM
    int lab_psynch_argument_error = 0;
    if (!arm_argument_error && arm_psynch_needs_stack_tail(code, shift_args)) {
        lab_psynch_argument_error = ios7lab_psynch_stack_tail((uint32_t)code,
            state->sp, (uint32_t *)uthread->uu_arg, (unsigned)callp->sy_narg);
    }
#endif

    /*
     * Set return values
     */
    uthread->uu_flag |= UT_NOTCANCELPT;
    uthread->uu_rval[0] = 0;
    uthread->uu_rval[1] = 0;

#if BOARD_CONFIG_EXYNOS4210_I9100
    unsigned int i9100_workq_trace = arm_argument_error ? 0 :
        i9100_workq_boundary_enter(p, code, (const uint32_t *)uthread->uu_arg,
                                  (unsigned)callp->sy_narg);
    unsigned mdns_role = i9100_mdns_trace_role(p);
    uint32_t mdns_args[7] = {0}, mdns_pc = state->pc, mdns_lr = state->lr;
    if (mdns_role && !arm_argument_error) {
        unsigned count = (unsigned)callp->sy_narg;
        for (unsigned n = 0; n < 7 && n < count; n++) mdns_args[n] = uthread->uu_arg[n];
        if (code == 1) {
            i9100_mdns_syscall_note(p, mdns_role, code, mdns_args, count,
                0, 0, mdns_pc, mdns_lr, 1);
            i9100_mdns_exit_user_note(p, mdns_role, state, mdns_args[0]);
        }
    }
    unsigned mdns_spawn_slot = 0;
    if (!arm_argument_error && code == 244 && i9100_mdns_spawn_diag[0] < 8) {
        int enabled = 0;
        if (PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) && enabled == 1) {
            const struct posix_spawn_args *a = (const void *)uthread->uu_arg;
            char path[128]; size_t copied = 0;
            if (!copyinstr(a->path, path, sizeof(path), &copied) &&
                !strcmp(path, "/usr/sbin/mDNSResponder")) {
                UInt32 slot = i9100_mdns_spawn_diag[0];
                if (slot < 8 && OSCompareAndSwap(slot, slot+1, &i9100_mdns_spawn_diag[0])) {
                    mdns_spawn_slot = slot+1;
                    i9100_mdns_spawn_diag[1+slot*4] = p->p_pid;
                    OSMemoryBarrier(); i9100_mdns_spawn_diag[2+slot*4] = 1;
                }
            }
        }
    }
    /* The distributed-notification service is demanded while SpringBoard
     * waits on LaunchServices. Observe its actual spawn result instead of
     * inferring absence from a missing process. At most eight attempts. */
    static unsigned i9100_dist_spawn_attempts;
    boolean_t i9100_dist_spawn_trace = FALSE;
    unsigned i9100_dist_spawn_slot = 0;
    if (!arm_argument_error && code == 244 && i9100_dist_spawn_attempts < 8) {
        const struct posix_spawn_args *spawn_args = (const void *)uthread->uu_arg;
        char path[128]; size_t copied = 0;
        if (!copyinstr(spawn_args->path, path, sizeof(path), &copied) &&
            !strcmp(path, "/usr/sbin/distnoted")) {
            i9100_dist_spawn_trace = TRUE;
            i9100_dist_spawn_slot = i9100_dist_spawn_attempts;
            ++i9100_dist_spawn_attempts;
            i9100_dist_spawn_diag[0] = i9100_dist_spawn_attempts;
            i9100_dist_spawn_diag[1 + 4*i9100_dist_spawn_slot] = p->p_pid;
            i9100_dist_spawn_diag[2 + 4*i9100_dist_spawn_slot] = 1;
            printf("I9100 DISTSPAWN enter attempt=%u caller=%d path=%s\n",
                   i9100_dist_spawn_attempts, p->p_pid, path);
        }
    }
#endif

#if BOARD_CONFIG_ARMPBA8
    unsigned int lab_syslog_io_index = ios7lab_syslogd_io_enter(p, code, (void *)uthread->uu_arg);
#endif
    AUDIT_SYSCALL_ENTER(code, p, uthread);
#if BOARD_CONFIG_EXYNOS4210_I9100
    uint64_t i9100_vm_sequence=i9100_backboard_vm_enter(p,code,uthread->uu_arg,
        (unsigned)callp->sy_narg,arm_argument_error,state,shift_args);
#endif
#if BOARD_CONFIG_ARMPBA8
    static boolean_t lab_preferences_marker_seen = FALSE;
    int lab_marker_enabled = 0;
    if (!lab_preferences_marker_seen &&
        !strncmp(p->p_comm, "Preferences", sizeof(p->p_comm)) &&
        PE_parse_boot_argn("ios7lab_vmabi", &lab_marker_enabled, sizeof(lab_marker_enabled)) &&
        lab_marker_enabled == 1) {
        lab_preferences_marker_seen = TRUE;
		ios7lab_preferences_user_marker(p, ios7lab_preferences_mach_header);
    }
    unsigned int lab_trace_index = 0;
    static unsigned int lab_trace_count[32] = {0};
    static unsigned int lab_trace_late_count[32] = {0};
    int lab_trace_enabled = 0;
    boolean_t lab_interest = code == SYS_csops || code == SYS_csops_audittoken || code == SYS_proc_info || code == SYS_exit || code >= NUM_SYSENT;
    boolean_t lab_path_interest = code == SYS_open || code == SYS_open_nocancel ||
        code == SYS_stat64 || code == SYS_lstat64 || code == SYS_access || code == SYS_execve;
    boolean_t lab_preferences_path = p->p_pid > 0 && p->p_pid < 32 &&
        !strncmp(p->p_comm, "Preferences", sizeof(p->p_comm)) && lab_path_interest &&
        lab_trace_count[p->p_pid] < 1200;
    if (p->p_pid > 0 && p->p_pid < 32 &&
        (lab_trace_count[p->p_pid] < 300 || lab_preferences_path ||
         (lab_interest && lab_trace_late_count[p->p_pid] < 64)) &&
        code != SYS_sigprocmask &&
        PE_parse_boot_argn("ios7lab_syscalls", &lab_trace_enabled, sizeof(lab_trace_enabled)) &&
        lab_trace_enabled == 1) {
        if (lab_trace_count[p->p_pid] >= 300) ++lab_trace_late_count[p->p_pid];
        lab_trace_index = ++lab_trace_count[p->p_pid];
        const uint32_t *lab_regs = &state->r[shift_args ? 1 : 0];
        printf("IOS7LAB pid=%d syscall %u ENTER %u %s raw_regs=%08x,%08x,%08x,%08x,%08x,%08x\n",
               p->p_pid, lab_trace_index, code, lab_guarded_queue ? "guarded_kqueue_np" : syscallnames[code >= NUM_SYSENT ? 63 : code],
               lab_regs[0], lab_regs[1], lab_regs[2], lab_regs[3], lab_regs[4], lab_regs[5]);
        if (lab_path_interest) {
            char lab_path[192];
            size_t lab_copied = 0;
            int lab_copy = copyinstr((user_addr_t)uthread->uu_arg[0], lab_path,
                                    sizeof(lab_path), &lab_copied);
            if (lab_copy == 0)
                printf("IOS7LAB pid=%d syscall %u PATH %s\n", p->p_pid, lab_trace_index, lab_path);
        }
    }
#endif
#if BOARD_CONFIG_EXYNOS4210_I9100
    if(!arm_argument_error){
        if (code == SYS_getpid)
            i9100_notes_shape_note(p, state);
        i9100_va_event_note(p,code,state);
        i9100_va_note(p,code,state);
    }
    i9100_audio_wait_note(p,code,arm_argument_error,state);
    i9100_early_process_note(p,code);
    i9100_assets_note(p,code,(void *)uthread->uu_arg,arm_argument_error,1,0,0,state);
#endif
    if (arm_argument_error) {
        error = arm_argument_error;
    } else
#if IOS7_COMPAT_PLATFORM
    if (lab_psynch_argument_error) {
        error = lab_psynch_argument_error;
    } else if (lab_guarded_queue) {
        unsigned int first = shift_args ? 1 : 0;
        error = ios7lab_guarded_kqueue(p, (user_addr_t)state->r[first],
                                      state->r[first + 1], &uthread->uu_rval[0]);
    } else
#endif
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (code >= 441 && code <= 444) {
        error = i9100_fdguard_dispatch(p, code, &state->r[shift_args ? 1 : 0],
            &uthread->uu_rval[0]);
    } else
#endif
    error = (*(callp->sy_call)) (p, (void *) uthread->uu_arg, &(uthread->uu_rval[0]));
#if BOARD_CONFIG_EXYNOS4210_I9100
    i9100_vm_leave(i9100_vm_sequence,p->p_pid,(unsigned)(uintptr_t)current_thread(),
        error,(uint32_t)uthread->uu_rval[0],(uint32_t)uthread->uu_rval[1]);
    i9100_tcc_identity_note(p, code, (const uint32_t *)uthread->uu_arg,
        (unsigned)callp->sy_narg, error, (uint32_t)uthread->uu_rval[0], state);
    i9100_workq_boundary_exit(i9100_workq_trace, error, (uint32_t)uthread->uu_rval[0]);
    i9100_addressbook_file_note(p,code,(void *)uthread->uu_arg,error,(uint32_t)uthread->uu_rval[0]);
    i9100_ls_file_note(p,code,(void *)uthread->uu_arg,arm_argument_error,error,
        (uint32_t)uthread->uu_rval[0],state);
    i9100_assets_note(p,code,(void *)uthread->uu_arg,arm_argument_error,2,error,
        (uint32_t)uthread->uu_rval[0],state);
    i9100_va_map_note(p,code,(const struct mmap_args *)uthread->uu_arg,
        arm_argument_error,error,(uint32_t)uthread->uu_rval[0],state);
    if (mdns_role) i9100_mdns_syscall_note(p, mdns_role, code, mdns_args,
        (unsigned)callp->sy_narg, error, (uint32_t)uthread->uu_rval[0], mdns_pc, mdns_lr, 2);
    if (mdns_spawn_slot) {
        volatile uint32_t *row = &i9100_mdns_spawn_diag[1+(mdns_spawn_slot-1)*4];
        row[2] = error; row[3] = (uint32_t)uthread->uu_rval[0];
        OSMemoryBarrier(); row[1] = 2;
    }
    if (i9100_dist_spawn_trace) {
        i9100_dist_spawn_diag[3 + 4*i9100_dist_spawn_slot] = (unsigned)error;
        i9100_dist_spawn_diag[4 + 4*i9100_dist_spawn_slot] = (unsigned)uthread->uu_rval[0];
        i9100_dist_spawn_diag[2 + 4*i9100_dist_spawn_slot] = 2;
        printf("I9100 DISTSPAWN result caller=%d error=%d value0=%u value1=%u\n",
               p->p_pid, error, (unsigned)uthread->uu_rval[0], (unsigned)uthread->uu_rval[1]);
    }
#endif
    AUDIT_SYSCALL_EXIT(code, p, uthread, error);
#if BOARD_CONFIG_ARMPBA8
    if (lab_syslog_io_index)
        printf("IOS7LAB SYSLOGIO EXIT call=%u pid=%d code=%u error=%d result0=%08x result1=%08x\n",
            lab_syslog_io_index, p->p_pid, code, error,
            (unsigned)uthread->uu_rval[0], (unsigned)uthread->uu_rval[1]);
#endif
#if BOARD_CONFIG_ARMPBA8
    if (lab_trace_index)
        printf("IOS7LAB pid=%d syscall %u EXIT error=%d values=%08x,%08x\n",
               p->p_pid, lab_trace_index, error, (unsigned)uthread->uu_rval[0], (unsigned)uthread->uu_rval[1]);
#endif

#if 0
    kprintf("SYSCALL: %s (%d, routine %p), args %p, return %x (%x, %x) pc 0x%08x\n", syscallnames[code >= NUM_SYSENT ? 63 : code], code, callp->sy_call, (void *) uthread->uu_arg, error, uthread->uu_rval[0], uthread->uu_rval[1], state->pc);
#endif

#if CONFIG_MACF
    mac_thread_userret(code, error, thread);
#endif

#if BOARD_CONFIG_EXYNOS4210_I9100
    /* Successful dyld shared-region check/map precedes native GS metrics.
     * Use only the returned cache base or kernel-validated slide; the helper
     * admits exact original UI owners and never changes the syscall result. */
    if(!error && (code==294U || code==438U)){
        uint64_t hint=code==294U?((struct shared_region_check_np_args *)uthread->uu_arg)->start_address:
            ((struct shared_region_map_and_slide_np_args *)uthread->uu_arg)->slide;
        error=i9100_ui_density_region_completed(p,state->pc,state->cpsr,code,hint);
        if(error)psignal(p,SIGKILL);
    }
    if(!error && code==372U){
        error=i9100_ui_density_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_lockbar_layout_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_setup_dev_finish_bootstrap(p);
        if(!error)error=i9100_quiet_charge_bootstrap(p);
        if(!error)error=i9100_ui_sounds_unavailable_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_slab_publication_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_hid_execution_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_ui_execution_bootstrap(p,state->pc,state->cpsr);
        if(!error)error=i9100_notes_background_prepare(p,state->pc,state->cpsr);
        if(!error)error=i9100_cal_artwork_prepare(p,state->pc,state->cpsr);
        if(!error)error=i9100_setup_native_disable_classic_prepare(p,state->pc,state->cpsr);
        if(!error)error=i9100_global_keyboard_width_prepare(p,state->pc,state->cpsr);
        if(!error)error=i9100_switcher_fix_prepare(p,state->pc,state->cpsr);
        if(error)psignal(p,SIGKILL);
    }
    if(!error && code==20U)i9100_hid_execution_note(p,state->pc,state->sp,state->r[0]);
    if(!error && code==20U)i9100_ui_sounds_unavailable_note(p,state->pc,state->r[0]);
    if(!error && code==20U)i9100_slab_publication_note(p,state->pc,state->sp);
    if(!error && code==20U)i9100_ui_execution_note(p,state->pc,state->sp,state->r[0]);
    if(!error && code==20U)i9100_ui_density_note(p,state->pc,state->sp,state->r[0]);
#endif
    if (error)
        state->cpsr |= (1 << 29);  /* C-bit IIRC, turn this into a Define */
#if BOARD_CONFIG_EXYNOS4210_I9100
    if(!error){
        i9100_icon_assets_prepare(p,code,state);
        i9100_audio_property_lock_prepare(p,code,state);
    }
#endif

    if (error == ERESTART) {
#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_arm_syscall_restart(state,code);
#else
        panic("unix_syscall: restarting syscall\n");
#endif
    } else if(error != EJUSTRETURN) {
        if(error) {
            state->r[0] = error;
        } else { /* Not error. */
            switch(callp->sy_return_type) {
                case _SYSCALL_RET_INT_T:
                    state->r[0] = (int)uthread->uu_rval[0];
                    state->r[1] = (int)uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_UINT_T:
                    state->r[0] = (u_int)uthread->uu_rval[0];
                    state->r[1] = (u_int)uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_OFF_T:
                case _SYSCALL_RET_UINT64_T:
                    state->r[0] = uthread->uu_rval[0];
                    state->r[1] = uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_ADDR_T:
                case _SYSCALL_RET_SIZE_T:
                case _SYSCALL_RET_SSIZE_T: {
                    user_addr_t *retp = (user_addr_t *)&uthread->uu_rval[0];
                    state->r[0] = *retp;
                    state->r[1] = 0;
                }
                    break;
                case _SYSCALL_RET_NONE:
                    break;
                default:
                    panic("unix_syscall: unknown return type");
                    break;
            }
        }
    }

#if BOARD_CONFIG_EXYNOS4210_I9100
    if(!error && code==372U)i9100_hid_execution_resume(p,&state->pc,&state->cpsr);
#endif
    uthread->uu_flag &= ~UT_NOTCANCELPT;

    /*
     * panic if funnel is held
     */
    syscall_exit_funnelcheck();

    if (uthread->uu_lowpri_window) {
        /*
         * task is marked as a low priority I/O type
         * and the I/O we issued while in this system call
         * collided with normal I/O operations... we'll
         * delay in order to mitigate the impact of this
         * task on the normal operation of the system
         */
        throttle_lowpri_io(TRUE);
    }

#if defined(BOARD_CONFIG_QSD8250_LEO)
    ios7leo_frontier_bsd_return(state,error);
#endif

    thread_exception_return();
}

#if BOARD_CONFIG_EXYNOS4210_I9100
/* A blocked syscall returns through unix_syscall_return, bypassing the
 * synchronous dispatcher tail that normally sets Carry. libsystem_kernel's
 * ARM SVC stub branches to its errno veneer only when Carry is set. */
static void i9100_arm_syscall_error(arm_saved_state_t *state,int error)
{
    state->r[0]=(uint32_t)error;
    state->cpsr|=1U<<29;
}
#endif

void unix_syscall_return(int error)
{
    thread_t thread_act;
    struct uthread *uthread;
    struct proc *proc;
    arm_saved_state_t *state;
    unsigned int code = 0;
    struct sysent *callp;

    thread_act = current_thread();
    proc = current_proc();
    uthread = get_bsdthread_info(thread_act);

    state = find_user_regs(thread_act);

    if (state->r[12] != 0)
        code = state->r[12];

    callp = (code >= NUM_SYSENT) ? &sysent[63] : &sysent[code];

    AUDIT_SYSCALL_EXIT(code, proc, uthread, error);

    if (error == ERESTART) {
#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_arm_syscall_restart(state,code);
#else
        panic("unix_syscall: restarting syscall\n");
#endif
    } else if(error != EJUSTRETURN) {
        if(error) {
#if BOARD_CONFIG_EXYNOS4210_I9100
            i9100_arm_syscall_error(state,error);
#else
            state->r[0] = error;
#endif
        } else { /* Not error. */
            switch(callp->sy_return_type) {
                case _SYSCALL_RET_INT_T:
                    state->r[0] = uthread->uu_rval[0];
                    state->r[1] = uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_UINT_T:
                    state->r[0] = (u_int)uthread->uu_rval[0];
                    state->r[1] = (u_int)uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_OFF_T:
                case _SYSCALL_RET_UINT64_T:
                    state->r[0] = uthread->uu_rval[0];
                    state->r[1] = uthread->uu_rval[1];
                    break;
                case _SYSCALL_RET_ADDR_T:
                case _SYSCALL_RET_SIZE_T:
                case _SYSCALL_RET_SSIZE_T: {
                    user_addr_t *retp = (user_addr_t *)&uthread->uu_rval[0];
                    state->r[0] = *retp;
                    state->r[1] = 0;
                }
                    break;
                case _SYSCALL_RET_NONE:
                    break;
                default:
                    panic("unix_syscall: unknown return type");
                    break;
            }
            state->cpsr &= ~(1 << 29);  /* C-bit IIRC, turn this into a Define */
        }
    }

    uthread->uu_flag &= ~UT_NOTCANCELPT;

#if FUNNEL_DEBUG
    /*
     * if we're holding the funnel panic
     */
    syscall_exit_funnelcheck();
#endif /* FUNNEL_DEBUG */

    if (uthread->uu_lowpri_window) {
        /*
         * task is marked as a low priority I/O type
         * and the I/O we issued while in this system call
         * collided with normal I/O operations... we'll
         * delay in order to mitigate the impact of this
         * task on the normal operation of the system
         */
        throttle_lowpri_io(TRUE);
    }
    if (kdebug_enable && (code != 180)) {
        if (callp->sy_return_type == _SYSCALL_RET_SSIZE_T)
            KERNEL_DEBUG_CONSTANT(BSDDBG_CODE(DBG_BSD_EXCP_SC, code) | DBG_FUNC_END, error, uthread->uu_rval[1], 0, 0, 0);
        else
            KERNEL_DEBUG_CONSTANT(BSDDBG_CODE(DBG_BSD_EXCP_SC, code) | DBG_FUNC_END, error, uthread->uu_rval[0], uthread->uu_rval[1], 0, 0);
    }

#if defined(BOARD_CONFIG_QSD8250_LEO)
    ios7leo_frontier_bsd_return(state,error);
#endif

    thread_exception_return();
    /*
     * NOTREACHED
     */
}
