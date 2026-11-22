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
	a->root=(uintptr_t)r;r->actor_ids[i]=self;r->actors++;e=0;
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
	for(i=0;i<I9100_UPHY_CLK_COUNT;i++)
		if(a->clock_held[i]){e=I9100_HSIC_BUSY;goto out;}
	if(r->txn_owner==(uintptr_t)a){e=I9100_HSIC_BUSY;goto out;}
	for(i=0;i<4;i++)if(r->actor_ids[i]==a->reg_self)
		{r->actor_ids[i]=0;break;}
	a->live=0;a->root=0;a->reg_self=0;r->actors--;e=0;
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
	if(r->closing||r->txn){ /* occupied or winding down */
		r->deferred++;e=I9100_HSIC_BUSY;goto out;
	}
	r->generation++;if(!r->generation)r->generation=1;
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
	struct i9100_usb_phy_root *r=actor_root(ap);int e;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	e=lqual(r,ap,l);runlock(r);return e;
}
static int release(void *ap,struct i9100_usb_phy_lease *l)
{
	struct i9100_usb_phy_root *r=actor_root(ap);int e;
	if(!r)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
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
	if(!r||w>=I9100_UPHY_CLK_COUNT)return I9100_HSIC_ARGUMENT;
	if((e=rlock(r)))return e;
	if(set){
		if(a->clock_held[w]>=0xffff){e=I9100_HSIC_BUSY;goto out;}
		if(!r->gate_ref[w])r->gate_home[w]=r->io.gate_read(r->io.cookie,w);
		r->gate_ref[w]++;a->clock_held[w]++;
		if(!r->io.gate_read(r->io.cookie,w))
			r->io.gate_set(r->io.cookie,w,1);
		e=0;
	}else{
		if(!a->clock_held[w]){e=I9100_HSIC_OWNER;goto out;}
		a->clock_held[w]--;r->gate_ref[w]--;
		if(!r->gate_ref[w]&&r->io.gate_read(r->io.cookie,w)!=
			(r->gate_home[w]&1U))
			r->io.gate_set(r->io.cookie,w,r->gate_home[w]&1U);
		e=0;
	}
out:
	runlock(r);return e;
}
static int cacq(void *a,unsigned w){return cget(a,w,1);}
static int crel(void *a,unsigned w){return cget(a,w,0);}
static int cchk(void *ap,unsigned w)
{
	struct i9100_usb_phy_actor *a=(struct i9100_usb_phy_actor *)ap;
	struct i9100_usb_phy_root *r=actor_root(a);int e;
	if(!r||w>=I9100_UPHY_CLK_COUNT)return I9100_HSIC_OWNER;
	if((e=rlock(r)))return e;
	e=(!a->clock_held[w]||!r->io.gate_read(r->io.cookie,w))?
		I9100_HSIC_OWNER:0;
	runlock(r);return e;
}
const struct i9100_usb_phy_clock_ops i9100_usb_phy_shared_clk={
	cacq,cchk,crel};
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
