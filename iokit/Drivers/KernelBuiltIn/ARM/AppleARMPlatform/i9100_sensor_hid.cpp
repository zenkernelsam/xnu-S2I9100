/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_sensor_hid.h"

static void sh_live_le32(uint8_t *p,uint32_t n)
{
 p[0]=(uint8_t)(n&0xFFU);
 p[1]=(uint8_t)((n>>8U)&0xFFU);
 p[2]=(uint8_t)((n>>16U)&0xFFU);
 p[3]=(uint8_t)((n>>24U)&0xFFU);
}
static void sh_live_le64(uint8_t *p,uint64_t n)
{
 sh_live_le32(p,(uint32_t)n);
 sh_live_le32(p+4,(uint32_t)(n>>32U));
}
static void sh_live_zero(void *dst,uint32_t bytes)
{
 uint8_t *p=(uint8_t *)dst;
 for(uint32_t i=0U;i<bytes;i++)p[i]=0U;
}

int i9100_sensor_hid_live_pack_packet(uint32_t kind,
 const i9100_vec3_q16_t *vec_q16,
 uint64_t absolute_ticks,
 uint64_t sender,
 struct i9100_sensor_hid_packet *out)
{
 static const uint32_t k_event_types[3]={13U,20U,21U};
 if(!vec_q16||!out||!absolute_ticks||!sender||kind<1U||kind>3U)return I9100_SH_ARGUMENT;
 sh_live_zero(out->bytes,(uint32_t)sizeof(out->bytes));
 sh_live_le64(out->bytes,absolute_ticks);
 sh_live_le32(out->bytes+12U,1U);
 sh_live_le32(out->bytes+16U,44U);
 sh_live_le32(out->bytes+20U,k_event_types[kind-1U]);
 sh_live_le64(out->bytes+40U,sender);
 sh_live_le32(out->bytes+48U,(uint32_t)vec_q16->x);
 sh_live_le32(out->bytes+52U,(uint32_t)vec_q16->y);
 sh_live_le32(out->bytes+56U,(uint32_t)vec_q16->z);
 return 0;
}

int i9100_sensor_hid_live_init(struct i9100_sensor_hid_live_state *st,
 const struct i9100_sensor_hid_live_ops *ops,
 uint32_t mask)
{
 i9100_k3dh_config_t k3dh_cfg;
 uint8_t id=0U;
 uint8_t asa[3]={128U,128U,128U};
 if(!st||!ops||!ops->read_regs||!ops->write_reg||!ops->now_ns||!mask||(mask&~7U))return I9100_SH_ARGUMENT;
 sh_live_zero(st,(uint32_t)sizeof(*st));
 st->ops=*ops;
 st->mask=mask;
 st->heading_deg_x10=-1;

 i9100_k3dh_default_config(&k3dh_cfg);
 (void)i9100_k3dh_init(&st->k3dh,&k3dh_cfg);
 i9100_k3g_default_config(&st->k3g);

 /* Synthetic idle fallbacks used only on transient I2C NACK before first good frame */
 st->last_q16[0].x=0;st->last_q16[0].y=-I9100_Q16_ONE;st->last_q16[0].z=0;
 st->last_q16[1].x=0;st->last_q16[1].y=0;st->last_q16[1].z=0;
 st->last_q16[2].x=0;st->last_q16[2].y=0;st->last_q16[2].z=0;
 st->orientation=I9100_ORIENT_PORTRAIT;

 if((mask&1U)!=0U){
  id=0U;
  if(ops->read_regs(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3DH_I2C_ADDR,0x0FU,&id,1U)&&id==I9100_K3DH_WHO_AM_I){
   /* K3DH: 50Hz normal mode XYZ enable (0x47), BDU + 12-bit HR +/-2g (0x88) */
   if(ops->write_reg(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3DH_I2C_ADDR,0x23U,0x88U)&&
      ops->write_reg(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3DH_I2C_ADDR,0x20U,0x47U)){
    st->live_hw_mask|=1U;
   }
  }
 }
 if((mask&2U)!=0U){
  id=0U;
  if(ops->read_regs(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3G_I2C_ADDR,0x0FU,&id,1U)&&id==I9100_K3G_WHO_AM_I){
   /* K3G: 100Hz normal mode XYZ enable (0x0F), BDU 250dps (0x80) */
   if(ops->write_reg(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3G_I2C_ADDR,0x23U,0x80U)&&
      ops->write_reg(ops->cookie,I9100_SH_BUS_I2C1,I9100_K3G_I2C_ADDR,0x20U,0x0FU)){
    st->live_hw_mask|=2U;
   }
  }
 }
 if((mask&4U)!=0U){
  id=0U;
  if(ops->read_regs(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x00U,&id,1U)&&id==I9100_AK8975_WHO_AM_I){
   /* Read factory ASA Fuse ROM (0x10..0x12), then trigger first single-shot measurement */
   (void)ops->write_reg(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x00U);
   if(ops->write_reg(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x0FU)){
    uint8_t fuse[3]={0U,0U,0U};
    if(ops->read_regs(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x10U,fuse,3U)){
     if(fuse[0]!=0U&&fuse[0]!=0xFFU)asa[0]=fuse[0];
     if(fuse[1]!=0U&&fuse[1]!=0xFFU)asa[1]=fuse[1];
     if(fuse[2]!=0U&&fuse[2]!=0xFFU)asa[2]=fuse[2];
    }
    (void)ops->write_reg(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x00U);
   }
   st->live_hw_mask|=4U;
   if(ops->write_reg(ops->cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x01U)){
    st->ak8975_converting=1U;
   }
  }
 }
 i9100_ak8975_default_config(&st->ak8975,asa[0],asa[1],asa[2]);
 st->initialized=1U;
 return 0;
}

void i9100_sensor_hid_live_shutdown(struct i9100_sensor_hid_live_state *st)
{
 if(!st||!st->initialized)return;
 if((st->live_hw_mask&1U)!=0U){
  (void)st->ops.write_reg(st->ops.cookie,I9100_SH_BUS_I2C1,I9100_K3DH_I2C_ADDR,0x20U,0x00U);
 }
 if((st->live_hw_mask&2U)!=0U){
  (void)st->ops.write_reg(st->ops.cookie,I9100_SH_BUS_I2C1,I9100_K3G_I2C_ADDR,0x20U,0x00U);
 }
 if((st->live_hw_mask&4U)!=0U){
  (void)st->ops.write_reg(st->ops.cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x00U);
 }
 st->ak8975_converting=0U;
 st->initialized=0U;
}

int i9100_sensor_hid_live_poll(struct i9100_sensor_hid_live_state *st,
 uint64_t absolute_ticks,
 const uint64_t sender[3],
 struct i9100_sensor_hid_record out_records[3],
 uint32_t *out_count)
{
 uint32_t produced=0U;
 uint64_t sample_ns;
 if(!st||!st->initialized||!absolute_ticks||!sender||!out_records||!out_count)return I9100_SH_ARGUMENT;
 *out_count=0U;
 sample_ns=st->ops.now_ns(st->ops.cookie);
 st->tick_count++;

 if((st->mask&1U)!=0U){
  uint8_t raw6[6]={0U,0U,0U,0U,0U,0U};
  i9100_vec3_q16_t out_g;
  i9100_orientation_t orient=st->orientation;
  if(st->ops.read_regs(st->ops.cookie,I9100_SH_BUS_I2C1,I9100_K3DH_I2C_ADDR,0xA8U,raw6,6U)&&
     i9100_k3dh_process_sample(&st->k3dh,raw6,&out_g,&orient)==I9100_SENSOR_OK){
   st->last_q16[0]=out_g;
   st->orientation=orient;
   st->valid_mask|=1U;
  }else{
   st->nack_count[0]++;
   st->fallback_count[0]++;
  }
  st->seq[0]++;
  if(i9100_sensor_hid_live_pack_packet(I9100_SENSOR_K3DH,&st->last_q16[0],absolute_ticks,sender[0],&out_records[produced].packet)==0){
   out_records[produced].kind=I9100_SENSOR_K3DH;
   out_records[produced].sequence=st->seq[0];
   out_records[produced].sample_ns=sample_ns;
   out_records[produced].absolute_ticks=absolute_ticks;
   produced++;
  }
 }

 if((st->mask&2U)!=0U){
  uint8_t raw6[6]={0U,0U,0U,0U,0U,0U};
  i9100_k3g_sample_t gsample;
  if(st->ops.read_regs(st->ops.cookie,I9100_SH_BUS_I2C1,I9100_K3G_I2C_ADDR,0xA8U,raw6,6U)&&
     i9100_k3g_process_sample(&st->k3g,raw6,&gsample)==I9100_SENSOR_OK){
   st->last_q16[1]=gsample.rads_q16;
   st->valid_mask|=2U;
  }else{
   st->nack_count[1]++;
   st->fallback_count[1]++;
  }
  st->seq[1]++;
  if(i9100_sensor_hid_live_pack_packet(I9100_SENSOR_K3G,&st->last_q16[1],absolute_ticks,sender[1],&out_records[produced].packet)==0){
   out_records[produced].kind=I9100_SENSOR_K3G;
   out_records[produced].sequence=st->seq[1];
   out_records[produced].sample_ns=sample_ns;
   out_records[produced].absolute_ticks=absolute_ticks;
   produced++;
  }
 }

 if((st->mask&4U)!=0U){
  uint8_t frame8[8]={0U,0U,0U,0U,0U,0U,0U,0U};
  i9100_ak8975_sample_t msample;
  if(st->ak8975_converting&&
     st->ops.read_regs(st->ops.cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x02U,frame8,8U)&&
     i9100_ak8975_decode_frame(&st->ak8975,frame8,&msample)==I9100_SENSOR_OK){
   st->last_q16[2]=msample.ut_q16;
   st->heading_deg_x10=i9100_ak8975_heading_deg_x10(msample.ut_q16.x,msample.ut_q16.y);
   st->valid_mask|=4U;
   st->ak8975_converting=0U;
  }else{
   st->nack_count[2]++;
   st->fallback_count[2]++;
   st->ak8975_converting=0U;
  }
  if(st->ops.write_reg(st->ops.cookie,I9100_SH_BUS_I2C7,I9100_AK8975_I2C_ADDR,0x0AU,0x01U)){
   st->ak8975_converting=1U;
  }
  st->seq[2]++;
  if(i9100_sensor_hid_live_pack_packet(I9100_SENSOR_AK8975,&st->last_q16[2],absolute_ticks,sender[2],&out_records[produced].packet)==0){
   out_records[produced].kind=I9100_SENSOR_AK8975;
   out_records[produced].sequence=st->seq[2];
   out_records[produced].sample_ns=sample_ns;
   out_records[produced].absolute_ticks=absolute_ticks;
   produced++;
  }
 }

 *out_count=produced;
 return 0;
}

#ifndef I9100_SENSOR_HID_LIVE_STANDALONE
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <machine/machine_routines.h>
#include <string.h>
#undef nanoseconds_to_absolutetime
extern "C" void nanoseconds_to_absolutetime(uint64_t,uint64_t *);
enum {SH_START=1,SH_STOP,SH_RECOVER,SH_READ,SH_STATUS,SH_DETACH,SH_GET,SH_PUT,SH_BIND,SH_HOLD_GET,SH_HOLD_PUT,SH_CAPACITY=16};
#ifdef KERNEL
extern "C" volatile uint32_t i9100_display_vsync_power_diag[16];
#define I9100_SENSOR_HID_POLL_MAX_US 200000U
#define I9100_SENSOR_HID_SLEEP_US    500000U
static bool sensor_hid_display_sleeping(void)
{
 uint32_t calls=i9100_display_vsync_power_diag[2];
 uint32_t state=i9100_display_vsync_power_diag[3];
 uint32_t paused=i9100_display_vsync_power_diag[5];
 return paused!=0U||(calls!=0U&&state==0U);
}

/* Exynos4210 GPIO1 (0x11400000) open-drain bit-bang I2C1 (GPD1[2:3]) & I2C7 (GPD0[2:3]) */
struct sh_bb_bus { volatile uint8_t *gpio; uint32_t bank_off; uint32_t sda_pin; uint32_t scl_pin; };
struct sh_bb_ctx { IOMemoryDescriptor *desc; IOMemoryMap *map; struct sh_bb_bus i2c1; struct sh_bb_bus i2c7; };
static inline uint32_t sh_mmio_r32(volatile uint8_t *b,uint32_t off){return *(volatile uint32_t *)(b+off);}
static inline void sh_mmio_w32(volatile uint8_t *b,uint32_t off,uint32_t v){*(volatile uint32_t *)(b+off)=v;}
static void sh_bb_rel(const struct sh_bb_bus *b,uint32_t pin){
 uint32_t sh=pin<<2U;
 sh_mmio_w32(b->gpio,b->bank_off,sh_mmio_r32(b->gpio,b->bank_off)&~(0xFU<<sh));
}
static void sh_bb_low(const struct sh_bb_bus *b,uint32_t pin){
 uint32_t sh=pin<<2U;
 sh_mmio_w32(b->gpio,b->bank_off+4U,sh_mmio_r32(b->gpio,b->bank_off+4U)&~(1U<<pin));
 sh_mmio_w32(b->gpio,b->bank_off,(sh_mmio_r32(b->gpio,b->bank_off)&~(0xFU<<sh))|(1U<<sh));
}
static int sh_bb_scl_hi(const struct sh_bb_bus *b){
 sh_bb_rel(b,b->scl_pin);
 for(uint32_t t=0U;t<250U;t++){if(sh_mmio_r32(b->gpio,b->bank_off+4U)&(1U<<b->scl_pin))return 1;IODelay(2);}
 return 0;
}
static int sh_bb_start(const struct sh_bb_bus *b){
 sh_bb_rel(b,b->sda_pin);if(!sh_bb_scl_hi(b))return 0;IODelay(4);
 sh_bb_low(b,b->sda_pin);IODelay(4);sh_bb_low(b,b->scl_pin);IODelay(4);return 1;
}
static void sh_bb_stop(const struct sh_bb_bus *b){
 sh_bb_low(b,b->sda_pin);IODelay(4);(void)sh_bb_scl_hi(b);IODelay(4);sh_bb_rel(b,b->sda_pin);IODelay(4);
}
static int sh_bb_tx(const struct sh_bb_bus *b,uint8_t byte){
 for(uint32_t i=0U;i<8U;i++){
  if(byte&0x80U)sh_bb_rel(b,b->sda_pin);else sh_bb_low(b,b->sda_pin);
  IODelay(4);if(!sh_bb_scl_hi(b))return 0;IODelay(4);sh_bb_low(b,b->scl_pin);byte=(uint8_t)(byte<<1U);
 }
 sh_bb_rel(b,b->sda_pin);IODelay(4);if(!sh_bb_scl_hi(b))return 0;
 int ack=!(sh_mmio_r32(b->gpio,b->bank_off+4U)&(1U<<b->sda_pin));
 sh_bb_low(b,b->scl_pin);IODelay(4);return ack;
}
static int sh_bb_rx(const struct sh_bb_bus *b,uint8_t *out,int last){
 uint8_t v=0U;sh_bb_rel(b,b->sda_pin);
 for(uint32_t i=0U;i<8U;i++){
  IODelay(4);if(!sh_bb_scl_hi(b))return 0;
  v=(uint8_t)((v<<1U)|((sh_mmio_r32(b->gpio,b->bank_off+4U)>>b->sda_pin)&1U));
  sh_bb_low(b,b->scl_pin);IODelay(4);
 }
 if(last)sh_bb_rel(b,b->sda_pin);else sh_bb_low(b,b->sda_pin);
 IODelay(4);if(!sh_bb_scl_hi(b))return 0;sh_bb_low(b,b->scl_pin);sh_bb_rel(b,b->sda_pin);
 *out=v;return 1;
}
static int sh_kernel_read_regs(void *cookie,uint32_t bus,uint8_t addr,uint8_t reg,uint8_t *buf,uint32_t len){
 struct sh_bb_ctx *c=(struct sh_bb_ctx *)cookie;
 const struct sh_bb_bus *b=(bus==I9100_SH_BUS_I2C7)?&c->i2c7:&c->i2c1;
 uint32_t s_con=sh_mmio_r32(b->gpio,b->bank_off),s_dat=sh_mmio_r32(b->gpio,b->bank_off+4U),s_pud=sh_mmio_r32(b->gpio,b->bank_off+8U);
 uint32_t pmask=(3U<<(b->sda_pin<<1U))|(3U<<(b->scl_pin<<1U));
 sh_bb_rel(b,b->sda_pin);sh_bb_rel(b,b->scl_pin);sh_mmio_w32(b->gpio,b->bank_off+8U,(s_pud&~pmask)|pmask);
 int ok=sh_bb_start(b)&&sh_bb_tx(b,(uint8_t)(addr<<1U))&&sh_bb_tx(b,reg)&&sh_bb_start(b)&&sh_bb_tx(b,(uint8_t)((addr<<1U)|1U));
 for(uint32_t i=0U;ok&&i<len;i++)ok=sh_bb_rx(b,buf+i,(i+1U==len));
 sh_bb_stop(b);
 uint32_t dmask=(1U<<b->sda_pin)|(1U<<b->scl_pin),cmask=(0xFU<<(b->sda_pin<<2U))|(0xFU<<(b->scl_pin<<2U));
 sh_mmio_w32(b->gpio,b->bank_off+4U,(sh_mmio_r32(b->gpio,b->bank_off+4U)&~dmask)|(s_dat&dmask));
 sh_mmio_w32(b->gpio,b->bank_off+8U,(sh_mmio_r32(b->gpio,b->bank_off+8U)&~pmask)|(s_pud&pmask));
 sh_mmio_w32(b->gpio,b->bank_off,(sh_mmio_r32(b->gpio,b->bank_off)&~cmask)|(s_con&cmask));
 return ok;
}
static int sh_kernel_write_reg(void *cookie,uint32_t bus,uint8_t addr,uint8_t reg,uint8_t val){
 struct sh_bb_ctx *c=(struct sh_bb_ctx *)cookie;
 const struct sh_bb_bus *b=(bus==I9100_SH_BUS_I2C7)?&c->i2c7:&c->i2c1;
 uint32_t s_con=sh_mmio_r32(b->gpio,b->bank_off),s_dat=sh_mmio_r32(b->gpio,b->bank_off+4U),s_pud=sh_mmio_r32(b->gpio,b->bank_off+8U);
 uint32_t pmask=(3U<<(b->sda_pin<<1U))|(3U<<(b->scl_pin<<1U));
 sh_bb_rel(b,b->sda_pin);sh_bb_rel(b,b->scl_pin);sh_mmio_w32(b->gpio,b->bank_off+8U,(s_pud&~pmask)|pmask);
 int ok=sh_bb_start(b)&&sh_bb_tx(b,(uint8_t)(addr<<1U))&&sh_bb_tx(b,reg)&&sh_bb_tx(b,val);
 sh_bb_stop(b);
 uint32_t dmask=(1U<<b->sda_pin)|(1U<<b->scl_pin),cmask=(0xFU<<(b->sda_pin<<2U))|(0xFU<<(b->scl_pin<<2U));
 sh_mmio_w32(b->gpio,b->bank_off+4U,(sh_mmio_r32(b->gpio,b->bank_off+4U)&~dmask)|(s_dat&dmask));
 sh_mmio_w32(b->gpio,b->bank_off+8U,(sh_mmio_r32(b->gpio,b->bank_off+8U)&~pmask)|(s_pud&pmask));
 sh_mmio_w32(b->gpio,b->bank_off,(sh_mmio_r32(b->gpio,b->bank_off)&~cmask)|(s_con&cmask));
 return ok;
}
static uint64_t sh_kernel_now_ns(void *){clock_sec_t s=0;clock_usec_t u=0;clock_get_system_microtime(&s,&u);return (uint64_t)s*1000000000ULL+(uint64_t)u*1000ULL;}
#else
#define I9100_SENSOR_HID_POLL_MAX_US 20000U
#endif
struct sensor_hid_state {
 IOWorkLoop *loop;IOTimerEventSource *timer;i9100_sensor_worker *worker;
 i9100_sensor_consumer_lease lease;i9100_sensor_hid_profile profile;
 i9100_sensor_hid_record queue[3][SH_CAPACITY];uint32_t head[3],count[3],added;
 struct i9100_sensor_hid_status status;
 i9100_sensor_hid_consumer *consumers[3];uint32_t generations[3];
 i9100_sensor_hid_hold *service_hold;uint32_t service_generation;
 uint32_t live_mode;
 struct i9100_sensor_hid_live_state live;
#ifdef KERNEL
 struct sh_bb_ctx kernel_bb;
#endif
};
struct i9100_sensor_hid : public OSObject {
 OSDeclareDefaultStructors(i9100_sensor_hid)
public:
 sensor_hid_state s;
 bool initialize(){memset(&s,0,sizeof(s));return OSObject::init();}
 virtual void free();
};
OSDefineMetaClassAndStructors(i9100_sensor_hid,OSObject)
static void inc(uint64_t *n){if(*n!=~(uint64_t)0)(*n)++;}
static bool outside(const void *object,size_t bytes,const void *p,size_t length)
{uintptr_t a=(uintptr_t)object,b=(uintptr_t)p;return object&&p&&a<=~(uintptr_t)0-bytes&&b<=~(uintptr_t)0-length&&!(a+bytes>b&&b+length>a);}
static int native_ticks(void *,uint64_t ns,uint64_t *out)
{if(!ns||!out)return I9100_SH_CLOCK;nanoseconds_to_absolutetime(ns,out);return *out?0:I9100_SH_CLOCK;}
void i9100_sensor_hid_native_clock(struct i9100_sensor_hid_clock *out)
{if(out){out->cookie=0;out->absolute_ticks=native_ticks;}}
static void sources_off(i9100_sensor_hid *p)
{p->s.status.running=0;if(p->s.timer){p->s.timer->disable();p->s.timer->cancelTimeout();}}
static int halt(i9100_sensor_hid *p,int recover)
{
 sources_off(p);p->s.status.closing=1;
 if(p->s.live_mode){i9100_sensor_hid_live_shutdown(&p->s.live);}
 if(p->s.lease.owned){int e=i9100_sensor_worker_consumer_stop(&p->s.lease,recover);
  if(e){p->s.status.cleanup_error=e;p->s.status.fault=1;if(!p->s.status.error)p->s.status.error=e;return e;}
  e=i9100_sensor_worker_consumer_put(&p->s.lease);if(e){p->s.status.cleanup_error=e;p->s.status.fault=1;if(!p->s.status.error)p->s.status.error=e;return e;}}
 p->s.status.ready=0;p->s.status.closed=1;p->s.status.worker_owned=0;p->s.status.cleanup_error=0;return 0;
}
static void fault(i9100_sensor_hid *p,int e)
{p->s.status.fault=1;if(!p->s.status.error)p->s.status.error=e;(void)halt(p,0);}
static void discard(i9100_sensor_hid *p,unsigned n)
{for(unsigned i=0;i<n;i++)inc(&p->s.status.discarded);}
static void process(i9100_sensor_hid *p)
{
 if(!p->s.status.running||p->s.status.fault||p->s.status.closing)return;
 inc(&p->s.status.timer_ticks);
#ifdef KERNEL
 if(sensor_hid_display_sleeping()){
  if(p->s.timer->setTimeoutUS(I9100_SENSOR_HID_SLEEP_US)!=kIOReturnSuccess)fault(p,I9100_SH_FAULT);
  return;
 }
#endif
 if(p->s.live_mode){
  uint64_t now_ns=p->s.live.ops.now_ns(p->s.live.ops.cookie);
  uint64_t ticks=0;
  int e=p->s.profile.clock.absolute_ticks(p->s.profile.clock.cookie,now_ns,&ticks);
  if(e||!ticks){fault(p,I9100_SH_CLOCK);return;}
  i9100_sensor_hid_record recs[3];uint32_t produced=0;
  e=i9100_sensor_hid_live_poll(&p->s.live,ticks,p->s.profile.sender,recs,&produced);
  if(e){fault(p,e);return;}
  for(uint32_t n=0U;n<produced;n++){
   uint32_t slot=recs[n].kind-1U;
   if(slot>=3U)continue;
   if(p->s.count[slot]==SH_CAPACITY){p->s.head[slot]=(p->s.head[slot]+1U)&(SH_CAPACITY-1U);p->s.count[slot]--;inc(&p->s.status.dropped);}
   p->s.queue[slot][(p->s.head[slot]+p->s.count[slot])&(SH_CAPACITY-1U)]=recs[n];p->s.count[slot]++;
   p->s.status.last_sequence[slot]=recs[n].sequence;p->s.status.last_ns[slot]=recs[n].sample_ns;
   p->s.status.last_ticks[slot]=recs[n].absolute_ticks;inc(&p->s.status.produced);
  }
  if(p->s.timer->setTimeoutUS(p->s.profile.poll_us)!=kIOReturnSuccess)fault(p,I9100_SH_FAULT);
  return;
 }

 struct i9100_sensor_worker_status state={};int e=i9100_sensor_worker_status(p->s.worker,&state);
 if(e){fault(p,e);return;}
 if(state.fault||!state.ready||!state.running||state.mask!=p->s.status.mask||!state.consumer_owned){fault(p,state.error?state.error:I9100_SH_OWNER);return;}
 if(state.consumer_generation!=p->s.lease.generation){fault(p,I9100_SH_OWNER);return;}
 i9100_sensor_sample samples[32];uint32_t received=0;
 e=i9100_sensor_worker_consumer_read(&p->s.lease,samples,32,&received);if(e){fault(p,e);return;}
 for(unsigned n=0;n<received;n++){
  const auto &sample=samples[n];unsigned slot=sample.kind-1U;
  if(slot>=3U||!(p->s.status.mask&(1U<<slot))||sample.sequence<=p->s.status.last_sequence[slot]||
     sample.timestamp_ns<=p->s.status.last_ns[slot]){discard(p,received-n);fault(p,I9100_SH_OWNER);return;}
  i9100_sensor_hid_record r={};r.kind=sample.kind;r.sequence=sample.sequence;r.sample_ns=sample.timestamp_ns;
  e=p->s.profile.clock.absolute_ticks(p->s.profile.clock.cookie,sample.timestamp_ns,&r.absolute_ticks);
  if(e||!r.absolute_ticks||r.absolute_ticks<=p->s.status.last_ticks[slot]){discard(p,received-n);fault(p,I9100_SH_CLOCK);return;}
  e=i9100_sensor_hid_encode(&sample,r.absolute_ticks,p->s.profile.sender[slot],&r.packet);
  if(e){discard(p,received-n);fault(p,e);return;}
  if(p->s.count[slot]==SH_CAPACITY){p->s.head[slot]=(p->s.head[slot]+1U)%SH_CAPACITY;p->s.count[slot]--;inc(&p->s.status.dropped);}
  p->s.queue[slot][(p->s.head[slot]+p->s.count[slot])%SH_CAPACITY]=r;p->s.count[slot]++;
  p->s.status.last_sequence[slot]=sample.sequence;p->s.status.last_ns[slot]=sample.timestamp_ns;
  p->s.status.last_ticks[slot]=r.absolute_ticks;inc(&p->s.status.produced);
 }
 if(p->s.timer->setTimeoutUS(p->s.profile.poll_us)!=kIOReturnSuccess)fault(p,I9100_SH_FAULT);
}
static void timer_action(OSObject *owner,IOTimerEventSource *){process((i9100_sensor_hid *)owner);}
struct hid_read_request {uint32_t kind,capacity,*received;i9100_sensor_hid_record *records;};
struct hid_bind_request {uint64_t sender;};
struct hid_get_request {uint32_t kind;};
static bool consumer_valid(i9100_sensor_hid *p,i9100_sensor_hid_consumer *l)
{return l&&l->owned&&l->self==(uintptr_t)l&&l->collector==p&&l->kind>=1U&&l->kind<=3U&&
 p->s.consumers[l->kind-1U]==l&&l->generation==p->s.generations[l->kind-1U];}
static bool separate_leases(i9100_sensor_hid *p,const void *out,size_t bytes)
{
 if(p->s.service_hold&&!outside(p->s.service_hold,sizeof(*p->s.service_hold),out,bytes))return false;
 for(unsigned n=0;n<3;n++)if(p->s.consumers[n]&&!outside(p->s.consumers[n],sizeof(*p->s.consumers[n]),out,bytes))return false;
 return true;
}
static IOReturn control(OSObject *owner,void *operation,void *argument,void *consumer,void *)
{
 auto *p=(i9100_sensor_hid *)owner;
 auto *l=(i9100_sensor_hid_consumer *)consumer;
 switch((uintptr_t)operation){
 case SH_START:{
  if(!p->s.status.ready||p->s.status.running||p->s.status.fault||p->s.status.closing||p->s.status.closed)return I9100_SH_BUSY;
  int e=p->s.live_mode?0:i9100_sensor_worker_consumer_start(&p->s.lease);if(e){fault(p,e);return e;}
  p->s.status.running=1;p->s.timer->enable();
  e=p->s.timer->setTimeoutUS(p->s.profile.poll_us);if(e){fault(p,I9100_SH_FAULT);return I9100_SH_FAULT;}return 0;}
 case SH_STOP:return halt(p,0);
 case SH_RECOVER:
  if(!p->s.status.fault&&!p->s.status.closing)return I9100_SH_ARGUMENT;return halt(p,1);
 case SH_READ:{
  auto *r=(hid_read_request *)argument;unsigned slot=r->kind-1U;
  if(!separate_leases(p,r->records,r->capacity*sizeof(*r->records))||!separate_leases(p,r->received,sizeof(*r->received)))return I9100_SH_ARGUMENT;
  if(l){if(!consumer_valid(p,l)||l->kind!=r->kind)return I9100_SH_OWNER;}
  else if(p->s.consumers[slot])return I9100_SH_BUSY;
  uint32_t count=p->s.count[slot]<r->capacity?p->s.count[slot]:r->capacity;
  for(unsigned n=0;n<count;n++)r->records[n]=p->s.queue[slot][(p->s.head[slot]+n)%SH_CAPACITY];
  p->s.head[slot]=(p->s.head[slot]+count)%SH_CAPACITY;p->s.count[slot]-=count;
  for(unsigned n=0;n<count;n++)inc(&p->s.status.consumed);*r->received=count;return 0;}
 case SH_STATUS:{if(!separate_leases(p,argument,sizeof(struct i9100_sensor_hid_status)))return I9100_SH_ARGUMENT;
  auto value=p->s.status;for(unsigned n=0;n<3;n++)value.queued[n]=p->s.count[n];
  value.consumer_mask=0;for(unsigned n=0;n<3;n++)if(p->s.consumers[n])value.consumer_mask|=1U<<n;
  value.worker_owned=p->s.lease.owned;value.service_owned=p->s.service_hold!=0;*(struct i9100_sensor_hid_status *)argument=value;return 0;}
 case SH_GET:{
  uint32_t kind=((hid_get_request *)argument)->kind;
  if(!l||l->owned||l->self||l->collector||l->kind||kind<1U||kind>3U||!outside(p,sizeof(*p),l,sizeof(*l)))return I9100_SH_ARGUMENT;
  unsigned slot=kind-1U;if(p->s.status.closing||p->s.status.closed||p->s.status.running||!(p->s.status.mask&(1U<<slot))||p->s.consumers[slot])return I9100_SH_BUSY;
  if(p->s.generations[slot]==0xffffffffU)return I9100_SH_OWNER;
  l->kind=kind;l->collector=p;l->self=(uintptr_t)l;l->generation=++p->s.generations[slot];l->owned=1;p->s.consumers[slot]=l;p->retain();return 0;}
 case SH_PUT:
  if(!consumer_valid(p,l))return I9100_SH_OWNER;if(p->s.status.running)return I9100_SH_BUSY;
  p->s.consumers[l->kind-1U]=0;l->owned=0;return 0;
 case SH_BIND:
  if(!consumer_valid(p,l))return I9100_SH_OWNER;
  if(p->s.status.running||p->s.status.closing||p->s.status.closed||p->s.status.produced)return I9100_SH_BUSY;
  p->s.profile.sender[l->kind-1U]=((hid_bind_request *)argument)->sender;return 0;
 case SH_HOLD_GET:{
  auto *hold=(i9100_sensor_hid_hold *)argument;
  if(!hold||hold->owned||hold->self||hold->collector||!outside(p,sizeof(*p),hold,sizeof(*hold)))return I9100_SH_ARGUMENT;
  if(p->s.service_hold||!p->s.status.ready||p->s.status.running||p->s.status.closing||p->s.status.closed)return I9100_SH_BUSY;
  if(p->s.service_generation==0xffffffffU)return I9100_SH_OWNER;
  hold->self=(uintptr_t)hold;hold->collector=p;hold->generation=++p->s.service_generation;hold->owned=1;p->s.service_hold=hold;p->retain();return 0;}
 case SH_HOLD_PUT:{
  auto *hold=(i9100_sensor_hid_hold *)argument;
  if(!hold||!hold->owned||hold->self!=(uintptr_t)hold||hold->collector!=p||p->s.service_hold!=hold||hold->generation!=p->s.service_generation)return I9100_SH_OWNER;
  if(p->s.status.running||!p->s.status.closed||p->s.lease.owned)return I9100_SH_BUSY;
  for(unsigned n=0;n<3;n++)if(p->s.consumers[n])return I9100_SH_BUSY;
  p->s.service_hold=0;hold->owned=0;return 0;}
 case SH_DETACH:{
  if(p->s.service_hold)return I9100_SH_BUSY;
  for(unsigned n=0;n<3;n++)if(p->s.consumers[n])return I9100_SH_BUSY;
  int e=halt(p,0);if(e)return e;
  if(p->s.added){e=p->s.loop->removeEventSource(p->s.timer);if(e){p->s.status.cleanup_error=e;return e;}p->s.added=0;}return 0;}
 default:return I9100_SH_ARGUMENT;
 }
}
void i9100_sensor_hid::free()
{
#ifdef KERNEL
 if(s.kernel_bb.map)s.kernel_bb.map->release();if(s.kernel_bb.desc)s.kernel_bb.desc->release();
#endif
 if(s.timer)s.timer->release();if(s.loop)s.loop->release();OSObject::free();}
static int run(i9100_sensor_hid *p,unsigned op,void *arg=0,i9100_sensor_hid_consumer *l=0)
{
 if(!p||!p->s.loop||!p->s.timer||!ml_get_interrupts_enabled())return I9100_SH_ARGUMENT;
 if(p->s.loop->onThread()&&op!=SH_READ&&op!=SH_STATUS)return I9100_SH_BUSY;
 return p->s.loop->runAction(control,p,(void *)(uintptr_t)op,arg,l);
}
int i9100_sensor_hid_create(int enabled,i9100_sensor_worker *worker,const i9100_sensor_hid_profile *profile,i9100_sensor_hid **out)
{
 if(!out)return I9100_SH_ARGUMENT;if(*out)return I9100_SH_BUSY;if(enabled!=1)return I9100_SH_DISABLED;
 if(!worker||!profile||!profile->clock.absolute_ticks||!ml_get_interrupts_enabled()||profile->poll_us<1000U||profile->poll_us>I9100_SENSOR_HID_POLL_MAX_US)return I9100_SH_ARGUMENT;
 struct i9100_sensor_worker_status state={};int e=i9100_sensor_worker_status(worker,&state);if(e)return e;
 if(!state.ready||state.running||state.closed||state.fault||state.consumer_owned)return I9100_SH_BUSY;
 for(unsigned n=0;n<3;n++)if((state.mask&(1U<<n))&&!profile->sender[n])return I9100_SH_ARGUMENT;
 auto *p=new i9100_sensor_hid;if(!p)return I9100_SH_FAULT;
 if(!p->initialize()){p->release();return I9100_SH_FAULT;}p->s.worker=worker;p->s.profile=*profile;p->s.status.mask=state.mask;
 p->s.loop=IOWorkLoop::workLoop();if(!p->s.loop){p->release();return I9100_SH_FAULT;}
 p->s.timer=IOTimerEventSource::timerEventSource(p,timer_action);if(!p->s.timer){p->release();return I9100_SH_FAULT;}
 p->s.timer->disable();e=p->s.loop->addEventSource(p->s.timer);if(!e)p->s.added=1;
 if(!e)e=i9100_sensor_worker_consumer_get(worker,&p->s.lease);
 if(e){int cleanup=p->s.loop->runAction(control,p,(void *)SH_DETACH);
  if(cleanup){p->s.status.error=e;p->s.status.fault=1;p->s.status.cleanup_error=cleanup;*out=p;}else p->release();return e;}
 p->s.status.ready=p->s.status.worker_owned=1;*out=p;return 0;
}
int i9100_sensor_hid_create_live(int enabled,const struct i9100_sensor_hid_live_ops *ops,const struct i9100_sensor_hid_profile *profile,uint32_t mask,struct i9100_sensor_hid **out)
{
 if(!out)return I9100_SH_ARGUMENT;if(*out)return I9100_SH_BUSY;if(enabled!=1)return I9100_SH_DISABLED;
 if(!profile||!profile->clock.absolute_ticks||!mask||(mask&~7U)||!ml_get_interrupts_enabled()||
    profile->poll_us<10000U||profile->poll_us>I9100_SENSOR_HID_POLL_MAX_US)return I9100_SH_ARGUMENT;
 for(uint32_t n=0U;n<3U;n++)if((mask&(1U<<n))&&!profile->sender[n])return I9100_SH_ARGUMENT;
 auto *p=new i9100_sensor_hid;if(!p)return I9100_SH_FAULT;
 if(!p->initialize()){p->release();return I9100_SH_FAULT;}
 p->s.profile=*profile;p->s.status.mask=mask;p->s.live_mode=1U;
 struct i9100_sensor_hid_live_ops eff_ops={0,0,0,0};
 if(ops){
  eff_ops=*ops;
 }else{
#ifdef KERNEL
  p->s.kernel_bb.desc=IOMemoryDescriptor::withPhysicalAddress(0x11400000U,0x1000U,kIODirectionInOut);
  p->s.kernel_bb.map=p->s.kernel_bb.desc?p->s.kernel_bb.desc->map(kIOMapInhibitCache):0;
  if(!p->s.kernel_bb.map){p->release();return I9100_SH_FAULT;}
  volatile uint8_t *g=(volatile uint8_t *)p->s.kernel_bb.map->getVirtualAddress();
  p->s.kernel_bb.i2c1.gpio=g;p->s.kernel_bb.i2c1.bank_off=0x0C0U;p->s.kernel_bb.i2c1.sda_pin=2U;p->s.kernel_bb.i2c1.scl_pin=3U;
  p->s.kernel_bb.i2c7.gpio=g;p->s.kernel_bb.i2c7.bank_off=0x0A0U;p->s.kernel_bb.i2c7.sda_pin=2U;p->s.kernel_bb.i2c7.scl_pin=3U;
  eff_ops.cookie=&p->s.kernel_bb;eff_ops.read_regs=sh_kernel_read_regs;eff_ops.write_reg=sh_kernel_write_reg;eff_ops.now_ns=sh_kernel_now_ns;
#else
  p->release();return I9100_SH_ARGUMENT;
#endif
 }
 int e=i9100_sensor_hid_live_init(&p->s.live,&eff_ops,mask);
 if(e){p->release();return e;}
 p->s.loop=IOWorkLoop::workLoop();if(!p->s.loop){i9100_sensor_hid_live_shutdown(&p->s.live);p->release();return I9100_SH_FAULT;}
 p->s.timer=IOTimerEventSource::timerEventSource(p,timer_action);if(!p->s.timer){i9100_sensor_hid_live_shutdown(&p->s.live);p->release();return I9100_SH_FAULT;}
 p->s.timer->disable();e=p->s.loop->addEventSource(p->s.timer);if(!e)p->s.added=1;
 if(e){i9100_sensor_hid_live_shutdown(&p->s.live);p->release();return e;}
 p->s.status.ready=1;p->s.status.worker_owned=0;*out=p;return 0;
}
int i9100_sensor_hid_start(i9100_sensor_hid *p){return run(p,SH_START);}
int i9100_sensor_hid_stop(i9100_sensor_hid *p){return run(p,SH_STOP);}
int i9100_sensor_hid_recover_and_stop(i9100_sensor_hid *p){return run(p,SH_RECOVER);}
int i9100_sensor_hid_read(i9100_sensor_hid *p,uint32_t kind,i9100_sensor_hid_record *records,uint32_t capacity,uint32_t *received)
{
 if(kind<1U||kind>3U||!capacity||capacity>SH_CAPACITY||!outside(p,sizeof(*p),records,capacity*sizeof(*records))||
    !outside(p,sizeof(*p),received,sizeof(*received))||!outside(records,capacity*sizeof(*records),received,sizeof(*received)))return I9100_SH_ARGUMENT;
 hid_read_request r={kind,capacity,received,records};return run(p,SH_READ,&r);
}
int i9100_sensor_hid_status(i9100_sensor_hid *p,struct i9100_sensor_hid_status *out)
{return outside(p,sizeof(*p),out,sizeof(*out))?run(p,SH_STATUS,out):I9100_SH_ARGUMENT;}
int i9100_sensor_hid_destroy(i9100_sensor_hid **owner)
{if(!owner||!*owner)return I9100_SH_ARGUMENT;auto *p=*owner;int e=run(p,SH_DETACH);if(e)return e;p->release();*owner=0;return 0;}
int i9100_sensor_hid_consumer_get(i9100_sensor_hid *p,uint32_t kind,i9100_sensor_hid_consumer *l)
{if(!l||l->owned||l->self||l->collector||l->kind||kind<1U||kind>3U)return I9100_SH_ARGUMENT;
 hid_get_request r={kind};return run(p,SH_GET,&r,l);}
int i9100_sensor_hid_consumer_put(i9100_sensor_hid_consumer *l)
{if(!l||!l->owned||l->self!=(uintptr_t)l||!l->collector)return I9100_SH_OWNER;
 auto *p=l->collector;int e=run(p,SH_PUT,0,l);if(!e)p->release();return e;}
int i9100_sensor_hid_consumer_bind_sender(i9100_sensor_hid_consumer *l,uint64_t sender)
{if(!l||!l->owned||l->self!=(uintptr_t)l||!l->collector||!sender)return I9100_SH_ARGUMENT;
 hid_bind_request r={sender};return run(l->collector,SH_BIND,&r,l);}
int i9100_sensor_hid_consumer_read(i9100_sensor_hid_consumer *l,i9100_sensor_hid_record *records,uint32_t capacity,uint32_t *received)
{
 if(!l||!l->owned||l->self!=(uintptr_t)l||!l->collector||l->kind<1U||l->kind>3U||!capacity||capacity>SH_CAPACITY||
    !outside(l,sizeof(*l),records,capacity*sizeof(*records))||!outside(l,sizeof(*l),received,sizeof(*received))||
    !outside(l->collector,sizeof(*l->collector),records,capacity*sizeof(*records))||
    !outside(l->collector,sizeof(*l->collector),received,sizeof(*received))||
    !outside(records,capacity*sizeof(*records),received,sizeof(*received)))return I9100_SH_ARGUMENT;
 hid_read_request r={l->kind,capacity,received,records};return run(l->collector,SH_READ,&r,l);
}
int i9100_sensor_hid_hold_get(i9100_sensor_hid *p,i9100_sensor_hid_hold *hold)
{return run(p,SH_HOLD_GET,hold);}
int i9100_sensor_hid_hold_put(i9100_sensor_hid_hold *hold)
{if(!hold||!hold->owned||hold->self!=(uintptr_t)hold||!hold->collector)return I9100_SH_OWNER;
 auto *p=hold->collector;int e=run(p,SH_HOLD_PUT,hold);if(!e)p->release();return e;}
#endif /* !I9100_SENSOR_HID_LIVE_STANDALONE */
