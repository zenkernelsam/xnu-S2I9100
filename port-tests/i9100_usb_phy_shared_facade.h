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
	/* participants + their long-lived lease slots */
	struct i9100_usb_phy_root root;
	struct i9100_usb_phy_actor cdc,hsic;
	struct i9100_usb_phy_lease cdc_lease,hsic_lease;
};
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
	return (m->cmu_fsys>>uphy_bit(w))&1U;
}
static void uphy_gate_set(void *c,unsigned w,unsigned on)
{
	struct i9100_uphy_model *m=c;m->gate_writes++;
	if(m->gate_writes==m->fail_gate)return; /* dropped store */
	if(m->gate_writes==m->fail_gate_rel)return;
	/* exact-bit write: every other FSYS bit preserved */
	if(on)m->cmu_fsys|=1U<<uphy_bit(w);else m->cmu_fsys&=~(1U<<uphy_bit(w));
}
static void uphy_setup(struct i9100_uphy_model *m,uint32_t fsys)
{
	memset(m,0,sizeof(*m));m->cmu_fsys=fsys;
	struct i9100_usb_phy_root_io io={
		m,uphy_lock,uphy_unlock,uphy_now,uphy_gate_read,uphy_gate_set};
	assert(!i9100_usb_phy_root_init(&m->root,&io));
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&m->cdc,&m->cdc));
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_HSIC,
		(uintptr_t)&m->hsic,&m->hsic));
}
#endif
