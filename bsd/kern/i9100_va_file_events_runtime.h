#ifndef I9100_VA_FILE_EVENTS_RUNTIME_H
#define I9100_VA_FILE_EVENTS_RUNTIME_H
#include "../dev/arm/i9100_va_file_events.h"
#include <pexpert/pexpert.h>
#include <libkern/OSAtomic.h>
#include "i9100_va_sha256.h"

/* Called only with an owned, fully decoded Type4 buffer. Admission is
 * independent of the faulting task: file pages can be requested by a pager.
 * The caller holds the compressed-data lock and excludes conversion reads.
 * Nothing here modifies the vnode, UPL mappings, executable pages or SD. */
volatile uint32_t i9100_va_file_events_diag[8];
static int i9100_va_file_events_eligible(vnode_t vp,decmpfs_header *hdr,int read_only)
{
 int requested=0;
 if(!read_only || !hdr || hdr->uncompressed_size!=2382944ULL ||
    !PE_parse_boot_argn("i9100vafileevents",&requested,sizeof(requested)) ||
    requested!=1)return 0;
 const char *name=vnode_getname(vp);
 int match=name && !strcmp(name,"VirtualAudio");
 if(name)vnode_putname(name);
 if(!match)return 0;
 char path[128];int length=sizeof(path);
 return !vn_getpath(vp,path,&length) && length>0 && length<=(int)sizeof(path) &&
  !strcmp(path,"/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio");
}
static int i9100_va_file_events_decoded(uint8_t *block,unsigned bytes,unsigned chunk)
{
 if(chunk!=0 && chunk!=3 && chunk!=5)return 0;
 OSAddAtomic(1,(volatile SInt32 *)&i9100_va_file_events_diag[0]);
 uint8_t digest[32];
 if(bytes!=65536 || !i9100_va_sha256(block,bytes,digest)){
  OSAddAtomic(1,(volatile SInt32 *)&i9100_va_file_events_diag[1]);return EIO;
 }
 if(!i9100_va_file_events_transform(block,bytes,chunk,digest)){
  OSAddAtomic(1,(volatile SInt32 *)&i9100_va_file_events_diag[2]);return EIO;
 }
 OSAddAtomic(1,(volatile SInt32 *)&i9100_va_file_events_diag[chunk==5?4:3+chunk]);
 return 0;
}
#endif
