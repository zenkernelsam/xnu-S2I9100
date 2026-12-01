/*
 * Copyright (c) 2000-2007 Apple Inc. All rights reserved.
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
 * @OSF_COPYRIGHT@
 */
/* 
 * Mach Operating System
 * Copyright (c) 1991,1990,1989 Carnegie Mellon University
 * All Rights Reserved.
 * 
 * Permission to use, copy, modify and distribute this software and its
 * documentation is hereby granted, provided that both the copyright
 * notice and this permission notice appear in all copies of the
 * software, derivative works or modified versions, and any portions
 * thereof, and that both notices appear in supporting documentation.
 * 
 * CARNEGIE MELLON ALLOWS FREE USE OF THIS SOFTWARE IN ITS "AS IS"
 * CONDITION.  CARNEGIE MELLON DISCLAIMS ANY LIABILITY OF ANY KIND FOR
 * ANY DAMAGES WHATSOEVER RESULTING FROM THE USE OF THIS SOFTWARE.
 * 
 * Carnegie Mellon requests users of this software to return to
 * 
 *  Software Distribution Coordinator  or  Software.Distribution@CS.CMU.EDU
 *  School of Computer Science
 *  Carnegie Mellon University
 *  Pittsburgh PA 15213-3890
 * 
 * any improvements or extensions that they make and grant Carnegie Mellon
 * the rights to redistribute these changes.
 */
/*
 * NOTICE: This file was modified by McAfee Research in 2004 to introduce
 * support for mandatory and extensible security protections.  This notice
 * is included in support of clause 2.2 (b) of the Apple Public License,
 * Version 2.0.
 * Copyright (c) 2005 SPARTA, Inc.
 */
/*
 */
/*
 *	File:	ipc/mach_msg.c
 *	Author:	Rich Draves
 *	Date:	1989
 *
 *	Exported message traps.  See mach/message.h.
 */

#include <mach/mach_types.h>
#include <mach/kern_return.h>
#include <mach/port.h>
#include <mach/message.h>
#include <mach/mig_errors.h>
#include <mach/mach_traps.h>

#include <kern/kern_types.h>
#include <kern/assert.h>
#include <kern/counters.h>
#include <kern/cpu_number.h>
#include <kern/ipc_kobject.h>
#include <kern/ipc_mig.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/lock.h>
#include <kern/sched_prim.h>
#include <kern/exception.h>
#include <kern/misc_protos.h>
#include <kern/kalloc.h>
#include <kern/processor.h>
#include <kern/syscall_subr.h>

#include <vm/vm_map.h>

#include <ipc/ipc_types.h>
#include <ipc/ipc_kmsg.h>
#include <ipc/ipc_mqueue.h>
#include <ipc/ipc_object.h>
#include <ipc/ipc_notify.h>
#include <ipc/ipc_port.h>
#include <ipc/ipc_pset.h>
#include <ipc/ipc_space.h>
#include <ipc/ipc_entry.h>

#include <machine/machine_routines.h>
#include <security/mac_mach_internal.h>

#include <sys/kdebug.h>
#if BOARD_CONFIG_QSD8250_LEO
#include <mach/mach_time.h>
#include <libsa/string.h>
extern int proc_pid(struct proc *);
extern int proc_pidversion(struct proc *);
extern char *proc_name_address(void *);
#include "IOS7LeoPreferencesRPC060.h"
#endif
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
#include <pexpert/pexpert.h>
#include <libsa/string.h>
#include <libkern/OSAtomic.h>
extern int proc_selfpid(void);
extern void proc_name(int pid, char *buffer, int size);

/* Header-only protocol boundaries. These IDs do not identify an XPC command. */
static volatile UInt32 ios7lab_xpc_lines, ios7lab_asl_lines;
#if BOARD_CONFIG_EXYNOS4210_I9100
/* Opt-in metadata only, retained after the early console ring scrolls away.
 * count, then512 records {pid,stage,id,size,user-size,bits,options,result}.
 * stage is published last:0 means an incomplete reservation. No payloads. */
volatile uint32_t i9100_xpc_boundary_diag[1 + 512 * 8];
/* Dedicated QuartzCore render request/reply metadata; normal XPC traffic
 * cannot exhaust this table before the first compositor transaction. */
volatile uint32_t i9100_render_boundary_diag[1 + 64 * 8];
/* iOS6 commit messages are40002/40003; compositor acknowledgements use ID0,
 * not the MIG reply ID40301. Keep a rolling trace as early fence traffic
 * must not exhaust the evidence before the first actual layer commit. */
volatile uint32_t i9100_render_transport_diag[1 + 128 * 10];
static volatile UInt32 i9100_render_transport_guard;
/* Latest converted receive payload for the selected compositor request.
 * Keep actual wire bytes, including the embedded reply-port descriptor. */
volatile uint32_t i9100_render_receive_payload[6+32];
/* Latest BB commit header and descriptor prefix, after native copyout. */
volatile uint32_t i9100_render_commit_payload[6+32];
static int i9100_xpc_boundary_enabled(void);
/* Retain the actual XPC handshake and LS store envelopes separately. A
 * successful bootstrap lookup does not prove that libxpc accepted the
 * following descriptor/trailer layout. Records never alter the message. */
volatile uint32_t i9100_tcc_wire_diag[1+64*140];
volatile uint32_t i9100_ls_wire_diag[1+64*48];
static volatile UInt32 i9100_service_wire_guard[2];
#define I9100_LS_QUERY_IMPLEMENTATION 1
#include "../../pexpert/arm/i9100_ls_query_diag.h"
#define I9100_FIG_RPC_IMPLEMENTATION 1
#include "../../pexpert/arm/i9100_fig_rpc_diag.h"
static unsigned i9100_fig_rpc_kmsg(unsigned stage,ipc_kmsg_t kmsg,
    mach_msg_option_t option,mach_msg_return_t result)
{
    if(!kmsg || !kmsg->ikm_header || !i9100_xpc_boundary_enabled())return 0;
    uintptr_t begin=(uintptr_t)(kmsg+1),at=(uintptr_t)kmsg->ikm_header;
    if(at<begin || at-begin>kmsg->ikm_size)return 0;
    unsigned available=kmsg->ikm_size-(at-begin),size=kmsg->ikm_header->msgh_size;
    if(size<24 || size>available || size>I9100_FIG_RPC_BYTES ||
       (kmsg->ikm_header->msgh_id!=9393 && kmsg->ikm_header->msgh_id!=9493 &&
        kmsg->ikm_header->msgh_id!=2020 && kmsg->ikm_header->msgh_id!=2120))return 0;
    char name[16]={0};proc_name(proc_selfpid(),name,sizeof(name));
    unsigned sender=UINT32_MAX,euid=UINT32_MAX,offset=round_msg(size);
    if((stage==3 || stage==4) && offset<=available &&
       available-offset>=sizeof(mach_msg_audit_trailer_t)){
        const mach_msg_audit_trailer_t *t=(const void *)(at+offset);
        if(t->msgh_trailer_type==MACH_MSG_TRAILER_FORMAT_0 &&
           t->msgh_trailer_size>=sizeof(*t) && t->msgh_trailer_size<=MAX_TRAILER_SIZE &&
           t->msgh_trailer_size<=available-offset){sender=t->msgh_audit.val[5];euid=t->msgh_audit.val[1];}
    }
    return i9100_fig_rpc_record(stage,(const void *)at,available,size,proc_selfpid(),
        (unsigned)(uintptr_t)current_thread(),(unsigned)(uintptr_t)current_task(),name,
        1,option,result,0,(unsigned)(uintptr_t)kmsg->ikm_header->msgh_remote_port,sender,euid,0);
}
static unsigned i9100_ls_query_kmsg(unsigned stage,ipc_kmsg_t kmsg,
    mach_msg_option_t option,mach_msg_return_t result)
{
    if(!kmsg || !kmsg->ikm_header || !i9100_xpc_boundary_enabled())return 0;
    uintptr_t begin=(uintptr_t)(kmsg+1),at=(uintptr_t)kmsg->ikm_header;
    if(at<begin || at-begin>kmsg->ikm_size)return 0;
    unsigned available=kmsg->ikm_size-(at-begin),length=kmsg->ikm_header->msgh_size;
    if(length<24 || length>available || length>I9100_LS_QUERY_BYTES)return 0;
    if(kmsg->ikm_header->msgh_id!=14012 && kmsg->ikm_header->msgh_id!=14112)return 0;
    char name[16]={0};proc_name(proc_selfpid(),name,sizeof(name));
    unsigned sender=UINT32_MAX,euid=UINT32_MAX;
    unsigned offset=round_msg(length);
    if((stage==3 || stage==4) && offset<=available && available-offset>=sizeof(mach_msg_audit_trailer_t)){
        const mach_msg_audit_trailer_t *t=(const void *)(at+offset);
        if(t->msgh_trailer_type==MACH_MSG_TRAILER_FORMAT_0 &&
           t->msgh_trailer_size>=sizeof(*t) && t->msgh_trailer_size<=MAX_TRAILER_SIZE &&
           t->msgh_trailer_size<=available-offset){sender=t->msgh_audit.val[5];euid=t->msgh_audit.val[1];}
    }
    return i9100_ls_query_record(stage,(const void *)at,available,length,proc_selfpid(),
        (unsigned)(uintptr_t)current_thread(),name,1,sender,euid,option,result,0,0);
}
/* Full publish and witnessed application-query envelopes must survive the
 * many ordinary get-store calls. Send completion updates only this copied
 * record, never a consumed kmsg. */
volatile uint32_t i9100_ls_publish_wire_diag[1+16*352];
static volatile UInt32 i9100_ls_publish_guard;
static unsigned i9100_ls_publish_record(unsigned stage, ipc_kmsg_t kmsg,
    mach_msg_option_t option, mach_msg_return_t status)
{
    if (!kmsg || !kmsg->ikm_header) return 0;
    const mach_msg_header_t *h = kmsg->ikm_header;
    uintptr_t begin=(uintptr_t)(kmsg+1), address=(uintptr_t)h;
    if (address<begin || address-begin>kmsg->ikm_size) return 0;
    unsigned available=kmsg->ikm_size-(address-begin);
    if (available<sizeof(*h)) return 0;
    if ((h->msgh_id != 14008 && h->msgh_id != 14108 &&
         h->msgh_id != 14012 && h->msgh_id != 14112) ||
        !i9100_xpc_boundary_enabled()) return 0;
    char name[16] = {0}; proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name,"lsd") && strcmp(name,"installd") && strcmp(name,"SpringBoard")) return 0;
    unsigned length=h->msgh_size;
    if (length<sizeof(*h) || length>available) return 0;
    unsigned wire=length,sender=UINT32_MAX,euid=UINT32_MAX,offset=round_msg(length);
    if ((stage==3 || stage==4) && offset<=available && available-offset>=sizeof(mach_msg_audit_trailer_t)) {
        const mach_msg_audit_trailer_t *t=(const void *)(address+offset);
        if(t->msgh_trailer_type==MACH_MSG_TRAILER_FORMAT_0 &&
           t->msgh_trailer_size>=sizeof(*t) && t->msgh_trailer_size<=MAX_TRAILER_SIZE &&
           t->msgh_trailer_size<=available-offset){
            sender=t->msgh_audit.val[5];euid=t->msgh_audit.val[1];
            if(offset+t->msgh_trailer_size<=1344)length=offset+t->msgh_trailer_size;
        }
    }
    if(length>1344)length=1344;
    if(!OSCompareAndSwap(0U,1U,&i9100_ls_publish_guard))return 0;
    unsigned sequence=i9100_ls_publish_wire_diag[0]+1U;if(!sequence)sequence=1;
    volatile uint32_t *r=&i9100_ls_publish_wire_diag[1+((sequence-1U)&15U)*352];
    memset((void *)r,0,352*4);
    r[1]=proc_selfpid();r[2]=(uint32_t)(uintptr_t)current_thread();r[3]=stage;
    r[4]=h->msgh_id;r[5]=wire;r[6]=length;r[7]=h->msgh_bits;r[8]=option;r[9]=status;
    r[10]=sender;r[11]=euid;
    if(stage==2){r[12]=1;r[13]=MACH_MSG_SUCCESS;}
    memcpy((void *)&r[16],h,length);
    OSMemoryBarrier();r[0]=sequence;i9100_ls_publish_wire_diag[0]=sequence;
    OSMemoryBarrier();i9100_ls_publish_guard=0;return sequence;
}
static void i9100_ls_publish_finish(unsigned sequence, unsigned sending, mach_msg_return_t status)
{
    if(!sequence || !OSCompareAndSwap(0U,1U,&i9100_ls_publish_guard))return;
    volatile uint32_t *r=&i9100_ls_publish_wire_diag[1+((sequence-1U)&15U)*352];
    if(r[0]==sequence && r[1]==(unsigned)proc_selfpid() &&
       r[2]==(uint32_t)(uintptr_t)current_thread()){
        unsigned field=sending?14:12;r[field]=0;r[field+1]=status;OSMemoryBarrier();r[field]=1;
    }
    OSMemoryBarrier();i9100_ls_publish_guard=0;
}
static void i9100_service_wire_record(unsigned stage, ipc_kmsg_t kmsg,
    mach_msg_option_t option, mach_msg_return_t status)
{
    if(stage==3 || stage==4)(void)i9100_fig_rpc_kmsg(stage,kmsg,option,status);
    if(stage==3 || stage==4)(void)i9100_ls_query_kmsg(stage,kmsg,option,status);
    if(stage==3 || stage==4)(void)i9100_ls_publish_record(stage,kmsg,option,status);
    if (!kmsg || !kmsg->ikm_header || !i9100_xpc_boundary_enabled()) return;
    const mach_msg_header_t *header = kmsg->ikm_header;
    char name[16] = {0};
    proc_name(proc_selfpid(), name, sizeof(name));
    unsigned category, stride, cap;
    if ((header->msgh_id == 0x10000000 || header->msgh_id == 0x20000000 ||
         header->msgh_id == 0x30000000 || header->msgh_id == 0x77303074) &&
        (!strcmp(name, "tccd") || !strcmp(name, "kbd") || !strcmp(name, "SpringBoard"))) {
        category = 0; stride = 140; cap = 512;
    } else if (header->msgh_id >= 14000 && header->msgh_id < 14200 &&
        (!strcmp(name, "lsd") || !strcmp(name, "installd") || !strcmp(name, "SpringBoard"))) {
        category = 1; stride = 48; cap = 144;
    } else return;
    uintptr_t begin = (uintptr_t)(kmsg + 1), address = (uintptr_t)header;
    if (address < begin || address - begin > kmsg->ikm_size) return;
    unsigned available = kmsg->ikm_size - (address - begin);
    unsigned length = header->msgh_size, wire_size = length;
    if (length < sizeof(*header) || length > available) return;
    unsigned sender = 0xffffffffU, euid = 0xffffffffU;
    unsigned offset = round_msg(length);
    if ((stage == 3 || stage == 4) && offset <= available &&
        available - offset >= sizeof(mach_msg_audit_trailer_t)) {
        const mach_msg_audit_trailer_t *trailer = (const void *)(address + offset);
        if (trailer->msgh_trailer_type == MACH_MSG_TRAILER_FORMAT_0 &&
            trailer->msgh_trailer_size >= sizeof(*trailer) &&
            trailer->msgh_trailer_size <= MAX_TRAILER_SIZE &&
            trailer->msgh_trailer_size <= available - offset) {
            sender = trailer->msgh_audit.val[5]; euid = trailer->msgh_audit.val[1];
            if (offset + trailer->msgh_trailer_size <= cap)
                length = offset + trailer->msgh_trailer_size;
        }
    }
    if (length > cap) length = cap;
    if (!OSCompareAndSwap(0U, 1U, &i9100_service_wire_guard[category])) return;
    volatile uint32_t *table = category ? i9100_ls_wire_diag : i9100_tcc_wire_diag;
    unsigned sequence = table[0] + 1U;
    if (!sequence) sequence = 1;
    volatile uint32_t *row = &table[1 + ((sequence - 1U) & 63U) * stride];
    row[0] = 0; row[1] = proc_selfpid(); row[2] = (uint32_t)(uintptr_t)current_thread();
    row[3] = stage; row[4] = header->msgh_id; row[5] = wire_size; row[6] = length;
    row[7] = header->msgh_bits; row[8] = option; row[9] = status;
    row[10] = sender; row[11] = euid;
    memcpy((void *)&row[12], header, length);
    OSMemoryBarrier(); row[0] = sequence; table[0] = sequence;
    OSMemoryBarrier(); i9100_service_wire_guard[category] = 0;
}
/* Pair the real TCC bootstrap lookup with its reply on the same Mach thread.
 * No lookup redirection, reply fabrication or policy changes. */
volatile uint32_t i9100_tcc_bootstrap_diag[1+32*72];
static volatile UInt32 i9100_tcc_bootstrap_guard;
static uint32_t i9100_tcc_bootstrap_pending[8][3];
static void i9100_tcc_bootstrap_record(unsigned stage,ipc_kmsg_t kmsg,unsigned status,
    unsigned id)
{
    unsigned sequence=i9100_tcc_bootstrap_diag[0]+1U,length=0,bits=0;
    if(kmsg){length=kmsg->ikm_header->msgh_size;bits=kmsg->ikm_header->msgh_bits;if(length>256)length=256;}
    if(stage==2 && kmsg){
        uintptr_t begin=(uintptr_t)(kmsg+1),address=(uintptr_t)kmsg->ikm_header;
        unsigned offset=round_msg(kmsg->ikm_header->msgh_size);
        if(address>=begin && address-begin<=kmsg->ikm_size){
            unsigned available=kmsg->ikm_size-(address-begin);
            if(offset<=available && available-offset>=sizeof(mach_msg_trailer_t)){
                const mach_msg_trailer_t *trailer=(const void *)(address+offset);
                if(trailer->msgh_trailer_type==MACH_MSG_TRAILER_FORMAT_0 &&
                   trailer->msgh_trailer_size>=sizeof(*trailer) &&
                   trailer->msgh_trailer_size<=MAX_TRAILER_SIZE &&
                   trailer->msgh_trailer_size<=available-offset &&
                   offset+trailer->msgh_trailer_size<=256)
                    length=offset+trailer->msgh_trailer_size;
            }
        }
    }
    volatile uint32_t *row=&i9100_tcc_bootstrap_diag[1+((sequence-1U)&31U)*72];
    row[0]=0;row[1]=proc_selfpid();row[2]=(uint32_t)(uintptr_t)current_thread();
    row[3]=stage;row[4]=id;row[5]=length;row[6]=bits;row[7]=status;
    if(length)memcpy((void *)&row[8],kmsg->ikm_header,length);
    OSMemoryBarrier();row[0]=sequence?sequence:1;i9100_tcc_bootstrap_diag[0]=row[0];
}
static int i9100_tcc_bootstrap_send(ipc_kmsg_t kmsg)
{
    if(!kmsg || !kmsg->ikm_header || !i9100_xpc_boundary_enabled())return 0;
    mach_msg_header_t *h=kmsg->ikm_header;uintptr_t begin=(uintptr_t)(kmsg+1),address=(uintptr_t)h;
    if(h->msgh_id<400 || h->msgh_id>=500 || h->msgh_size<24 || h->msgh_size>256 ||
       address<begin || address-begin>kmsg->ikm_size || h->msgh_size>kmsg->ikm_size-(address-begin))return 0;
    const char *bytes=(const char *)h;unsigned found=0;
    for(unsigned n=24;n+15<=h->msgh_size;n++)if(!memcmp(bytes+n,"com.apple.tccd",15)){found=1;break;}
    if(!found || !OSCompareAndSwap(0U,1U,&i9100_tcc_bootstrap_guard))return 0;
    unsigned thread=(uint32_t)(uintptr_t)current_thread(),slot=i9100_tcc_bootstrap_diag[0]&7U;
    for(unsigned n=0;n<8;n++)if(i9100_tcc_bootstrap_pending[n][0]==thread || !i9100_tcc_bootstrap_pending[n][0]){slot=n;break;}
    i9100_tcc_bootstrap_pending[slot][0]=thread;i9100_tcc_bootstrap_pending[slot][1]=proc_selfpid();
    i9100_tcc_bootstrap_pending[slot][2]=h->msgh_id;
    i9100_tcc_bootstrap_record(1,kmsg,0,h->msgh_id);
    OSMemoryBarrier();i9100_tcc_bootstrap_guard=0;return 1;
}
static void i9100_tcc_bootstrap_finish(ipc_kmsg_t kmsg,unsigned status)
{
    if(!OSCompareAndSwap(0U,1U,&i9100_tcc_bootstrap_guard))return;
    unsigned thread=(uint32_t)(uintptr_t)current_thread(),pid=proc_selfpid();
    for(unsigned n=0;n<8;n++){
        uint32_t *p=i9100_tcc_bootstrap_pending[n];
        if(p[0]!=thread || p[1]!=pid || (kmsg && kmsg->ikm_header->msgh_id!=p[2]+100))continue;
        i9100_tcc_bootstrap_record(kmsg?2:3,kmsg,status,kmsg?kmsg->ikm_header->msgh_id:p[2]);p[0]=0;break;
    }
    OSMemoryBarrier();i9100_tcc_bootstrap_guard=0;
}
static void i9100_render_payload_record(ipc_kmsg_t kmsg)
{
    if (!kmsg || !kmsg->ikm_header ||
        !i9100_xpc_boundary_enabled()) return;
    int id=kmsg->ikm_header->msgh_id;
    if (id!=40201 && id!=40002 && id!=40003) return;
    char name[16]={0};proc_name(proc_selfpid(),name,sizeof(name));
    if (strcmp(name,"backboardd")) return;
    unsigned length=kmsg->ikm_header->msgh_size;
    if (length<24)return;
    if (id==40201 && length>128)return;
    volatile uint32_t *payload=id==40201?i9100_render_receive_payload:i9100_render_commit_payload;
    unsigned sequence=payload[0]+1U, prefix=length>128?128:length;
    payload[0]=0;
    payload[1]=proc_selfpid();payload[2]=prefix;
    payload[3]=id;payload[4]=kmsg->ikm_header->msgh_bits;
    payload[5]=id==40201?0:length;
    memcpy((void *)&payload[6],kmsg->ikm_header,prefix);
    OSMemoryBarrier();payload[0]=sequence ? sequence : 1;
}
/* Failure-only metadata, independent of the normal trace's capacity.
 * count +64 rows {pid,stage(1 get/2 receive),addr-low,size,options,result}. */
volatile uint32_t i9100_mach_failure_diag[1 + 64 * 6];
/* Error MIG replies can have a successful transport result. count +128
 * rows {pid,id,retcode,size,bits,options}; original reply remains untouched. */
volatile uint32_t i9100_mig_error_diag[1 + 128 * 6];
/* VM errors have their own capacity; frequent bootstrap and LS errors
 * cannot hide the legacy remap failure that creates a null CoreData IMP. */
volatile uint32_t i9100_vm_error_diag[1 + 64 * 6];
/* The actual iOS6 launchd MIG table starts at400. Its second routine is
 * _Xreboot2 (static21ac), ID401: simple40B request, NDR +64-bit flags.
 * count +16 rows {receiver,sender,flags-lo,flags-hi,id,size,bits,name[4],stage}.
 * Observes validated receive-header copyout; never changes the request. */
volatile uint32_t i9100_reboot_rpc_diag[1 + 16 * 12];
#include "i9100_reboot_sender.h"
static int i9100_xpc_boundary_enabled(void)
{
#if BOARD_CONFIG_EXYNOS4210_I9100
    extern int i9100_bootargs_xpcdiag_enabled(void);
    return i9100_bootargs_xpcdiag_enabled();
#else
    int enabled = 0;
    return PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) && enabled == 1;
#endif
}
void
ios7i9100_reboot_rpc_note(ipc_kmsg_t kmsg)
{
    vm_offset_t begin, address;
    mach_msg_size_t available;
    mach_msg_header_t *header;
    mach_msg_audit_trailer_t *trailer;
    const unsigned char *body;
    UInt32 slot, flags[2], sender;
    char name[16] = {0};
    volatile uint32_t *row;
    if (!kmsg || !kmsg->ikm_header || proc_selfpid() != 1 ||
        !i9100_xpc_boundary_enabled()) return;
    begin = (vm_offset_t)(kmsg + 1);
    address = (vm_offset_t)kmsg->ikm_header;
    if (address < begin || address - begin > kmsg->ikm_size) return;
    available = kmsg->ikm_size - (mach_msg_size_t)(address - begin);
    if (available < 40 + sizeof(*trailer)) return;
    header = kmsg->ikm_header;
    if (header->msgh_id != 401 || header->msgh_size != 40 ||
        (header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) return;
    body = (const unsigned char *)(header + 1);
    if (body[0] || body[1] || body[2] || body[3] || body[4] != 1 ||
        body[5] || body[6] || body[7]) return;
    trailer = (mach_msg_audit_trailer_t *)((unsigned char *)header + 40);
    if (trailer->msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0) return;
    sender = trailer->msgh_audit.val[5];
    memcpy(flags, body + 8, sizeof(flags));
    slot = i9100_reboot_rpc_diag[0];
    if (slot >= 16 || !OSCompareAndSwap(slot, slot + 1, &i9100_reboot_rpc_diag[0])) return;
    proc_name(sender, name, sizeof(name));
    row = &i9100_reboot_rpc_diag[1 + slot * 12];
    row[0] = 1; row[1] = sender; row[2] = flags[0]; row[3] = flags[1];
    row[4] = header->msgh_id; row[5] = header->msgh_size; row[6] = header->msgh_bits;
    memcpy((void *)&row[7], name, sizeof(name));
    OSMemoryBarrier(); row[11] = 1;
    /* A single rare line also survives in an already-open host capture if
     * the OS immediately tears down USB and performs the real reboot. */
    printf("I9100 reboot2 sender=%u name=%s flags=%08x:%08x\n",
        sender, name, flags[1], flags[0]);
}
static void
i9100_mig_error_record(ipc_kmsg_t kmsg, mach_msg_option_t option,
    mach_msg_return_t result)
{
    mach_msg_header_t *header;
    UInt32 slot, retcode;
    char name[32] = {0};
    volatile uint32_t *row;
    const unsigned char *body;
    if (result != MACH_MSG_SUCCESS || !kmsg ||
        !(header = kmsg->ikm_header) || header->msgh_size != 36 ||
        (header->msgh_bits & MACH_MSGH_BITS_COMPLEX) ||
        MACH_MSGH_BITS_PORTS(header->msgh_bits)!=MACH_MSGH_BITS(MACH_MSG_TYPE_PORT_SEND_ONCE,0) ||
        !i9100_xpc_boundary_enabled()) return;
    body = (const unsigned char *)(header + 1);
    /* Native little-endian NDR: avoid mistaking unrelated simple payloads
     * for a generated MIG error reply. */
    if (body[0] || body[1] || body[2] || body[3] || body[4] != 1 ||
        body[5] || body[6] || body[7]) return;
    memcpy(&retcode, body + 8, sizeof(retcode));
    if (!retcode) return;
    proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name, "lsd") && strcmp(name, "installd") &&
        strcmp(name, "SpringBoard") && strcmp(name, "accountsd") &&
        strcmp(name, "backboardd")) return;
    if ((header->msgh_id>=3900 && header->msgh_id<4000) ||
        (header->msgh_id>=4900 && header->msgh_id<5000)) {
        UInt32 vm_slot=i9100_vm_error_diag[0];
        if (vm_slot<64 && OSCompareAndSwap(vm_slot,vm_slot+1,&i9100_vm_error_diag[0])) {
            volatile uint32_t *vm_row=&i9100_vm_error_diag[1+vm_slot*6];
            vm_row[0]=proc_selfpid();vm_row[1]=header->msgh_id;vm_row[2]=retcode;
            vm_row[3]=header->msgh_size;vm_row[4]=header->msgh_bits;vm_row[5]=option;
            OSMemoryBarrier();
        }
    }
    slot = i9100_mig_error_diag[0];
    if (slot >= 128 || !OSCompareAndSwap(slot, slot + 1, &i9100_mig_error_diag[0])) return;
    row = &i9100_mig_error_diag[1 + slot * 6];
    row[0] = proc_selfpid(); row[1] = header->msgh_id; row[2] = retcode;
    row[3] = header->msgh_size; row[4] = header->msgh_bits; row[5] = option;
    OSMemoryBarrier();
}
static void
i9100_mach_failure_record(unsigned int stage, mach_vm_address_t address,
    mach_msg_size_t size, mach_msg_option_t option, mach_msg_return_t result)
{
    UInt32 slot;
    char name[32] = {0};
    volatile uint32_t *row;
    if (result == MACH_MSG_SUCCESS || result == MACH_RCV_TIMED_OUT ||
        !i9100_xpc_boundary_enabled()) return;
    proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name, "lsd") && strcmp(name, "installd")) return;
    slot = i9100_mach_failure_diag[0];
    if (slot >= 64 || !OSCompareAndSwap(slot, slot + 1, &i9100_mach_failure_diag[0])) return;
    row = &i9100_mach_failure_diag[1 + slot * 6];
    row[0] = proc_selfpid(); row[2] = (uint32_t)address; row[3] = size;
    row[4] = option; row[5] = result;
    OSMemoryBarrier(); row[1] = stage;
}
static void i9100_xpc_boundary_record(const char *stage, int id,
    mach_msg_size_t size, mach_msg_size_t user_size, mach_msg_bits_t bits,
    mach_msg_option_t option, mach_msg_return_t result)
{
    UInt32 slot = i9100_xpc_boundary_diag[0], phase = 0;
    volatile uint32_t *row;
    if (!i9100_xpc_boundary_enabled() || slot >= 512) return;
    if (!strcmp(stage, "SEND-PRE-COPYIN")) phase = 1;
    else if (!strcmp(stage, "COPYIN-ERROR")) phase = 2;
    else if (!strcmp(stage, "SEND-RESULT")) phase = 3;
    else if (!strcmp(stage, "RECEIVE-PRE-COPYOUT")) phase = 4;
    else if (!strcmp(stage, "COPYOUT")) phase = 5;
    else if (!strcmp(stage, "RECEIVE-RESULT")) phase = 6;
    if (!phase || !OSCompareAndSwap(slot, slot + 1, &i9100_xpc_boundary_diag[0])) return;
    row = &i9100_xpc_boundary_diag[1 + slot * 8];
    row[0] = proc_selfpid(); row[2] = id; row[3] = size; row[4] = user_size;
    row[5] = bits; row[6] = option; row[7] = result;
    OSMemoryBarrier(); row[1] = phase;
}
static void i9100_render_boundary_record(const char *stage,int id,
    mach_msg_size_t size,mach_msg_size_t user_size,mach_msg_bits_t bits,
    mach_msg_option_t option,mach_msg_return_t result)
{
    UInt32 phase=0,slot=i9100_render_boundary_diag[0];
    if (!i9100_xpc_boundary_enabled()) return;
    if (!strcmp(stage,"SEND-PRE-COPYIN")) phase=1;
    else if (!strcmp(stage,"COPYIN-ERROR")) phase=2;
    else if (!strcmp(stage,"SEND-RESULT")) phase=3;
    else if (!strcmp(stage,"RECEIVE-PRE-COPYOUT")) phase=4;
    else if (!strcmp(stage,"COPYOUT")) phase=5;
    else if (!strcmp(stage,"RECEIVE-RESULT")) phase=6;
    if (!phase)return;
    if (OSCompareAndSwap(0U,1U,&i9100_render_transport_guard)) {
        UInt32 sequence=i9100_render_transport_diag[0]+1U;
        if (!sequence)sequence=1;
        volatile uint32_t *latest=&i9100_render_transport_diag[1+((sequence-1U)&127U)*10];
        latest[0]=0;latest[1]=proc_selfpid();latest[2]=(uint32_t)(uintptr_t)current_thread();
        latest[3]=phase;latest[4]=id;latest[5]=size;latest[6]=user_size;
        latest[7]=bits;latest[8]=option;latest[9]=result;
        OSMemoryBarrier();latest[0]=sequence;
        OSMemoryBarrier();i9100_render_transport_diag[0]=sequence;
        OSMemoryBarrier();i9100_render_transport_guard=0;
    }
    /* Preserve the old bounded table's ABI for existing evidence readers. */
    if (slot>=64 || !OSCompareAndSwap(slot,slot+1,&i9100_render_boundary_diag[0]))return;
    volatile uint32_t *row=&i9100_render_boundary_diag[1+slot*8];
    row[0]=proc_selfpid();row[2]=id;row[3]=size;row[4]=user_size;
    row[5]=bits;row[6]=option;row[7]=result;
    OSMemoryBarrier();row[1]=phase;
}
#endif
static int ios7lab_boundary_trace(mach_msg_header_t *header)
{
    int enabled = 0, kind;
    char name[32] = {0};
    if (!header) return 0;
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (i9100_xpc_boundary_enabled()) {
        proc_name(proc_selfpid(), name, sizeof(name));
        if (((header->msgh_id>=40000 && header->msgh_id<40600) || header->msgh_id==0) &&
            (!strcmp(name,"SpringBoard") || !strcmp(name,"backboardd"))) return 3;
        /* Capture every LSD Mach boundary: a missing selected XPC ID does
         * not establish that no message was sent through another path. */
        if (!strcmp(name, "lsd")) return 1;
    }
#endif
    if (header->msgh_id == 0x10000000 || header->msgh_id == 0x77303074)
        kind = 1;
    else if (header->msgh_id == 118)
        kind = 2;
    else return 0;
    if (!PE_parse_boot_argn("ios7lab_vmabi", &enabled, sizeof(enabled)) || enabled != 1) {
#if BOARD_CONFIG_EXYNOS4210_I9100
        if (kind != 1 || !i9100_xpc_boundary_enabled()) return 0;
#else
        return 0;
#endif
    }
    proc_name(proc_selfpid(), name, sizeof(name));
    if (kind == 1) {
        if (strcmp(name, "lsd") && strcmp(name, "installd")) return 0;
    } else {
        if (strcmp(name, "syslogd") && strcmp(name, "mstreamd") &&
            strcmp(name, "SpringBoard") && strcmp(name, "backboardd")) return 0;
    }
    return kind;
}
static void ios7lab_boundary_log(int kind, const char *stage, int id,
    mach_msg_size_t internal_size, mach_msg_size_t user_size,
    mach_msg_bits_t bits, mach_msg_option_t option, mach_msg_return_t result)
{
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (kind==3) {
        i9100_render_boundary_record(stage,id,internal_size,user_size,bits,option,result);
        return;
    }
#endif
    volatile UInt32 *counter = kind == 1 ? &ios7lab_xpc_lines : &ios7lab_asl_lines;
    UInt32 limit = kind == 1 ? 32 : 16, used = *counter;
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (kind == 1)
        i9100_xpc_boundary_record(stage, id, internal_size, user_size, bits, option, result);
#endif
    /* One CAS attempt: strict line cap, drop a contended diagnostic, never wait. */
    if (used >= limit || !OSCompareAndSwap(used, used + 1, counter)) return;
    printf("IOS7LAB %s %s seq=%u pid=%d tid=%llu id=%d internal-size=%u converted-user-size=%u bits=%x option=%x result=%x\n",
        kind == 1 ? "XPCIPC" : "ASLIPC", stage, used + 1, proc_selfpid(),
        (unsigned long long)thread_tid(current_thread()), id, internal_size,
        user_size, bits, option, result);
}
/* Receive-only metadata from normalized kernel descriptors, before copyout. */
static volatile UInt32 ios7lab_xpc_descriptor_lines;
static void ios7lab_xpc_descriptor_log(ipc_kmsg_t kmsg)
{
    mach_msg_header_t *header;
    mach_msg_body_t *body;
    mach_msg_descriptor_t *descriptors;
    vm_offset_t begin, address;
    mach_msg_size_t available, base, count, inspected, i;
    unsigned int types[4] = {255, 255, 255, 255};
    unsigned int dispositions[4] = {0, 0, 0, 0};
    unsigned int scalars[4] = {0, 0, 0, 0};
    UInt32 used;
    char name[32] = {0};
    if (!kmsg || !kmsg->ikm_header) return;
    /* ikm_size excludes struct ipc_kmsg; headers may sit inside its buffer. */
    begin = (vm_offset_t)(kmsg + 1);
    address = (vm_offset_t)kmsg->ikm_header;
    if (address < begin || address - begin > kmsg->ikm_size) return;
    available = kmsg->ikm_size - (mach_msg_size_t)(address - begin);
    if (available < sizeof(mach_msg_header_t)) return;
    header = kmsg->ikm_header;
    if (header->msgh_id != 0x10000000 ||
        !(header->msgh_bits & MACH_MSGH_BITS_COMPLEX)) return;
    base = sizeof(mach_msg_header_t) + sizeof(mach_msg_body_t);
    if (header->msgh_size < base || header->msgh_size > available) return;
    body = (mach_msg_body_t *)(header + 1);
    count = body->msgh_descriptor_count;
    /* Kernel copyin normalized every descriptor to the kernel union stride. */
    if (count > (header->msgh_size - base) / sizeof(mach_msg_descriptor_t)) return;
    proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name, "lsd")) return;
    used = ios7lab_xpc_descriptor_lines;
    if (used >= 8 || !OSCompareAndSwap(used, used + 1,
        &ios7lab_xpc_descriptor_lines)) return;
    inspected = count < 4 ? count : 4;
    descriptors = (mach_msg_descriptor_t *)(body + 1);
    for (i = 0; i < inspected; ++i) {
        types[i] = descriptors[i].type.type;
        switch (types[i]) {
        case MACH_MSG_PORT_DESCRIPTOR:
            dispositions[i] = descriptors[i].port.disposition;
            break;
        case MACH_MSG_OOL_DESCRIPTOR:
        case MACH_MSG_OOL_VOLATILE_DESCRIPTOR:
            scalars[i] = descriptors[i].out_of_line.size;
            break;
        case MACH_MSG_OOL_PORTS_DESCRIPTOR:
            dispositions[i] = descriptors[i].ool_ports.disposition;
            scalars[i] = descriptors[i].ool_ports.count;
            break;
        default:
            break;
        }
    }
    /* Only type/disposition and length/count: no port/object/address/payload. */
    printf("IOS7LAB XPCDESC RECEIVE-PRE-COPYOUT seq=%u pid=%d tid=%llu id=%d internal-size=%u count=%u inspected=%u d0=%u/%u/%u d1=%u/%u/%u d2=%u/%u/%u d3=%u/%u/%u\n",
        used + 1, proc_selfpid(), (unsigned long long)thread_tid(current_thread()),
        header->msgh_id, header->msgh_size, count, inspected,
        types[0], dispositions[0], scalars[0], types[1], dispositions[1], scalars[1],
        types[2], dispositions[2], scalars[2], types[3], dispositions[3], scalars[3]);
}

static int ios7lab_ls_trace(mach_msg_header_t *header)
{
    static unsigned int count;
    int enabled = 0;
    char name[32] = {0};
    if (!header || (header->msgh_id != 14007 && header->msgh_id != 14107) || count >= 32)
        return 0;
    if (!PE_parse_boot_argn("ios7lab_vmabi", &enabled, sizeof(enabled)) || enabled != 1)
        return 0;
    proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name, "SpringBoard") && strcmp(name, "lsd") && strcmp(name, "installd"))
        return 0;
    ++count;
    return 1;
}
static int ios7lab_checkin_trace(mach_msg_header_t *header)
{
    static unsigned int count;
    int enabled = 0;
    if (!header || (header->msgh_id != 6003000 && header->msgh_id != 6003001) || count >= 64)
        return 0;
    if (!PE_parse_boot_argn("ios7lab_syscalls", &enabled, sizeof(enabled)) || enabled != 1)
        return 0;
    ++count;
    return 1;
}
#endif

#if BOARD_CONFIG_EXYNOS4210_I9100
#include <pexpert/pexpert.h>
#include <libsa/string.h>
#include <libkern/OSAtomic.h>
extern int proc_selfpid(void);
extern void proc_name(int pid, char *buffer, int size);

/* During iOS6 LS store reconstruction, installd's application
 * registration requests/publishes a store while lsd builds it with an MI Lookup
 * back to installd's occupied request queue. Bound synchronous calls within
 * the verified LS MIG subsystem, rather than one step of its fallback chain,
 * until any client actually receives a usable store reply. A timeout takes
 * the original MIG error/deallocate path; no reply or store is invented.
 * Explicit experiment opt-in: i9100lsbootstrap=1. */
/* First four: budgets, timeouts, replies, ready. Last four: most recently
 * bounded request id/send size/receive size/original options (not atomic). */
volatile uint32_t i9100_ls_bootstrap_diag[8];
#define I9100_LS_UI_IMPLEMENTATION 1
#include "../../pexpert/arm/i9100_ls_ui_budget.h"
static unsigned i9100_ls_ui_send_budget(ipc_kmsg_t kmsg,mach_msg_option_t option,
    mach_msg_size_t send_size,mach_msg_size_t receive_size,mach_msg_timeout_t timeout)
{
    int enabled=0;char caller[32]={0};
    if(!kmsg || !kmsg->ikm_header || !i9100_xpc_boundary_enabled() ||
       !PE_parse_boot_argn("i9100lsuitimeout",&enabled,sizeof(enabled)) || enabled!=1)return 0;
    uintptr_t start=(uintptr_t)(kmsg+1),address=(uintptr_t)kmsg->ikm_header;
    if(address<start || address-start>kmsg->ikm_size)return 0;
    proc_name(proc_selfpid(),caller,sizeof(caller));
    return i9100_ls_ui_pick(kmsg->ikm_header,kmsg->ikm_size-(address-start),
        enabled,caller,option,send_size,receive_size,timeout);
}
/* Native and contracted store sizes must be observed at different stages.
 * count +16 {pid,native-size,user-size,type,bytes,initial-result,result,stage}. */
volatile uint32_t i9100_ls_store_reply_diag[1+16*8];
static unsigned
i9100_ls_store_reply_record(ipc_kmsg_t kmsg, mach_msg_return_t result)
{
    if (result != MACH_MSG_SUCCESS || !kmsg || !kmsg->ikm_header ||
        kmsg->ikm_header->msgh_id != 14107 || !i9100_xpc_boundary_enabled()) return 0;
    UInt32 slot = i9100_ls_store_reply_diag[0];
    if (slot >= 16 || !OSCompareAndSwap(slot, slot + 1, &i9100_ls_store_reply_diag[0])) return 0;
    const mach_msg_header_t *header = kmsg->ikm_header;
    volatile uint32_t *row = &i9100_ls_store_reply_diag[1+slot*8];
    row[0] = proc_selfpid(); row[1] = header->msgh_size; row[2] = 0;
    row[3] = UINT32_MAX; row[4] = 0; row[5] = result; row[6] = UINT32_MAX; row[7] = 0;
    if ((header->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
        header->msgh_size >= sizeof(*header) + sizeof(mach_msg_body_t) + sizeof(mach_msg_descriptor_t)) {
        const mach_msg_body_t *body = (const void *)(header + 1);
        if (body->msgh_descriptor_count == 1) {
            const mach_msg_descriptor_t *d = (const void *)(body + 1);
            row[3] = d->type.type;
            if (d->type.type == MACH_MSG_OOL_DESCRIPTOR) row[4] = d->out_of_line.size;
        }
    }
    return slot + 1;
}

static unsigned int
i9100_ls_bootstrap_budget(const mach_msg_header_t *header, int enabled,
    unsigned int ready, const char *caller, mach_msg_option_t option,
    mach_msg_size_t send_size, mach_msg_size_t rcv_size,
    mach_msg_timeout_t timeout)
{
    if (!header || !caller || enabled != 1 || ready ||
        strcmp(caller, "installd") || header->msgh_id < 14000 ||
        header->msgh_id >= 14024 ||
        option != (MACH_SEND_MSG | MACH_RCV_MSG) || timeout != 0)
        return 0;
    /* Real iOS6 MIG table at39644980: start14000/end14024. Demux32466b78
     * rejects (id-14000)>23. Registration14002, get14007, publish14008 all
     * belong to this same initialization dependency, with different bodies.
     * Original copyin and the real service keep validating those bodies. */
    if ((header->msgh_bits & ~MACH_MSGH_BITS_COMPLEX) !=
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE) ||
        send_size < sizeof(mach_msg_header_t) || send_size > 32768 ||
        rcv_size < sizeof(mach_msg_header_t) || rcv_size > 32768 ||
        (send_size & 3) || (rcv_size & 3))
        return 0;
    return 250;
}

static int
i9100_ls_bootstrap_peer(unsigned int active, uint64_t context,
    unsigned int receiver_name)
{
    return active && context == 0x6c736400 && receiver_name != 0;
}

static unsigned int
i9100_ls_bootstrap_send_budget(const mach_msg_header_t *header,
    mach_msg_option_t option, mach_msg_size_t send_size,
    mach_msg_size_t rcv_size, mach_msg_timeout_t timeout)
{
    int enabled = 0;
    char caller[32] = {0};
    if (!header || header->msgh_id < 14000 || header->msgh_id >= 14024 ||
        i9100_ls_bootstrap_diag[3] ||
        !PE_parse_boot_argn("i9100lsbootstrap", &enabled, sizeof(enabled)))
        return 0;
    proc_name(proc_selfpid(), caller, sizeof(caller));
    return i9100_ls_bootstrap_budget(header, enabled,
        i9100_ls_bootstrap_diag[3], caller, option, send_size, rcv_size, timeout);
}

static int
i9100_ls_bootstrap_store_reply(ipc_kmsg_t kmsg, mach_msg_return_t result)
{
    mach_msg_header_t *header;
    mach_msg_body_t *body;
    mach_msg_descriptor_t *descriptor;
    /* iOS6 MIG checks0x538 on the user wire. The normalized kernel OOL
     * descriptor is16 bytes instead of12, before ipc_kmsg_copyout contracts
     * the message. Checking the wire size here leaves ready permanently0. */
    const mach_msg_size_t native_size = 0x538U + sizeof(mach_msg_descriptor_t) -
        sizeof(mach_msg_ool_descriptor32_t);
    if (result != MACH_MSG_SUCCESS || !kmsg || !(header = kmsg->ikm_header) ||
        header->msgh_id != 14107 || header->msgh_size != native_size ||
        !(header->msgh_bits & MACH_MSGH_BITS_COMPLEX))
        return 0;
    body = (mach_msg_body_t *)(header + 1);
    if (body->msgh_descriptor_count != 1)
        return 0;
    descriptor = (mach_msg_descriptor_t *)(body + 1);
    return descriptor->type.type == MACH_MSG_OOL_DESCRIPTOR &&
        descriptor->out_of_line.address != 0 && descriptor->out_of_line.size != 0;
}

static void
i9100_ls_bootstrap_receive_done(thread_t self, mach_msg_return_t result,
    int store_reply)
{
    if (store_reply && result == MACH_MSG_SUCCESS) {
        OSIncrementAtomic((volatile SInt32 *)&i9100_ls_bootstrap_diag[2]);
        if (OSCompareAndSwap(0, 1, &i9100_ls_bootstrap_diag[3]))
            printf("I9100 LSBOOT store-ready pid=%d bounded=%u timeouts=%u\n",
                proc_selfpid(), i9100_ls_bootstrap_diag[0],
                i9100_ls_bootstrap_diag[1]);
    } else if (result == MACH_RCV_TIMED_OUT &&
        self->ith_option == (MACH_SEND_MSG | MACH_RCV_MSG |
                            MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT)) {
        mach_msg_header_t header;
        char caller[32] = {0};
        proc_name(proc_selfpid(), caller, sizeof(caller));
        if (!strcmp(caller, "installd") &&
            copyin(self->ith_msg_addr, &header, sizeof(header)) == 0 &&
            header.msgh_id >= 14000 && header.msgh_id < 14024)
            OSIncrementAtomic((volatile SInt32 *)&i9100_ls_bootstrap_diag[1]);
    }
}
#endif


#ifndef offsetof
#define offsetof(type, member)  ((size_t)(&((type *)0)->member))
#endif /* offsetof */

/*
 * Forward declarations - kernel internal routines
 */

mach_msg_return_t mach_msg_send(
	mach_msg_header_t	*msg,
	mach_msg_option_t	option,
	mach_msg_size_t		send_size,
	mach_msg_timeout_t	send_timeout,
	mach_port_name_t	notify);

mach_msg_return_t mach_msg_receive(
	mach_msg_header_t	*msg,
	mach_msg_option_t	option,
	mach_msg_size_t		rcv_size,
	mach_port_name_t	rcv_name,
	mach_msg_timeout_t	rcv_timeout,
	void 			(*continuation)(mach_msg_return_t),
	mach_msg_size_t		slist_size);


mach_msg_return_t msg_receive_error(
	ipc_kmsg_t		kmsg,
	mach_vm_address_t	msg_addr,
	mach_msg_option_t	option,
	mach_port_seqno_t	seqno,
	ipc_space_t		space);

security_token_t KERNEL_SECURITY_TOKEN = KERNEL_SECURITY_TOKEN_VALUE;
audit_token_t KERNEL_AUDIT_TOKEN = KERNEL_AUDIT_TOKEN_VALUE;

mach_msg_format_0_trailer_t trailer_template = {
	/* mach_msg_trailer_type_t */ MACH_MSG_TRAILER_FORMAT_0,
	/* mach_msg_trailer_size_t */ MACH_MSG_TRAILER_MINIMUM_SIZE,
        /* mach_port_seqno_t */       0,
	/* security_token_t */        KERNEL_SECURITY_TOKEN_VALUE
};

/*
 *	Routine:	mach_msg_send
 *	Purpose:
 *		Send a message.
 *	Conditions:
 *		Nothing locked.
 *	Returns:
 *		MACH_MSG_SUCCESS	Sent the message.
 *		MACH_SEND_MSG_TOO_SMALL	Message smaller than a header.
 *		MACH_SEND_NO_BUFFER	Couldn't allocate buffer.
 *		MACH_SEND_INVALID_DATA	Couldn't copy message data.
 *		MACH_SEND_INVALID_HEADER
 *			Illegal value in the message header bits.
 *		MACH_SEND_INVALID_DEST	The space is dead.
 *		MACH_SEND_INVALID_NOTIFY	Bad notify port.
 *		MACH_SEND_INVALID_DEST	Can't copyin destination port.
 *		MACH_SEND_INVALID_REPLY	Can't copyin reply port.
 *		MACH_SEND_TIMED_OUT	Timeout expired without delivery.
 *		MACH_SEND_INTERRUPTED	Delivery interrupted.
 */

/*
 *	Routine:	mach_msg_destroy_from_kernel
 *	Purpose:
 *		Destroy a message (usually an error reply) that was
 *		built in kernel memory by a MIG server routine.
 *		Cleans up port rights and out-of-line memory described
 *		by the message's descriptors.
 */
void
mach_msg_destroy_from_kernel(
	mach_msg_header_t       *msg)
{
	ipc_kmsg_t              kmsg;

	if (!(msg->msgh_bits & MACH_MSGH_BITS_COMPLEX))
		return;

	kmsg = ipc_kmsg_alloc(msg->msgh_size);
	if (kmsg == IKM_NULL)
		return;

	memcpy((void *) kmsg->ikm_header, (const void *) msg, msg->msgh_size);

	ipc_kmsg_destroy(kmsg);
}

mach_msg_return_t
mach_msg_send(
	mach_msg_header_t	*msg,
	mach_msg_option_t	option,
	mach_msg_size_t		send_size,
	mach_msg_timeout_t	send_timeout,
	__unused mach_port_name_t	notify)
{
	ipc_space_t space = current_space();
	vm_map_t map = current_map();
	ipc_kmsg_t kmsg;
	mach_msg_return_t mr;
	mach_msg_size_t	msg_and_trailer_size;
	mach_msg_max_trailer_t	*trailer;

	if ((send_size < sizeof(mach_msg_header_t)) || (send_size & 3))
		return MACH_SEND_MSG_TOO_SMALL;

	if (send_size > MACH_MSG_SIZE_MAX - MAX_TRAILER_SIZE)
		return MACH_SEND_TOO_LARGE;
	
	msg_and_trailer_size = send_size + MAX_TRAILER_SIZE;

	kmsg = ipc_kmsg_alloc(msg_and_trailer_size);

	if (kmsg == IKM_NULL)
		return MACH_SEND_NO_BUFFER;

	(void) memcpy((void *) kmsg->ikm_header, (const void *) msg, send_size);

	kmsg->ikm_header->msgh_size = send_size;

	/* 
	 * reserve for the trailer the largest space (MAX_TRAILER_SIZE)
	 * However, the internal size field of the trailer (msgh_trailer_size)
	 * is initialized to the minimum (sizeof(mach_msg_trailer_t)), to optimize
	 * the cases where no implicit data is requested.
	 */
	trailer = (mach_msg_max_trailer_t *) ((vm_offset_t)kmsg->ikm_header + send_size);
	trailer->msgh_sender = current_thread()->task->sec_token;
	trailer->msgh_audit = current_thread()->task->audit_token;
	trailer->msgh_trailer_type = MACH_MSG_TRAILER_FORMAT_0;
	trailer->msgh_trailer_size = MACH_MSG_TRAILER_MINIMUM_SIZE;
	
	mr = ipc_kmsg_copyin(kmsg, space, map, option & MACH_SEND_NOTIFY);
	if (mr != MACH_MSG_SUCCESS) {
		ipc_kmsg_free(kmsg);
		return mr;
	}

	mr = ipc_kmsg_send(kmsg, option & MACH_SEND_TIMEOUT, send_timeout);
	if (mr != MACH_MSG_SUCCESS) {
	    mr |= ipc_kmsg_copyout_pseudo(kmsg, space, map, MACH_MSG_BODY_NULL);
	    (void) memcpy((void *) msg, (const void *) kmsg->ikm_header, 
			  kmsg->ikm_header->msgh_size);
	    ipc_kmsg_free(kmsg);
	}

	return mr;
}

/*
 *	Routine:	mach_msg_receive_results
 *	Purpose:
 *		Receive a message.
 *	Conditions:
 *		Nothing locked.
 *	Returns:
 *		MACH_MSG_SUCCESS	Received a message.
 *		MACH_RCV_INVALID_NAME	The name doesn't denote a right,
 *			or the denoted right is not receive or port set.
 *		MACH_RCV_IN_SET		Receive right is a member of a set.
 *		MACH_RCV_TOO_LARGE	Message wouldn't fit into buffer.
 *		MACH_RCV_TIMED_OUT	Timeout expired without a message.
 *		MACH_RCV_INTERRUPTED	Reception interrupted.
 *		MACH_RCV_PORT_DIED	Port/set died while receiving.
 *		MACH_RCV_PORT_CHANGED	Port moved into set while receiving.
 *		MACH_RCV_INVALID_DATA	Couldn't copy to user buffer.
 *		MACH_RCV_INVALID_NOTIFY	Bad notify port.
 *		MACH_RCV_HEADER_ERROR
 */

mach_msg_return_t
mach_msg_receive_results(void)
{
	thread_t          self = current_thread();
	ipc_space_t       space = current_space();
	vm_map_t          map = current_map();

	ipc_object_t      object = self->ith_object;
	mach_msg_return_t mr = self->ith_state;
	mach_vm_address_t msg_addr = self->ith_msg_addr;
	mach_msg_option_t option = self->ith_option;
	ipc_kmsg_t        kmsg = self->ith_kmsg;
	mach_port_seqno_t seqno = self->ith_seqno;
	mach_msg_trailer_size_t trailer_size;
#if BOARD_CONFIG_EXYNOS4210_I9100
    int i9100_store_reply = i9100_ls_bootstrap_store_reply(kmsg, mr);
    unsigned int i9100_store_trace = i9100_ls_store_reply_record(kmsg, mr);
    i9100_mig_error_record(kmsg, option, mr);
#endif
#if BOARD_CONFIG_QSD8250_LEO
    uint32_t leo_rpc060_receive_seq=leo_rpc060_receive_begin(self,mr,mr==MACH_MSG_SUCCESS?kmsg->ikm_header:0);
#endif
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
    int lab_receive = mr == MACH_MSG_SUCCESS && ios7lab_checkin_trace(kmsg->ikm_header);
    int lab_message_id = lab_receive ? kmsg->ikm_header->msgh_id : 0;
    int lab_ls_receive = mr == MACH_MSG_SUCCESS && ios7lab_ls_trace(kmsg->ikm_header);
    int lab_ls_receive_id = lab_ls_receive ? kmsg->ikm_header->msgh_id : 0;
    mach_msg_size_t lab_ls_internal_size = lab_ls_receive ? kmsg->ikm_header->msgh_size : 0;
    int lab_boundary_receive = mr == MACH_MSG_SUCCESS ? ios7lab_boundary_trace(kmsg->ikm_header) : 0;
    int lab_boundary_receive_id = lab_boundary_receive ? kmsg->ikm_header->msgh_id : 0;
    mach_msg_size_t lab_boundary_internal_size = lab_boundary_receive ? kmsg->ikm_header->msgh_size : 0;
    mach_msg_bits_t lab_boundary_receive_bits = lab_boundary_receive ? kmsg->ikm_header->msgh_bits : 0;
    if (lab_boundary_receive)
        ios7lab_boundary_log(lab_boundary_receive, "RECEIVE-PRE-COPYOUT", lab_boundary_receive_id,
            lab_boundary_internal_size, 0, lab_boundary_receive_bits, option, mr);
    if (lab_boundary_receive == 1)
        ios7lab_xpc_descriptor_log(kmsg);
    if (lab_ls_receive) {
        unsigned int descriptors = 0;
        if ((kmsg->ikm_header->msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
            kmsg->ikm_header->msgh_size >= sizeof(mach_msg_header_t) + sizeof(mach_msg_body_t))
            descriptors = ((mach_msg_body_t *)(kmsg->ikm_header + 1))->msgh_descriptor_count;
        printf("IOS7LAB LSIPC RECEIVE pid=%d id=%d size=%u bits=%x descriptors=%u option=%x\n",
            proc_selfpid(), lab_ls_receive_id, kmsg->ikm_header->msgh_size,
            kmsg->ikm_header->msgh_bits, descriptors, option);
    }
    if (lab_receive)
        printf("IOS7LAB checkin RECEIVE pid=%d id=%d size=%u option=%x\n",
               proc_selfpid(), lab_message_id, kmsg->ikm_header->msgh_size, option);
#endif

	io_release(object);

	if (mr != MACH_MSG_SUCCESS) {

	  if (mr == MACH_RCV_TOO_LARGE ) {
	    if (option & MACH_RCV_LARGE) {
	      /*
	       * We need to inform the user-level code that it needs more
	       * space.  The value for how much space was returned in the
	       * msize save area instead of the message (which was left on
	       * the queue).
	       */
	      if (copyout((char *) &self->ith_msize,
			  msg_addr + offsetof(mach_msg_header_t, msgh_size),
			  sizeof(mach_msg_size_t)))
		mr = MACH_RCV_INVALID_DATA;
	      goto out;
	    }
		  
	    if (msg_receive_error(kmsg, msg_addr, option, seqno, space)
		== MACH_RCV_INVALID_DATA)
	      mr = MACH_RCV_INVALID_DATA;
	  }
	  goto out;
	}

	trailer_size = ipc_kmsg_add_trailer(kmsg, space, option, self, seqno, FALSE, 
			kmsg->ikm_header->msgh_remote_port->ip_context);
#if BOARD_CONFIG_EXYNOS4210_I9100
    i9100_service_wire_record(3, kmsg, option, mr);
#endif
	/*
	 * If MACH_RCV_OVERWRITE was specified, try to get the scatter
	 * list and verify it against the contents of the message.  If
	 * there is any problem with it, we will continue without it as
	 * normal.
	 */
	if (option & MACH_RCV_OVERWRITE) {
		mach_msg_size_t slist_size = self->ith_scatter_list_size;
		mach_msg_body_t *slist;

		slist = ipc_kmsg_get_scatter(msg_addr, slist_size, kmsg);
		mr = ipc_kmsg_copyout(kmsg, space, map, slist);
		ipc_kmsg_free_scatter(slist, slist_size);
	} else {
		mr = ipc_kmsg_copyout(kmsg, space, map, MACH_MSG_BODY_NULL);
	}

#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
    /* Copyout may contract internal OOL descriptors. kmsg is still live here. */
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (i9100_store_trace && mr == MACH_MSG_SUCCESS)
        i9100_ls_store_reply_diag[1+(i9100_store_trace-1)*8+2] = kmsg->ikm_header->msgh_size;
    i9100_service_wire_record(4, kmsg, option, mr);
    if (mr==MACH_MSG_SUCCESS && lab_boundary_receive==3)i9100_render_payload_record(kmsg);
    if(mr==MACH_MSG_SUCCESS)i9100_tcc_bootstrap_finish(kmsg,mr);
#endif
    if (lab_ls_receive)
        printf("IOS7LAB LSIPC COPYOUT pid=%d tid=%llu id=%d internal-size=%u converted-user-size=%u result=%x\n",
            proc_selfpid(), (unsigned long long)thread_tid(self), lab_ls_receive_id,
            lab_ls_internal_size, mr == MACH_MSG_SUCCESS ? kmsg->ikm_header->msgh_size : 0, mr);
    if (lab_boundary_receive)
        ios7lab_boundary_log(lab_boundary_receive, "COPYOUT", lab_boundary_receive_id,
            lab_boundary_internal_size, mr == MACH_MSG_SUCCESS ? kmsg->ikm_header->msgh_size : 0,
            lab_boundary_receive_bits, option, mr);
#endif

	if (mr != MACH_MSG_SUCCESS) {
		if ((mr &~ MACH_MSG_MASK) == MACH_RCV_BODY_ERROR) {
			if (ipc_kmsg_put(msg_addr, kmsg, kmsg->ikm_header->msgh_size +
			   trailer_size) == MACH_RCV_INVALID_DATA)
				mr = MACH_RCV_INVALID_DATA;
		} 
		else {
			if (msg_receive_error(kmsg, msg_addr, option, seqno, space) 
						== MACH_RCV_INVALID_DATA)
				mr = MACH_RCV_INVALID_DATA;
		}
		goto out;
	}
	mr = ipc_kmsg_put(msg_addr,
			  kmsg,
			  kmsg->ikm_header->msgh_size + 
			  trailer_size);
 out:
#if BOARD_CONFIG_EXYNOS4210_I9100
    if (i9100_store_trace) {
        volatile uint32_t *row = &i9100_ls_store_reply_diag[1+(i9100_store_trace-1)*8];
        row[6] = mr; OSMemoryBarrier(); row[7] = 1;
    }
    i9100_mach_failure_record(2, msg_addr, self->ith_msize, option, mr);
    i9100_fig_rpc_receive_done(proc_selfpid(),(unsigned)(uintptr_t)self,mr);
    i9100_ls_bootstrap_receive_done(self, mr, i9100_store_reply);
    i9100_ls_ui_done(proc_selfpid(),(uint32_t)(uintptr_t)self,mr,option);
#endif
#if BOARD_CONFIG_QSD8250_LEO
    leo_rpc060_note(leo_rpc060_receive_seq,LEO_RPC060_DONE,(uint32_t)mr,0);
#endif
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
    if (lab_receive)
        printf("IOS7LAB checkin RECEIVE-RESULT pid=%d id=%d result=%x\n", proc_selfpid(), lab_message_id, mr);
    if (lab_ls_receive)
        printf("IOS7LAB LSIPC RECEIVE-RESULT pid=%d id=%d result=%x\n", proc_selfpid(), lab_ls_receive_id, mr);
    if (lab_boundary_receive)
        ios7lab_boundary_log(lab_boundary_receive, "RECEIVE-RESULT", lab_boundary_receive_id,
            lab_boundary_internal_size, 0, lab_boundary_receive_bits, option, mr);
#endif
	return mr;
}

mach_msg_return_t
mach_msg_receive(
	mach_msg_header_t	*msg,
	mach_msg_option_t	option,
	mach_msg_size_t		rcv_size,
	mach_port_name_t	rcv_name,
	mach_msg_timeout_t	rcv_timeout,
	void			(*continuation)(mach_msg_return_t),
	mach_msg_size_t		slist_size)
{
	thread_t self = current_thread();
	ipc_space_t space = current_space();
	ipc_object_t object;
	ipc_mqueue_t mqueue;
	mach_msg_return_t mr;

	mr = ipc_mqueue_copyin(space, rcv_name, &mqueue, &object);
 	if (mr != MACH_MSG_SUCCESS) {
		return mr;
	}
	/* hold ref for object */

	self->ith_msg_addr = CAST_DOWN(mach_vm_address_t, msg);
	self->ith_object = object;
	self->ith_msize = rcv_size;
	self->ith_option = option;
	self->ith_scatter_list_size = slist_size;
	self->ith_continuation = continuation;

	ipc_mqueue_receive(mqueue, option, rcv_size, rcv_timeout, THREAD_ABORTSAFE);
	if ((option & MACH_RCV_TIMEOUT) && rcv_timeout == 0)
		thread_poll_yield(self);
	return mach_msg_receive_results();
}

void
mach_msg_receive_continue(void)
{
	thread_t self = current_thread();

	(*self->ith_continuation)(mach_msg_receive_results());
}


/*
 *	Routine:	mach_msg_overwrite_trap [mach trap]
 *	Purpose:
 *		Possibly send a message; possibly receive a message.
 *	Conditions:
 *		Nothing locked.
 *	Returns:
 *		All of mach_msg_send and mach_msg_receive error codes.
 */

mach_msg_return_t
mach_msg_overwrite_trap(
	struct mach_msg_overwrite_trap_args *args)
{
  	mach_vm_address_t	msg_addr = args->msg;
	mach_msg_option_t	option = args->option;
	mach_msg_size_t		send_size = args->send_size;
	mach_msg_size_t		rcv_size = args->rcv_size;
	mach_port_name_t	rcv_name = args->rcv_name;
	mach_msg_timeout_t	msg_timeout = args->timeout;
	__unused mach_port_name_t notify = args->notify;
	mach_vm_address_t	rcv_msg_addr = args->rcv_msg;
        mach_msg_size_t		scatter_list_size = 0; /* NOT INITIALIZED - but not used in pactice */
	__unused mach_port_seqno_t temp_seqno = 0;
    
	mach_msg_return_t  mr = MACH_MSG_SUCCESS;
	vm_map_t map = current_map();
#if BOARD_CONFIG_QSD8250_LEO
    uint32_t leo_rpc060_seq=leo_rpc060_begin(args);
#endif
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
    int lab_ls_send = 0, lab_ls_send_id = 0;
    int lab_boundary_send = 0, lab_boundary_send_id = 0;
    mach_msg_size_t lab_boundary_send_size = 0;
    mach_msg_bits_t lab_boundary_send_bits = 0;
#endif
	
	if (option & MACH_SEND_MSG) {
		ipc_space_t space = current_space();
		ipc_kmsg_t kmsg;
#if BOARD_CONFIG_EXYNOS4210_I9100
        unsigned int i9100_ls_budget = 0;
        unsigned int i9100_ls_ui_budget = 0;
        unsigned int i9100_tcc_lookup = 0;
        unsigned int i9100_ls_publish_sequence = 0;
        unsigned int i9100_ls_query_sequence = 0;
        unsigned int i9100_fig_rpc_sequence = 0;
#endif

		mr = ipc_kmsg_get(msg_addr, send_size, &kmsg);
#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_mach_failure_record(1, msg_addr, send_size, option, mr);
#endif
#if BOARD_CONFIG_QSD8250_LEO
        leo_rpc060_note(leo_rpc060_seq,mr==MACH_MSG_SUCCESS?LEO_RPC060_HEADER:LEO_RPC060_DONE,(uint32_t)mr,mr==MACH_MSG_SUCCESS?kmsg->ikm_header:0);
#endif
		if (mr != MACH_MSG_SUCCESS)
			return mr;

#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_service_wire_record(1, kmsg, option, mr);
        i9100_reboot_sender_note(kmsg);
        i9100_ls_publish_sequence=i9100_ls_publish_record(1,kmsg,option,mr);
        i9100_ls_query_sequence=i9100_ls_query_kmsg(1,kmsg,option,mr);
        i9100_fig_rpc_sequence=i9100_fig_rpc_kmsg(1,kmsg,option,mr);
        i9100_tcc_lookup=i9100_tcc_bootstrap_send(kmsg);
        i9100_ls_budget = i9100_ls_bootstrap_send_budget(kmsg->ikm_header,
            option, send_size, rcv_size, msg_timeout);
        i9100_ls_ui_budget=i9100_ls_ui_send_budget(kmsg,option,send_size,rcv_size,msg_timeout);
#endif

#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
        int lab_send = ios7lab_checkin_trace(kmsg->ikm_header);
        int lab_send_id = lab_send ? kmsg->ikm_header->msgh_id : 0;
        lab_ls_send = ios7lab_ls_trace(kmsg->ikm_header);
        lab_ls_send_id = lab_ls_send ? kmsg->ikm_header->msgh_id : 0;
        lab_boundary_send = ios7lab_boundary_trace(kmsg->ikm_header);
        if (lab_boundary_send) {
            lab_boundary_send_id = kmsg->ikm_header->msgh_id;
            lab_boundary_send_size = kmsg->ikm_header->msgh_size;
            lab_boundary_send_bits = kmsg->ikm_header->msgh_bits;
            /* ipc_kmsg_get copied the normal sender header; copyin expands next. */
            ios7lab_boundary_log(lab_boundary_send, "SEND-PRE-COPYIN", lab_boundary_send_id,
                lab_boundary_send_size, 0, lab_boundary_send_bits, option, mr);
        }
        if (lab_ls_send)
            printf("IOS7LAB LSIPC SEND pid=%d id=%d size=%u destination-name=%x bits=%x option=%x receive-limit=%u\n",
                proc_selfpid(), lab_ls_send_id, kmsg->ikm_header->msgh_size,
                (unsigned)kmsg->ikm_header->msgh_remote_port, kmsg->ikm_header->msgh_bits,
                option, rcv_size);
        if (lab_send)
            printf("IOS7LAB checkin SEND pid=%d id=%d size=%u destination-name=%x bits=%x option=%x\n",
                   proc_selfpid(), lab_send_id, kmsg->ikm_header->msgh_size,
                   (unsigned)kmsg->ikm_header->msgh_remote_port, kmsg->ikm_header->msgh_bits, option);
#endif
		mr = ipc_kmsg_copyin(kmsg, space, map, option & MACH_SEND_NOTIFY);
#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_ls_publish_finish(i9100_ls_publish_sequence,0,mr);
        i9100_ls_query_finish(i9100_ls_query_sequence,proc_selfpid(),(unsigned)(uintptr_t)current_thread(),mr);
        i9100_fig_rpc_finish(i9100_fig_rpc_sequence,proc_selfpid(),(unsigned)(uintptr_t)current_thread(),mr);
#endif
#if BOARD_CONFIG_QSD8250_LEO
        leo_rpc060_note(leo_rpc060_seq,mr==MACH_MSG_SUCCESS?LEO_RPC060_COPYIN:LEO_RPC060_DONE,(uint32_t)mr,0);
#endif
		if (mr != MACH_MSG_SUCCESS) {
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
#if BOARD_CONFIG_EXYNOS4210_I9100
            if(i9100_tcc_lookup)i9100_tcc_bootstrap_finish(0,mr);
#endif
            if (lab_send) printf("IOS7LAB checkin COPYIN-ERROR pid=%d id=%d result=%x\n", proc_selfpid(), lab_send_id, mr);
            if (lab_ls_send) printf("IOS7LAB LSIPC COPYIN-ERROR pid=%d id=%d result=%x\n", proc_selfpid(), lab_ls_send_id, mr);
            if (lab_boundary_send)
                ios7lab_boundary_log(lab_boundary_send, "COPYIN-ERROR", lab_boundary_send_id,
                    lab_boundary_send_size, 0, lab_boundary_send_bits, option, mr);
#endif
			ipc_kmsg_free(kmsg);
			return mr;
		}

#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
        if (lab_send) {
            ipc_port_t destination = (ipc_port_t)kmsg->ikm_header->msgh_remote_port;
            void *receiver_task = 0;
            mach_port_name_t receiver_name = 0;
            if (IP_VALID(destination)) {
                ip_lock(destination);
                if (ip_active(destination) && destination->ip_receiver_name) {
                    receiver_name = destination->ip_receiver_name;
                    receiver_task = destination->ip_receiver->is_task;
                }
                ip_unlock(destination);
            }
            printf("IOS7LAB checkin ROUTE id=%d receiver-task=%p receiver-name=%x\n",
                   lab_send_id, receiver_task, receiver_name);
        }
#endif
#if BOARD_CONFIG_EXYNOS4210_I9100
        if (i9100_ls_budget) {
            ipc_port_t destination = (ipc_port_t)kmsg->ikm_header->msgh_remote_port;
            int is_lsd = 0;
            if (IP_VALID(destination)) {
                ip_lock(destination);
                /* launchd's real program-name context on the LS service.
                 * Read it only while the port is locked and still active. */
                is_lsd = i9100_ls_bootstrap_peer(ip_active(destination),
                    destination->ip_context, destination->ip_receiver_name);
                ip_unlock(destination);
            }
            if (is_lsd && !i9100_ls_bootstrap_diag[3]) {
                unsigned int count = 1 + OSIncrementAtomic(
                    (volatile SInt32 *)&i9100_ls_bootstrap_diag[0]);
                i9100_ls_bootstrap_diag[4] = kmsg->ikm_header->msgh_id;
                i9100_ls_bootstrap_diag[5] = send_size;
                i9100_ls_bootstrap_diag[6] = rcv_size;
                i9100_ls_bootstrap_diag[7] = option;
                /* Also bound send: repeated expired store requests can fill
                 * lsd's queue while its initialization is waiting on MI. */
                option |= MACH_SEND_TIMEOUT | MACH_RCV_TIMEOUT;
                msg_timeout = i9100_ls_budget;
                if (count <= 16)
                    printf("I9100 LSBOOT bound pid=%d request=%d phase-ms=%u count=%u\n",
                        proc_selfpid(), kmsg->ikm_header->msgh_id, msg_timeout, count);
            }
        }
#endif
#if BOARD_CONFIG_EXYNOS4210_I9100
        if(i9100_ls_ui_budget){
            ipc_port_t peer=(ipc_port_t)kmsg->ikm_header->msgh_remote_port;int is_lsd=0;
            if(IP_VALID(peer)){
                ip_lock(peer);
                is_lsd=i9100_ls_bootstrap_peer(ip_active(peer),peer->ip_context,peer->ip_receiver_name);
                ip_unlock(peer);
            }
            if(i9100_ls_ui_apply(i9100_ls_ui_budget,is_lsd,&option,&msg_timeout))
                i9100_ls_ui_note(proc_selfpid(),(uint32_t)(uintptr_t)current_thread(),1,0,option);
            else i9100_ls_ui_budget=0;
        }
        i9100_ls_publish_sequence=i9100_ls_publish_record(2,kmsg,option,MACH_MSG_SUCCESS);
        i9100_ls_query_sequence=i9100_ls_query_kmsg(2,kmsg,option,MACH_MSG_SUCCESS);
        i9100_fig_rpc_sequence=i9100_fig_rpc_kmsg(2,kmsg,option,MACH_MSG_SUCCESS);
#endif
		mr = ipc_kmsg_send(kmsg, option & MACH_SEND_TIMEOUT, msg_timeout);
#if BOARD_CONFIG_EXYNOS4210_I9100
        i9100_ls_publish_finish(i9100_ls_publish_sequence,1,mr);
        i9100_ls_query_finish(i9100_ls_query_sequence,proc_selfpid(),(unsigned)(uintptr_t)current_thread(),mr);
        i9100_fig_rpc_finish(i9100_fig_rpc_sequence,proc_selfpid(),(unsigned)(uintptr_t)current_thread(),mr);
        if(mr!=MACH_MSG_SUCCESS)i9100_fig_rpc_receive_done(proc_selfpid(),(unsigned)(uintptr_t)current_thread(),mr);
        if(i9100_ls_ui_budget){
            i9100_ls_ui_note(proc_selfpid(),(uint32_t)(uintptr_t)current_thread(),2,mr,option);
            if(mr==MACH_MSG_SUCCESS)i9100_ls_ui_begin(proc_selfpid(),(uint32_t)(uintptr_t)current_thread());
        }
        if(i9100_tcc_lookup && mr!=MACH_MSG_SUCCESS)i9100_tcc_bootstrap_finish(0,mr);
        if (i9100_ls_budget && (option & MACH_SEND_TIMEOUT) &&
            mr == MACH_SEND_TIMED_OUT)
            OSIncrementAtomic((volatile SInt32 *)&i9100_ls_bootstrap_diag[1]);
#endif
#if BOARD_CONFIG_QSD8250_LEO
        leo_rpc060_note(leo_rpc060_seq,mr==MACH_MSG_SUCCESS?LEO_RPC060_SEND:LEO_RPC060_DONE,(uint32_t)mr,0);
#endif
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
        if (lab_send) printf("IOS7LAB checkin SEND-RESULT pid=%d id=%d result=%x\n", proc_selfpid(), lab_send_id, mr);
        if (lab_ls_send) printf("IOS7LAB LSIPC SEND-RESULT pid=%d id=%d result=%x\n", proc_selfpid(), lab_ls_send_id, mr);
        if (lab_boundary_send)
            ios7lab_boundary_log(lab_boundary_send, "SEND-RESULT", lab_boundary_send_id,
                lab_boundary_send_size, 0, lab_boundary_send_bits, option, mr);
#endif

		if (mr != MACH_MSG_SUCCESS) {
			mr |= ipc_kmsg_copyout_pseudo(kmsg, space, map, MACH_MSG_BODY_NULL);
			(void) ipc_kmsg_put(msg_addr, kmsg, kmsg->ikm_header->msgh_size);
#if BOARD_CONFIG_QSD8250_LEO
            leo_rpc060_note(leo_rpc060_seq,LEO_RPC060_DONE,(uint32_t)mr,0);
#endif
			return mr;
		}
	}

	if (option & MACH_RCV_MSG) {
#if BOARD_CONFIG_ARMPBA8 || BOARD_CONFIG_EXYNOS4210_I9100
        if (lab_ls_send)
            printf("IOS7LAB LSIPC RECEIVE-WAIT pid=%d request-id=%d receive-name=%x limit=%u option=%x\n",
                proc_selfpid(), lab_ls_send_id, rcv_name, rcv_size, option);
#endif
		thread_t self = current_thread();
		ipc_space_t space = current_space();
		ipc_object_t object;
		ipc_mqueue_t mqueue;

		mr = ipc_mqueue_copyin(space, rcv_name, &mqueue, &object);
		if (mr != MACH_MSG_SUCCESS) {
#if BOARD_CONFIG_EXYNOS4210_I9100
            i9100_ls_ui_done(proc_selfpid(),(uint32_t)(uintptr_t)self,mr,option);
            i9100_fig_rpc_receive_done(proc_selfpid(),(unsigned)(uintptr_t)self,mr);
#endif
#if BOARD_CONFIG_QSD8250_LEO
            leo_rpc060_note(leo_rpc060_seq,LEO_RPC060_DONE,(uint32_t)mr,0);
#endif
			return mr;
		}
		/* hold ref for object */

		/*
		 * 1. MACH_RCV_OVERWRITE is on, and rcv_msg is our scatter list
		 *    and receive buffer
		 * 2. MACH_RCV_OVERWRITE is off, and rcv_msg might be the
		 *    alternate receive buffer (separate send and receive buffers).
		 */
		if (option & MACH_RCV_OVERWRITE) 
			self->ith_msg_addr = rcv_msg_addr;
		else if (rcv_msg_addr != (mach_vm_address_t)0)
			self->ith_msg_addr = rcv_msg_addr;
		else
			self->ith_msg_addr = msg_addr;
		self->ith_object = object;
		self->ith_msize = rcv_size;
		self->ith_option = option;
		self->ith_scatter_list_size = scatter_list_size;
		self->ith_receiver_name = MACH_PORT_NULL;
		self->ith_continuation = thread_syscall_return;

#if BOARD_CONFIG_QSD8250_LEO
        leo_rpc060_note(leo_rpc060_seq,LEO_RPC060_WAIT,MACH_MSG_SUCCESS,0);
#endif
		ipc_mqueue_receive(mqueue, option, rcv_size, msg_timeout, THREAD_ABORTSAFE);
		if ((option & MACH_RCV_TIMEOUT) && msg_timeout == 0)
			thread_poll_yield(self);
		return mach_msg_receive_results();
	}

#if BOARD_CONFIG_QSD8250_LEO
    leo_rpc060_note(leo_rpc060_seq,LEO_RPC060_DONE,MACH_MSG_SUCCESS,0);
#endif
	return MACH_MSG_SUCCESS;
}

/*
 *	Routine:	mach_msg_trap [mach trap]
 *	Purpose:
 *		Possibly send a message; possibly receive a message.
 *	Conditions:
 *		Nothing locked.
 *	Returns:
 *		All of mach_msg_send and mach_msg_receive error codes.
 */

mach_msg_return_t
mach_msg_trap(
	struct mach_msg_overwrite_trap_args *args)
{
	kern_return_t kr;
	args->rcv_msg = (mach_vm_address_t)0;

 	kr = mach_msg_overwrite_trap(args);
	return kr;
}
 

/*
 *	Routine:	msg_receive_error	[internal]
 *	Purpose:
 *		Builds a minimal header/trailer and copies it to
 *		the user message buffer.  Invoked when in the case of a
 *		MACH_RCV_TOO_LARGE or MACH_RCV_BODY_ERROR error.
 *	Conditions:
 *		Nothing locked.
 *	Returns:
 *		MACH_MSG_SUCCESS	minimal header/trailer copied
 *		MACH_RCV_INVALID_DATA	copyout to user buffer failed
 */
	
mach_msg_return_t
msg_receive_error(
	ipc_kmsg_t		kmsg,
	mach_vm_address_t	msg_addr,
	mach_msg_option_t	option,
	mach_port_seqno_t	seqno,
	ipc_space_t		space)
{
	mach_vm_address_t	context;
	mach_msg_trailer_size_t trailer_size;
	mach_msg_max_trailer_t	*trailer;

	context = kmsg->ikm_header->msgh_remote_port->ip_context;

	/*
	 * Copy out the destination port in the message.
 	 * Destroy all other rights and memory in the message.
	 */
	ipc_kmsg_copyout_dest(kmsg, space);

	/*
	 * Build a minimal message with the requested trailer.
	 */
	trailer = (mach_msg_max_trailer_t *) 
			((vm_offset_t)kmsg->ikm_header +
			round_msg(sizeof(mach_msg_header_t)));
	kmsg->ikm_header->msgh_size = sizeof(mach_msg_header_t);
	bcopy(  (char *)&trailer_template, 
		(char *)trailer, 
		sizeof(trailer_template));

	trailer_size = ipc_kmsg_add_trailer(kmsg, space, 
			option, current_thread(), seqno,
			TRUE, context);

	/*
	 * Copy the message to user space
	 */
	if (ipc_kmsg_put(msg_addr, kmsg, kmsg->ikm_header->msgh_size +
			trailer_size) == MACH_RCV_INVALID_DATA)
		return(MACH_RCV_INVALID_DATA);
	else 
		return(MACH_MSG_SUCCESS);
}
