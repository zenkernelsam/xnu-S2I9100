#ifndef I9100_USB_PHY_SHARED_FACADE_H
#define I9100_USB_PHY_SHARED_FACADE_H
/* Model for the real shared USB-PHY provider: a fixed Exynos4210 CMU
 * FSYS gate word (bit12 usbhost, bit13 usbotg - every other bit is
 * foreign and must be preserved exactly), a try-lock, a shared PHY
 * register file, and injection knobs for gate/lock/claim failures. */
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_usb_phy_shared.h"

#define I9100_UPHY_CMU_FSYS	0x0C940U
#define I9100_UPHY_BIT_USBHOST	12U
#define I9100_UPHY_BIT_USBOTG	13U

struct i9100_uphy_model {
	uint32_t cmu_fsys;               /* FSYS gate word */
	uint32_t phy[64];                /* shared PHY regfile */
	unsigned locked,fail_lock,locks;
	uint64_t ns;unsigned spin_us;
	unsigned gate_reads,gate_writes,fail_gate,fail_gate_rel;
	/* Read-fault injection: gate_reads >= fault_from (and inside
	 * fault_for when nonzero) report an UNREADABLE cell (>=2), e.g. an
	 * all-ones word.  An all-ones FSYS word itself also reports
	 * unreadable - never a proven "on". */
	unsigned fault_from,fault_for;
	/* Peer interference knobs (bit per clock index): peer_off
	 * re-clears the gate right after our arm (stolen ownership);
	 * peer_on re-arms right after our release-side clear. */
	unsigned peer_off,peer_on;
	uint32_t pmu[512];               /* PMU window (0x704/0x708 live) */
	/* PHY-store fault injection: phy_reads counts every bound-path
	 * register read; when it lands on fault_read the answer is
	 * XORed with corrupt - so a scenario can make the READBACK of a
	 * store disagree without touching the model's register file. */
	unsigned phy_reads,fault_read,fault_read2;
	uint32_t corrupt;
	/* participants + their long-lived lease slots */
	struct i9100_usb_phy_root root;
	struct i9100_usb_phy_actor cdc,hsic;
	struct i9100_usb_phy_lease cdc_lease,hsic_lease;
	/* Model DWC2 device file for the detach quiesce hook - the
	 * standalone .inc TUs bind I9100_UPHY_QUIESCE to
	 * i9100_model_quiesce() over this array, so the SAME bounded
	 * mask/SFTDIS/EPDIS/readback sequence the patched production
	 * quiesce runs is exercised against observable register state.
	 * ureg_fault_off makes reads of that byte offset answer
	 * all-ones (unreadable) for quiesce-failure scenarios. */
	uint32_t cdc_ureg[0x400];
	unsigned ureg_fault_off;
	/* R029 stuck-condition injection: csft_stuck makes an in-flight
	 * core reset never complete (persistent CSFT); ep_stuck makes the
	 * device ignore EPDIS (EPENA never acks).  AHBIDLE needs NO knob -
	 * it is a live bus-state bit, not a self-clearing completion, so
	 * a scenario just leaves the bit clear to model a busy master. */
	unsigned ep_stuck,csft_stuck;
};
static uint32_t uphy_ureg_rd(struct i9100_uphy_model *m,unsigned off)
{
	uint32_t v=m->cdc_ureg[(off)>>2];
	if(off==m->ureg_fault_off)v=0xffffffffU;
	return v;
}
#define UPHY_UREG_GRSTCTL	0x010U
#define UPHY_UREG_GINTMSK	0x018U
#define UPHY_UREG_DCTL		0x804U
#define UPHY_UREG_DIEPMSK	0x810U
#define UPHY_UREG_DOEPMSK	0x814U
#define UPHY_UREG_DAINTMSK	0x81cU
#define UPHY_UREG_DIEPCTL(n)	(0x900U+(n)*0x20U)
#define UPHY_UREG_DOEPCTL(n)	(0xb00U+(n)*0x20U)
#define UPHY_UREG_CSFT		(1U<<0)
#define UPHY_UREG_AHBIDLE	(1U<<31)
#define UPHY_UREG_DCTL_SFTDIS	(1U<<1)
#define UPHY_UREG_EPENA		(1U<<31)
#define UPHY_UREG_EPDIS		(1U<<30)
static int uphy_ureg_isepctl(unsigned off)
{return (off>=0x900U&&off<0xa00U)||(off>=0xb00U&&off<0xc00U);}
static void uphy_ureg_wr(struct i9100_uphy_model *m,unsigned off,uint32_t v)
{
	m->cdc_ureg[(off)>>2]=v;
	/* Hardware ack in the WRITE model, not the wait: asserting EPDIS
	 * on an enabled endpoint is a device-handled command - a working
	 * core retires EPENA by itself; a software-written ~EPENA alone
	 * would fake the ack.  ep_stuck injects the core that never does. */
	if(uphy_ureg_isepctl(off)&&(v&UPHY_UREG_EPDIS)&&
		!m->ep_stuck)
		m->cdc_ureg[(off)>>2]&=~UPHY_UREG_EPENA;
}
/* The model-side quiesce: the same bounded order the production
 * i9100_usbcdc_quiesce() executes - mask first (nothing may re-arm),
 * soft disconnect, then per-endpoint retire with readback; every
 * read is unreadable-checked and a fault propagates instead of a
 * claimed success. */
/* R029: same bounded order the production i9100_usbcdc_quiesce()
 * executes - FIRST let an in-flight core reset complete (CSFT is
 * self-clearing; a stuck one is an honest fault, never a blind clear),
 * then drop every interrupt mask, SFTDIS, per-endpoint EPDIS with the
 * hardware EPENA ack read back (ep_stuck injects the core that never
 * acks - a software ~EPENA would fake it), and LAST the AHB master
 * idle proof: mask/SFTDIS/EPENA readbacks say the endpoint logic is
 * stopped, AHBIDLE says the bus is free - releasing the clock without
 * it is the R028 hole. */
static int i9100_model_quiesce(struct i9100_uphy_model *m)
{
	unsigned i;uint32_t v;
	v=uphy_ureg_rd(m,UPHY_UREG_GRSTCTL);
	if(v==0xffffffffU)return I9100_HSIC_IO;
	if(v&UPHY_UREG_CSFT){
		if(m->csft_stuck)return I9100_HSIC_IO;
		uphy_ureg_wr(m,UPHY_UREG_GRSTCTL,v&~UPHY_UREG_CSFT);
	}
	uphy_ureg_wr(m,UPHY_UREG_GINTMSK,0);
	uphy_ureg_wr(m,UPHY_UREG_DIEPMSK,0);
	uphy_ureg_wr(m,UPHY_UREG_DOEPMSK,0);
	uphy_ureg_wr(m,UPHY_UREG_DAINTMSK,0);
	if(uphy_ureg_rd(m,UPHY_UREG_GINTMSK)||
		uphy_ureg_rd(m,UPHY_UREG_DIEPMSK)||
		uphy_ureg_rd(m,UPHY_UREG_DOEPMSK)||
		uphy_ureg_rd(m,UPHY_UREG_DAINTMSK))
		return I9100_HSIC_IO;
	v=uphy_ureg_rd(m,UPHY_UREG_DCTL);
	if(v==0xffffffffU)return I9100_HSIC_IO;
	uphy_ureg_wr(m,UPHY_UREG_DCTL,v|UPHY_UREG_DCTL_SFTDIS);
	for(i=0;i<4;i++){
		v=uphy_ureg_rd(m,UPHY_UREG_DIEPCTL(i));
		if(v==0xffffffffU)return I9100_HSIC_IO;
		if(v&UPHY_UREG_EPENA){
			uphy_ureg_wr(m,UPHY_UREG_DIEPCTL(i),
				v|UPHY_UREG_EPDIS);
			v=uphy_ureg_rd(m,UPHY_UREG_DIEPCTL(i));
			if(v==0xffffffffU||(v&UPHY_UREG_EPENA))
				return I9100_HSIC_IO;
		}
		v=uphy_ureg_rd(m,UPHY_UREG_DOEPCTL(i));
		if(v==0xffffffffU)return I9100_HSIC_IO;
		if(v&UPHY_UREG_EPENA){
			uphy_ureg_wr(m,UPHY_UREG_DOEPCTL(i),
				v|UPHY_UREG_EPDIS);
			v=uphy_ureg_rd(m,UPHY_UREG_DOEPCTL(i));
			if(v==0xffffffffU||(v&UPHY_UREG_EPENA))
				return I9100_HSIC_IO;
		}
	}
	v=uphy_ureg_rd(m,UPHY_UREG_GRSTCTL);
	if(v==0xffffffffU||!(v&UPHY_UREG_AHBIDLE))
		return I9100_HSIC_IO;
	v=uphy_ureg_rd(m,UPHY_UREG_DCTL);
	if(v==0xffffffffU||!(v&UPHY_UREG_DCTL_SFTDIS))
		return I9100_HSIC_IO;
	return 0;
}
static int uphy_lock(void *c)
{
	struct i9100_uphy_model *m=c;
	if(++m->locks==m->fail_lock||m->locked)return -1;
	m->locked=1;return 0;
}
static void uphy_unlock(void *c){((struct i9100_uphy_model *)c)->locked=0;}
static uint64_t uphy_now(void *c){return ((struct i9100_uphy_model *)c)->ns;}
static unsigned uphy_bit(unsigned w)
{return w==I9100_UPHY_CLK_USBHOST?I9100_UPHY_BIT_USBHOST:I9100_UPHY_BIT_USBOTG;}
static uint32_t uphy_gate_read(void *c,unsigned w)
{
	struct i9100_uphy_model *m=c;m->gate_reads++;
	if(m->cmu_fsys==0xffffffffU)return 2U; /* all-ones: unreadable */
	if(m->fault_from&&m->gate_reads>=m->fault_from&&
		(!m->fault_for||m->gate_reads<m->fault_from+m->fault_for))
		return 2U; /* injected unreadable cell */
	return (m->cmu_fsys>>uphy_bit(w))&1U;
}
static void uphy_gate_set(void *c,unsigned w,unsigned on)
{
	struct i9100_uphy_model *m=c;m->gate_writes++;
	if(m->gate_writes==m->fail_gate)return; /* dropped store */
	if(m->gate_writes==m->fail_gate_rel)return;
	/* exact-bit write: every other FSYS bit preserved */
	if(on)m->cmu_fsys|=1U<<uphy_bit(w);else m->cmu_fsys&=~(1U<<uphy_bit(w));
	/* peer interference: a foreign owner can steal the bit between
	 * our store and the verifying readback. */
	if(on&&(m->peer_off&(1U<<w)))m->cmu_fsys&=~(1U<<uphy_bit(w));
	if(!on&&(m->peer_on&(1U<<w)))m->cmu_fsys|=1U<<uphy_bit(w);
}
/* Bound-path PHY/PMU accessors - the model-side binding for the
 * integration include's I9100_UPHY_* hooks.  Reads count through
 * phy_reads so a scenario can corrupt exactly one answer (e.g. the
 * store readback) via fault_read/corrupt. */
static uint32_t uphy_rd(struct i9100_uphy_model *m,unsigned off)
{
	uint32_t v=m->phy[(off)>>2];
	if(++m->phy_reads==m->fault_read||m->phy_reads==m->fault_read2)
		v^=m->corrupt;
	return v;
}
static void uphy_wr(struct i9100_uphy_model *m,unsigned off,uint32_t v)
{m->phy[(off)>>2]=v;}
static void uphy_setup(struct i9100_uphy_model *m,uint32_t fsys)
{
	memset(m,0,sizeof(*m));m->cmu_fsys=fsys;
	struct i9100_usb_phy_root_io io={
		m,uphy_lock,uphy_unlock,uphy_now,uphy_gate_read,uphy_gate_set,0};
	assert(!i9100_usb_phy_root_init(&m->root,&io));
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&m->cdc,&m->cdc));
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_HSIC,
		(uintptr_t)&m->hsic,&m->hsic));
}
#endif
