/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF USB enumeration consumer over the real EHCI control
 * core.  Global monotonic deadline bounds every phase; the per-
 * transfer budget is the REAL remaining time, a port reset is
 * never started with less than its spec time left, and the 2ms
 * address settle is proven by elapsed clock - a frozen or
 * backwards delay source is a bounded refusal, never a skipped
 * wait.  Cleanup debt (receipt/slot/consumer) is retained on any
 * failure for the same owner to settle; it never touches a
 * foreign reservation. */
#include "i9100_usb_enumeration.h"
#include "i9100_modem_sipc4.h"
#include <string.h>

#define REQ_DEVICE8   {0x80,6,0,1,0,0,8,0}
#define REQ_DEVICE18  {0x80,6,0,1,0,0,18,0}
#define REQ_CFGHDR    {0x80,6,0,2,0,0,9,0}
#define NEW_ADDR      6U
#define VID_NORMAL    0x1519U
#define VID_BOOT      0x058bU
#define VID_MAINT     0x0525U
#define PID_NORMAL    0x0020U
#define PID_BOOT      0x0041U
#define PID_MAINT     0xa4a7U

/* Enumerator-issued device identity: serial per attach so the
 * (dev_key, device_epoch) pair handed to the broker is always an
 * EN-verified identity - callers never supply it.  Issued
 * atomically (concurrent inits cannot collide); bounded at
 * 2^24-1 keys - exhaustion refuses instead of wrapping into an
 * aliased key. */
static unsigned en_key_seq;
#define EN_KEY_MAGIC 0x454E554DULL /* "ENUM" */
#define EN_KEY_BOUND 0xffffffU
/* Saturated bounded issuer: a CAS claims the next serial only when
 * it still fits the bound - past the bound the counter is NEVER
 * advanced again, so an old dev_key can never be re-issued and
 * repeated attaches keep refusing (same rule as the HC's
 * next_incarnation). */
static int en_key_issue(unsigned *out)
{
	unsigned old;
	for(;;){
		old=en_key_seq;
		if(old>=EN_KEY_BOUND)return I9100_EHCI_BUSY;
		if(__sync_bool_compare_and_swap(&en_key_seq,old,old+1)){
			*out=old+1;return 0;}
	}
}
static int evalid(struct i9100_usb_enum *en)
{return en&&en->self==(uintptr_t)en;}

/* Fail once: the first subject error and the phase it happened in
 * are recorded separately from the final phase. */
static int fail(struct i9100_usb_enum *en,int err)
{
	if(!en->r.error){en->r.error=err;en->r.fail_phase=en->r.phase;}
	return err;
}
static int gate(struct i9100_usb_enum *en)
{
	if(en->io.now_ns(en->io.cookie)>=en->deadline_ns)
		return fail(en,I9100_EHCI_TIMEOUT);
	return 0;
}
static unsigned left_us(struct i9100_usb_enum *en)
{
	uint64_t n=en->io.now_ns(en->io.cookie),d;
	if(n>=en->deadline_ns)return 0;
	/* divide in 64 bit FIRST, then bound: a legal multi-second
	 * budget must never be truncated by an early unsigned cast */
	d=(en->deadline_ns-n)/1000ULL;
	return d>0xffffffffULL?0xffffffffU:(unsigned)d;
}

/* Settle THIS consumer's own debt only: cancel our live receipt
 * (RESERVED release or a real LINKED unlink+IAA+handback) and then
 * collect the terminal to actually reap the slot.  A failed step
 * retains tok/slot/held and latches cleanup_error - the same owner
 * retries; foreign producers are never touched.  Cleanup runs on
 * the EHCI layer's own bounded waits, not the sequence deadline. */
static int cleanup(struct i9100_usb_enum *en)
{
	struct i9100_ehci_xsw v;uint8_t scratch[64];
	int rc;
	if(!en->tok||en->slot<0)return 0;
	rc=i9100_ehci_cancel_on(en->ehci,en->tok);
	if(rc==0||rc==I9100_EHCI_STATE){
		/* cancel success means the verdict latched / the reserved
		 * pin released; STATE means either a terminal result or a
		 * dead receipt.  Only collect can prove which: a real reap
		 * or a dead-receipt OWNER means our debt is over - a
		 * still-LINKED/still-RESERVED STATE or any transport error
		 * keeps tok/slot/held for a same-owner retry. */
		rc=i9100_ehci_collect(en->ehci,en->tok,&v,
			scratch,sizeof(scratch),0);
		if(rc==0||rc==I9100_EHCI_OWNER){
			en->tok=0;en->slot=-1;return 0;
		}
	}
	if(!en->cleanup_error)en->cleanup_error=rc;
	return rc;
}

/* One credentialed control request: reserve -> control_on ->
 * bounded poll -> protected collect -> reap.  The submit budget is
 * the REAL remaining sequence budget (capped at XFER_US); reaching
 * the deadline with a transfer in flight keeps the debt for
 * cleanup() instead of dropping the receipt.  report=0 leaves the
 * result error fields alone (optional phases). */
static int xf2(struct i9100_usb_enum *en,unsigned dev,
	const uint8_t req[8],unsigned is_in,unsigned len,
	uint8_t *dst,unsigned dcap,unsigned *dlen,
	unsigned short_ok,unsigned report,unsigned *landed)
{
	struct i9100_ehci_host *e=en->ehci;
	struct i9100_ehci_xsw v;
	uint64_t tok=0;unsigned tmo;
	int slot,rc;unsigned n=0;
/* A cleanup failure is never optional: the undelivered DMA/receipt
 * debt is a subject failure with exact tok/slot/held retained -
 * the sequence must not continue to the next request or DONE. */
#define XREP(err) do{int e_=(err),c_=cleanup(en); \
	if(c_){fail(en,e_);return c_;} \
	return report?fail(en,e_):e_;}while(0)
	if(dlen)*dlen=0;if(landed)*landed=0;
	if(left_us(en)<1U)XREP(I9100_EHCI_TIMEOUT);
	tmo=left_us(en);
	if(tmo>I9100_ENUM_XFER_US)tmo=I9100_ENUM_XFER_US;
	slot=i9100_ehci_reserve(e,&tok);
	if(slot<0){int e_=slot,c_=cleanup(en);
		if(c_){fail(en,e_);return c_;}
		return report?fail(en,e_):e_;}
	en->tok=tok;en->slot=slot;
	rc=i9100_ehci_control_on(e,tok,dev,0,64,req,is_in,len,tmo);
	if(rc<0)XREP(rc);
	for(;;){
		rc=i9100_ehci_poll(e);
		if(rc<0&&rc!=I9100_EHCI_STATE)XREP(rc);
		memset(&v,0,sizeof(v));
		rc=i9100_ehci_collect(e,tok,&v,dst,dcap,&n);
		if(!rc){
			unsigned late;
			en->tok=0;en->slot=-1;
			if(dlen)*dlen=n;
			if(landed&&(v.state==I9100_EHCI_X_DONE||
				v.state==I9100_EHCI_X_SHORT))*landed=1;
			/* The bytes landed - but the whole sequence still
			 * answers to the real deadline.  A collect after the
			 * budget is TIMEOUT, not a silent DONE. */
			late=en->io.now_ns(en->io.cookie)>=en->deadline_ns;
			if(!late&&v.state==I9100_EHCI_X_DONE)return 0;
			if(!late&&short_ok&&v.state==I9100_EHCI_X_SHORT)
				return 0; /* wLength was a bound, n is real */
			{int e_=late?I9100_EHCI_TIMEOUT:
				(v.first_error?v.first_error:
				I9100_ENUM_STATE);
			 return report?fail(en,e_):e_;}
		}
		if(rc!=I9100_EHCI_STATE)XREP(rc);
		if(gate(en))XREP(I9100_EHCI_TIMEOUT);
		en->io.delay_us(en->io.cookie,100);
	}
#undef XREP
}
static int xf(struct i9100_usb_enum *en,unsigned dev,
	const uint8_t req[8],unsigned is_in,unsigned len,
	uint8_t *dst,unsigned dcap,unsigned *dlen)
{return xf2(en,dev,req,is_in,len,dst,dcap,dlen,0,1,0);}

static int port_ok(struct i9100_usb_enum *en,unsigned port,
	uint32_t *psc)
{
	int rc=i9100_ehci_port_status(en->ehci,port,psc);
	if(rc)return fail(en,rc);
	if(*psc&I9100_EHCI_PSC_OWNER)
		return fail(en,I9100_ENUM_NO_DEVICE);
	if(*psc&(I9100_EHCI_PSC_OC|I9100_EHCI_PSC_OCC))
		return fail(en,I9100_ENUM_OVERCURRENT);
	if(!(*psc&I9100_EHCI_PSC_CCS))
		return fail(en,I9100_ENUM_NO_DEVICE);
	return 0;
}

/* Endpoint MPS bound by transfer type at HIGH speed: control must
 * be 64, high-speed bulk is exactly 512 (the enumeration path only
 * ever talks to a post-reset high-speed device; the passive SIPC4
 * matcher's 64/512 profile window is a separate concern and stays
 * untouched), interrupt/isochronous <=1024, always nonzero. */
static int ep_mps_ok(unsigned attr,unsigned mps)
{
	if(!mps)return 0;
	switch(attr&3U){
	case 0:return mps==64U;
	case 1:return mps<=1024U;
	case 2:return mps==512U;
	default:return mps<=1024U;
	}
}

/* Parse the raw configuration blob into the verified view: every
 * descriptor is bLength/type bounded inside cfg_len, (number,alt)
 * interface pairs are unique, per-interface declared endpoints
 * equal the counted ones, endpoint addresses are nonzero and
 * deduplicated inside an (intf,alt) - a legal alternate MAY reuse
 * another alternate's address - and an active-alt cross-interface
 * conflict refuses.  CDC UNION is only valid under a comm-class
 * interface with master==self and an existing slave. */
static int parse_config(struct i9100_usb_enum *en)
{
	struct i9100_usb_enum_result *r=&en->r;
	unsigned pos,cur=0xff,distinct=0,i;
	uint32_t seen_intf[8]={0},seen_alt0[8]={0},union_seen=0;
	uint8_t union_slave[I9100_ENUM_MAX_INTF];
	r->n_intf=0;r->n_ep=0;r->cdc_union_present=0;
	r->cdc_data_intf=0xff;
	for(pos=9;pos+2<=r->cfg_len&&pos<r->cfg_len;){
		unsigned len=r->cfg_raw[pos],type=r->cfg_raw[pos+1];
		if(len<2||pos+len>r->cfg_len)
			return fail(en,I9100_ENUM_PARSE);
		switch(type){
		case 4:{ /* interface */
			uint8_t num,alt,cls;
			if(len<9)return fail(en,I9100_ENUM_PARSE);
			num=r->cfg_raw[pos+2];alt=r->cfg_raw[pos+3];
			cls=r->cfg_raw[pos+5];
			for(i=0;i<r->n_intf;i++)
				if(r->intf[i].number==num&&
					r->intf[i].alt==alt)
					return fail(en,I9100_ENUM_PARSE);
			if(r->n_intf>=I9100_ENUM_MAX_INTF)
				return fail(en,I9100_ENUM_PARSE);
			{struct i9100_usb_enum_intf *it=
				&r->intf[r->n_intf++];
			it->number=num;it->alt=alt;it->class_=cls;
			it->sub=r->cfg_raw[pos+6];
			it->proto=r->cfg_raw[pos+7];
			it->num_eps=r->cfg_raw[pos+4];}
			if(!(seen_intf[num>>5]&(1U<<(num&31U)))){
				seen_intf[num>>5]|=1U<<(num&31U);
				distinct++;}
			if(!alt)seen_alt0[num>>5]|=1U<<(num&31U);
			cur=r->n_intf-1;
			break;}
		case 5:{ /* endpoint */
			unsigned a,dr,m,attr,iv;
			if(len<7||cur==0xff)
				return fail(en,I9100_ENUM_PARSE);
			a=r->cfg_raw[pos+2]&0x7fU;
			dr=(r->cfg_raw[pos+2]&0x80U)?1U:0;
			attr=r->cfg_raw[pos+3];
			m=r->cfg_raw[pos+4]|
				((unsigned)r->cfg_raw[pos+5]<<8);
			iv=r->cfg_raw[pos+6];
			/* attribute legality for the SUPPORTED high-speed
			 * types: control/bulk/interrupt carry no attribute
			 * bits beyond the type field - a set reserved bit is
			 * a malformed descriptor, not a quirk.  Isochronous
			 * (type 1) and high-bandwidth (mult>0 or reserved
			 * MPS bits set) are outside this stack's transfer
			 * ability - refused honestly, never silently bound. */
			if((attr&3U)==1U||(attr&0xfcU)||
				(m&0xe000U)||((m>>11)&3U))
				return fail(en,I9100_ENUM_PARSE);
			m&=0x7ffU;
			if(!a||a>=16||!ep_mps_ok(attr,m))
				return fail(en,I9100_ENUM_PARSE);
			if((attr&3U)==3U&&(!iv||iv>16U))
				return fail(en,I9100_ENUM_PARSE);
				/* HS interrupt interval is 2^(N-1) us, N=1..16 */
			for(i=0;i<r->n_ep;i++){
				const struct i9100_usb_enum_ep *p=&r->ep[i];
				if(p->addr==((uint8_t)a|(dr?0x80U:0))&&
					((p->intf==r->intf[cur].number&&
						p->alt==r->intf[cur].alt)||
					 (p->intf!=r->intf[cur].number&&
						p->alt==0&&
						r->intf[cur].alt==0)))
					return fail(en,I9100_ENUM_PARSE);
			}
			if(r->n_ep>=I9100_ENUM_MAX_EP)
				return fail(en,I9100_ENUM_PARSE);
			{struct i9100_usb_enum_ep *p=&r->ep[r->n_ep++];
			p->addr=(uint8_t)a|(dr?0x80U:0);
			p->attr=r->cfg_raw[pos+3]&3U;
			p->mps=(uint16_t)m;
			p->intf=r->intf[cur].number;
			p->alt=r->intf[cur].alt;}
			break;}
		case 0x24:{ /* CS_INTERFACE */
			unsigned sub;
			if(len<3||cur==0xff)
				return fail(en,I9100_ENUM_PARSE);
			sub=r->cfg_raw[pos+2];
			if(sub==6){ /* UNION: comm class, master=self,
			              * slave exists and != self, once
			              * per owning interface record */
				unsigned slave;
				if(len!=5||r->intf[cur].class_!=2||
					r->cfg_raw[pos+3]!=r->intf[cur].number||
					(union_seen&(1U<<cur)))
					return fail(en,I9100_ENUM_PARSE);
				slave=r->cfg_raw[pos+4];
				if(slave==r->intf[cur].number)
					return fail(en,I9100_ENUM_PARSE);
				union_seen|=1U<<cur;
				union_slave[cur]=(uint8_t)slave;
				if(++r->cdc_union_present==1)
					r->cdc_data_intf=(uint8_t)slave;
			}
			break;}
		default:break;
		}
		pos+=len;
	}
	if(pos!=r->cfg_len)return fail(en,I9100_ENUM_PARSE);
	if(!r->n_intf||distinct!=r->cfg_raw[4])
		return fail(en,I9100_ENUM_PARSE);
	/* UNION slaves are forward references: existence is proved
	 * against the COMPLETE interface set, not the walk prefix. */
	for(i=0;i<r->n_intf;i++){
		unsigned actual=0,j;
		for(j=0;j<r->n_ep;j++)
			if(r->ep[j].intf==r->intf[i].number&&
				r->ep[j].alt==r->intf[i].alt)actual++;
		if(actual!=r->intf[i].num_eps)
			return fail(en,I9100_ENUM_PARSE);
		/* every interface number must carry a legal default
		 * alternate setting 0 */
		if(!(seen_alt0[r->intf[i].number>>5]&
			(1U<<(r->intf[i].number&31U))))
			return fail(en,I9100_ENUM_PARSE);
		if(union_seen&(1U<<i)){
			unsigned found=0;
			for(j=0;j<r->n_intf;j++)
				if(r->intf[j].number==union_slave[i]&&
					!r->intf[j].alt){
					if(r->intf[j].class_!=0x0a)
						return fail(en,
							I9100_ENUM_PARSE);
					found=1;break;}
			if(!found)return fail(en,I9100_ENUM_PARSE);
		}
	}
	{unsigned b=r->cfg_raw[5];
	if(!b)return fail(en,I9100_ENUM_NO_CONFIG);
	r->cfg_value=(uint8_t)b;}
	return 0;
}

int i9100_usb_enum_init(struct i9100_usb_enum *en,int enabled,
	struct i9100_ehci_host *ehci,const struct i9100_usb_enum_io *io)
{
	int rc;
	if(!en||!ehci||!io||!io->lock||!io->unlock||!io->now_ns||
		!io->delay_us)return I9100_ENUM_ARGUMENT;
	if(evalid(en)&&en->initialized)return I9100_ENUM_STATE;
	memset(en,0,sizeof(*en));
	en->self=(uintptr_t)en;en->ehci=ehci;en->io=*io;
	en->slot=-1;en->debt_port=-1;en->claimed_port=-1;
	en->claimed_addr=-1;
	en->enabled=enabled==1;
	/* A disabled attach takes no device identity: the bounded key
	 * space is only consumed by an object that may actually talk
	 * to a device - OFF paths never burn a serial. */
	if(en->enabled){
		unsigned seq;
		rc=en_key_issue(&seq);
		if(rc)return rc; /* bounded key space saturated -
		                  * never wraps into an old identity */
		en->dev_key=(EN_KEY_MAGIC<<32)|(uint64_t)seq;
	}
	en->initialized=1;
	if(en->enabled){
		rc=i9100_ehci_consumer_acquire(ehci);
		if(rc){en->initialized=0;return rc;}
		en->held=1;
	}
	return 0;
}

int i9100_usb_enumerate(struct i9100_usb_enum *en,unsigned port,
	unsigned deadline_us)
{
	static const uint8_t gd8[8]=REQ_DEVICE8,gd18[8]=REQ_DEVICE18,
		gc9[8]=REQ_CFGHDR;
	uint32_t psc,total;unsigned n;int rc,cl;
	uint8_t addr=NEW_ADDR,tmp[18],dev8[8],hdr[9],gcf[8],sa[8],
		sc[8],gstr[8];
	struct i9100_usb_enum_result *r;
	if(!evalid(en)||!en->initialized||!deadline_us||
		port>=I9100_HSIC_MIN_PORTS)return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);
	if(rc)return I9100_EHCI_BUSY;
	if(!en->enabled||en->closed||en->closing||!en->held)
	{en->io.unlock(en->io.cookie);return I9100_ENUM_STATE;}
	if(en->running){en->io.unlock(en->io.cookie);return I9100_EHCI_BUSY;}
	/* A bound broker pins THIS object: a new sequence would reset
	 * the port and re-address the device underneath it.  Refuse
	 * while any child hold or transitory work lease lives - the
	 * broker must fully unbind and every in-flight qualification
	 * publish must end first. */
	if(en->children||en->workers){en->io.unlock(en->io.cookie);
		return I9100_EHCI_BUSY;}
	/* Old debt first: a previous sequence that left a live receipt
	 * (unretired LINKED or uncollected result) is explicitly settled
	 * by the SAME owner before any new sequence - never silently
	 * overwritten.  If it cannot be settled, this call fails with
	 * the old tok/slot/held/first-error untouched. */
	if(en->tok){
		rc=cleanup(en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
	}
	/* Owed hardware line first: a port whose RESET we may still hold
	 * is settled by the SAME owner before any new sequence - never
	 * stacked on top of an asserted line and never handed to DONE. */
	if(en->debt_port>=0&&
		i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port)){
		rc=i9100_ehci_enum_port_reset_settle(en->ehci,
			(unsigned)en->debt_port,left_us(en),
			(uintptr_t)en);
		if(rc||i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port)){
			en->io.unlock(en->io.cookie);
			return rc?rc:I9100_ENUM_STATE;
		}
		en->debt_port=-1;
	}
	/* Physical-port exclusivity BEFORE any device-state change:
	 * the wire port (and the default address behind it) belongs
	 * to one enumerator at a time - a second EN on this port is
	 * refused here with zero register writes, while the old
	 * binding, its children and its QH/result debt stay live. */
	if(en->claimed_port<0){
		rc=i9100_ehci_enum_port_claim(en->ehci,port,
			(uintptr_t)en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
		en->claimed_port=(int)port;
	}else if(en->claimed_port!=(int)port){
		en->io.unlock(en->io.cookie);return I9100_EHCI_BUSY;
	}
	/* Bus-address exclusivity on the SAME controller: every port
	 * is one shared bus - a configured address may belong to a
	 * single live device.  The fixed CP address is claimed
	 * controller-wide before anything changes state, so a second
	 * enumerator on ANOTHER port cannot re-address the bus
	 * underneath the live binding either. */
	if(en->claimed_addr<0){
		rc=i9100_ehci_enum_addr_claim(en->ehci,NEW_ADDR,
			(uintptr_t)en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
		en->claimed_addr=(int)NEW_ADDR;
	}else if(en->claimed_addr!=(int)NEW_ADDR){
		en->io.unlock(en->io.cookie);return I9100_EHCI_BUSY;
	}
	/* Ordered state-change barrier: BEFORE the port can be reset
	 * and the device re-addressed, the previous binding stops
	 * admitting new work inside this same lock domain.  The epoch
	 * only advances when a new SET_CONFIGURATION actually lands -
	 * the old generation's credentials must still settle through
	 * their own owner path. */
	en->device_valid=0;
	en->running=1;r=&en->r;
	memset(r,0,sizeof(*r));r->phase=I9100_ENUM_PORT;
	r->cdc_data_intf=0xff;
	en->deadline_ns=en->io.now_ns(en->io.cookie)+
		(uint64_t)deadline_us*1000ULL;
	/* 1. qualify + real reset (never started under its spec time,
	 * and the whole worst case answers to the real remaining
	 * budget - a nominal 55ms that could take 130ms is refused) */
	rc=port_ok(en,port,&psc);
	if(!rc){
		r->phase=I9100_ENUM_RESET;
		if(left_us(en)<I9100_ENUM_RESET_US)
			rc=fail(en,I9100_EHCI_TIMEOUT);
		else{
			/* record the port BEFORE the call: an assert that
			 * landed is this object's debt even on failure */
			en->debt_port=(int)port;
			rc=i9100_ehci_enum_port_reset_budget(en->ehci,
				port,left_us(en),(uintptr_t)en);
			if(!i9100_ehci_port_reset_debt(en->ehci,port))
				en->debt_port=-1;
			if(rc)rc=fail(en,rc);
			else{
				rc=port_ok(en,port,&psc);
				if(!rc&&!(psc&I9100_EHCI_PSC_PE))
					rc=fail(en,I9100_ENUM_NO_DEVICE);
			}
		}
	}
	if(!rc)rc=gate(en);
	/* 2. device descriptor: first 8B then full 18B at address0 -
	 * both reads must agree and pass the structure checks. */
	if(!rc){
		r->phase=I9100_ENUM_DEV8;
		rc=xf(en,0,gd8,1,8,dev8,sizeof(dev8),&n);
		if(!rc){r->dev_desc_len=n;
			if(n<8||dev8[0]!=18||dev8[1]!=1||dev8[7]!=64)
				rc=fail(en,I9100_ENUM_PARSE);}
	}
	if(!rc){
		rc=xf(en,0,gd18,1,18,r->dev_desc,sizeof(r->dev_desc),&n);
		if(!rc){
			if(n<18||memcmp(dev8,r->dev_desc,8))
				rc=fail(en,I9100_ENUM_PARSE);
			else{r->dev_desc_len=n;
				if(r->dev_desc[0]!=18||r->dev_desc[1]!=1||
					r->dev_desc[7]!=64||
					!r->dev_desc[17])
					rc=fail(en,I9100_ENUM_PARSE);
				else{r->vid=(uint16_t)(r->dev_desc[8]|
					((unsigned)r->dev_desc[9]<<8));
					r->pid=(uint16_t)(r->dev_desc[10]|
						((unsigned)r->dev_desc[11]<<8));}}
		}
	}
	if(!rc)rc=gate(en);
	/* 3. SET_ADDRESS: the status stage must land, then >=2ms of
	 * REAL elapsed clock before the new address is used - a
	 * frozen/backwards delay source is a bounded refusal. */
	if(!rc){
		r->phase=I9100_ENUM_SETADDR;
		memset(sa,0,8);sa[1]=5;sa[2]=addr;
		rc=xf(en,0,sa,0,0,0,0,0);
		if(!rc){
			uint64_t t0=en->io.now_ns(en->io.cookie),t1;
			en->io.delay_us(en->io.cookie,
				I9100_ENUM_SETTLE_US);
			t1=en->io.now_ns(en->io.cookie);
			if(t1<t0||t1-t0<(uint64_t)I9100_ENUM_SETTLE_US*1000ULL)
				rc=fail(en,I9100_EHCI_TIMEOUT);
			else r->address=addr;
		}
	}
	if(!rc)rc=gate(en);
	/* 4. re-read the 18B device descriptor at the new address:
	 * a wrong-address NAK/dead device cannot fake this. */
	if(!rc){
		r->phase=I9100_ENUM_DEV18;
		rc=xf(en,addr,gd18,1,18,tmp,sizeof(tmp),&n);
		if(!rc&&(n<18||memcmp(tmp,r->dev_desc,18)))
			rc=fail(en,I9100_ENUM_PARSE);
	}
	if(!rc)rc=gate(en);
	/* 5. config header -> bounded full set; the full blob's own
	 * header must match the 9B header already fetched. */
	if(!rc){
		r->phase=I9100_ENUM_CFGHDR;
		rc=xf(en,addr,gc9,1,9,hdr,sizeof(hdr),&n);
		if(!rc&&(n<9||hdr[0]!=9||hdr[1]!=2))
			rc=fail(en,I9100_ENUM_PARSE);
	}
	total=0;
	if(!rc){
		r->phase=I9100_ENUM_CFGFULL;
		total=(unsigned)hdr[2]|((unsigned)hdr[3]<<8);
		if(total<9||total>I9100_ENUM_CFG_CAP||!hdr[4])
			rc=fail(en,I9100_ENUM_NO_CONFIG);
	}
	if(!rc){
		memcpy(gcf,gc9,8);gcf[6]=(uint8_t)total;
		gcf[7]=(uint8_t)(total>>8);
		rc=xf(en,addr,gcf,1,total,r->cfg_raw,
			I9100_ENUM_CFG_CAP,&n);
		if(!rc){
			r->cfg_len=n;
			if(n<total||memcmp(r->cfg_raw,hdr,9))
				rc=fail(en,I9100_ENUM_PARSE);
		}
	}
	if(!rc)rc=gate(en);
	if(!rc){
		r->phase=I9100_ENUM_WALK;
		rc=parse_config(en);
	}
	/* classify from the recorded VID/PID */
	if(r->vid==VID_NORMAL&&r->pid==PID_NORMAL)
		r->profile=I9100_ENUM_PROF_NORMAL;
	else if(r->vid==VID_BOOT&&r->pid==PID_BOOT)
		r->profile=I9100_ENUM_PROF_BOOT;
	else if(r->vid==VID_MAINT&&r->pid==PID_MAINT)
		r->profile=I9100_ENUM_PROF_MAINT;
	else r->profile=I9100_ENUM_PROF_UNKNOWN;
	/* optional strings: independent failures only recorded, the
	 * product index is dev_desc[15] (iProduct) and the LANGID
	 * comes from the device's own language table - never
	 * fabricated and never fatal. */
	if(!rc&&r->dev_desc[15]){
		r->phase=I9100_ENUM_STRINGS;
		/* bounded header first: proves bLength without trusting it */
		memset(gstr,0,8);gstr[0]=0x80;gstr[1]=6;gstr[3]=3;gstr[6]=4;
		cl=xf2(en,addr,gstr,1,4,r->str_lang,4,&n,1,0,0);
		if(cl)r->str_error=cl;
		else if(n<4||r->str_lang[1]!=3||r->str_lang[0]<4||
			(r->str_lang[0]&1))
			r->str_error=I9100_ENUM_PARSE;
		else if(r->str_lang[0]>I9100_ENUM_STR_CAP)
			r->str_error=I9100_ENUM_PARSE; /* over-capacity table:
			            * explicit independent failure */
		else{
			/* real advertised length - fetch the COMPLETE table.
			 * The second response is re-proven on its own: same
			 * bLength as the header, type 3, even, >=4, in cap,
			 * and at least that many bytes actually arrived -
			 * a shrunk/odd/empty table must never reuse the
			 * stale pre-read bytes as a LANGID. */
			unsigned want=r->str_lang[0];
			memset(gstr,0,8);gstr[0]=0x80;gstr[1]=6;gstr[3]=3;
			gstr[6]=(uint8_t)want;
			cl=xf2(en,addr,gstr,1,want,r->str_lang,
				I9100_ENUM_STR_CAP,&n,1,0,0);
			if(cl)r->str_error=cl;
			else if(n<want||n<4||r->str_lang[1]!=3||
				r->str_lang[0]!=want||r->str_lang[0]<4||
				(r->str_lang[0]&1))
				r->str_error=I9100_ENUM_PARSE;
			else{
				r->str_lang_len=r->str_lang[0];
				r->str_langid=(uint16_t)(r->str_lang[2]|
					((unsigned)r->str_lang[3]<<8));
				memset(gstr,0,8);gstr[0]=0x80;gstr[1]=6;
				gstr[2]=r->dev_desc[15];gstr[3]=3;
				gstr[4]=(uint8_t)r->str_langid;
				gstr[5]=(uint8_t)(r->str_langid>>8);
				gstr[6]=I9100_ENUM_STR_CAP;
				cl=xf2(en,addr,gstr,1,I9100_ENUM_STR_CAP,
					r->str_product,I9100_ENUM_STR_CAP,&n,1,0,0);
				if(cl)r->str_error=cl;
				else if(n>=2&&r->str_product[1]==3&&
					r->str_product[0]>=2&&
					!(r->str_product[0]&1)&&
					r->str_product[0]<=n)
					r->str_product_len=n;
				else r->str_error=I9100_ENUM_PARSE;
			}
		}
		/* an escalated debt failure inside the optional block is
		 * still a subject failure - never continue to DONE */
		if(en->r.error)rc=en->r.error;
	}
	if(!rc)rc=gate(en);
	/* 6. configure policy: a NORMAL VID/PID still has to prove
	 * the real U1 three-pipe profile (0->1, 2->3, 4->5 control/
	 * data pairs) before SET_CONFIGURATION is issued; boot,
	 * maintenance and unknown devices are recorded for the
	 * layer above - the HC never configures them here. */
	if(!rc){
		r->phase=I9100_ENUM_CONFIGURE;
		if(r->profile==I9100_ENUM_PROF_NORMAL){
			cl=i9100_xmm6260_profile(r->dev_desc,
				r->dev_desc_len,r->cfg_raw,r->cfg_len,
				&r->xmm);
			if(!cl){
				unsigned landed=0;
				r->xmm_ok=1;
				memset(sc,0,8);sc[1]=9;sc[2]=r->cfg_value;
				rc=xf2(en,addr,sc,0,0,0,0,0,0,1,&landed);
				/* the SET_CONFIGURATION status may really have
				 * landed while the whole sequence ran late: the
				 * applied fact is recorded, but the sequence
				 * still answers TIMEOUT/FAILED honestly.  A
				 * landed configuration is also the device-
				 * generation boundary: epoch++ so the previous
				 * generation's endpoint/request credentials can
				 * never be used against this device; epoch
				 * exhaustion saturates (valid stays 0) instead
				 * of aliasing generation zero. */
				if(landed){r->configured=1;
					unsigned e=__atomic_load_n(
						&en->device_epoch,
						__ATOMIC_ACQUIRE)+1;
					if(e){
						/* release store pairs
						 * with the seal/gate's
						 * acquire readers */
						__atomic_store_n(
							&en->device_epoch,e,
							__ATOMIC_RELEASE);
						en->device_valid=1;
					}else __atomic_store_n(
						&en->device_epoch,~0U,
						__ATOMIC_RELEASE);}
				if(rc)rc=fail(en,rc);
			}
		}
	}
	if(!rc)r->phase=I9100_ENUM_DONE;
	else{r->error=r->error?r->error:rc;
		rc=r->error;r->phase=I9100_ENUM_FAILED;}
	en->running=0;
	en->io.unlock(en->io.cookie);
	return rc;
}

int i9100_usb_enum_cancel(struct i9100_usb_enum *en)
{
	int rc;
	if(!evalid(en))return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* The debt, not the flag: settle any live receipt/slot we
	 * still own - a foreign producer's reservation is never
	 * ours to cancel.  An unproven RESET release is attempted
	 * too; a dead clock keeps the object honest (rc!=0). */
	rc=cleanup(en);
	if(!rc&&en->debt_port>=0&&
		i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port)){
		rc=i9100_ehci_enum_port_reset_settle(en->ehci,
			(unsigned)en->debt_port,60000U,
			(uintptr_t)en);
		if(!rc&&!i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port))
			en->debt_port=-1;
	}
	en->running=0;
	en->io.unlock(en->io.cookie);
	return rc;
}

int i9100_usb_enum_close(struct i9100_usb_enum *en)
{
	int rc;
	if(evalid(en)&&en->closed&&!en->initialized)return 0;
	if(!evalid(en))return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* A bound broker pins this enumerator: the child hold must
	 * drop (endpoints closed, debts settled) and no in-flight
	 * qualification publish may be live before the EN - and with
	 * it the EHCI consumer lease - can be released. */
	if(en->children||en->workers){en->io.unlock(en->io.cookie);
		return I9100_EHCI_BUSY;}
	/* Terminal-lifecycle gate FIRST: everything below releases
	 * identity this object may only partially hold after a
	 * failed step - receipts, RESET debt, address, port,
	 * consumer lease.  Seal new admissions in THIS same lock
	 * hold so a half-released object can never bind, hold
	 * children, lease workers or re-enumerate; a same-owner
	 * close retry is the only way forward and a successful
	 * close drops every reference. */
	en->closing=1;
	/* Our own debt first: a still-linked or uncollected result
	 * means cleanup has to succeed before the consumer lease -
	 * and with it the close barrier - may drop. */
	if(en->tok&&en->slot>=0){
		rc=cleanup(en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
	}
	/* Owed RESET line: the consumer lease - and with it the
	 * close barrier - may drop only after our deassert is
	 * PROVEN.  A dead clock or dropped write keeps held and
	 * the object for a same-owner retry; a restored clock
	 * completes the real deassert + readback and then frees. */
	if(en->debt_port>=0&&
		i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port)){
		rc=i9100_ehci_enum_port_reset_settle(en->ehci,
			(unsigned)en->debt_port,60000U,
			(uintptr_t)en);
		if(rc||i9100_ehci_port_reset_debt(en->ehci,
			(unsigned)en->debt_port)){
			en->io.unlock(en->io.cookie);
			return rc?rc:I9100_ENUM_STATE;
		}
	}
	en->debt_port=-1;
	en->running=0;
	/* Surrender the bus-address and wire-port grants only after
	 * every own debt above is proven settled - a freed address or
	 * port may be handed to the next enumerator immediately. */
	if(en->claimed_addr>=0){
		rc=i9100_ehci_enum_addr_release(en->ehci,
			(unsigned)en->claimed_addr,(uintptr_t)en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
		en->claimed_addr=-1;
	}
	if(en->claimed_port>=0){
		rc=i9100_ehci_enum_port_release(en->ehci,
			(unsigned)en->claimed_port,(uintptr_t)en);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
		en->claimed_port=-1;
	}
	if(en->held){
		rc=i9100_ehci_consumer_release(en->ehci);
		if(rc){en->io.unlock(en->io.cookie);return rc;}
		en->held=0;
	}
	en->enabled=0;en->initialized=0;en->closed=1;
	en->io.unlock(en->io.cookie);
	return 0;
}

int i9100_usb_enum_binding(struct i9100_usb_enum *en,
	struct i9100_usb_enum_binding *out)
{
	int rc;
	if(!out)return I9100_ENUM_ARGUMENT;
	memset(out,0,sizeof(*out));
	if(!evalid(en))return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* The binding is only ever read out of the REAL result
	 * cache: a DONE phase, no subject error, a landed
	 * SET_CONFIGURATION, a proven XMM three-pipe profile and
	 * the NORMAL identity - plus the live generation flag.
	 * Nothing caller-supplied ever becomes device identity. */
	if(en->initialized&&!en->closed&&!en->closing&&
		en->device_valid&&
		!i9100_usb_enum_protocol_sealed(en)&&
		en->r.phase==I9100_ENUM_DONE&&!en->r.error&&
		en->r.configured&&en->r.xmm_ok&&
		en->r.profile==I9100_ENUM_PROF_NORMAL){
		out->valid=1;
		out->dev_key=en->dev_key;
		out->dev_gen=__atomic_load_n(&en->device_epoch,
			__ATOMIC_ACQUIRE);
		out->address=en->r.address;
		out->vid=en->r.vid;out->pid=en->r.pid;
		out->profile=en->r.profile;
		out->xmm=en->r.xmm;
	}
	en->io.unlock(en->io.cookie);
	return 0;
}

int i9100_usb_enum_child_hold(struct i9100_usb_enum *en)
{
	int rc;
	if(!evalid(en)||!en->initialized||en->closed||en->closing)
		return I9100_ENUM_STATE;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!en->initialized||en->closed||en->closing){
		en->io.unlock(en->io.cookie);return I9100_ENUM_STATE;}
	/* A sealed protocol epoch admits no NEW child pins either:
	 * checked inside the same lock hold so the binding read
	 * and the pin can never slip between a seal publish. */
	if(i9100_usb_enum_protocol_sealed(en)){
		en->io.unlock(en->io.cookie);return I9100_ENUM_STATE;}
	if(en->children==~0U){en->io.unlock(en->io.cookie);
		return I9100_EHCI_BUSY;}
	en->children++;
	en->io.unlock(en->io.cookie);
	return 0;
}

int i9100_usb_enum_child_release(struct i9100_usb_enum *en)
{
	int rc;
	if(!evalid(en))return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!en->children){en->io.unlock(en->io.cookie);
		return I9100_ENUM_STATE;}
	en->children--;
	en->io.unlock(en->io.cookie);
	return 0;
}

int i9100_usb_enum_invalidate(struct i9100_usb_enum *en)
{
	int rc;
	if(!evalid(en))return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* Linearized with the qualification lease: a consumer that
	 * just proved the binding live may be mid-publish - while
	 * any worker lease is held this answers BUSY and nothing is
	 * invalidated, so a successful invalidate NEVER lands on a
	 * freshly linked request. */
	if(en->workers){en->io.unlock(en->io.cookie);
		return I9100_EHCI_BUSY;}
	/* Ordered first half of a device-state change: the binding
	 * stops admitting new work NOW; old credentials keep their
	 * settlement rights until their owner reaps them. */
	en->device_valid=0;
	en->io.unlock(en->io.cookie);
	return 0;
}

int i9100_usb_enum_work_begin(struct i9100_usb_enum *en,
	uint64_t dev_key,unsigned dev_gen)
{
	int rc;
	if(!evalid(en)||!en->initialized)return I9100_ENUM_ARGUMENT;
	rc=en->io.lock(en->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* The lease IS this lock hold: the binding validity check,
	 * the pinned generation and the worker pin are one atomic
	 * hold - an invalidate cannot slip between the read and the
	 * publish, and the release below is an unconditional unlock
	 * that can never be refused or lost. */
	if(en->closed||en->closing||!en->device_valid||
		en->dev_key!=dev_key||
		__atomic_load_n(&en->device_epoch,__ATOMIC_ACQUIRE)
			!=dev_gen||
		(__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE)&&
			__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE)
				==dev_gen)){
		en->io.unlock(en->io.cookie);return I9100_ENUM_STATE;}
	if(en->workers==~0U){en->io.unlock(en->io.cookie);
		return I9100_EHCI_BUSY;}
	en->workers++;
	/* en->io.lock STAYS HELD - dropped only by work_end(). */
	return 0;
}

int i9100_usb_enum_work_end(struct i9100_usb_enum *en)
{
	/* Infallible release: the matching work_begin left the EN
	 * lock held, so this always ends in the same ordered unlock -
	 * no acquire, no refusal, no lost lease.  Callers pair this
	 * exactly once per successful begin. */
	if(!en)return I9100_ENUM_ARGUMENT;
	if(en->workers)en->workers--;
	en->io.unlock(en->io.cookie);
	return 0;
}

/* Publish the session-domain protocol seal: ONE atomic word
 * transition on `proto_seal`.  No lock is acquired - a first
 * broker-lock refusal, an EN lock refusal or an HC busy can
 * never delay the gate, so the admission door is closed at
 * the moment the request returns.
 *
 * The seal may ONLY ever name the LIVE epoch, and the entry
 * never trusts the supplied value: dev_gen must equal the
 * atomically-read current device_epoch or the request is
 * refused with STATE.  A stale credential (a closed broker's
 * bound generation), a zero or a future generation can
 * therefore neither unseal a live gate nor pre-seal an
 * unrelated session.  Same-epoch sealing is idempotent; an
 * older stale seal word left from a previous session is
 * re-published upward to the live epoch.
 *
 * `proto_seal` is a MONOTONE HIGH-WATER epoch mark.  The CAS
 * loop re-reads BOTH words every iteration and re-proves the
 * credential against the live epoch in the SAME iteration
 * that publishes it - an epoch check outside the loop is not
 * a joint atomic with the CAS (a delayed caller could pass
 * it, sleep through a new qualified session sealing the new
 * epoch, and then land its stale value over the newer gate).
 * With the check inside the loop and the CAS predicate
 * requiring the word still hold the observed older value:
 *
 *  - every committed write is strictly greater than the word
 *    it replaces and equals the live epoch read this
 *    iteration - the mark NEVER decreases, so no late CAS
 *    can ever demote a newer sealed epoch;
 *  - a CAS raced by a newer seal fails against the moved
 *    word, the loop re-reads, and a credential whose epoch
 *    has advanced is refused STATE without writing;
 *  - a delayed CAS that still finds the word unchanged
 *    commits an older-than-live residue - harmless, since it
 *    can never equal the live epoch and a later live seal
 *    simply re-arms upward;
 *  - epoch exhaustion saturates device_epoch at ~0U without
 *    wrap, so the mark cannot wrap or alias generation zero.
 *
 * device_epoch itself only advances inside the EN lock on a
 * really landed SET_CONFIGURATION, so the acquire loads
 * below pair with that release store.  Admission (binding,
 * child_hold, work_begin) linearizes inside the EN-lock-held
 * read of epoch+seal+valid: a gate published before that
 * hold is always observed; a work unit already holding the
 * B+EN lease legitimately finishes and the NEXT admission
 * refuses.  __atomic builtins compile to real
 * LDREX/STREX+DMB on ARMv7 - no lock, no volatile, no
 * runtime call. */
int i9100_usb_enum_protocol_seal(struct i9100_usb_enum *en,
	unsigned dev_gen)
{
	unsigned cur,seal;
	if(!evalid(en)||!dev_gen)return I9100_ENUM_ARGUMENT;
	for(;;){
		cur=__atomic_load_n(&en->device_epoch,__ATOMIC_ACQUIRE);
		seal=__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE);
		if(dev_gen!=cur)return I9100_ENUM_STATE;
		if(seal>=dev_gen)return 0;
		if(__atomic_compare_exchange_n(&en->proto_seal,&seal,
			cur,1,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
			return 0;
	}
}

/* Read side: is the LIVE session epoch the sealed one?  Both
 * words are real atomic acquire loads - same synchronization
 * discipline as the CAS writer and the EN-lock epoch store,
 * never a plain word.  Authoritative callers additionally hold
 * the EN or broker lock (the epoch can only change inside the
 * EN lock), so a published seal cannot be missed; lock-free
 * callers get a conservative pair read whose only transient is
 * a not-yet-visible epoch advance. */
int i9100_usb_enum_protocol_sealed(struct i9100_usb_enum *en)
{
	unsigned s;
	if(!evalid(en))return 0;
	s=__atomic_load_n(&en->proto_seal,__ATOMIC_ACQUIRE);
	return s&&s==__atomic_load_n(&en->device_epoch,
		__ATOMIC_ACQUIRE);
}
