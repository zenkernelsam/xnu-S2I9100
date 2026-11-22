#include "i9100_usb_phy_shared.h"
/* Single-instance shared USB-PHY domain serializer.  Everything is
 * try-lock based: any refusal returns to the caller with the shared
 * state untouched and the defer counter bumped where the call was a
 * claim.  No sleeping, no blocking waits, no recursive spinning. */

static int rlock(struct i9100_usb_phy_root *r)
{
	if(!r||r->self!=(uintptr_t)r||!r->live)return I9100_HSIC_STATE;
	if(!r->io.lock)return I9100_HSIC_NOT_READY;
	return r->io.lock(r->io.cookie)?I9100_HSIC_BUSY:0;
}
static void runlock(struct i9100_usb_phy_root *r)
{
	if(r->io.unlock)r->io.unlock(r->io.cookie);
}
static struct i9100_usb_phy_root *actor_root(const void *a)
{
	const struct i9100_usb_phy_actor *t=
		(const struct i9100_usb_phy_actor *)a;
	struct i9100_usb_phy_root *r;
	if(!t||t->self!=(uintptr_t)t||!t->live||!t->root)return 0;
	r=(struct i9100_usb_phy_root *)t->root;
	return (r->self==(uintptr_t)r&&r->live)?r:0;
}
/* Every fast path must resolve the actor through the root's own
 * registration table: a fabricated, copied or recycled actor object
 * has no actor_slots entry and is refused before any gate/txn state
 * can be touched. */
static int actor_registered(const struct i9100_usb_phy_root *r,
	const struct i9100_usb_phy_actor *a)
{
	unsigned i;
	for(i=0;i<4;i++)
		if(r->actor_slots[i]==(uintptr_t)a&&
			r->actor_ids[i]==a->reg_self)return 1;
	return 0;
}
int i9100_usb_phy_root_init(struct i9100_usb_phy_root *r,
	const struct i9100_usb_phy_root_io *io)
{
	if(!r||r->self||r->live||!io||!io->lock||!io->unlock||
		!io->gate_read||!io->gate_set)return I9100_HSIC_ARGUMENT;
	*r=(struct i9100_usb_phy_root){0};
	r->io=*io;r->live=1;r->self=(uintptr_t)r;
	return 0;
}
/* Registration is part of setup, not a fast path: take the lock like
 * everyone else so a CDC actor cannot be born mid-transaction. */
int i9100_usb_phy_actor_add(struct i9100_usb_phy_root *r,unsigned client,
	uintptr_t self,struct i9100_usb_phy_actor *a)
{
	unsigned i;
	int e;
	if(!a||a->self||a->live||!self)return I9100_HSIC_ARGUMENT;
	if(client!=I9100_UPHY_CLIENT_CDC&&client!=I9100_UPHY_CLIENT_HSIC)
		return I9100_HSIC_ARGUMENT;
	if((e=rlock(r)))return e;
	e=I9100_HSIC_BUSY; /* closing root refuses new children */
	if(r->closing)goto out;
	e=I9100_HSIC_STATE; /* duplicate self identity refuses */
	for(i=0;i<4;i++)if(r->actor_ids[i]==self)goto out;
	for(i=0;i<4&&r->actor_ids[i];i++);
	if(i==4){e=I9100_HSIC_BUSY;goto out;} /* registry full */
	*a=(struct i9100_usb_phy_actor){0};
	a->client=client;a->live=1;a->self=(uintptr_t)a;
	a->reg_self=self;
	a->root=(uintptr_t)r;r->actor_ids[i]=self;
	r->actor_slots[i]=(uintptr_t)a;r->actors++;e=0;
out:
	runlock(r);return e;
}
int i9100_usb_phy_actor_del(struct i9100_usb_phy_root *r,
	struct i9100_usb_phy_actor *a)
{
	unsigned i;int e;
	if(!a||a->self!=(uintptr_t)a||!a->live||
		a->root!=(uintptr_t)r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	if(!actor_registered(r,a)){e=I9100_HSIC_OWNER;goto out;}
	for(i=0;i<I9100_UPHY_CLK_COUNT;i++)
		if(a->clock_held[i]){e=I9100_HSIC_BUSY;goto out;}
	if(r->txn_owner==(uintptr_t)a){e=I9100_HSIC_BUSY;goto out;}
	for(i=0;i<4;i++)if(r->actor_slots[i]==(uintptr_t)a)
		{r->actor_slots[i]=0;r->actor_ids[i]=0;break;}
	a->live=0;a->root=0;a->reg_self=0;a->self=0;r->actors--;e=0;
out:
	runlock(r);return e;
}
static int claim(void *ap,struct i9100_usb_phy_lease *s)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);
	int e;
	if(!s)return I9100_HSIC_ARGUMENT;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r))){if(e==I9100_HSIC_BUSY)r->deferred++;return e;}
	if(!actor_registered(r,a)){e=I9100_HSIC_OWNER;goto out;}
	if(r->closing||r->txn){ /* occupied or winding down */
		r->deferred++;e=I9100_HSIC_BUSY;goto out;
	}
	if(r->generation==0xffffffffU){ /* cannot prove uniqueness */
		e=I9100_HSIC_STATE;goto out;
	}
	r->generation++;
	s->active=1;s->generation=r->generation;
	s->owner=(uintptr_t)a;s->address=(uintptr_t)s;
	r->txn=s;r->txn_owner=(uintptr_t)a;e=0;
out:
	runlock(r);return e;
}
/* The lease is live iff it is THE current transaction slot: same
 * address, live flag, registered owner and generation match. */
static int lqual(struct i9100_usb_phy_root *r,void *ap,
	const struct i9100_usb_phy_lease *l)
{
	if(!l||!l->active||l->address!=(uintptr_t)l||
		l->owner!=(uintptr_t)ap||r->txn!=l||
		l->generation!=r->generation)return I9100_HSIC_OWNER;
	return 0;
}
static int validate(void *ap,const struct i9100_usb_phy_lease *l)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	e=actor_registered(r,a)?lqual(r,ap,l):I9100_HSIC_OWNER;
	runlock(r);return e;
}
static int release(void *ap,struct i9100_usb_phy_lease *l)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	if(!actor_registered(r,a)){e=I9100_HSIC_OWNER;goto out;}
	if((e=lqual(r,ap,l)))goto out;
	l->active=0;r->txn=0;r->txn_owner=0;
out:
	runlock(r);return e;
}
const struct i9100_usb_phy_ops i9100_usb_phy_shared_txn={
	claim,validate,release};
/* Clock leases: refcounted per actor, gate bit driven through the
 * injected cell.  First acquire samples the inherited value and arms;
 * last release restores the home value (firmware-on stays on). */
static int cget(void *ap,unsigned w,int set)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e;
	uint32_t home,cur,orig;
	if(!r||w>=I9100_UPHY_CLK_COUNT)return I9100_HSIC_ARGUMENT;
	if((e=rlock(r)))return e;
	if(!actor_registered(r,a)){e=I9100_HSIC_OWNER;goto out;}
	if(set){
		if(r->closing){e=I9100_HSIC_BUSY;goto out;}
		if(a->clock_held[w]>=0xffff||r->gate_ref[w]>=0xffffU)
			{e=I9100_HSIC_BUSY;goto out;} /* refcount overflow */
		cur=r->io.gate_read(r->io.cookie,w);
		if(cur>1U){e=I9100_HSIC_IO;goto out;} /* unreadable cell */
		if(!r->gate_ref[w])r->gate_home[w]=cur;
		if(!cur){
			r->io.gate_set(r->io.cookie,w,1);
			cur=r->io.gate_read(r->io.cookie,w);
			if(cur!=1U){
				/* The armed store may have landed but cannot be
				 * proven: roll back to the pre-attempt value and
				 * verify.  If even the rollback is unprovable the
				 * gate stays owned as an explicit cleanup duty
				 * (release() retries the restore) instead of
				 * silently leaking the bit. */
				orig=r->gate_ref[w]?1U:(r->gate_home[w]&1U);
				cur=r->io.gate_read(r->io.cookie,w);
				if(cur!=orig){
					r->io.gate_set(r->io.cookie,w,orig);
					cur=r->io.gate_read(r->io.cookie,w);
				}
				if(cur!=orig){
					r->gate_ref[w]++;a->clock_held[w]++;
				}
				e=I9100_HSIC_IO;goto out;
			}
		}
		r->gate_ref[w]++;a->clock_held[w]++;
		e=0;
	}else{
		if(!a->clock_held[w]){e=I9100_HSIC_OWNER;goto out;}
		if(!r->gate_ref[w]||r->gate_ref[w]<a->clock_held[w])
			{e=I9100_HSIC_STATE;goto out;} /* underflow assert */
		if(r->gate_ref[w]==1U){
			/* Last release: restore the sampled home value and
			 * verify; a failed write/readback keeps held+ref so an
			 * explicit same-owner retry still owns the cleanup. */
			home=r->gate_home[w]&1U;
			cur=r->io.gate_read(r->io.cookie,w);
			if(cur!=home){
				r->io.gate_set(r->io.cookie,w,home);
				cur=r->io.gate_read(r->io.cookie,w);
				if(cur!=home){e=I9100_HSIC_IO;goto out;}
			}
		}
		a->clock_held[w]--;r->gate_ref[w]--;
		e=0;
	}
out:
	runlock(r);return e;
}
static int cacq(void *a,unsigned w){return cget(a,w,1);}
static int crel(void *a,unsigned w){return cget(a,w,0);}
/* Qualification check is three-way: the actor must hold the clock AND
 * the gate must read back proven-on.  A proven deasserted gate (0) is
 * a STATE failure - qualification cannot be claimed; an unreadable
 * cell (>=2, e.g. an all-ones word) is an IO fault, never collapsed
 * into an ownership verdict. */
static int cchk(void *ap,unsigned w)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e;uint32_t cur;
	if(!r||w>=I9100_UPHY_CLK_COUNT)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	if(!actor_registered(r,a)||!a->clock_held[w])
		{e=I9100_HSIC_OWNER;goto out;}
	cur=r->io.gate_read(r->io.cookie,w);
	e=cur>1U?I9100_HSIC_IO:(cur==1U?0:I9100_HSIC_STATE);
out:
	runlock(r);return e;
}
/* refs() answers the live gate refcount for `which` held by actors
 * OTHER than the caller - the exact "does a peer own this domain"
 * fact.  Both participants consult it before writing the common
 * CLKSEL: the CDC device path (which never holds usbhost) sees the
 * host-side count, and the HSIC host (which shares the usbotg access
 * clock) sees the device-side count with its own hold excluded - a
 * foreign lease is visible, never a guessed boolean. */
static int cref(void *ap,unsigned w)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e,v;
	if(w>=I9100_UPHY_CLK_COUNT)return I9100_HSIC_ARGUMENT;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	if(!actor_registered(r,a)){e=I9100_HSIC_OWNER;goto out;}
	v=(int)r->gate_ref[w]-(int)a->clock_held[w];
	if(v<0)v=0; /* accounting assert: own holds are inside the total */
	e=v;
out:
	runlock(r);return e;
}
const struct i9100_usb_phy_clock_ops i9100_usb_phy_shared_clk={
	cacq,cchk,crel,cref};
int i9100_usb_phy_root_close(struct i9100_usb_phy_root *r)
{
	int e;
	if(!r||r->self!=(uintptr_t)r||!r->live)return I9100_HSIC_ARGUMENT;
	if((e=rlock(r)))return e;
	r->closing=1; /* new actors/transactions refuse from here on */
	if(r->actors||r->txn||r->gate_ref[0]||r->gate_ref[1])
		{e=I9100_HSIC_BUSY;goto out;}
	r->live=0;r->self=0;e=0;
out:
	runlock(r);return e;
}
unsigned i9100_usb_phy_root_deferred(const struct i9100_usb_phy_root *r)
{
	return (r&&r->self==(uintptr_t)r)?r->deferred:0;
}
