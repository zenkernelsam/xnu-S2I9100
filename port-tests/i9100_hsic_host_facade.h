/* SPDX-License-Identifier: BSD-2-Clause */
/* Array-hardware facade for the HSIC host resource layer: four register
 * windows (EHCI 0x12580000, PHY 0x125B0000, PMU host 0x10020708, GPIO2/ETC
 * 0x11000000) stored as plain words, a serialized shared-domain provider
 * (single outstanding lease, generation-stamped), two clock-gate models
 * (usbhost for EHCI, usbotg for the PHY register file - the vendor
 * exynos_usb_phy_clock_enable() uses usbotg on 4210) and an IRQ-owner
 * flag.  PMU 0x708 is ONLY the analog host-power switch: its register is
 * always readable and never gates the PHY file.  A peer CDC model can
 * claim the same provider and do usbcdc-style whole-word PHYPWR writes,
 * so serialization and foreign-drift detection are exercised for real.
 * Callback convention matches the module: 0 = success everywhere
 * (validate 0 = valid lease, clock_check/phy_check 0 = gate held and on,
 * irq_in_use 0 = no borrower).
 * Injection knobs: busy lock, dropped/poisoned writes (readback IO),
 * clock/phy acquire/check/release failures and a stolen phy gate,
 * provider claim partial-out and one-shot BUSY release, stolen leases,
 * fixed validate/check returns, frozen/regressing/short/slow delays. */
#ifndef I9100_HSIC_HOST_FACADE_H
#define I9100_HSIC_HOST_FACADE_H
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_hsic_host.h"

struct i9100_hsic_model;
/* Participant identity: the claim cookie is the actor (provider-known
 * client), never the raw model or an arbitrary uintptr. */
struct i9100_hsic_actor {struct i9100_hsic_model *m;};
struct i9100_hsic_model {
	uint32_t regs[I9100_HSIC_WCOUNT][512];
	unsigned locked,reads,writes,locks;
	unsigned fail_lock,drop_write,drop_from,poison_from,partial_write;
	unsigned clock_held,clock_calls,fail_clock,fail_clock_rel,check_rc;
	/* usbotg PHY-access clock model: phy_gate counts current holders
	 * (our phy_held lease plus any peer hold - the domain clock is a
	 * refcount, not a mutex); phy_stolen means a peer forced the gate
	 * off while we still hold our lease, so phy_check must fail. */
	unsigned phy_held,phy_calls,fail_phy,fail_phy_rel,phy_check_rc;
	unsigned phy_gate,phy_stolen;
	/* phy_refs_rc: injected answer for the peer-domain query (the
	 * usbotg refcount held by actors OTHER than us).  A peer hold is
	 * modelled by bumping phy_gate without phy_held. */
	int phy_refs_rc;
	unsigned irq_held;int irq_rc;
	/* gated-domain accounting: the PHY regfile only answers while the
	 * usbotg access clock is on; the EHCI window only while the usbhost
	 * gate is held.  PMU 0x708 host power is analog power - it never
	 * gates a register read.  Gated reads return 0xffffffff, gated
	 * writes are dropped - both are counted, never silently applied. */
	unsigned gated_reads,gated_writes;
	/* shared provider: exactly one lease, owner+generation tracked */
	unsigned claim_calls,fail_claim,claim_busy,stolen,partial_claim;
	unsigned validate_rc,release_calls,fail_release,release_once;
	unsigned claim_bad_out;
	struct i9100_hsic_shared_lease active_lease;
	struct i9100_hsic_actor hsic_actor,peer_actor;
	uint64_t ns;
	/* delay model: 0=exact,1=freeze,2=regress,3=short,4=slow(20ms) */
	unsigned delay_mode;
	struct {unsigned win,off;uint32_t before,after;}log[256];unsigned log_n;
};
static unsigned hsic_gated(const struct i9100_hsic_model *m,unsigned w)
{
	if(w==I9100_HSIC_PHY)return !m->phy_gate;
	if(w==I9100_HSIC_EHCI)return !m->clock_held;
	return 0;
}
static int hsic_lock(void *c)
{struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;if(++m->locks==m->fail_lock||m->locked)return -1;m->locked=1;return 0;}
static void hsic_unlock(void *c)
{struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;assert(m->locked);m->locked=0;}
static uint64_t hsic_now(void *c){return ((struct i9100_hsic_model *)c)->ns;}
static void hsic_delay(void *c,unsigned us)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	switch(m->delay_mode){
	case 1:return;                       /* frozen clock */
	case 2:m->ns-=(uint64_t)us*1000U;return;  /* regressing */
	case 3:m->ns+=(uint64_t)us*500U;return;    /* short: half time */
	case 4:m->ns+=20000000ULL;return;          /* slow: 20ms jump */
	default:m->ns+=(uint64_t)us*1000U;return;
	}
}
static uint32_t hsic_read(void *c,unsigned w,unsigned off)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	m->reads++;
	if(hsic_gated(m,w)){m->gated_reads++;return 0xffffffffU;}
	return m->regs[w][off/4U];
}
static void hsic_write(void *c,unsigned w,unsigned off,uint32_t v)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;uint32_t *cell=&m->regs[w][off/4U];
	m->writes++;
	if(m->log_n<sizeof(m->log)/sizeof(m->log[0])){
		m->log[m->log_n].win=w;m->log[m->log_n].off=off;
		m->log[m->log_n].before=*cell;m->log[m->log_n].after=v;m->log_n++;
	}
	if(hsic_gated(m,w)){m->gated_writes++;return;}
	if(m->poison_from&&m->writes>=m->poison_from){*cell=~v;return;}
	if(m->writes==m->drop_write||(m->drop_from&&m->writes>=m->drop_from))return;
	/* partial store: only the low nibble lands - readback mismatches and
	 * the field must stay suspect, not be treated as unwritten. */
	if(m->writes==m->partial_write){*cell=(v&0xfU)|(*cell&0xfffffff0U);return;}
	*cell=v;
}
static struct i9100_hsic_model *amodel(void *c)
{return ((struct i9100_hsic_actor *)c)->m;}
static int hsic_issue(struct i9100_hsic_model *m,void *actor,
	struct i9100_hsic_shared_lease *slot)
{
	m->active_lease.active=1;m->active_lease.owner=(uintptr_t)actor;
	m->active_lease.generation++;
	slot->active=1;slot->owner=(uintptr_t)actor;
	slot->generation=m->active_lease.generation;
	slot->address=(uintptr_t)slot;
	return 0;
}
static int hsic_claim(void *c,struct i9100_hsic_shared_lease *slot)
{
	struct i9100_hsic_model *m=amodel(c);
	void *actor=c; /* the actor cookie IS the registered identity */
	if(++m->claim_calls==m->fail_claim)return I9100_HSIC_IO;
	if(m->claim_busy||m->active_lease.active)return I9100_HSIC_BUSY;
	/* bad-out claim: provider reports success with a garbage lease -
	 * the module must not adopt an unissued owner/generation. */
	if(m->claim_bad_out){
		m->claim_bad_out=0;
		slot->active=1;slot->owner=0xdeadbeefU;slot->generation=0;
		slot->address=(uintptr_t)slot;
		return 0;
	}
	/* partial claim: provider reports BUSY but still issues a valid
	 * lease into the caller slot (one-shot cleanup obligation). */
	if(m->partial_claim){
		m->partial_claim=0;hsic_issue(m,actor,slot);
		return I9100_HSIC_BUSY;
	}
	return hsic_issue(m,actor,slot);
}
static int hsic_validate(void *c,const struct i9100_hsic_shared_lease *l)
{
	struct i9100_hsic_model *m=amodel(c);
	if(m->validate_rc)return m->validate_rc;
	if(m->stolen)return I9100_HSIC_OWNER;
	return (l->active&&l->address==(uintptr_t)l&&
		l->generation==m->active_lease.generation&&
		l->owner==(uintptr_t)c)?0:I9100_HSIC_OWNER;
}
static int hsic_release(void *c,struct i9100_hsic_shared_lease *l)
{
	struct i9100_hsic_model *m=amodel(c);
	if(++m->release_calls==m->release_once)return I9100_HSIC_BUSY;
	if(m->fail_release)return I9100_HSIC_BUSY;
	if(!l->active||l->address!=(uintptr_t)l||
		l->owner!=(uintptr_t)c||
		l->generation!=m->active_lease.generation)return I9100_HSIC_OWNER;
	m->active_lease.active=0;l->active=0;
	return 0;
}
static const struct i9100_hsic_shared_ops hsic_shared_ops={
	hsic_claim,hsic_validate,hsic_release};
/* Peer "CDC" path: a DIFFERENT registered actor claims the same
 * provider, does whole-word writes like pexpert/arm/i9100_usbcdc.c. */
static int __attribute__((unused)) hsic_peer_cdc(struct i9100_hsic_model *m,uintptr_t peer,
	uint32_t phypwr,uint32_t phyclk,uint32_t rstcon)
{
	struct i9100_hsic_shared_lease l={0,0,0,0};int e;
	(void)peer;e=hsic_claim(&m->peer_actor,&l);if(e)return e;
	m->regs[I9100_HSIC_PHY][I9100_HSIC_PHYPWR/4U]=phypwr;
	m->regs[I9100_HSIC_PHY][I9100_HSIC_PHYCLK/4U]=phyclk;
	m->regs[I9100_HSIC_PHY][I9100_HSIC_RSTCON/4U]=rstcon;
	return hsic_release(&m->peer_actor,&l);
}
static int hsic_clock_acq(void *c)
{struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;if(++m->clock_calls==m->fail_clock||m->clock_held)return -1;m->clock_held=1;return 0;}
static int hsic_clock_rel(void *c)
{struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;if(m->fail_clock_rel)return -1;if(!m->clock_held)return -1;m->clock_held=0;return 0;}
static int hsic_clock_chk(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(m->check_rc)return m->check_rc;
	return m->clock_held?0:I9100_HSIC_STATE;
}
/* usbotg PHY-access clock: a refcounted domain gate - our lease adds
 * one holder, a peer may hold it too; a stolen gate makes check fail
 * even while our lease flag is still set. */
static int hsic_phy_acq(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(++m->phy_calls==m->fail_phy||m->phy_held)return -1;
	m->phy_held=1;m->phy_gate++;return 0;
}
static int hsic_phy_rel(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(m->fail_phy_rel)return -1;
	if(!m->phy_held)return -1;
	m->phy_held=0;m->phy_gate--;return 0;
}
static int hsic_phy_chk(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(m->phy_check_rc)return m->phy_check_rc;
	if(m->phy_stolen)return I9100_HSIC_OWNER;
	return m->phy_held?0:I9100_HSIC_STATE;
}
/* usbotg refs held by actors OTHER than us: the domain gate counts
 * every holder (our phy_held lease plus any peer's); subtract ours. */
static int hsic_phy_refs(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(m->phy_refs_rc)return m->phy_refs_rc;
	return (int)m->phy_gate-(m->phy_held?1:0);
}
static int hsic_irq_use(void *c)
{
	struct i9100_hsic_model *m=(struct i9100_hsic_model *)c;
	if(m->irq_rc)return m->irq_rc;
	return m->irq_held?1:0;
}
static void __attribute__((unused)) hsic_io_make(struct i9100_hsic_host_io *io,struct i9100_hsic_model *m)
{
	memset(io,0,sizeof(*io));
	io->cookie=m;io->lock=hsic_lock;io->unlock=hsic_unlock;
	io->now_ns=hsic_now;io->delay_us=hsic_delay;
	io->read32=hsic_read;io->write32=hsic_write;
	m->hsic_actor.m=m;m->peer_actor.m=m;
	io->shared=&hsic_shared_ops;io->shared_cookie=&m->hsic_actor;
	io->clock_acquire=hsic_clock_acq;io->clock_release=hsic_clock_rel;
	io->clock_check=hsic_clock_chk;
	io->phy_acquire=hsic_phy_acq;io->phy_release=hsic_phy_rel;
	io->phy_check=hsic_phy_chk;io->phy_refs=hsic_phy_refs;
	io->irq_in_use=hsic_irq_use;
}
/* Cold state: host PHY domains asleep (all NORMAL bits set), PMU host
 * analog power off (the register file is still readable once the usbotg
 * access clock is acquired - PMU power is not an access gate), EHCI
 * halted (RUN=0), no schedules active.  Capability word reads a sane
 * caplength=0x20/hciversion 1.0; operational base = +0x20. */
static void __attribute__((unused)) hsic_model_cold(struct i9100_hsic_model *m)
{
	memset(m,0,sizeof(*m));
	m->regs[I9100_HSIC_PHY][I9100_HSIC_PHYPWR/4U]=
		I9100_HSIC_HOST_MASK|0x3fU; /* host asleep, device bits set */
	m->regs[I9100_HSIC_PHY][I9100_HSIC_PHYCLK/4U]=
		I9100_HSIC_P1_COMMON_N;     /* PHY1 common clock off */
	m->regs[I9100_HSIC_EHCI][0]=0x01000020U; /* v1.0, caplength 0x20 */
	m->regs[I9100_HSIC_EHCI][4/4U]=0x00001113U; /* HCS_PARAMS N_PORTS=3 */
	m->regs[I9100_HSIC_EHCI][8/4U]=0x0000a010U; /* HCC_PARAMS */
	m->regs[I9100_HSIC_EHCI][(0x20+I9100_HSIC_USBSTS)/4U]=I9100_HSIC_STS_HCH;
	m->regs[I9100_HSIC_GPIO2][I9100_HSIC_ETC6PUD/4U]=0x12345678U&~I9100_HSIC_OVERCUR_MASK;
}
#define HSIC_EHCI_CMD(m) ((m)->regs[I9100_HSIC_EHCI][(0x20+I9100_HSIC_USBCMD)/4U])
#define HSIC_EHCI_STS(m) ((m)->regs[I9100_HSIC_EHCI][(0x20+I9100_HSIC_USBSTS)/4U])
#endif
