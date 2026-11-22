/* Test-side model of the CDC shared-domain path: it #includes and
 * EXECUTES the real i9100_usb_phy_cdc_integration.inc against the
 * facade register/provider model, so the exact code that the unapplied
 * patch adds to usbcdc.c runs here.  The model mirrors the patched
 * hardinit ordering: shared transaction (claim under the usbotg clock)
 * -> the bound device-domain own-mask stores (or the unconditional
 * factory profile while unbound) -> controller reset -> ONLY THEN
 * advance USB mode; a refused claim or a refused profile write defers
 * without touching mode/endpoints. */
static unsigned cdc_mode,cdc_enum,cdc_configured;
static unsigned cdc_reset_calls;
enum { CDC_DEAD=0,CDC_ADOPT=1,CDC_OURS=2 };

static __attribute__((unused)) int cdc_hardinit(struct i9100_uphy_model *m)
{
	int e=i9100_usb_shared_begin(),f;
	if(e){i9100_usb_phy_deferred++;return e;}
	if(i9100_usb_phy_actor){
		/* bound: the real device-domain own-mask profile - same
		 * function the patched caller runs. */
		e=i9100_usb_phy_device_profile();
	}else{
		/* unbound (production default): the unconditional
		 * whole-word factory sequence over the same bound hooks. */
		I9100_UPHY_PMU_WR(0x704U,1U);
		I9100_UPHY_WR(0x00U,0x1f80U);I9100_UPHY_WR(0x04U,3U);
		I9100_UPHY_WR(0x08U,1U);
		m->spin_us+=20000U;I9100_UPHY_WR(0x08U,0U);
		m->spin_us+=20000U;I9100_UPHY_WR(0x24U,0x001819bbU);
	}
	f=i9100_usb_shared_end();
	/* F6: the profile's own error is the first error and wins; an
	 * end/handback refusal is recorded as retryable debt, never
	 * overwriting the original cause. */
	if(e){i9100_usb_phy_deferred++;return e?e:f;}
	if(f){i9100_usb_phy_deferred++;return f;}
	/* controller soft-reset would run here (GRSTCTL sequence) */
	cdc_reset_calls++;
	cdc_mode=CDC_OURS;cdc_enum=0;cdc_configured=1;
	return 0;
}
/* Mirrors the patched i9100_usbcdc_init wrapper ordering: lifecycle
 * access clock first, then the per-entry runtime proof (init variant
 * may adopt a new epoch), the body, the epoch stamp and live_exit. */
static __attribute__((unused)) int cdc_init(struct i9100_uphy_model *m)
{
	int e=i9100_usb_phy_access();
	if(e){i9100_usb_phy_deferred++;return e;}
	e=i9100_usb_phy_live_enter(1);
	if(e){i9100_usb_phy_deferred++;return e;}
	/* qualified debt service BEFORE the body - the patched init
	 * wrapper order; owed reset/handback state retires here, never
	 * inside the ordinary UREG path. */
	e=i9100_usb_phy_repair();
	if(e){i9100_usb_phy_deferred++;i9100_usb_phy_live_exit();return e;}
	/* R029: hardware-silent sessions re-run the full body - the
	 * attempt ledger is set BEFORE the body so a partial attempt is
	 * real evidence for the detach quiesce; a still-live adopted
	 * session is inherited without re-initialising it.  The body's
	 * own return is THE attempt result - a stale probed flag can
	 * never stand in for this attempt: failure keeps dev_epoch at
	 * its old value, hw_silent and the dirty ledger for a same-owner
	 * repair/retry. */
	if(cdc_mode!=CDC_OURS||i9100_usb_phy_hw_silent){
		i9100_usb_phy_dirty=1;
		e=cdc_hardinit(m);
	}
	if(!e){i9100_usb_phy_dev_epoch=i9100_usb_phy_epoch;
		i9100_usb_phy_hw_silent=0;i9100_usb_phy_dirty=0;}
	i9100_usb_phy_live_exit();
	return e;
}
/* Mirrors the patched i9100_usb_poll wrapper: a non-init entry must
 * belong to the running session's epoch and re-prove the live gate. */
static __attribute__((unused)) int cdc_poll_entry(struct i9100_uphy_model *m)
{
	int e=i9100_usb_phy_live_enter(0);
	if(!e)i9100_usb_phy_live_exit();
	(void)m;
	return e;
}
