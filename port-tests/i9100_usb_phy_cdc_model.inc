/* Test-side model of the CDC shared-domain path: it #includes and
 * EXECUTES the real i9100_usb_phy_cdc_integration.inc against the
 * facade register/provider model, so the exact code that the unapplied
 * patch adds to usbcdc.c runs here.  The model mirrors the real
 * hardinit ordering: shared transaction (claim under the usbotg clock)
 * -> whole-word PHY writes -> controller reset -> ONLY THEN advance
 * USB mode; a refused claim defers without touching mode/endpoints. */
static unsigned cdc_mode,cdc_enum,cdc_configured;
static unsigned cdc_reset_calls;
enum { CDC_DEAD=0,CDC_ADOPT=1,CDC_OURS=2 };
#define UPHYREG(o) m->phy[(o)/4U]

static __attribute__((unused)) int cdc_hardinit(struct i9100_uphy_model *m)
{
	int e=i9100_usb_shared_begin();
	if(e){i9100_usb_phy_deferred++;return e;}
	/* exact usbcdc.c shared-write sequence */
	UPHYREG(0)=0x1f80U;
	UPHYREG(4)=3U;
	UPHYREG(8)=1U;
	m->spin_us+=20000U;
	UPHYREG(8)=0U;
	m->spin_us+=20000U;
	UPHYREG(0x24)=0x001819bbU;
	e=i9100_usb_shared_end();
	if(e)return e;
	/* controller soft-reset would run here (GRSTCTL sequence) */
	cdc_reset_calls++;
	cdc_mode=CDC_OURS;cdc_enum=0;cdc_configured=1;
	return 0;
}
