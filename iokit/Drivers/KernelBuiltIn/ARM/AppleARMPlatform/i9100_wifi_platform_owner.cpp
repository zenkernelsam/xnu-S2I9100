/* SPDX-License-Identifier: BSD-2-Clause
 * R187 Wi-Fi platform owner: composes the real shared radio domain, WSA
 * lease, native SDIO3 session and the full bcm firmware/boot/worker chain
 * behind the integrator evidence contract. open stops at BOUND with zero
 * MMIO/GPIO/radio contact; start performs the full composition; stop is a
 * full quiesce in strict reverse order; close releases the borrow and the
 * evidence pin last. No scan, no RF transmission authorization, no flash
 * writes, no production wpa integration. */
#include "i9100_wifi_platform_owner.h"
#include "i9100_bcm_core_download.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifndef I9100_WIFI_OWNER_GENERATION_LIMIT
#define I9100_WIFI_OWNER_GENERATION_LIMIT 0xffffff00U
#endif
#ifdef I9100_WIFI_OWNER_MODEL_HOOK
extern "C" void i9100_wifi_owner_model_hook(int);
#define WIFI_HOOK(n) i9100_wifi_owner_model_hook(n)
#else
#define WIFI_HOOK(n) do{}while(0)
#endif

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile void *reservation_owner;
static volatile uint32_t next_generation;
static volatile uint32_t admission_holds;

struct i9100_wifi_platform_owner {
 uintptr_t self;
 uint32_t generation,phase;
 struct i9100_wifi_owner_evidence evidence;
 struct i9100_wifi_owner_claims claims;
 IOService *platform;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_radio_share *share;
 struct i9100_radio_native *radio;
 struct i9100_native_transport_hold session;
 struct i9100_sdio *card;
 struct i9100_f2_io f2io;
 struct i9100_bcm_f2 packets;
 struct i9100_bcm4330 bus;
 struct i9100_bcm_chip chip;
 struct i9100_bcm_fw_profile profile;
 struct i9100_bcm_fw_integrity integrity;
 struct i9100_bcm_firmware firmware;
 struct i9100_bcm_boot boot;
 struct i9100_bcm_output output;
 struct i9100_bcm_worker *worker;
 struct i9100_bcm_irq *irq;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t share_acquired,wifi_powered,session_opened,chain_staged,boot_started;
 uint32_t worker_created,worker_started,irq_opened;
 volatile uint32_t op_busy;
 uint32_t unexpected_frames;
 int32_t error,cleanup_error;
};

static int validate_claims(const struct i9100_wifi_owner_claims *c)
{
 if(!c||c->abi!=I9100_WIFI_OWNER_CLAIMS_ABI||c->size<sizeof(*c))return I9100_WIFI_OWNER_PROVIDER;
 /* the owner never derives board reality: missing or mismatched declarations
  * are bounded refusals. The only acceptable wake wiring on this board is the
  * reviewed U1 low-edge form; the mainline level-high form does not match the
  * EUR U1 hardware and is refused rather than adapted. */
 if(!c->board_data_reviewed||!c->lpo_declared||!c->verified_sclk_mmc3_hz||
    c->eur_u1_verified!=1U)return I9100_WIFI_OWNER_PROVIDER;
 if(c->hwake_form!=I9100_WIFI_HWAKE_U1_LOWEDGE)return I9100_WIFI_OWNER_REFUSED;
 if(!c->firmware_bytes||!c->nvram_bytes||c->nvram_bytes>I9100_BCM_NVRAM_MAX)return I9100_WIFI_OWNER_PROVIDER;
 if(c->poll_us<500U||c->poll_us>10000U)return I9100_WIFI_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_wifi_owner_evidence *ev)
{
 if(!ev||ev->abi!=I9100_WIFI_OWNER_EVIDENCE_ABI||ev->size<sizeof(*ev)||ev->ready!=1)
  return I9100_WIFI_OWNER_PROVIDER;
 if(!ev->claims||!ev->firmware||!ev->nvram||!ev->wsa||
    !ev->supply.cookie||!ev->supply.get||!ev->supply.verify||!ev->supply.put||
    !ev->pin||!ev->check||!ev->release)return I9100_WIFI_OWNER_PROVIDER;
 return 0;
}

static struct i9100_wifi_platform_owner *qualify(
 struct i9100_wifi_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_wifi_platform_owner_handle)-1U))){
  *error=I9100_WIFI_OWNER_ARGUMENT;return 0;}
 struct i9100_wifi_platform_owner *a=(struct i9100_wifi_platform_owner *)
  __sync_fetch_and_add(&reservation_owner,0);
 if(h->self!=(uintptr_t)h||h->arbiter!=a||!a||a->self!=(uintptr_t)a||
    h->owned!=1U||!h->generation||h->generation!=a->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)){
  *error=I9100_WIFI_OWNER_OWNER;return 0;}
 return a;
}

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_WIFI_OWNER_OWNER:I9100_WIFI_OWNER_BUSY;
}

static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static void clear_handle(struct i9100_wifi_platform_owner_handle *h)
{if(h)memset(h,0,sizeof(*h));}

/* the only radio consumer of the owner chain today is the worker; frames
 * arriving outside the integrator contract are counted, never fabricated
 * into a delivery path. */
static int wifi_owner_unexpected_frame(void *cookie,const uint8_t *frame,unsigned bytes,unsigned priority)
{
 struct i9100_wifi_platform_owner *a=(struct i9100_wifi_platform_owner *)cookie;
 if(!a||a->self!=(uintptr_t)a||!frame||!bytes)return I9100_WIFI_OWNER_FAULT;
 (void)priority;
 __sync_add_and_fetch(&a->unexpected_frames,1U);
 return 0;
}

/* strict reverse teardown of the live composition. Every step is attempted
 * exactly once in order; failures are latched in cleanup_error and the
 * teardown continues because partial radio power is worse than a partial
 * log. Mirrors the R185 BT owner discipline with the deeper chain. */
static int teardown_live(struct i9100_wifi_platform_owner *a)
{
 int e=0;
 if(a->irq_opened){
  int rc=i9100_bcm_irq_close(&a->irq);
  if(rc&&!e)e=rc;
  if(!rc)a->irq_opened=0;
 }
 if(a->worker_created){
  int rc=i9100_bcm_worker_disconnect(a->worker);
  if(rc==I9100_PUMP_ARGUMENT||rc==I9100_PUMP_DISABLED||rc==I9100_WLAN_BUSY||rc==I9100_PUMP_CANCELLED)rc=0;
  if(rc&&!e)e=rc;
  rc=i9100_bcm_worker_abort(a->worker);
  /* aborting a worker with in-flight rx honestly reports PUMP_CANCELLED;
   * cancellation is the mechanism of teardown, not a fault (canonical
   * bcm worker test expects exactly this result). */
  if(rc==I9100_PUMP_ARGUMENT||rc==I9100_PUMP_DISABLED||rc==I9100_PUMP_CANCELLED)rc=0;
  if(rc&&!e)e=rc;
  rc=i9100_bcm_worker_destroy(&a->worker);
  if(rc&&!e)e=rc;
  if(!a->worker){a->worker_created=0;a->worker_started=0;}
 }
 if(a->boot_started){
  int rc=i9100_bcm_boot_stop(&a->boot);
  if(rc&&!e)e=rc;
  if(!rc)a->boot_started=0;
 }
 if(a->boot.initialized){
  int rc=i9100_bcm_boot_close(&a->boot);
  if(rc&&!e)e=rc;
 }
 if(a->firmware.initialized){
  int rc=i9100_bcm_fw_abort(&a->firmware);
  if(rc&&!e)e=rc;
  rc=i9100_bcm_fw_close(&a->firmware);
  if(rc&&!e)e=rc;
 }
 if(a->chip.ram_selector_owned){
  int rc=i9100_bcm_chip_ram_restore(&a->chip);
  if(rc&&!e)e=rc;
 }
 if(a->chip.core_download_owned){
  int rc=i9100_bcm_core_download_stop(&a->chip);
  if(rc&&!e)e=rc;
 }
 if(a->chip.initialized){
  int rc=i9100_bcm_chip_close(&a->chip);
  if(rc&&!e)e=rc;
 }
 if(a->bus.enabled){
  int rc=i9100_bcm_enable(&a->bus,0,0,0);
  if(rc&&!e)e=rc;
 }
 a->chain_staged=0;
 if(a->session.owned){
  int rc=i9100_peripheral_native_transport_hold_put(&a->session);
  if(rc&&!e)e=rc;
 }
 if(a->session_opened&&a->radio){
  int rc=i9100_radio_native_transport_close(a->radio,I9100_RADIO_WLAN);
  if(rc&&!e)e=rc;
  if(!rc)a->session_opened=0;
 }
 if(a->wifi_powered){
  int rc=i9100_radio_native_set_power(a->radio,I9100_RADIO_WLAN,0);
  if(rc&&!e)e=rc;
  if(!rc)a->wifi_powered=0;
 }
 if(a->share_acquired){
  int rc=i9100_radio_share_release(&a->share);
  if(rc&&!e)e=rc;
  if(!a->share)a->share_acquired=0;
  if(!a->share)a->radio=0;
 }
 if(e)a->cleanup_error=e;
 return e;
}

int i9100_wifi_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_wifi_owner_evidence *ev,
 struct i9100_wifi_platform_owner_handle *out)
{
 WIFI_HOOK(1);
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_wifi_platform_owner_handle)-1U)))
  return I9100_WIFI_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_WIFI_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_WIFI_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))
  return I9100_WIFI_OWNER_BUSY;
 if(out->self||out->arbiter||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WIFI_OWNER_BUSY;}
 if(!ev){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WIFI_OWNER_PROVIDER;}
 struct i9100_wifi_owner_evidence captured=*ev;
 int e=validate_evidence(&captured);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 e=validate_claims(captured.claims);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_WIFI_OWNER_GENERATION_LIMIT){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WIFI_OWNER_EXHAUSTED;}
 struct i9100_wifi_platform_owner *a=(struct i9100_wifi_platform_owner *)IOMalloc(sizeof(*a));
 if(!a){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WIFI_OWNER_IO;}
 memset(a,0,sizeof(*a));
 a->self=(uintptr_t)a;
 a->phase=I9100_WIFI_OWNER_PHASE_BUILDING;
 a->evidence=captured;
 memcpy(&a->claims,captured.claims,sizeof(a->claims));
 a->evidence.claims=&a->claims;
 a->platform=platform;
 platform->retain();
 a->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 a->generation=generation;

 e=a->evidence.pin(a->evidence.cookie);
 if(e){e=I9100_WIFI_OWNER_PROVIDER;goto fail;}
 a->evidence_pinned=1;
 e=a->evidence.check(a->evidence.cookie,&a->claims);
 if(e){e=I9100_WIFI_OWNER_PROVIDER;goto fail;}
 e=i9100_peripheral_parent_borrow(&a->parent_hold);
 if(e)goto fail;
 a->parent_borrowed=1;
 if(!a->parent_hold.context){e=I9100_WIFI_OWNER_OWNER;goto fail;}
 /* open stops at BOUND: zero GPIO, zero MMIO, zero radio contact. The bounded
  * refusals for missing firmware/wake declarations are enforced at validation
  * time because the claims would actually be consumed by start(). */
 a->phase=I9100_WIFI_OWNER_PHASE_BOUND;
 out->self=(uintptr_t)out;out->arbiter=a;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,a);
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 WIFI_HOOK(2);
 return 0;
fail:
 if(a->parent_borrowed){
  i9100_peripheral_parent_release(&a->parent_hold);
  a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  int rc=a->evidence.release(a->evidence.cookie);
  if(rc)a->cleanup_error=rc;
  a->evidence_pinned=0;
 }
 a->platform->release();
 IOFree(a,sizeof(*a));
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 return e?e:I9100_WIFI_OWNER_IO;
}

int i9100_wifi_platform_owner_start(struct i9100_wifi_platform_owner_handle *h)
{
 WIFI_HOOK(3);
 int ae=admission_begin();
 if(ae)return ae;
 int error=0;
 struct i9100_wifi_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_WIFI_OWNER_BUSY;}
 if(a->phase==I9100_WIFI_OWNER_PHASE_LIVE){__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(!__sync_bool_compare_and_swap(&a->phase,I9100_WIFI_OWNER_PHASE_BOUND,I9100_WIFI_OWNER_PHASE_BUILDING)){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_WIFI_OWNER_BUSY;
 }
 a->cleanup_error=0;
 struct i9100_peripheral_native *parent=(struct i9100_peripheral_native *)a->parent_hold.context;
 int e=i9100_radio_share_acquire(1,parent,&a->evidence.supply,
  a->claims.eur_u1_verified?1:0,a->evidence.wsa,&a->share);
 if(e)goto fail;
 a->share_acquired=1;
 e=i9100_radio_share_radio(a->share,&a->radio);
 if(e)goto fail;
 /* hold the WLAN role power before touching the controller: the shared rail
  * alone does not enable the wifi role path. */
 e=i9100_radio_native_set_power(a->radio,I9100_RADIO_WLAN,1);
 if(e)goto fail;
 a->wifi_powered=1;
 e=i9100_radio_native_sdio_open(a->radio,
  a->claims.verified_sclk_mmc3_hz,&a->card,&a->f2io);
 if(e)goto fail;
 a->session_opened=1;
 memset(&a->session,0,sizeof(a->session));
 e=i9100_radio_native_borrow(a->radio,I9100_RADIO_WLAN,&a->session);
 if(e)goto fail;
 /* firmware/boot chain composition, mirroring the reviewed bcm runtime
  * recipe exactly: f2 over the native card, bus over f2, chip over bus. */
 memset(&a->packets,0,sizeof(a->packets));
 e=i9100_bcm_f2_init(&a->packets,a->card,&a->f2io);
 if(e)goto fail;
 struct i9100_bcm_io bio;
 memset(&bio,0,sizeof(bio));
 e=i9100_bcm_f2_get_io(&a->packets,&bio);
 if(e)goto fail;
 memset(&a->bus,0,sizeof(a->bus));
 e=i9100_bcm_init(&a->bus,&bio);
 if(e)goto fail;
 e=i9100_bcm_enable(&a->bus,1,0x02d0,0x4330);
 if(e)goto fail;
 memset(&a->chip,0,sizeof(a->chip));
 e=i9100_bcm_chip_init(&a->chip,&a->bus);
 if(e)goto fail;
 e=i9100_bcm_chip_probe(&a->chip,1,1);
 if(e)goto fail;
 e=i9100_bcm_core_download_prepare(&a->chip,1);
 if(e)goto fail;
 e=i9100_bcm_chip_ram_probe(&a->chip);
 if(e)goto fail;
 /* the firmware layer itself verifies the claimed revision and ram size
  * against the probed chip identity: a board/firmware mismatch is fw_init's
  * bounded refusal, never an owner-side adaptation. */
 memset(&a->profile,0,sizeof(a->profile));
 a->profile.chip_revision=a->claims.chip_revision;
 a->profile.ram_bytes=a->chip.ram_size;
 memcpy(a->profile.verified_factory_mac,a->claims.verified_factory_mac,6);
 a->profile.firmware_bytes=a->claims.firmware_bytes;
 a->profile.nvram_bytes=a->claims.nvram_bytes;
 a->profile.board_data_reviewed=a->claims.board_data_reviewed;
 memcpy(a->profile.firmware_sha256,a->claims.fw_sha256,32);
 memcpy(a->profile.nvram_sha256,a->claims.nvram_sha256,32);
 memset(&a->integrity,0,sizeof(a->integrity));
 a->integrity.sha256=i9100_bcm_fw_kernel_sha256;
 memset(&a->firmware,0,sizeof(a->firmware));
 e=i9100_bcm_fw_init(&a->firmware,1,&a->chip,&a->profile,&a->integrity);
 if(e)goto fail;
 e=i9100_bcm_fw_load(&a->firmware,a->evidence.firmware,a->evidence.nvram);
 if(e)goto fail;
 memset(&a->boot,0,sizeof(a->boot));
 e=i9100_bcm_boot_init(&a->boot,1,&a->firmware,&a->packets,1);
 if(e)goto fail;
 a->chain_staged=1;
 e=i9100_bcm_boot_start(&a->boot);
 if(e)goto fail;
 a->boot_started=1;
 memset(&a->output,0,sizeof(a->output));
 a->output.cookie=a;
 a->output.ethernet=wifi_owner_unexpected_frame;
 a->worker=0;
 e=i9100_bcm_worker_create(1,&a->boot,&a->session,a->claims.poll_us,&a->output,&a->worker);
 if(e)goto fail;
 a->worker_created=1;
 e=i9100_bcm_worker_start(a->worker);
 if(e)goto fail;
 a->worker_started=1;
 /* the HWAKE irq composition opens only for the reviewed U1 low-edge form
  * (verified_iar_dispatch=1, eur_u1_verified=1), remaining masked until an
  * upper layer explicitly enables delivery. */
 a->irq=0;
 e=i9100_bcm_irq_open(1,a->worker,&a->session,1,a->claims.eur_u1_verified?1:0,&a->irq);
 if(e)goto fail;
 a->irq_opened=1;
 a->phase=I9100_WIFI_OWNER_PHASE_LIVE;
 WIFI_HOOK(4);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
fail:
 a->error=e;
 (void)teardown_live(a);
 a->phase=I9100_WIFI_OWNER_PHASE_FAILED;
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return e?e:I9100_WIFI_OWNER_IO;
}

int i9100_wifi_platform_owner_stop(struct i9100_wifi_platform_owner_handle *h)
{
 WIFI_HOOK(5);
 int ae=admission_begin();
 if(ae)return ae;
 int error=0;
 struct i9100_wifi_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_WIFI_OWNER_BUSY;}
 if(a->phase==I9100_WIFI_OWNER_PHASE_BOUND){__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(a->phase!=I9100_WIFI_OWNER_PHASE_LIVE&&a->phase!=I9100_WIFI_OWNER_PHASE_FAILED){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_WIFI_OWNER_BUSY;
 }
 a->phase=I9100_WIFI_OWNER_PHASE_CLOSING;
 a->cleanup_error=0;
 /* stop is a full quiesce: the SDIO session and the shared rail do not
  * survive into an idle owner. A later start recomposes everything across
  * a new power generation. */
 int te=teardown_live(a);
 a->phase=te?I9100_WIFI_OWNER_PHASE_FAILED:I9100_WIFI_OWNER_PHASE_BOUND;
 WIFI_HOOK(6);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return te?I9100_WIFI_OWNER_FAULT:0;
}

int i9100_wifi_platform_owner_status(struct i9100_wifi_platform_owner_handle *h,
 struct i9100_wifi_owner_status *st)
{
 if(!st)return I9100_WIFI_OWNER_ARGUMENT;
 int ae=admission_begin();
 if(ae)return ae;
 int error=0;
 struct i9100_wifi_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 memset(st,0,sizeof(*st));
 st->phase=a->phase;
 st->generation=a->generation;
 st->evidence_pinned=a->evidence_pinned;
 st->parent_borrowed=a->parent_borrowed;
 st->share_acquired=a->share_acquired;
 st->powered=a->wifi_powered;
 st->session_opened=a->session_opened;
 st->boot_staged=a->chain_staged;
 st->worker_created=a->worker_created;
 st->worker_started=a->worker_started;
 st->irq_opened=a->irq_opened;
 st->irq_enabled=0;
 st->error=a->error;
 st->cleanup_error=a->cleanup_error;
 admission_end();
 return 0;
}

int i9100_wifi_platform_owner_close(struct i9100_wifi_platform_owner_handle *h)
{
 WIFI_HOOK(7);
 int error=0;
 struct i9100_wifi_platform_owner *a=qualify(h,&error);
 if(!a)return error;
 uint32_t prev=__sync_fetch_and_add(&reservation_state,0);
 uint32_t restore;
 if(prev==RES_LIVE){
  if(__sync_val_compare_and_swap(&reservation_state,RES_LIVE,RES_CLOSING)!=RES_LIVE)
   return I9100_WIFI_OWNER_BUSY;
  restore=RES_LIVE;
 }else if(prev==RES_FAILED){
  if(__sync_val_compare_and_swap(&reservation_state,RES_FAILED,RES_CLOSING)!=RES_FAILED)
   return I9100_WIFI_OWNER_BUSY;
  restore=RES_FAILED;
 }else return I9100_WIFI_OWNER_BUSY;
 uint32_t prev_phase=a->phase;
 a->phase=I9100_WIFI_OWNER_PHASE_CLOSING;
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&admission_holds,0);spin++);
 if(__sync_fetch_and_add(&admission_holds,0)){
  a->phase=prev_phase;
  __sync_lock_test_and_set(&reservation_state,restore);
  return I9100_WIFI_OWNER_BUSY;
 }
 /* live debt is torn down first, in the same strict reverse order as stop */
 a->cleanup_error=0;
 int e=teardown_live(a);
 if(a->parent_borrowed){
  int rc=i9100_peripheral_parent_release(&a->parent_hold);
  if(rc&&!e)e=rc;
  if(!rc)a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  int rc=a->evidence.release(a->evidence.cookie);
  if(rc&&!e)e=rc;
  if(!rc)a->evidence_pinned=0;
 }
 if(e){
  a->cleanup_error=e;
  a->phase=I9100_WIFI_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return I9100_WIFI_OWNER_FAULT;
 }
 if(a->platform_retained){
  a->platform->release();
  a->platform_retained=0;
 }
 __sync_lock_test_and_set(&reservation_owner,(void *)0);
 __sync_lock_test_and_set(&reservation_generation,0);
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 clear_handle(h);
 IOFree(a,sizeof(*a));
 WIFI_HOOK(8);
 return 0;
}
