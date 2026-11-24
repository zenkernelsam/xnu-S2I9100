/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_gpio2_domain.h"
#include <string.h>
#define DOM_SELF 0x67444f4dU /* 'gDOM' - set only by a completed init */
/* Fixed per-writer owned field masks [writer][bank][CON,DAT,PUD,DRV].
 * A zero row means the writer has no registered fields on that bank. */
static const uint32_t owned[I9100_GDOM_W_COUNT][I9100_GDOM_BANK_COUNT][4]={
 {{0x0ffff0ffU,0x00000000U,0x00003fcfU,0x00003fcfU},
  {0U,0U,0U,0U}},
 {{0U,0U,0U,0U},
  {0x0ffff0ffU,0x0000007bU,0x00003fcfU,0x00003fcfU}},
 {{0x00000f00U,0x00000004U,0x00000030U,0x00000030U},
  {0x00000f00U,0x00000004U,0x00000030U,0x00000030U}}};
/* INTERNAL_CD hosts additionally drive pin 2 as their card-detect. */
static const uint32_t internal_cd[4]={0x00000f00U,0x00000004U,
 0x00000030U,0x00000030U};
static int bank_of(unsigned offset)
{
 if(offset>=0x80U&&offset<0x90U)return I9100_GDOM_BANK_GPK2;
 if(offset>=0xa0U&&offset<0xb0U)return I9100_GDOM_BANK_GPK3;
 return -1;
}
static uint32_t host_owned(unsigned profile,unsigned writer,
                           unsigned bank,unsigned reg)
{
 uint32_t m=owned[writer][bank][reg];
 if(profile==I9100_GDOM_PROFILE_INTERNAL_CD&&
    (writer==I9100_GDOM_W_SD2_SETUP||writer==I9100_GDOM_W_SDIO3_SETUP)&&m)
  m|=internal_cd[reg];
 return m;
}
/* Real pointer-span validation done without dereferencing p: the
 * object must exist, satisfy its type alignment and not wrap the
 * exclusive end. Only after this may the pointer be read. */
static int span_ok(const void *p,size_t len,size_t align)
{
 uintptr_t a=(uintptr_t)p;
 return p&&len&&!(a&(align-1U))&&a+len>=a;
}
static int xsect(const void *a,size_t al,const void *b,size_t bl)
{
 return (uintptr_t)a<(uintptr_t)b+bl&&(uintptr_t)b<(uintptr_t)a+al;
}
/* A domain is usable only after a completed init stamped self. */
static int dom_ok(const struct i9100_gpio2_domain *d)
{
 return span_ok(d,sizeof(*d),__alignof__(*d))&&d->self==DOM_SELF;
}
/* An output object must satisfy its own real span and must not
 * overlap the domain, the caller's io descriptor or the declared
 * callback-parent extent (a corrupting out would otherwise land on
 * live state or on the shared-lock control object). */
static int out_ok(const struct i9100_gpio2_domain *d,const void *out,
                  size_t len,size_t align)
{
 if(!span_ok(out,len,align))return 0;
 if(xsect(out,len,d,sizeof(*d)))return 0;
 if(xsect(out,len,d->io_desc,sizeof(*d->io_desc)))return 0;
 if(d->parent&&xsect(out,len,d->parent,d->parent_len))return 0;
 return 1;
}
int i9100_gdom_eval(unsigned profile,unsigned bank,unsigned writer,
                    struct i9100_gdom_eval *out)
{
 struct i9100_gdom_eval e;
 if(!span_ok(out,sizeof(*out),__alignof__(*out)))
  return I9100_GDOM_ARGUMENT;
 memset(&e,0,sizeof(e));e.verdict=I9100_GDOM_V_UNKNOWN;
 if(profile!=I9100_GDOM_PROFILE_GT_I9100&&
    profile!=I9100_GDOM_PROFILE_INTERNAL_CD){*out=e;return 0;}
 if(bank>=I9100_GDOM_BANK_COUNT||writer>=I9100_GDOM_W_COUNT){
  *out=e;return 0;}
 for(unsigned w=0;w<I9100_GDOM_W_COUNT;w++)
  if(w!=writer)for(unsigned r=0;r<4;r++)
   e.peer_masks[r]|=host_owned(profile,w,bank,r);
 e.peer_external=1;
 unsigned any=0;
 for(unsigned r=0;r<4;r++){e.masks[r]=host_owned(profile,writer,bank,r);
  any|=e.masks[r];}
 if(!any){*out=e;return 0;}
 for(unsigned r=0;r<4;r++)
  if(e.masks[r]&e.peer_masks[r]){
   e.verdict=I9100_GDOM_V_NEEDS_SERIALIZATION;*out=e;return 0;}
 e.verdict=I9100_GDOM_V_COMPATIBLE;*out=e;return 0;
}
int i9100_gpio2_domain_init(struct i9100_gpio2_domain *d,
                            const struct i9100_gdom_io *io,
                            void *cookie_parent,unsigned cookie_parent_len,
                            unsigned extent_base,unsigned extent_len,
                            unsigned participant)
{
 if(!span_ok(d,sizeof(*d),__alignof__(*d)))return I9100_GDOM_ARGUMENT;
 if(d->self)return I9100_GDOM_ARGUMENT;
 if(!span_ok(io,sizeof(*io),__alignof__(*io)))
  return I9100_GDOM_ARGUMENT;
 if(xsect(d,sizeof(*d),io,sizeof(*io)))return I9100_GDOM_ARGUMENT;
 if(!io->thread_ok||!io->lock||!io->unlock||!io->read32||!io->write32)
  return I9100_GDOM_ARGUMENT;
 if(!io->cookie){
  if(cookie_parent||cookie_parent_len)return I9100_GDOM_ARGUMENT;
 }else{
  if(cookie_parent_len<sizeof(void*)||
     !span_ok(cookie_parent,cookie_parent_len,__alignof__(void*)))
   return I9100_GDOM_ARGUMENT;
  /* cookie is a pointer-sized word first: its own exclusive end may
   * not wrap. Containment inside the validated parent is decided by a
   * difference (cookie-parent <= len-sizeof), never by adding a
   * possibly wrapping cookie end. */
  if(!span_ok(io->cookie,sizeof(void*),__alignof__(void*))||
     (uintptr_t)io->cookie<(uintptr_t)cookie_parent||
     (uintptr_t)io->cookie-(uintptr_t)cookie_parent>
      cookie_parent_len-sizeof(void*))
   return I9100_GDOM_ARGUMENT;
  if(xsect(cookie_parent,cookie_parent_len,d,sizeof(*d))||
     xsect(cookie_parent,cookie_parent_len,io,sizeof(*io)))
   return I9100_GDOM_ARGUMENT;
 }
 if(!((extent_base==0x80U&&extent_len==0x10U)||
      (extent_base==0xa0U&&extent_len==0x10U)||
      (extent_base==0x80U&&extent_len==0x30U)))
  return I9100_GDOM_ARGUMENT;
 memset(d,0,sizeof(*d));
 d->io=*io;d->io_desc=io;
 d->parent=cookie_parent;d->parent_len=cookie_parent_len;
 d->extent_base=extent_base;d->extent_len=extent_len;
 d->participant=participant;d->self=DOM_SELF;
 return 0;
}
int i9100_gpio2_domain_enable(struct i9100_gpio2_domain *d,unsigned on)
{
 if(!dom_ok(d)||on>1U)return I9100_GDOM_ARGUMENT;
 if(d->in_window)return I9100_GDOM_BUSY;
 if(on&&d->faulted)return I9100_GDOM_STATE;
 d->enabled=on;return 0;
}
int i9100_gpio2_domain_field(struct i9100_gpio2_domain *d,unsigned writer,
                             unsigned offset,uint32_t mask,uint32_t value,
                             struct i9100_gdom_receipt *out)
{
 if(!dom_ok(d)||writer>=I9100_GDOM_W_COUNT||!mask||
    (offset&3U)||(value&~mask))return I9100_GDOM_ARGUMENT;
 if(offset<d->extent_base||
    offset>=d->extent_base+d->extent_len)return I9100_GDOM_ARGUMENT;
 int bank=bank_of(offset);
 if(bank<0)return I9100_GDOM_UNKNOWN;
 unsigned reg=(offset&0xcU)>>2;
 uint32_t cell=host_owned(I9100_GDOM_PROFILE_GT_I9100,writer,
                          (unsigned)bank,reg);
 if(!cell||(mask&~cell))return I9100_GDOM_UNKNOWN;
 if(out&&!out_ok(d,out,sizeof(*out),__alignof__(*out)))
  return I9100_GDOM_ARGUMENT;
 if(!d->enabled)return I9100_GDOM_DISABLED;
 if(d->in_window)return I9100_GDOM_BUSY;
 if(d->faulted)return I9100_GDOM_STATE;
 d->in_window=1;
 if(d->io.thread_ok(d->io.cookie)){
  d->in_window=0;return I9100_GDOM_BUSY;}
 if(d->io.lock(d->io.cookie)){d->in_window=0;return I9100_GDOM_BUSY;}
 struct i9100_gdom_receipt r;
 memset(&r,0,sizeof(r));
 r.offset=offset;r.mask=mask;r.value=value;
 r.prior=d->io.read32(d->io.cookie,offset);
 uint32_t next=(r.prior&~mask)|(value&mask);
 d->io.write32(d->io.cookie,offset,next);
 r.write_issued=1;
 r.read_back=d->io.read32(d->io.cookie,offset);
 if((r.read_back&mask)!=(value&mask)){
  r.result=I9100_GDOM_IO;r.terminal=1;d->faulted=1;
 }else{r.result=0;if(d->ops<0xffffffffU)d->ops++;}
 d->io.unlock(d->io.cookie);
 d->last=r;if(out)*out=r;
 d->in_window=0;
 return r.result;
}
int i9100_gpio2_domain_reset(struct i9100_gpio2_domain *d)
{
 if(!dom_ok(d))return I9100_GDOM_ARGUMENT;
 if(d->in_window)return I9100_GDOM_BUSY;
 if(d->enabled)return I9100_GDOM_STATE;
 d->faulted=0;memset(&d->last,0,sizeof(d->last));
 return 0;
}
int i9100_gpio2_domain_shutdown(struct i9100_gpio2_domain *d)
{
 if(!dom_ok(d))return I9100_GDOM_ARGUMENT;
 if(d->in_window)return I9100_GDOM_BUSY;
 memset(d,0,sizeof(*d));
 return 0;
}
int i9100_gpio2_domain_status(const struct i9100_gpio2_domain *d,
                              struct i9100_gdom_status *out)
{
 if(!dom_ok(d))return I9100_GDOM_ARGUMENT;
 if(!out_ok((struct i9100_gpio2_domain *)d,out,sizeof(*out),
            __alignof__(*out)))return I9100_GDOM_ARGUMENT;
 struct i9100_gdom_status s;
 s.enabled=d->enabled;s.in_window=d->in_window;s.faulted=d->faulted;
 s.ops=d->ops;s.participant=d->participant;s.last=d->last;
 *out=s;
 return 0;
}
