/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake host-controller model for the EHCI async/control core.  This is
 * an INDEPENDENT engine: it owns a memory-backed EHCI register file
 * (W1C / read-only / synthesised semantics), walks the async QH ring
 * out of the real descriptor pool by pointer, decodes each qTD token
 * (PID / length / data-toggle / ACTIVE / IOC), simulates device
 * answers (ACK, NAK countdown, STALL, transaction error, short-IN),
 * writes the status back into the descriptors and raises USBSTS
 * interrupt bits accordingly.  It knows nothing about the driver's
 * poll/decode logic - agreement is only reached through the shared
 * descriptor memory, like real hardware. */
#ifndef I9100_EHCI_HOST_FACADE_H
#define I9100_EHCI_HOST_FACADE_H
#include "i9100_hsic_host_facade.h"
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_ehci_host.h"

struct i9100_ehci_model {
	struct i9100_hsic_model h;
	/* When non-NULL the register file lives externally (the native
	 * memory-backed window); the same engine then serves both the
	 * C-model and the native-level tests. */
	uint32_t *ext;
	/* descriptor pool window for the HC executor */
	uint8_t *desc_cpu;uint32_t desc_phys,desc_bytes;
	/* separate lock for the ehci core (hsic model lock is the
	 * host's - the child API takes it on every MMIO access). */
	unsigned locked2;
	/* register behaviour state */
	unsigned run,ase,pse,reset_ticks,iaa_ticks;
	uint32_t sts_w1c; /* interrupt-class bits only */
	uint32_t portsc[3];
	unsigned port_rst[3]; /* per-port driver-held RESET countdown */
	/* device-answer knobs */
	unsigned ff;        /* all EHCI-window reads -> 0xffffffff */
	unsigned nak;       /* per-qTD NAK countdown */
	unsigned stall;     /* STALL the next executed qTD */
	unsigned xact;      /* transaction error on next qTD */
	unsigned short_len; /* complete IN qTDs after N bytes (short) */
	unsigned iaa_dead;  /* STS_IAA never lands */
	unsigned no_ass;    /* ASS never reflects ASE */
	unsigned halt_late; /* HALT lands only after N extra ticks */
	unsigned pe_stuck;  /* port-reset never completes */
	unsigned connect1;  /* modem CCS on port index 1 */
	/* in-flight software-write detection: a hash over every ACTIVE
	 * qTD taken each tick; a change we did not make is a violation. */
	uint32_t owned_hash;
	unsigned violation;
	unsigned exec_ticks,int_seen;
	uint8_t fill;       /* pattern for IN payload writes */
	/* data pages the HC can DMA into (per xfer slot) + OUT snoop */
	uint8_t *data_cpu[4];uint32_t data_phys[4];
	uint8_t setup8[8];unsigned setup_len;
	uint8_t last_out[16];unsigned last_out_len;
	/* USB device answerer: called on every IN-pid qTD (including the
	 * len==0 status IN) when set - the hook writes real payload
	 * bytes into dst and returns the count; -1 = STALL the qTD,
	 * -2 = NAK (stays ACTIVE).  devaddr is the QH info1 address so
	 * the device can only answer its own effective address. */
	int (*answer)(void *cookie,unsigned devaddr,const uint8_t *req8,
		uint8_t *dst,unsigned cap);
	void *answer_cookie;
	/* Bulk packet device: for DTC=0 QHs the executor runs one USB
	 * packet per step (<= mps bytes), advances the buffer offset
	 * and flips the overlay data-toggle on every ACK - a zero-
	 * length packet flips too, a NAK'd packet does not.  `answer`
	 * still supplies IN data per packet; `out_answer` (optional)
	 * receives every OUT packet's bytes: 0 = ACK, -1 = STALL,
	 * -2 = NAK.  act_* expose the packet's real address/endpoint/
	 * direction/toggle so the device can check its own expected
	 * data-toggle instead of trusting the QH. */
	unsigned act_dev,act_ep,act_dir,act_dt;
	int (*out_answer)(void *cookie,unsigned devaddr,
		const uint8_t *src,unsigned len);
	void *out_cookie;
};
static __attribute__((unused)) uint32_t *ereg(struct i9100_ehci_model *m,unsigned off)
{return m->ext?m->ext+off/4U:&m->h.regs[I9100_HSIC_EHCI][off/4U];}
#define EOPS_OFF(m) (*ereg(m,0)&0xffU)
static __attribute__((unused)) uint32_t ehci_erd_raw(struct i9100_ehci_model *m,unsigned off)
{return *ereg(m,off);}

/* ---- register semantics ---------------------------------------- */
static __attribute__((unused)) uint32_t ehci_sts(struct i9100_ehci_model *m)
{
	uint32_t v=m->sts_w1c&I9100_EHCI_STS_W1C;
	if(!m->run)v|=I9100_EHCI_STS_HALT;
	if(m->ase&&m->run&&!m->no_ass)v|=I9100_EHCI_STS_ASS;
	if(m->pse&&m->run)v|=I9100_EHCI_STS_PSS;
	return v;
}
static __attribute__((unused)) void ehci_reg_write(struct i9100_ehci_model *m,unsigned off,uint32_t v)
{
	unsigned ops=EOPS_OFF(m),rel=off-ops;
	switch(rel){
	case I9100_EHCI_USBCMD:
		*ereg(m,off)=v;
		m->run=!!(v&I9100_EHCI_CMD_RUN);
		m->ase=!!(v&I9100_EHCI_CMD_ASE);
		m->pse=!!(v&I9100_EHCI_CMD_PSE);
		if(v&I9100_EHCI_CMD_RESET)m->reset_ticks=2;
		if(v&I9100_EHCI_CMD_IAAD)m->iaa_ticks=m->iaa_dead?0:2;
		break;
	case I9100_EHCI_USBSTS:
		m->sts_w1c&=~(v&I9100_EHCI_STS_W1C); /* W1C */
		*ereg(m,off)&=~(v&I9100_EHCI_STS_W1C); /* keep raw honest */
		break;
	case I9100_EHCI_USBINTR:case I9100_EHCI_FRINDEX:
	case I9100_EHCI_SEGMENT:case I9100_EHCI_PERIODIC:
	case I9100_EHCI_ASYNCLIST:case I9100_EHCI_CFGFLAG:
		*ereg(m,off)=v;break;
	default:
		if(rel>=I9100_EHCI_PORTSC0&&
			rel<I9100_EHCI_PORTSC0+4*sizeof(m->portsc)/sizeof(m->portsc[0])){
			unsigned p=(rel-I9100_EHCI_PORTSC0)/4;
			uint32_t w1c=v&(I9100_EHCI_PSC_CSC|
				I9100_EHCI_PSC_PEC|I9100_EHCI_PSC_OCC);
			m->portsc[p]&=~w1c;
			/* host-writable control bits: OWNER/SUSPEND/RESET */
			m->portsc[p]&=~(I9100_EHCI_PSC_OWNER|
				I9100_EHCI_PSC_SUSPEND|I9100_EHCI_PSC_RESET);
			m->portsc[p]|=v&(I9100_EHCI_PSC_OWNER|
				I9100_EHCI_PSC_SUSPEND|I9100_EHCI_PSC_RESET);
			if(v&I9100_EHCI_PSC_RESET){
				/* reset asserted: port disabled while held */
				m->portsc[p]&=~I9100_EHCI_PSC_PE;
				m->port_rst[p]=m->pe_stuck?0:2;
			}else if(m->port_rst[p]&&
				!(m->portsc[p]&I9100_EHCI_PSC_RESET)){
				/* deassert edge: device present -> enabled */
				m->port_rst[p]=0;
				if(m->portsc[p]&I9100_EHCI_PSC_CCS)
					m->portsc[p]|=I9100_EHCI_PSC_PE|
						I9100_EHCI_PSC_PEC;
			}
			break;
		}
		*ereg(m,off)=v;
	}
}
static __attribute__((unused)) uint32_t ehci_reg_read(struct i9100_ehci_model *m,unsigned off)
{
	unsigned ops=EOPS_OFF(m),rel=off-ops;
	if(rel==I9100_EHCI_USBSTS)return ehci_sts(m);
	if(rel==I9100_EHCI_USBCMD&&m->reset_ticks)
		return ehci_erd_raw(m,off)|I9100_EHCI_CMD_RESET;
	if(rel>=I9100_EHCI_PORTSC0&&
		rel<I9100_EHCI_PORTSC0+4*sizeof(m->portsc)/sizeof(m->portsc[0]))
		return m->portsc[(rel-I9100_EHCI_PORTSC0)/4];
	return ehci_erd_raw(m,off);
}
static __attribute__((unused)) uint32_t ehci_read(void *c,unsigned w,unsigned off)
{
	struct i9100_ehci_model *m=(struct i9100_ehci_model *)c;
	m->h.reads++;
	if(hsic_gated(&m->h,w)){m->h.gated_reads++;return 0xffffffffU;}
	if(w==I9100_HSIC_EHCI){
		if(m->ff)return 0xffffffffU;
		return ehci_reg_read(m,off);
	}
	return m->h.regs[w][off/4U];
}
static __attribute__((unused)) void ehci_write(void *c,unsigned w,unsigned off,uint32_t v)
{
	struct i9100_ehci_model *m=(struct i9100_ehci_model *)c;
	m->h.writes++;
	if(hsic_gated(&m->h,w)){m->h.gated_writes++;return;}
	if(w==I9100_HSIC_EHCI){
		if(m->ff)return;
		ehci_reg_write(m,off,v);return;
	}
	m->h.regs[w][off/4U]=v;
}
static __attribute__((unused)) int ehci_lock2(void *c)
{struct i9100_ehci_model *m=(struct i9100_ehci_model *)c;
	if(m->locked2)return -1;m->locked2=1;return 0;}
static __attribute__((unused)) void ehci_unlock2(void *c)
{((struct i9100_ehci_model *)c)->locked2=0;}


/* ---- descriptor-ring executor ---------------------------------- */
static __attribute__((unused)) uint8_t *ehci_cpu(struct i9100_ehci_model *m,uint32_t pa)
{
	uint32_t d=pa-m->desc_phys;
	if(pa<m->desc_phys||d>=m->desc_bytes)return 0;
	return m->desc_cpu+d;
}
static __attribute__((unused)) uint8_t *ehci_dmap(struct i9100_ehci_model *m,uint32_t pa)
{
	unsigned i;
	for(i=0;i<4;i++)
		if(m->data_cpu[i]&&pa>=m->data_phys[i]&&
			pa<m->data_phys[i]+I9100_EHCI_DATA_BYTES)
			return m->data_cpu[i]+(pa-m->data_phys[i]);
	return 0;
}
static __attribute__((unused)) uint32_t ehci_d32(struct i9100_ehci_model *m,uint8_t *p,unsigned w)
{(void)m;return ((volatile uint32_t *)p)[w];}
static __attribute__((unused)) void ehci_d32w(struct i9100_ehci_model *m,uint8_t *p,unsigned w,uint32_t v)
{(void)m;((volatile uint32_t *)p)[w]=v;}
static __attribute__((unused)) uint32_t ehci_hash(const uint8_t *p)
{ /* hash an ACTIVE qTD's link/len fields - detects foreign writes */
	uint32_t h=5381U;unsigned i;
	for(i=0;i<12;i++)h=h*33U+p[i];
	return h;
}
/* One QH step: either FETCH the overlay's qtd_next into the overlay
 * (the hardware copy, like real HC fetch semantics) or EXECUTE the
 * ACTIVE overlay qTD and WRITE BACK the verdict into both the qTD and
 * the overlay token, then advance.  Every phase is visible in memory
 * - a poll can observe the chain at any qTD boundary. */
static __attribute__((unused)) void ehci_exec_qh(struct i9100_ehci_model *m,
	uint8_t *qh,uint32_t *hash)
{
	uint32_t info1=ehci_d32(m,qh,1);
	unsigned dtc=(info1>>14)&1U,mps=(info1>>16)&0x7ffU,steps=0;
	m->act_dev=info1&0x7fU;m->act_ep=(info1>>8)&0xfU;
	if(!mps)mps=512;
	for(;steps<8;steps++){
		uint32_t ov_tok=ehci_d32(m,qh,6);
		if(ov_tok&I9100_EHCI_TOK_ACTIVE){
			/* EXECUTE + WRITEBACK the overlay'ed qTD */
			uint32_t cur=ehci_d32(m,qh,3)&~0x1fU,alt,nxt;
			uint8_t *td=ehci_cpu(m,cur);
			uint32_t tok=ov_tok;
			unsigned pid,len=0,done=0,shorty=0,step;
			if(!td)break;
			if(hash)*hash=*hash*33U+ehci_hash(td);
			if(m->nak){m->nak--;return;} /* NAK: stays ACTIVE,
				* no packet ACKed - toggle never flips */
			if(m->stall){m->stall=0;
				tok=(tok&~I9100_EHCI_TOK_ACTIVE)|
					I9100_EHCI_TOK_HALT;}
			else if(m->xact){m->xact=0;
				tok=(tok&~I9100_EHCI_TOK_ACTIVE)|
					I9100_EHCI_TOK_HALT|I9100_EHCI_TOK_XACT;}
			else{
				pid=(tok>>8)&3U;
				len=I9100_EHCI_TOK_LEN_GET(tok);
				uint8_t *dp=ehci_dmap(m,ehci_d32(m,td,3));
				/* SETUP stage lives inside the desc pool: buf0's
				 * low 12 bits are the current offset - map it
				 * exactly, never a page base. */
				if(!dp)dp=ehci_cpu(m,ehci_d32(m,td,3));
				m->act_dir=pid==1U;m->act_dt=(tok>>31)&1U;
				if(!dtc&&pid!=2U){
					/* DTC=0 bulk: ONE packet per step.  The
					 * data-toggle lives in the QH overlay and
					 * flips on every ACKed packet - including a
					 * zero-length one. */
					step=len<mps?len:mps;
					if(pid==1U){
						done=step;
						if(m->answer){
							int ar=m->answer(m->answer_cookie,
								m->act_dev,m->setup8,dp,step);
							if(ar==-2)return; /* NAK */
							if(ar==-3){tok=(tok&
								~I9100_EHCI_TOK_ACTIVE)|
								I9100_EHCI_TOK_HALT|
								I9100_EHCI_TOK_XACT;
								ehci_d32w(m,td,2,tok);
								ehci_d32w(m,qh,6,tok);
								return;}
							if(ar<0){tok=(tok&
								~I9100_EHCI_TOK_ACTIVE)|
								I9100_EHCI_TOK_HALT;
								ehci_d32w(m,td,2,tok);
								ehci_d32w(m,qh,6,tok);
								return;}
							done=(unsigned)ar>step?
								step:(unsigned)ar;
						}else if(dp)memset(dp,m->fill,done);
					}else{ /* OUT packet */
						int oar=0;
						done=step;
						if(m->out_answer){
							oar=m->out_answer(m->out_cookie,
								m->act_dev,dp,step);
							if(oar==-2)return; /* NAK */
							if(oar==-3){tok=(tok&
								~I9100_EHCI_TOK_ACTIVE)|
								I9100_EHCI_TOK_HALT|
								I9100_EHCI_TOK_XACT;
								ehci_d32w(m,td,2,tok);
								ehci_d32w(m,qh,6,tok);
								return;}
							if(oar<0){tok=(tok&
								~I9100_EHCI_TOK_ACTIVE)|
								I9100_EHCI_TOK_HALT;
								ehci_d32w(m,td,2,tok);
								ehci_d32w(m,qh,6,tok);
								return;}
						}
						if(dp&&step){
							unsigned c=step>16U?16U:step;
							memcpy(m->last_out,dp,c);
							m->last_out_len=c;
						}
					}
					/* packet ACKed: toggle flips, bytes and
					 * buffer offset advance. */
					tok^=I9100_EHCI_TOK_DT;
					tok&=~(0x7fffU<<16);
					tok|=I9100_EHCI_TOK_LEN(len-done);
					if(dp&&(ehci_d32(m,td,3)&0xfffU)+done<=0xfffU)
						ehci_d32w(m,td,3,
							(ehci_d32(m,td,3)&~0xfffU)|
							(((ehci_d32(m,td,3)&0xfffU)+done)&0xfffU));
					if(pid==1U&&done<step){
						/* IN short: device delivered less than a
						 * full packet - the qTD retires early with
						 * the honest remainder (alt link like HW). */
						shorty=1;
					}else if(len>done){
						/* more full packets remain: stay ACTIVE */
						ehci_d32w(m,td,2,tok);
						ehci_d32w(m,qh,6,tok);
						if(hash)*hash=*hash*33U+ehci_hash(td);
						continue;
					}
					tok&=~I9100_EHCI_TOK_ACTIVE;
				}else{ /* DTC=1 control: whole-qTD execute,
				        * unchanged legacy semantics */
					done=len;
					if(pid==1U){
						if(m->answer){
							int ar=m->answer(m->answer_cookie,
								m->act_dev,m->setup8,dp,len);
							if(ar==-2){return;} /* NAK */
							if(ar<0){tok=(tok&
								~I9100_EHCI_TOK_ACTIVE)|
								I9100_EHCI_TOK_HALT;
								ehci_d32w(m,td,2,tok);
								ehci_d32w(m,qh,6,tok);
								return;}
							done=(unsigned)ar>len?
								len:(unsigned)ar;
						}else if(m->short_len&&len)
							done=len>m->short_len?
								m->short_len:len;
						else if(dp)memset(dp,m->fill,done);
						tok&=~(0x7fffU<<16);
						tok|=I9100_EHCI_TOK_LEN(len-done);
						shorty=(len>done)?1U:0;
					}else if(pid==2U&&dp){
						memcpy(m->setup8,dp,8);m->setup_len=8;
					}else if(pid!=2U&&dp){
						unsigned c=len>16U?16U:len;
						memcpy(m->last_out,dp,c);
						m->last_out_len=c;
					}
					/* writeback len = bytes REMAINING: a fully
					 * consumed OUT/SETUP reports 0. */
					if(pid!=1U)tok&=~(0x7fffU<<16);
					tok&=~I9100_EHCI_TOK_ACTIVE;
				}
			}
			/* writeback: qTD token AND overlay token together */
			ehci_d32w(m,td,2,tok);
			ehci_d32w(m,qh,6,tok);
			if(tok&I9100_EHCI_TOK_IOC)
				m->sts_w1c|=I9100_EHCI_STS_INT;
			if(tok&I9100_EHCI_TOK_HALT)return; /* QH halted */
			alt=ehci_d32(m,td,1);
			nxt=(shorty&&!(alt&I9100_EHCI_LIST_END))?
				alt:ehci_d32(m,td,0);
			ehci_d32w(m,qh,4,nxt); /* overlay qtd_next advances */
			continue;
		}
		/* FETCH: copy the pending qTD into the overlay and mark
		 * it current - the only path that sets ACTIVE here.
		 * On a DTC=0 QH the overlay's OWN data-toggle survives
		 * the fetch: the qTD's dt bit is never adopted, because
		 * the QH is the running toggle's home. */
		{uint32_t nxt=ehci_d32(m,qh,4);
		 uint8_t *td;unsigned w;uint32_t keep_dt;
		 if(nxt&I9100_EHCI_LIST_END)return;
		 td=ehci_cpu(m,nxt&~0x1fU);if(!td)return;
		 keep_dt=dtc?0:(ehci_d32(m,qh,6)&I9100_EHCI_TOK_DT);
		 for(w=0;w<13;w++)ehci_d32w(m,qh,4+w,ehci_d32(m,td,w));
		 if(!dtc)ehci_d32w(m,qh,6,
			(ehci_d32(m,qh,6)&~I9100_EHCI_TOK_DT)|keep_dt);
		 ehci_d32w(m,qh,3,nxt&~0x1fU); /* hw current */
		}
	}
}
/* Execute one async ring pass: visit every linked QH once and let
 * each advance its own fetch/execute/writeback state machine. */
static __attribute__((unused)) void ehci_exec(struct i9100_ehci_model *m)
{
	uint32_t head_pa,new_hash=5381U;
	uint8_t *qh;
	unsigned hops=0;
	m->exec_ticks++;
	if(!m->desc_cpu||!m->run||!m->ase)return;
	head_pa=ehci_erd_raw(m,(EOPS_OFF(m))+
		I9100_EHCI_ASYNCLIST)&~0x1fU;
	qh=ehci_cpu(m,head_pa);
	if(!qh)return;
	for(;;){
		uint32_t nx=ehci_d32(m,qh,0);
		uint8_t *next_qh;
		if(nx&I9100_EHCI_LIST_END)break;
		next_qh=ehci_cpu(m,nx&~0x1fU);
		if(!next_qh||++hops>I9100_EHCI_MAX_XFER+1)break;
		qh=next_qh;
		if((nx&~0x1fU)==head_pa)break; /* back at head */
		ehci_exec_qh(m,qh,&new_hash);
	}
	/* software-write check: ACTIVE descriptors changed under us */
	if(m->owned_hash!=new_hash)m->violation=
		(m->owned_hash!=5381U&&new_hash!=5381U)?1:m->violation;
	m->owned_hash=new_hash;
}
/* Advance model time: schedule-state, reset/iaa/pe countdowns, then
 * one executor pass. */
static __attribute__((unused)) void ehci_tick(struct i9100_ehci_model *m)
{
	if(m->reset_ticks&&!--m->reset_ticks){
		*ereg(m,(EOPS_OFF(m))+I9100_EHCI_USBCMD)
			&=~I9100_EHCI_CMD_RESET;
		m->run=m->ase=m->pse=0;m->sts_w1c=0;
		*ereg(m,(EOPS_OFF(m))+I9100_EHCI_USBCMD)
			&=~(I9100_EHCI_CMD_RUN|I9100_EHCI_CMD_ASE|I9100_EHCI_CMD_PSE);
	}
	if(m->iaa_ticks&&!--m->iaa_ticks){
		m->sts_w1c|=I9100_EHCI_STS_IAA|I9100_EHCI_STS_INT;
		/* IAAD is a doorbell: the HC self-clears it once the
		 * advance is acknowledged - it never stays set. */
		*ereg(m,(EOPS_OFF(m))+I9100_EHCI_USBCMD)
			&=~I9100_EHCI_CMD_IAAD;
	}
	ehci_exec(m);
}
static __attribute__((unused)) uint64_t ehci_now2(void *c){return ((struct i9100_ehci_model *)c)->h.ns;}
static __attribute__((unused)) void ehci_delay2(void *c,unsigned us)
{
	struct i9100_ehci_model *m=(struct i9100_ehci_model *)c;
	m->h.ns+=(uint64_t)us*1000U;
	ehci_tick(m);
}
/* hsic host io wired to the EHCI-aware register model (EHCI window
 * gets real semantics; the other windows stay plain arrays). */
static void __attribute__((unused)) ehci_hio_make(struct i9100_hsic_host_io *io,
	struct i9100_ehci_model *m)
{
	hsic_io_make(io,&m->h);
	io->read32=ehci_read;io->write32=ehci_write;
}
static void __attribute__((unused)) ehci_io_make(struct i9100_ehci_io *io,
	struct i9100_ehci_model *m)
{
	memset(io,0,sizeof(*io));
	io->cookie=m;io->lock=ehci_lock2;io->unlock=ehci_unlock2;
	io->now_ns=ehci_now2;io->delay_us=ehci_delay2;
}
static void __attribute__((unused)) ehci_drive(struct i9100_ehci_model *m,
	unsigned ticks)
{while(ticks--){m->h.ns+=10000U;ehci_tick(m);}} /* 10us poll cadence */
/* Cold state: sane EHCI capability file, halted controller, modem
 * attached on port index 1 (vendor CP_PORT=2 -> index 1). */
static void __attribute__((unused)) ehci_model_cold(struct i9100_ehci_model *m,
	uint8_t *desc_cpu,uint32_t desc_phys,uint32_t desc_bytes)
{
	hsic_model_cold(&m->h);
	m->desc_cpu=desc_cpu;m->desc_phys=desc_phys;m->desc_bytes=desc_bytes;
	m->owned_hash=5381U;m->fill=0xa5U;
	m->connect1=1;
	m->portsc[1]=I9100_EHCI_PSC_CCS|I9100_EHCI_PSC_CSC;
}
/* DMA-buffer model: plain memory + modelled guard io (sync counted,
 * is_idle delegates to the core's engine proof). */
struct i9100_ehci_dma_model {
	struct i9100_dma_buffer buf;
	uint8_t *mem;
	struct i9100_ehci_model *m;
	struct i9100_ehci_host *core;
	unsigned which,slot;
	unsigned locked,syncs,idles;
};
static __attribute__((unused)) int dm_lock(void *c)
{struct i9100_ehci_dma_model *d=(struct i9100_ehci_dma_model *)c;
	if(d->locked)return -1;d->locked=1;return 0;}
static __attribute__((unused)) void dm_unlock(void *c){((struct i9100_ehci_dma_model *)c)->locked=0;}
static __attribute__((unused)) int dm_sync(void *c,uintptr_t cpu,uint32_t pa,uint32_t bytes,unsigned action)
{struct i9100_ehci_dma_model *d=(struct i9100_ehci_dma_model *)c;
	(void)cpu;(void)pa;(void)bytes;(void)action;d->syncs++;return 0;}
static __attribute__((unused)) int dm_idle(void *c)
{
	struct i9100_ehci_dma_model *d=(struct i9100_ehci_dma_model *)c;
	d->idles++;
	return d->core?i9100_ehci_dma_idle(d->core,d->which,d->slot):1;
}
static __attribute__((unused)) void dm_release(void *c,uintptr_t cpu,uint32_t pa,uint32_t bytes)
{(void)c;(void)cpu;(void)pa;(void)bytes;}
static int __attribute__((unused)) dm_bind(struct i9100_ehci_dma_model *d,
	struct i9100_ehci_model *m,struct i9100_ehci_host *core,
	uint8_t *mem,uint32_t phys,uint32_t bytes,unsigned which,unsigned slot)
{
	struct i9100_dma_io io;
	memset(&io,0,sizeof(io));
	io.cookie=d;io.lock=dm_lock;io.unlock=dm_unlock;
	io.sync=dm_sync;io.is_idle=dm_idle;io.release=dm_release;
	d->mem=mem;d->m=m;d->core=core;d->which=which;d->slot=slot;
	return i9100_dma_bind(&d->buf,&io,(uintptr_t)mem,phys,bytes);
}
#endif
