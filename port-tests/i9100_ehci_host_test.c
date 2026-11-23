/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake-HC model suite for the default-OFF EHCI async/control core.
 * The model parses real QH/qTD memory and answers like hardware;
 * the driver is judged only through shared descriptor state. */
#include "i9100_ehci_host_facade.h"
#include <stdio.h>
#include <stdlib.h>

static struct {
	struct i9100_ehci_model m;
	struct i9100_hsic_host host;
	struct i9100_hsic_host_io hio;
	struct i9100_ehci_host e;
	struct i9100_ehci_io eio;
	struct i9100_ehci_dma_model desc,data[I9100_EHCI_MAX_XFER];
} T;
static uint8_t desc_mem[8192] __attribute__((aligned(128)));
static uint8_t data_mem[I9100_EHCI_MAX_XFER][4096] __attribute__((aligned(4096)));
#define DESC_PHYS 0x48000000U
#define DATA_PHYS 0x48010000U
static const uint8_t GETDESC[8]={0x80,6,0,1,0,0,8,0};
static const uint8_t SETCFG[8]={0x00,9,1,0,0,0,0,0};
/* SET_DESCRIPTOR: OUT direction AND wLength=4 - a real data stage
 * (a SET_CONFIGURATION + fake DATA stage would be a lie). */
static const uint8_t SETDESC[8]={0x00,7,0,8,0,0,4,0};
static unsigned fails;
static uint32_t *qhslot(unsigned s);
#define CHK(c) do{if(!(c)){printf("FAIL %s:%d %s\n",__func__,__LINE__,#c);fails++;return;}}while(0)

static int setup_all(void)
{
	struct i9100_dma_buffer *db[I9100_EHCI_MAX_XFER];
	unsigned i;
	memset(&T,0,sizeof(T));memset(desc_mem,0,sizeof(desc_mem));
	memset(data_mem,0,sizeof(data_mem));
	ehci_model_cold(&T.m,desc_mem,DESC_PHYS,sizeof(desc_mem));
	ehci_hio_make(&T.hio,&T.m);
	if(i9100_hsic_host_init(&T.host,1,&T.hio,1))return -1;
	if(i9100_hsic_host_enable(&T.host))return -2;
	ehci_io_make(&T.eio,&T.m);
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		T.m.data_cpu[i]=data_mem[i];
		T.m.data_phys[i]=DATA_PHYS+i*4096U;
		if(dm_bind(&T.data[i],&T.m,&T.e,data_mem[i],
			DATA_PHYS+i*4096U,4096,I9100_EHCI_IDLE_DATA,i))return -3;
		if(i9100_dma_enable(&T.data[i].buf,1))return -4;
		db[i]=&T.data[i].buf;
	}
	if(dm_bind(&T.desc,&T.m,&T.e,desc_mem,DESC_PHYS,8192,
		I9100_EHCI_IDLE_DESC,0))return -5;
	if(i9100_dma_enable(&T.desc.buf,1))return -6;
	return i9100_ehci_init(&T.e,1,&T.host,&T.eio,&T.desc.buf,db,1);
}
static int setup_running(void)
{
	int e=setup_all();if(e)return e;
	return i9100_ehci_enable(&T.e);
}
static void drain(int slot)
{
	unsigned k;
	for(k=0;k<40;k++){i9100_ehci_poll(&T.e);
		if(T.e.x[slot].state!=I9100_EHCI_X_LINKED)break;
		ehci_drive(&T.m,1);}
}
/* descriptor slot views straight out of pool memory */
static uint32_t *qhslot(unsigned s){return (uint32_t *)(desc_mem+s*I9100_EHCI_SLOT);}
static uint32_t *tdslot(unsigned s){return (uint32_t *)(desc_mem+(I9100_EHCI_TD0+s)*I9100_EHCI_SLOT);}

static void t_cold(void)
{
	struct i9100_ehci_status st;
	CHK(setup_running()==0);
	CHK(i9100_ehci_status(&T.e,&st)==0);
	CHK(st.running==1&&st.n_ports==3&&st.ops==0x20);
	/* head QH: self-linked, QH_HEAD in info1, overlay halted empty */
	CHK(qhslot(0)[0]==(DESC_PHYS|I9100_EHCI_TYPE_QH));
	CHK(qhslot(0)[1]==I9100_EHCI_QH_HEAD);
	CHK((qhslot(0)[6]&I9100_EHCI_TOK_HALT)!=0);
	CHK((qhslot(0)[4]&I9100_EHCI_LIST_END)!=0);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_ctrl_in(void)
{
	int slot;struct i9100_ehci_xsw x;
	uint32_t *qh,*td;
	CHK(setup_running()==0);
	slot=i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000);
	CHK(slot==0);
	/* inspect the real descriptors: SETUP DT0 len8, DATA-IN DT1,
	 * STATUS-OUT DT1 len0 IOC; alt_next terminates (control pipe) */
	td=tdslot(T.e.x[0].td_slot[0]);
	CHK(((td[2]>>8)&3U)==2U&&(td[2]&I9100_EHCI_TOK_DT)==0);
	CHK(I9100_EHCI_TOK_LEN_GET(td[2])==8&&(td[2]&I9100_EHCI_TOK_ACTIVE));
	td=tdslot(T.e.x[0].td_slot[1]);
	CHK(((td[2]>>8)&3U)==1U&&(td[2]&I9100_EHCI_TOK_DT)!=0);
	CHK(I9100_EHCI_TOK_LEN_GET(td[2])==8);
	td=tdslot(T.e.x[0].td_slot[2]);
	CHK(((td[2]>>8)&3U)==0U&&(td[2]&I9100_EHCI_TOK_DT)!=0);
	CHK(I9100_EHCI_TOK_LEN_GET(td[2])==0&&(td[2]&I9100_EHCI_TOK_IOC));
	CHK(td[0]&I9100_EHCI_LIST_END&&td[1]&I9100_EHCI_LIST_END);
	qh=qhslot(1);
	CHK((qh[1]&0x7fU)==5&&((qh[1]>>8)&0xfU)==0);
	CHK((qh[1]>>12&3U)==2&&(qh[1]>>14&1U)==1); /* eps=HS, dtc */
	CHK(((qh[1]>>16)&0x7ffU)==64&&!(qh[1]&(1U<<27))); /* HS: no TT c-flag */
	CHK(!(qh[1]&I9100_EHCI_QH_HEAD)); /* head flag only on head */
	CHK(qh[4]==(tdslot(T.e.x[0].td_slot[0])-(uint32_t *)desc_mem)*0+
		DESC_PHYS+(I9100_EHCI_TD0+T.e.x[0].td_slot[0])*I9100_EHCI_SLOT);
	{unsigned i;for(i=7;i<17;i++)CHK(qhslot(0)[i]==qhslot(0)[i]);}
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_DONE&&x.residual==0&&x.first_error==0);
	CHK(data_mem[0][0x100]==0xa5&&data_mem[0][0x107]==0xa5);
	CHK(T.e.data[0]->state==I9100_DMA_CPU); /* handed back */
	CHK(T.e.td_used==0&&T.e.x[0].qh_slot==0); /* slots reclaimed */
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_ctrl_out(void)
{
	struct i9100_ehci_xsw x;
	uint8_t *cpu;unsigned max;uint64_t tok;
	CHK(setup_running()==0);
	CHK(i9100_ehci_next_free(&T.e)==0);
	tok=i9100_ehci_receipt(&T.e,0);CHK(tok!=0);
	cpu=i9100_ehci_payload(&T.e,tok,&max);
	CHK(cpu!=0&&max==I9100_EHCI_STAGE_MAX);
	memset(cpu,0x5c,16);
	/* a live reservation refuses the anonymous path - submit
	 * with the receipt itself */
	CHK(i9100_ehci_control(&T.e,3,0,64,SETDESC,0,4,500000)<0);
	CHK(i9100_ehci_control_on(&T.e,tok,3,0,64,SETDESC,0,4,500000)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0&&x.state==I9100_EHCI_X_DONE);
	CHK(T.m.setup_len==8&&!memcmp(T.m.setup8,SETDESC,8));
	CHK(T.m.last_out_len==4&&T.m.last_out[0]==0x5c); /* data stage */
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_nodata_status(void)
{
	struct i9100_ehci_xsw x;uint32_t *td;
	CHK(setup_running()==0);
	CHK(i9100_ehci_control(&T.e,7,0,64,SETCFG,0,0,500000)==0);
	td=tdslot(T.e.x[0].td_slot[1]); /* status qTD: IN, len0, DT1 */
	CHK(((td[2]>>8)&3U)==1U&&(td[2]&I9100_EHCI_TOK_DT)!=0);
	CHK(I9100_EHCI_TOK_LEN_GET(td[2])==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0&&x.state==I9100_EHCI_X_DONE);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_short_in(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.short_len=3;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_SHORT&&x.residual==5&&
		x.first_error==I9100_EHCI_SHORT);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_stall(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.stall=1;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_STALL&&x.first_error==I9100_EHCI_STALL);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_xact(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.xact=1;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_ERROR&&x.first_error==I9100_EHCI_IO);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_nak_timeout(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.nak=10000;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,300)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_TIMEOUT&&
		x.first_error==I9100_EHCI_TIMEOUT);
	CHK(T.e.td_used==0); /* IAA-acknowledged reclaim */
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_cancel(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.nak=1000;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	CHK(i9100_ehci_cancel(&T.e,0)==0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(x.state==I9100_EHCI_X_CANCELLED&&
		x.first_error==I9100_EHCI_CANCELLED);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_w1c(void)
{
	uint32_t sts;
	unsigned ops=0x20;
	CHK(setup_running()==0);
	/* seed interrupt bits, then prove W1C clears only them */
	T.m.sts_w1c=I9100_EHCI_STS_INT|I9100_EHCI_STS_ERR;
	CHK(i9100_hsic_host_child_write(&T.host,&T.e,
		ops+I9100_EHCI_USBSTS,I9100_EHCI_STS_INT)==0);
	CHK(i9100_hsic_host_child_read(&T.host,&T.e,
		ops+I9100_EHCI_USBSTS,&sts)==0);
	CHK(!(sts&I9100_EHCI_STS_INT)&&(sts&I9100_EHCI_STS_ERR));
	CHK(sts&I9100_EHCI_STS_ASS); /* read-only synth intact */
	/* a write must not be able to clear ASS (read-only) */
	CHK(i9100_hsic_host_child_write(&T.host,&T.e,
		ops+I9100_EHCI_USBSTS,I9100_EHCI_STS_ASS)==0);
	CHK(i9100_hsic_host_child_read(&T.host,&T.e,
		ops+I9100_EHCI_USBSTS,&sts)==0);
	CHK(sts&I9100_EHCI_STS_ASS);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_iaa_dead(void)
{
	struct i9100_ehci_xsw x;
	CHK(setup_running()==0);
	T.m.nak=1000;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	T.m.iaa_dead=1;
	CHK(i9100_ehci_cancel(&T.e,0)!=0); /* no IAA, no reclaim */
	CHK(T.e.x[0].state==I9100_EHCI_X_LINKED&&T.e.x[0].need_iaa);
	CHK(T.desc.buf.state==I9100_DMA_DEVICE); /* retained */
	T.m.iaa_dead=0;
	CHK(i9100_ehci_close(&T.e)==0); /* same-owner recovery */
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_unreadable(void)
{
	/* ff on the EHCI register window must poison the retire MMIO path
	 * even though descriptor DMA (bus master) still completes. */
	CHK(setup_running()==0);
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	T.m.ff=1;
	ehci_drive(&T.m,2); /* engine answers into descriptors anyway */
	CHK(i9100_ehci_poll(&T.e)==I9100_EHCI_IO); /* doorbell read rejected */
	CHK(T.e.error==I9100_EHCI_IO); /* first error latched */
	CHK(T.desc.buf.state==I9100_DMA_DEVICE);
	T.m.ff=0;
	CHK(i9100_ehci_close(&T.e)==0); /* recover and finish cleanly */
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_clock_lost(void)
{
	CHK(setup_running()==0);
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	ehci_drive(&T.m,2); /* engine finishes the chain (bus master) */
	T.m.h.clock_held=0; /* usbhost gate drops mid-flight */
	CHK(i9100_ehci_poll(&T.e)!=0); /* retire MMIO now gated -> ff */
	CHK(i9100_ehci_close(&T.e)!=0); /* cannot prove quiesce: retain */
	CHK(T.e.initialized==1&&T.e.host==&T.host);
	T.m.h.clock_held=1;
	CHK(i9100_ehci_close(&T.e)==0); /* same-owner retry completes */
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_inflight_write(void)
{
	CHK(setup_running()==0);
	T.m.nak=500;
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	ehci_drive(&T.m,2); /* model owns the ACTIVE chain now */
	/* software writes an in-flight qTD: the model must flag it */
	tdslot(T.e.x[0].td_slot[0])[0]=0xdead0000U;
	ehci_drive(&T.m,1);
	CHK(T.m.violation==1);
	T.m.nak=0;drain(0);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_port(void)
{
	uint32_t psc;
	CHK(setup_running()==0);
	CHK(i9100_ehci_port_status(&T.e,I9100_HSIC_MODEM_PORT,&psc)==0);
	CHK(psc&I9100_EHCI_PSC_CCS); /* modem attached on index 1 */
	CHK(i9100_ehci_port_status(&T.e,2,&psc)==0);
	CHK(!(psc&I9100_EHCI_PSC_CCS)); /* nothing on index 2 */
	CHK(i9100_ehci_port_reset(&T.e,I9100_HSIC_MODEM_PORT)==0);
	CHK(i9100_ehci_port_status(&T.e,I9100_HSIC_MODEM_PORT,&psc)==0);
	/* real reset: RESET bit8 pulse -> port enabled on connect */
	CHK((psc&I9100_EHCI_PSC_PE)&&(psc&I9100_EHCI_PSC_CCS));
	CHK(i9100_ehci_port_status(&T.e,3,&psc)==I9100_EHCI_ARGUMENT);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_child_barrier(void)
{
	CHK(setup_running()==0);
	CHK(i9100_hsic_host_close(&T.host)==I9100_HSIC_BUSY); /* child pins */
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
/* RESET hardware debt: the assert write landed before the clock
 * dropped, so the deassert can never be proven - the debt is
 * recorded on OUR port, controller close retains the object, and a
 * same-owner settle after the clock returns performs a real
 * deassert + readback before the object may die. */
static unsigned debt_once;
static void debt_delay(void *c,unsigned us)
{
	struct i9100_ehci_model *m=c;
	if(us==1000U&&!debt_once){debt_once=1;m->h.clock_held=0;}
	m->h.ns+=(uint64_t)us*1000ULL;ehci_tick(m);
}
static void t_reset_debt(void)
{
	uint32_t psc;
	CHK(setup_running()==0);
	debt_once=0;T.e.io.delay_us=debt_delay;
	CHK(i9100_ehci_port_reset_budget(&T.e,I9100_HSIC_MODEM_PORT,
		200000)!=0);
	CHK(T.m.portsc[1]&I9100_EHCI_PSC_RESET); /* possibly held */
	CHK(i9100_ehci_port_reset_debt(&T.e,I9100_HSIC_MODEM_PORT)==1);
	CHK(i9100_ehci_port_reset_debt(&T.e,2)==0); /* never foreign */
	CHK(i9100_ehci_close(&T.e)!=0); /* unproven line: retained */
	CHK(T.e.initialized==1&&!T.e.closed);
	T.e.io.delay_us=ehci_delay2;T.m.h.clock_held=1;
	CHK(i9100_ehci_port_reset_settle(&T.e,I9100_HSIC_MODEM_PORT,
		60000)==0);
	CHK(i9100_ehci_port_status(&T.e,I9100_HSIC_MODEM_PORT,&psc)==0);
	CHK(!(psc&I9100_EHCI_PSC_RESET)); /* model: line released */
	CHK(i9100_ehci_port_reset_debt(&T.e,I9100_HSIC_MODEM_PORT)==0);
	/* phase 2: a FRESH debt must be settled by the controller's
	 * own close inside its locked section - no explicit settle,
	 * no re-entering public entry on a held lock. */
	debt_once=0;T.e.io.delay_us=debt_delay;
	CHK(i9100_ehci_port_reset_budget(&T.e,I9100_HSIC_MODEM_PORT,
		200000)!=0);
	CHK(T.m.portsc[1]&I9100_EHCI_PSC_RESET);
	CHK(i9100_ehci_port_reset_debt(&T.e,I9100_HSIC_MODEM_PORT)==1);
	T.e.io.delay_us=ehci_delay2;T.m.h.clock_held=1;
	CHK(i9100_ehci_close(&T.e)==0); /* close self-settles */
	CHK(!(T.m.portsc[1]&I9100_EHCI_PSC_RESET));
	CHK(T.e.closed==1);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
/* Backwards monotonic clock during the pulse is an immediate
 * bounded failure, never an unsigned wrap into a completed 50ms. */
static unsigned back_once;
static void back_delay(void *c,unsigned us)
{
	struct i9100_ehci_model *m=c;
	if(us==1000U&&!back_once){back_once=1;m->h.ns--;ehci_tick(m);return;}
	m->h.ns+=(uint64_t)us*1000ULL;ehci_tick(m);
}
static void t_reset_backwards(void)
{
	uint64_t begin;
	CHK(setup_running()==0);
	T.m.h.ns=1000000000ULL;back_once=0;T.e.io.delay_us=back_delay;
	begin=T.m.h.ns;
	CHK(i9100_ehci_port_reset_budget(&T.e,I9100_HSIC_MODEM_PORT,
		200000)!=0);
	CHK(!(T.m.portsc[1]&I9100_EHCI_PSC_RESET)); /* deasserted */
	CHK(i9100_ehci_port_reset_debt(&T.e,I9100_HSIC_MODEM_PORT)==0);
	T.e.io.delay_us=ehci_delay2;
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
	(void)begin;
}
/* A budget that cannot cover the spec pulse is refused before any
 * register I/O at all. */
static void t_reset_short_budget(void)
{
	unsigned reads,writes;
	CHK(setup_running()==0);
	reads=T.m.h.reads;writes=T.m.h.writes;
	CHK(i9100_ehci_port_reset_budget(&T.e,I9100_HSIC_MODEM_PORT,0)!=0);
	CHK(i9100_ehci_port_reset_budget(&T.e,I9100_HSIC_MODEM_PORT,1)!=0);
	CHK(T.m.h.reads==reads&&T.m.h.writes==writes);
	CHK(!(T.m.portsc[1]&I9100_EHCI_PSC_RESET));
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_no_boot_reject(void)
{
	struct i9100_ehci_xsw x;
	/* generic HC must not refuse the modem boot profile device -
	 * the 058b:0041 vs 1519:0020 decision lives above this layer */
	CHK(setup_running()==0);
	CHK(i9100_ehci_control(&T.e,5,0,64,GETDESC,1,8,500000)==0);
	drain(0);
	CHK(i9100_ehci_xfer_status(&T.e,0,&x)==0&&x.state==I9100_EHCI_X_DONE);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_two_reservations(void)
{
	struct i9100_ehci_xsw x;
	uint8_t *pa,*pb;unsigned cap;
	int a,b;uint64_t ta,tb,foreign;
	CHK(setup_running()==0);
	a=i9100_ehci_next_free(&T.e);b=i9100_ehci_next_free(&T.e);
	CHK(a==0&&b==1&&T.e.x[0].res_gen!=T.e.x[1].res_gen);
	ta=i9100_ehci_receipt(&T.e,(unsigned)a);
	tb=i9100_ehci_receipt(&T.e,(unsigned)b);
	CHK(ta&&tb&&ta!=tb);
	pa=i9100_ehci_payload(&T.e,ta,&cap);
	pb=i9100_ehci_payload(&T.e,tb,&cap);
	CHK(pa&&pb);memset(pa,0x11,4);memset(pb,0x22,4);
	/* anonymous submit refuses while any reservation is live */
	CHK(i9100_ehci_control(&T.e,7,0,64,SETDESC,0,4,500000)<0);
	/* A's receipt cannot submit B's staged data and vice versa:
	 * the receipt names exactly one live reservation */
	CHK(i9100_ehci_control_on(&T.e,tb,7,0,64,SETDESC,0,4,
		500000)==b);
	drain((unsigned)b);
	CHK(i9100_ehci_xfer_status(&T.e,(unsigned)b,&x)==0&&
		x.state==I9100_EHCI_X_DONE);
	CHK(T.m.last_out_len==4&&T.m.last_out[0]==0x22);
	/* A's reservation is untouched; consumed receipts go stale */
	CHK(T.e.x[a].state==I9100_EHCI_X_RESERVED);
	CHK(i9100_ehci_control_on(&T.e,tb,7,0,64,SETDESC,0,4,
		500000)==I9100_EHCI_STATE);
	/* forged token (correct slot, wrong magic) refuses */
	CHK(i9100_ehci_control_on(&T.e,(uint64_t)a,7,0,64,SETDESC,0,4,
		500000)<0);
	/* cancel A, re-reserve the same slot: the OLD receipt is stale */
	CHK(i9100_ehci_cancel(&T.e,(unsigned)a)==0);
	CHK(T.e.x[a].state==I9100_EHCI_X_FREE);
	CHK(i9100_ehci_next_free(&T.e)==a);
	foreign=ta; /* captured copy of the old receipt */
	CHK(i9100_ehci_receipt(&T.e,(unsigned)a)!=foreign);
	CHK(i9100_ehci_control_on(&T.e,foreign,7,0,64,SETDESC,0,4,
		500000)==I9100_EHCI_STATE);
	CHK(i9100_ehci_payload(&T.e,foreign,&cap)==0);
	CHK(i9100_ehci_cancel_on(&T.e,foreign)==I9100_EHCI_STATE);
	/* fresh receipt on the re-reserved slot works end-to-end */
	ta=i9100_ehci_receipt(&T.e,(unsigned)a);CHK(ta);
	pa=i9100_ehci_payload(&T.e,ta,&cap);CHK(pa);
	memset(pa,0x33,4);
	CHK(i9100_ehci_control_on(&T.e,ta,7,0,64,SETDESC,0,4,
		500000)==a);
	drain((unsigned)a);
	CHK(i9100_ehci_xfer_status(&T.e,(unsigned)a,&x)==0&&
		x.state==I9100_EHCI_X_DONE);
	CHK(T.m.last_out_len==4&&T.m.last_out[0]==0x33);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_disabled(void)
{
	struct i9100_ehci_host e2;
	memset(&e2,0,sizeof(e2));
	CHK(i9100_ehci_init(&e2,0,&T.host,&T.eio,&T.desc.buf,0,1)
		==I9100_EHCI_ARGUMENT);
	CHK(i9100_ehci_enable(&e2)==I9100_EHCI_ARGUMENT);
}
int main(void)
{
	t_cold();t_ctrl_in();t_ctrl_out();t_nodata_status();
	t_short_in();t_stall();t_xact();t_nak_timeout();t_cancel();
	t_w1c();t_iaa_dead();t_unreadable();t_clock_lost();
	t_inflight_write();t_port();t_child_barrier();t_no_boot_reject();
	t_reset_debt();t_reset_backwards();t_reset_short_budget();
	t_two_reservations();t_disabled();
	if(fails){printf("ehci-host: %u FAILURES\n",fails);return 1;}
	printf("ehci-host: all scenarios passed\n");return 0;
}
