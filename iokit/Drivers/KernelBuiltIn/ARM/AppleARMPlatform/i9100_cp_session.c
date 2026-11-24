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
		/* a non-canonical EN window can never keep a CMD
		 * declaration - the whole dimension reverts to the
		 * zero UNKNOWN state with valid=0, never a partial
		 * DECLARED or a stale live_binding. */
		memset(&tmp.dims.en.cmd,0,sizeof(tmp.dims.en.cmd));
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
/* CMD declaration dimension: a pure grammar evaluation of the
 * COPIED configuration cache t->result (cfg_raw/cfg_len/vid/pid/
 * profile) - the live EN object is never dereferenced here, the
 * evaluation is host-side only: no probe, no bind, no TX, no 0x61,
 * and DECLARED is never ONLINE/submit evidence.  UNKNOWN is the
 * zero state for unusable evidence (truncated/missing/non-NORMAL/
 * unreadable structure); ABSENT requires a complete structurally
 * valid NORMAL-profile configuration that declares neither
 * interface 6 nor 7; MALFORMED marks a present-but-illegal pair;
 * DECLARED marks the fully legal intf6(ACM 2/2/1 union->7)+intf7
 * (0x0a, alt0 only, exactly one bulk IN and one bulk OUT, equal
 * MPS 64 or 512) declaration.  The completeness grammar is the
 * enumerator's own contract applied to the WHOLE cache - config
 * value/bNumInterfaces nonzero, every interface number carrying a
 * default alt0, every endpoint passing the supported-shape MPS
 * and legality rules, endpoint uniqueness inside each (number,
 * alternate) record and across alt0 interface numbers, and every
 * union owned by a COMM master referencing an existing alt0 data
 * slave - so ABSENT/DECLARED never rest on a pair3-only view. */
static uint16_t cmd_le16(const uint8_t *p)
{return (uint16_t)(p[0]|((uint16_t)p[1]<<8));}
/* identical to the enumerator's ep_mps_ok: only the supported
 * HS transfer shapes - control 64, bulk 512, interrupt <=1024 -
 * applied to every endpoint, not just the pair3 pair. */
static int cmd_ep_mps_ok(unsigned attr,unsigned mps)
{
	if(!mps)return 0;
	switch(attr&3U){
	case 0:return mps==64U;
	case 2:return mps==512U;
	default:return mps<=1024U;
	}
}
static void cmd_eval(struct i9100_en_snapshot *t)
{
 const struct i9100_usb_enum_result *r=&t->result;
 struct i9100_cmd_dim *d=&t->cmd;
 const uint8_t *c=r->cfg_raw;
 unsigned len=r->cfg_len,pos=9,bnum,distinct=0,nia=0,cur=0xff,i,j;
 unsigned seen[8]={0},alt0[8]={0},epseen[8]={0},recep[8]={0};
 unsigned notify=0,u6=0,i6=0,i7=0,s6=0xff,urec=0;
 unsigned i7in=0,i7out=0;uint16_t m_in=0,m_out=0;
 unsigned cls6=0,sub6=0,proto6=0,cls7=0;
 uint16_t ia[16];uint8_t decl[16],act[16],cls[16],uslave[16];
 if(!t->valid)return;              /* refused capture: UNKNOWN */
 if(!len){d->reason=I9100_CMD_RSN_NO_CFG;goto unk;}
 if(len>I9100_ENUM_CFG_CAP){d->reason=I9100_CMD_RSN_CAP;goto unk;}
 if(len<9){d->reason=I9100_CMD_RSN_TRUNCATED;goto unk;}
 if(c[0]!=9||c[1]!=2){d->reason=I9100_CMD_RSN_BAD_HEADER;goto unk;}
 if(cmd_le16(c+2)!=len){d->reason=I9100_CMD_RSN_TOTAL_MISMATCH;
	goto unk;}
 if(!(r->vid==0x1519&&r->pid==0x0020&&
	r->profile==I9100_ENUM_PROF_NORMAL)){
	d->reason=I9100_CMD_RSN_NON_NORMAL;goto unk;}
 /* config-level required fields: a zero bConfigurationValue or
  * bNumInterfaces is a structurally illegal complete header, not
  * an absent pair. */
 if(!c[5]){d->reason=I9100_CMD_RSN_BAD_HEADER;goto malf;}
 if(!(bnum=c[4])){d->reason=I9100_CMD_RSN_BNUM;goto malf;}
 while(pos+2<=len){
	unsigned dl=c[pos],ty=c[pos+1];
	/* a bLength 0/1 inside a COMPLETE buffer is an illegal
	 * record (MALFORMED); only a record overruns the buffer or
	 * a trailing byte fragment means incomplete evidence. */
	if(dl<2){d->reason=I9100_CMD_RSN_DESC_BOUND;goto malf;}
	if(pos+dl>len){d->reason=I9100_CMD_RSN_DESC_BOUND;goto unk;}
	if(ty==4){
		unsigned num,alt;
		if(dl<9){d->reason=I9100_CMD_RSN_DESC_BOUND;goto malf;}
		num=c[pos+2];alt=c[pos+3];
		for(i=0;i<nia;i++)
			if(ia[i]==(uint16_t)((num<<8)|alt)){
				d->reason=I9100_CMD_RSN_DUP_INTF;
				goto malf;}
		if(nia>=16){d->reason=I9100_CMD_RSN_DESC_BOUND;
			goto unk;}
		ia[nia]=(uint16_t)((num<<8)|alt);
		decl[nia]=c[pos+4];act[nia]=0;cls[nia]=c[pos+5];
		cur=nia;nia++;memset(recep,0,sizeof(recep));
		if(!(seen[num>>5]&(1U<<(num&31U)))){
			seen[num>>5]|=1U<<(num&31U);distinct++;}
		if(!alt)alt0[num>>5]|=1U<<(num&31U);
		if((num==6||num==7)&&alt){
			d->reason=I9100_CMD_RSN_ALT;goto malf;}
		if(num==6){i6=1;cls6=c[pos+5];sub6=c[pos+6];
			proto6=c[pos+7];}
		if(num==7){i7=1;cls7=c[pos+5];}
	} else if(ty==5){
		unsigned a,attr,iv,num,mraw;uint16_t m;
		if(dl<7||cur==0xff){d->reason=I9100_CMD_RSN_DESC_BOUND;
			goto malf;}
		a=c[pos+2];attr=c[pos+3];mraw=cmd_le16(c+pos+4);
		m=(uint16_t)(mraw&0x7ff);
		iv=c[pos+6];num=ia[cur]>>8;
		if((attr&3)==1||(attr&0xfc)||(mraw&0xe000)||
			((mraw>>11)&3)||
			!(a&0x7f)||(a&0x7f)>=16||
			!cmd_ep_mps_ok(attr,m)||
			((attr&3)==3&&(!iv||iv>16))){
			d->reason=I9100_CMD_RSN_EP_SHAPE;goto malf;}
		act[cur]++;
		/* enumerator's dup rule: same (number,alt) record or
		 * a different interface number at alt0 - a non-alt0
		 * alternate may legally reuse the default's eps. */
		if(recep[a>>5]&(1U<<(a&31U))){
			d->reason=I9100_CMD_RSN_DUP_EP;goto malf;}
		recep[a>>5]|=1U<<(a&31U);
		if(!(ia[cur]&0xff)){       /* alt0 global uniqueness
		                            * on the full addr+dir byte */
			if(epseen[a>>5]&(1U<<(a&31U))){
				d->reason=I9100_CMD_RSN_DUP_EP;goto malf;}
			epseen[a>>5]|=1U<<(a&31U);}
		if(num==6){
			if((attr&3)==2){d->reason=I9100_CMD_RSN_EP_SHAPE;
				goto malf;}
			if((attr&3)==3&&(a&0x80))notify++;
			else{d->reason=I9100_CMD_RSN_EP_SHAPE;goto malf;}
		}
		if(num==7){
			if((attr&3)!=2){d->reason=I9100_CMD_RSN_EP_SHAPE;
				goto malf;}
			if(a&0x80){i7in++;m_in=m;}
			else{i7out++;m_out=m;}
			if(i7in>1||i7out>1){d->reason=
				I9100_CMD_RSN_EP_SHAPE;goto malf;}
		}
	} else if(ty==0x24){
		unsigned slave;
		if(dl<3||cur==0xff){d->reason=I9100_CMD_RSN_DESC_BOUND;
			goto malf;}
		if(c[pos+2]==6){
			/* the enumerator's union contract on EVERY owner:
			 * len 5, COMM class, master field == own number,
			 * at most once per record, slave != owner. */
			if(dl!=5||cls[cur]!=2||
				c[pos+3]!=(ia[cur]>>8)||
				(urec&(1U<<cur))){
				d->reason=I9100_CMD_RSN_UNION;goto malf;}
			slave=c[pos+4];
			if(slave==(ia[cur]>>8)){
				d->reason=I9100_CMD_RSN_UNION;goto malf;}
			urec|=1U<<cur;uslave[cur]=(uint8_t)slave;
			if((ia[cur]>>8)==6){u6=1;s6=slave;}
		}
	}
	pos+=dl;
 }
 if(pos!=len){d->reason=I9100_CMD_RSN_DESC_BOUND;goto unk;}
 for(i=0;i<nia;i++)
	if(act[i]!=decl[i]){d->reason=I9100_CMD_RSN_EP_COUNT;
		goto malf;}
 if(distinct!=bnum){d->reason=I9100_CMD_RSN_BNUM;goto malf;}
 /* every interface number must carry a default alt0 member */
 for(i=0;i<256;i++)
	if((seen[i>>5]&(1U<<(i&31U)))&&
		!(alt0[i>>5]&(1U<<(i&31U)))){
		d->reason=I9100_CMD_RSN_ALT;goto malf;}
 /* every recorded union slave must exist as an alt0 data-class
  * interface - proved against the whole set, not a walk prefix */
 for(i=0;i<nia;i++)
	if(urec&(1U<<i)){
		unsigned found=0;
		for(j=0;j<nia;j++)
			if((ia[j]>>8)==uslave[i]&&!(ia[j]&0xff)&&
				cls[j]==0x0a){found=1;break;}
		if(!found){d->reason=I9100_CMD_RSN_UNION;goto malf;}
	}
 if(!i6&&!i7){d->state=I9100_CMD_ABSENT;d->valid=1;
	d->reason=I9100_CMD_RSN_NO_PAIR;goto fin;}
 if(i6!=i7){d->reason=I9100_CMD_RSN_SINGLE_SIDE;goto malf;}
 if(cls6!=2||sub6!=2||proto6!=1||cls7!=0x0a){
	d->reason=I9100_CMD_RSN_CLASS;goto malf;}
 if(!u6||s6!=7){d->reason=I9100_CMD_RSN_UNION;goto malf;}
 if(notify>1){d->reason=I9100_CMD_RSN_EP_SHAPE;goto malf;}
 d->master_intf=6;d->slave_intf=7;d->ctrl_notify=(uint8_t)notify;
 /* intf7 shape: exactly one bulk IN and one bulk OUT with an
  * equal legal MPS (64 FS or 512 HS) - recorded on every endpoint
  * during the walk; class/sub/proto for both pair interfaces and
  * the declared endpoint counts were checked inline. */
 if(i7in!=1||i7out!=1||m_in!=m_out||(m_in!=64&&m_in!=512)){
	d->reason=I9100_CMD_RSN_EP_SHAPE;goto malf;}
 d->state=I9100_CMD_DECLARED;d->data_in_ep=0;d->data_out_ep=0;
 d->mps=m_in;d->valid=1;goto fin;
malf:
 d->state=I9100_CMD_MALFORMED;d->valid=1;goto fin;
unk:
 d->state=I9100_CMD_UNKNOWN;d->valid=1;goto fin;
fin:
 /* source epoch is the in-lock device_epoch read (0 when that
  * diagnostic never landed - a zero can never fake a live
  * identity); live_binding requires the captured binding to be
  * valid AND no post-window seal/epoch shift - a shifted window
  * keeps the descriptor state as history with live_binding=0. */
 d->source_epoch=(t->diag_valid&I9100_EN_SNAP_DV_EPOCH_AT)?
	t->epoch_at:0;
 if(t->binding.valid&&d->source_epoch&&
	!(t->flags&(I9100_EN_SNAP_SEAL_SHIFTED|
	I9100_EN_SNAP_EPOCH_SHIFTED)))
	d->live_binding=1;
 else if(d->valid&&d->state&&
	(t->flags&(I9100_EN_SNAP_SEAL_SHIFTED|
	I9100_EN_SNAP_EPOCH_SHIFTED)))
	d->flags|=I9100_CMD_F_SHIFT_DOWNGRADE;
 /* pair3 endpoint addresses are diagnostic only; they are filled
  * here from the walk only for DECLARED to keep MALFORMED output
  * minimal - re-scan the copied pair3 tail cheaply. */
 if(d->state==I9100_CMD_DECLARED){
	pos=9;cur=0xff;
	while(pos+2<=len){
		unsigned dl=c[pos],ty=c[pos+1];
		if(ty==4&&dl>=9)cur=c[pos+2];
		else if(ty==5&&cur==7&&dl>=7){
			if(c[pos+2]&0x80)d->data_in_ep=(uint8_t)c[pos+2];
			else d->data_out_ep=(uint8_t)c[pos+2];}
		pos+=dl;}
 }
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
 t.valid=1;snap_finish(&t,en);cmd_eval(&t);*out=t;return 0;
}
