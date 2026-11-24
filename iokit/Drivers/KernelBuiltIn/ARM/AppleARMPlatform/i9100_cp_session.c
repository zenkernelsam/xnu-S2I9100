/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF no-action CP observation. See i9100_cp_session.h for
 * the lifetime, ownership and evidence contracts - nothing below
 * performs hardware, protocol or lifecycle actions. */
#include <string.h>
#include "i9100_cp_session.h"
static int overlap(const void *a,uintptr_t al,const void *b,uintptr_t bl)
{
 uintptr_t ab=(uintptr_t)a,bb=(uintptr_t)b;
 if(ab+al<ab||bb+bl<bb)return 1;
 return ab<bb+bl&&bb<ab+al;
}
/* self names the object's own address: a byte-copied struct fails
 * this guard (copy guard only, never a UAF claim). */
static int misaligned(const void *p,size_t a)
{return (uintptr_t)p&(a-1);}
static int bad_span(const void *p,size_t n)
{return (uintptr_t)p+n<(uintptr_t)p;}
/* every argument that CAN be refused is proven before the first
 * typed dereference: NULL then alignment then the full uintptr
 * span, using only address arithmetic on the pointer value itself.
 * A misaligned or wrapping argument is ARGUMENT - it is never
 * dereferenced to find out. */
static int cps_valid(const struct i9100_cp_session *s)
{return s&&!misaligned(s,__alignof__(*s))&&!bad_span(s,sizeof(*s))&&
	s->self==(uintptr_t)s&&s->initialized;}
int i9100_cp_session_init(struct i9100_cp_session *s,int enabled,
	const struct i9100_cp_session_io *io)
{
 if(!s)return I9100_CPS_ARGUMENT;
 if(misaligned(s,__alignof__(*s))||bad_span(s,sizeof(*s)))
	return I9100_CPS_ARGUMENT;
 if(s->self==(uintptr_t)s&&s->initialized)return I9100_CPS_STATE;
 if(enabled!=1){
	/* disabled observer: no io access at all - a useless io
	 * argument may be NULL and is never dereferenced */
	memset(s,0,sizeof(*s));s->enabled=0;s->initialized=1;
	s->self=(uintptr_t)s;return 0;
 }
 if(!io)return I9100_CPS_ARGUMENT;
 /* the io argument's own span and its separation from s are proven
  * BEFORE io->lock is ever read - an aliased io is refused with
  * the object untouched. */
 if(misaligned(io,__alignof__(*io))||bad_span(io,sizeof(*io)))
	return I9100_CPS_ARGUMENT;
 if(overlap(io,sizeof(*io),s,sizeof(*s)))return I9100_CPS_ARGUMENT;
 if(!io->lock||!io->unlock||!io->now_ns)return I9100_CPS_ARGUMENT;
 memset(s,0,sizeof(*s));s->io=*io;s->enabled=1;s->initialized=1;
 s->self=(uintptr_t)s;return 0;
}
int i9100_cp_session_close(struct i9100_cp_session *s)
{
 int rc;
 if(!cps_valid(s))return I9100_CPS_STATE;
 if(!s->enabled){s->closed=1;return 0;}   /* zero io, idempotent */
 rc=s->io.lock(s->io.cookie);             /* serialize with sample */
 if(rc)return rc;
 if(!s->closed)s->closed=1;               /* idempotent under lock */
 s->io.unlock(s->io.cookie);return 0;
}
/* per-dimension normalization: publishable ONLY for canonical
 * valid==1 + error==0 + legal window; a failed receipt keeps its
 * error with zeroed payload, a non-canonical valid is never truthy,
 * a reversed window invalidates only that dimension. */
static void norm_cp_dim(unsigned *valid,int *error,uint64_t st,
	uint64_t en,int *published)
{
 if(*valid!=1){if(*error==0)*error=I9100_CPS_CP_UNAVAILABLE;
	*valid=0;*published=0;return;}
 if(*error){*valid=0;*published=0;return;}
 if(en<st){*valid=0;*error=I9100_CPS_TIME_REVERSED;*published=0;}
}
int i9100_cp_session_sample(struct i9100_cp_session *s,
	const struct i9100_cp_session_sources *src,
	struct i9100_cp_session_observation *out)
{
 struct i9100_cp_session_observation tmp;
 int rc,pub;
 if(!cps_valid(s))return I9100_CPS_STATE;
 if(!s->enabled)return I9100_CPS_DISABLED;
 if(!src||!out)return I9100_CPS_ARGUMENT;
 if(misaligned(out,__alignof__(*out))||misaligned(src,__alignof__(*src)))
	return I9100_CPS_ARGUMENT;
 if(overlap(out,sizeof(*out),src,sizeof(*src))||
	overlap(out,sizeof(*out),s,sizeof(*s))||
	overlap(src,sizeof(*src),s,sizeof(*s)))
	return I9100_CPS_ARGUMENT;
 rc=s->io.lock(s->io.cookie);if(rc)return I9100_CPS_BUSY;
 if(s->closed){s->io.unlock(s->io.cookie);return I9100_CPS_STATE;}
 if(s->obs_gen==~0U){s->io.unlock(s->io.cookie);
	return I9100_CPS_SATURATED;}
 memset(&tmp,0,sizeof(tmp));
 tmp.taken_ns=s->io.now_ns(s->io.cookie);
 if(s->has_prev&&tmp.taken_ns<=s->prev_taken_ns)
	tmp.flags|=I9100_CPS_OBS_CLOCK_ANOMALY;
 pub=1;
 tmp.dims.cp.pins=src->cp.pins;
 norm_cp_dim(&tmp.dims.cp.pins.valid,&tmp.dims.cp.pins.error,
	tmp.dims.cp.pins.start_ns,tmp.dims.cp.pins.end_ns,&pub);
 if(!tmp.dims.cp.pins.valid)
	memset(&tmp.dims.cp.pins.pins,0,sizeof(tmp.dims.cp.pins.pins));
 tmp.dims.cp.status=src->cp.status;
 norm_cp_dim(&tmp.dims.cp.status.valid,&tmp.dims.cp.status.error,
	tmp.dims.cp.status.start_ns,tmp.dims.cp.status.end_ns,&pub);
 if(!tmp.dims.cp.status.valid)
	memset(&tmp.dims.cp.status.status,0,
		sizeof(tmp.dims.cp.status.status));
 tmp.dims.en_present=src->en_present;
 if(!src->en_present){tmp.dims.en.error=I9100_CPS_EN_ABSENT;pub=0;}
 else{
	tmp.dims.en=src->en;
	/* proven diagnostics survive a refused/invalid capture;
	 * only the mutable payload is dropped */
	if(tmp.dims.en.valid!=1||tmp.dims.en.error){
		tmp.dims.en.valid=0;
		memset(&tmp.dims.en.result,0,sizeof(tmp.dims.en.result));
		memset(&tmp.dims.en.binding,0,sizeof(tmp.dims.en.binding));
		pub=0;
	}
	if(tmp.dims.en.flags&I9100_EN_SNAP_SEAL_SHIFTED)
		tmp.flags|=I9100_CPS_OBS_SEAL_SHIFTED;
	if(tmp.dims.en.flags&I9100_EN_SNAP_EPOCH_SHIFTED)
		tmp.flags|=I9100_CPS_OBS_EPOCH_SHIFTED;
 }
 /* every published EN dimension keeps the fixed CMD-qualification
  * UNKNOWN bit - absent, refused and valid captures alike; the
  * fourth pipe is never parsed here. */
 tmp.dims.en.flags|=I9100_EN_SNAP_CMD_UNKNOWN;
 if(!pub)tmp.flags|=I9100_CPS_OBS_PARTIAL;
 tmp.obs_gen=s->obs_gen+1;s->obs_gen=tmp.obs_gen;
 s->prev_taken_ns=tmp.taken_ns;s->has_prev=1;
 *out=tmp;s->io.unlock(s->io.cookie);return 0;
}
static unsigned lc_bits(const struct i9100_usb_enum *en)
{
 return (en->initialized?I9100_EN_LC_INITIALIZED:0)|
	(en->closed?I9100_EN_LC_CLOSED:0)|
	(en->closing?I9100_EN_LC_CLOSING:0)|
	(en->device_valid?I9100_EN_LC_VALID:0)|
	(en->held?I9100_EN_LC_HELD:0)|
	(en->running?I9100_EN_LC_RUNNING:0)|
	(en->children?I9100_EN_LC_CHILDREN:0)|
	(en->enabled?I9100_EN_LC_ENABLED:0);
}
/* post-window diagnostics: the second seal/epoch reads and the end
 * clock sample happen after the lock window (held or refused) and
 * each marks its own diag_valid bit; shifts/anomalies are reported,
 * never hidden. */
static void snap_finish(struct i9100_en_snapshot *t,
	struct i9100_usb_enum *en)
{
 t->seal_after=__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE);
 t->diag_valid|=I9100_EN_SNAP_DV_SEAL;
 t->epoch_after=__atomic_load_n(&en->device_epoch,__ATOMIC_ACQUIRE);
 t->diag_valid|=I9100_EN_SNAP_DV_EPOCH_AFTER;
 t->end_ns=en->io.now_ns(en->io.cookie);
 if(t->end_ns<t->start_ns)t->flags|=I9100_EN_SNAP_CLOCK_ANOMALY;
 if(t->seal_after!=t->seal_before)t->flags|=I9100_EN_SNAP_SEAL_SHIFTED;
 if((t->diag_valid&I9100_EN_SNAP_DV_EPOCH_AT)&&
	(t->epoch_before!=t->epoch_at||t->epoch_at!=t->epoch_after))
	t->flags|=I9100_EN_SNAP_EPOCH_SHIFTED;
 else if(!(t->diag_valid&I9100_EN_SNAP_DV_EPOCH_AT)&&
	t->epoch_before!=t->epoch_after)
	t->flags|=I9100_EN_SNAP_EPOCH_SHIFTED;
}
int i9100_cp_session_en_snapshot(int enabled,struct i9100_usb_enum *en,
	struct i9100_en_snapshot *out)
{
 struct i9100_en_snapshot t;int rc;
 if(enabled!=1)return I9100_CPS_DISABLED;
 if(!en||!out)return I9100_CPS_ARGUMENT;
 /* en/out full spans and their separation are proven BEFORE any
  * member of the typed EN object is read. */
 if(misaligned(en,__alignof__(*en))||misaligned(out,__alignof__(*out)))
	return I9100_CPS_ARGUMENT;
 if(bad_span(en,sizeof(*en))||bad_span(out,sizeof(*out)))
	return I9100_CPS_ARGUMENT;
 if(overlap(out,sizeof(*out),en,sizeof(*en)))return I9100_CPS_ARGUMENT;
 /* entry proof of a real EN instance BEFORE any state read: self
  * must name this address, the object must be initialized and its
  * io callbacks live - a zeroed or foreign struct is not an EN. */
 if(en->self!=(uintptr_t)en||!en->initialized)return I9100_CPS_ARGUMENT;
 if(!en->io.lock||!en->io.unlock||!en->io.now_ns)
	return I9100_CPS_ARGUMENT;
 memset(&t,0,sizeof(t));
 t.flags=I9100_EN_SNAP_CMD_UNKNOWN;
 t.start_ns=en->io.now_ns(en->io.cookie);
 t.diag_valid=I9100_EN_SNAP_DV_TIME;
 t.seal_before=__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE);
 t.epoch_before=__atomic_load_n(&en->device_epoch,__ATOMIC_ACQUIRE);
 t.diag_valid|=I9100_EN_SNAP_DV_EPOCH_BEFORE;
 rc=en->io.lock(en->io.cookie);
 if(rc){t.error=I9100_CPS_EN_IO_BUSY;
	snap_finish(&t,en);*out=t;return 0;}
 t.lifecycle_bits=lc_bits(en);
 t.diag_valid|=I9100_EN_SNAP_DV_LIFECYCLE;
 t.epoch_at=__atomic_load_n(&en->device_epoch,__ATOMIC_ACQUIRE);
 t.diag_valid|=I9100_EN_SNAP_DV_EPOCH_AT;
 if(en->running){en->io.unlock(en->io.cookie);
	t.error=I9100_CPS_EN_RUNNING;snap_finish(&t,en);*out=t;return 0;}
 /* under the real EN io.lock: the complete result cache and the
  * inline binding predicate - the same conditions
  * i9100_usb_enum_binding() uses, evaluated without re-entering
  * that API while its lock is already held. */
 t.result=en->r;
 if(en->initialized&&!en->closed&&!en->closing&&en->device_valid&&
	!i9100_usb_enum_protocol_sealed(en)&&
	en->r.phase==I9100_ENUM_DONE&&!en->r.error&&
	en->r.configured&&en->r.xmm_ok&&
	en->r.profile==I9100_ENUM_PROF_NORMAL){
	t.binding.valid=1;t.binding.dev_key=en->dev_key;
	t.binding.dev_gen=t.epoch_at;
	t.binding.address=en->r.address;
	t.binding.vid=en->r.vid;t.binding.pid=en->r.pid;
	t.binding.profile=en->r.profile;
	t.binding.xmm=en->r.xmm;
 }
 en->io.unlock(en->io.cookie);
 t.valid=1;snap_finish(&t,en);*out=t;return 0;
}
