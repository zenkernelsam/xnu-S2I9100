/* R143 root-discovery scenarios. The original R142 BSD+alias test is included
 * with its main renamed so this file reuses the SAME World/drive/cleanup code
 * and real compiled client/alias/provider slices, then adds a new main for
 * verbatim patched IOFindBSDRoot. Each scenario is an independent process. */
#include "i9100_emmc_rootfind_model.h"
#define main r142_legacy_bsd_alias_main
#include "i9100_emmc_bsd_alias_test.cpp"
#undef main

struct RootCtx {
 World *w=nullptr;
 int mode=0;
 unsigned misses=0;
 bool before_done=false;
 IOMedia *oldsys=nullptr,*olddat=nullptr;
 DriveResult rs,rd;
};
static RootCtx rcx;

static void rf_reset(){
 r143_boot_args_clear();r143_iolog_clear();
 g_r143_sim_time_ms=0;g_r143_wait_calls=0;g_r143_usb_state_count=0;
 g_r143_wait_hook=nullptr;g_r143_osalloc_fail=false;g_r143_iomalloc_fail=false;
 memset((void *)g_r143_wait_timeout_seconds,0,sizeof(g_r143_wait_timeout_seconds));
 memset((void *)g_r143_usb_states,0,sizeof(g_r143_usb_states));
 rcx=RootCtx();
}
static kern_return_t rf_call(char *name,unsigned size,dev_t *dev,u_int32_t *flags){
 return IOFindBSDRoot(name,size,dev,flags);
}
static void rf_set_internal_bootarg(){r143_boot_arg_set("rootdev","i9100-system");}
static unsigned low32dev(dev_t d){return (unsigned)(uint32_t)d;}

static void start_system(RootCtx *c){
 if(!c->w->clientSys){c->rs=drive(c->w->sys);c->w->clientSys=c->rs.client;}
}
static void start_data(RootCtx *c){
 if(!c->w->clientDat){c->rd=drive(c->w->dat);c->w->clientDat=c->rd.client;}
}
static void start_pair(RootCtx *c){start_data(c);start_system(c);}

/* Replace both media objects at the exact provider-owned media[] boundary.
 * The old initial references become harness-owned when media[] is overwritten;
 * they are detached/released at scenario end. Replacement initial references
 * are owned by media[] exactly as in production attachMedia. */
static void replace_pair(RootCtx *c){
 World *w=c->w;
 IOMedia *os=w->sys,*od=w->dat;
 cleanup_client(w->clientSys,os);
 cleanup_client(w->clientDat,od);
 c->oldsys=os;c->olddat=od;
 w->prov->media[0]=nullptr;w->prov->media[1]=nullptr;
 w->prov->generation[0]++;w->prov->generation[1]++;
 IOMedia *ns=new IOMedia;
 ns->init(I9100_SYS_START_LBA*512,I9100_SYS_SECTORS*512,512,0,false,false,"Apple_HFS");
 ns->setName("FACTORYFS");ns->setLocation("9");ns->attach(w->prov);
 IOMedia *nd=new IOMedia;
 nd->init(I9100_DATA_START_LBA*512,I9100_DATA_SECTORS*512,512,0,false,true,"Apple_HFS");
 nd->setName("DATAFS");nd->setLocation("10");nd->attach(w->prov);
 w->prov->media[0]=ns;w->prov->media[1]=nd;w->sys=ns;w->dat=nd;
 start_pair(c);
}
static void release_replaced(RootCtx *c){
 if(c->oldsys){c->oldsys->detach(c->w->prov);c->oldsys->release();c->oldsys=nullptr;}
 if(c->olddat){c->olddat->detach(c->w->prov);c->olddat->release();c->olddat=nullptr;}
}

/* mode: 1=complete missing half on first miss; 2=long-wait publish on 7th;
 * 3=invalidate/terminate old pair before first match then replace on miss;
 * 4=withdraw pair in the post-match/pre-copy_root window. */
static void root_hook(const char *phase,IOService *){
 RootCtx *c=&rcx;
 if(c->mode==1&&!strcmp(phase,"miss")){c->misses++;if(c->misses==2)start_pair(c);return;}
 if(c->mode==2&&!strcmp(phase,"miss")){
  c->misses++;
  if(c->misses==7)start_pair(c);
  return;
 }
 if(c->mode==3){
  if(!strcmp(phase,"before")&&!c->before_done){
   c->before_done=true;
   cleanup_client(c->w->clientSys,c->w->sys);
   cleanup_client(c->w->clientDat,c->w->dat);
   return;
  }
  if(!strcmp(phase,"miss")&&c->before_done&&c->misses==0){c->misses++;replace_pair(c);}
  return;
 }
 if(c->mode==4&&!strcmp(phase,"match")&&!c->before_done){
  c->before_done=true;
  i9100_emmc_alias_invalidate(c->w->sys);
  i9100_emmc_alias_invalidate(c->w->dat);
 }
}

static void expect_internal_success(const char *scn,World &w,DriveResult &rs,const char *name,dev_t dev,u_int32_t flags){
 REQUIRE(!strcmp(name,"disk0s9"),"root name did not remain the real BSD table name");
 REQUIRE(flags==0,"internal root unexpectedly marked network");
 REQUIRE(r141_major(dev)==14,"root major did not come from real BSD table");
 REQUIRE((unsigned)r141_minor(dev)==(unsigned)rs.minorID,"root minor did not come from real BSD table");
 IOMedia *pin=i9100_emmc_alias_copy_root();
 REQUIRE(pin==w.sys,"selected root was not exact system media");
 if(pin)pin->release();
}

int main(int argc,char **argv){
 setbuf(stdout,nullptr);
 if(argc<2){printf("usage: scenario\n");return 2;}
 scn=argv[1];
 i9100_emmc_alias_prepare();
 rf_reset();

 if(!strcmp(scn,"internal-system-first")||!strcmp(scn,"internal-data-first")){
  World w;rcx.w=&w;rcx.mode=1;g_r143_wait_hook=root_hook;
  DriveResult first;
  if(!strcmp(scn,"internal-system-first")){first=drive(w.sys);w.clientSys=first.client;}
  else {first=drive(w.dat);w.clientDat=first.client;}
  REQUIRE(first.attached&&first.started,"initial half did not start");
  REQUIRE(!has_prop("i9100-system-media"),"partial pair exposed root resource before wait");
  rf_set_internal_bootarg();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnSuccess,"IOFindBSDRoot failed for completed pair");
  DriveResult sysres=(!strcmp(scn,"internal-system-first"))?first:rcx.rs;
  expect_internal_success(scn,w,sysres,name,dev,flags);
  REQUIRE(g_r143_wait_calls==2,"partial pair did not produce one real empty wait before completion");
  REQUIRE(g_r143_wait_timeout_seconds[0]==5&&g_r143_wait_timeout_seconds[1]==5,"resource waits did not use timeout.seconds=5");
  REQUIRE(g_r143_sim_time_ms==5100,"first empty wait did not record exactly five seconds plus 100ms poll");
  REQUIRE(g_r143_usb_state_count==2&&g_r143_usb_states[0]==R143_STATE_WAITING&&g_r143_usb_states[1]==R143_STATE_MEDIA_FOUND,"WAITING/MEDIA_FOUND state sequence mismatch");
  REQUIRE(strstr(r143_iolog(),"MEDIA_FOUND")!=nullptr,"kernel log missed MEDIA_FOUND");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"internal-long-wait-no-reset")){
  World w;rcx.w=&w;rcx.mode=2;g_r143_wait_hook=root_hook;
  rf_set_internal_bootarg();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnSuccess,"long-wait pair was not eventually selected");
  expect_internal_success(scn,w,rcx.rs,name,dev,flags);
  REQUIRE(g_r143_wait_calls>=7,"fewer than seven wait callbacks before media");
  for(unsigned i=0;i<7;i++)REQUIRE(g_r143_wait_timeout_seconds[i]==5,"wait callback timeout was not five seconds");
  REQUIRE(g_r143_usb_state_count==3,"WAITING/NO_ROOT/MEDIA_FOUND count mismatch");
  REQUIRE(g_r143_usb_states[0]==R143_STATE_WAITING&&g_r143_usb_states[1]==R143_STATE_MISSING&&g_r143_usb_states[2]==R143_STATE_MEDIA_FOUND,"root state order mismatch");
  REQUIRE(g_r143_sim_time_ms==6*5100,"simulated timeout/poll time mismatch");
  REQUIRE(strcmp(name,"en0"),"missing media fell back to en0/network");
  REQUIRE(strstr(r143_iolog(),"WAIT_ROOT")&&strstr(r143_iolog(),"NO_ROOT")&&strstr(r143_iolog(),"MEDIA_FOUND"),"kernel log missed three-state evidence");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"internal-invalidate-reselect")){
  World w;rcx.w=&w;rcx.mode=3;g_r143_wait_hook=root_hook;
  DriveResult os=drive(w.sys);w.clientSys=os.client;
  DriveResult od=drive(w.dat);w.clientDat=od.client;
  REQUIRE(os.started&&od.started,"initial pair did not start");
  require_pair_visible();
  rf_set_internal_bootarg();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnSuccess,"replacement pair was not selected");
  expect_internal_success(scn,w,rcx.rs,name,dev,flags);
  REQUIRE(rcx.oldsys&&rcx.olddat,"old pair was not retained for forensic comparison");
  REQUIRE(i9100_emmc_alias_ticket(rcx.oldsys)==0&&i9100_emmc_alias_ticket(rcx.olddat)==0,"terminated old pair retained alias tickets");
  release_replaced(&rcx);
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"repeat-rootfind-balanced")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started,"pair did not start");
  rf_set_internal_bootarg();
  unsigned beforeRefs=w.sys->getRetainCount();
  char n1[128]={0},n2[128]={0};dev_t d1=0,d2=0;u_int32_t f1=0,f2=0;
  kern_return_t r1=rf_call(n1,sizeof(n1),&d1,&f1);
  kern_return_t r2=rf_call(n2,sizeof(n2),&d2,&f2);
  REQUIRE(r1==kIOReturnSuccess&&r2==kIOReturnSuccess,"repeat IOFindBSDRoot failed");
  REQUIRE(!strcmp(n1,n2)&&low32dev(d1)==low32dev(d2)&&f1==f2,"repeat root selection was inconsistent");
  expect_internal_success(scn,w,rs,n1,d1,f1);
  REQUIRE(g_r143_wait_calls==2,"repeat rootfind did not perform exactly two successful waits");
  REQUIRE(g_r143_sim_time_ms==5000,"second mountAttempts IOSleep was not simulated exactly once");
  REQUIRE(w.sys->getRetainCount()==beforeRefs,"repeat rootfind leaked a copy_root pin");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"iomalloc-failure-nomemory")){
  rf_set_internal_bootarg();g_r143_iomalloc_fail=true;
  char name[128];memset(name,'X',sizeof(name));dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnNoMemory,"IOMalloc failure did not return kIOReturnNoMemory");
  REQUIRE(g_r143_wait_calls==0,"matching ran despite input allocation failure");
  REQUIRE(g_r143_usb_state_count==0,"USB root state changed despite allocation failure");
  pass(scn);return 0;
 }

 if(!strcmp(scn,"nonemmc-bsdname-control")){
  IOService *plain=new IOService;
  IOMedia *wm=new IOMedia;wm->init(0,4096*512,512,0,true,true,"usb-whole");wm->attach(plain);
  IOMedia *sl=new IOMedia;sl->init(0,2048*512,512,0,false,true,"usb-part");sl->setLocation("1");sl->attach(wm);
  DriveResult r=drive(sl);
  REQUIRE(r.attached&&r.started&&r.minorID>=0,"non-eMMC media did not get a real BSD node");
  sl->registerService(); /* harness stands in for normal storage-stack media registration */
  r143_boot_arg_set("rd","disk0s1");
  char name[128]={0};dev_t dev=0;u_int32_t flags=99;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnSuccess,"non-eMMC BSD-name root failed");
  REQUIRE(!strcmp(name,"disk0s1"),"original rd=disk0s1 name behavior changed");
  REQUIRE(flags==0,"non-network disk incorrectly marked network");
  REQUIRE(r141_major(dev)==14&&(unsigned)r141_minor(dev)==(unsigned)r.minorID,"non-eMMC dev_t did not come from real node table");
  REQUIRE(g_r143_usb_state_count==2,"non-eMMC control did not use normal i9100 wait report path");
  IOMediaBSDClient *c=r.client;cleanup_plain(plain,wm,sl,c);
  pass(scn);return 0;
 }

 if(!strcmp(scn,"generic-hfs-control")){
  IOService *plain=new IOService;
  IOMedia *wm=new IOMedia;wm->init(0,4096*512,512,0,true,true,"usb-whole");wm->attach(plain);
  IOMedia *sl=new IOMedia;sl->init(0,2048*512,512,0,false,true,"usb-part");sl->setLocation("1");sl->attach(wm);
  sl->setProperty("Content","Apple_HFS");
  DriveResult r=drive(sl);
  REQUIRE(r.attached&&r.started,"generic HFS media did not start");
  sl->registerService();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=rf_call(name,sizeof(name),&dev,&flags);
  REQUIRE(rc==kIOReturnSuccess,"generic Apple_HFS fallback failed");
  REQUIRE(!strcmp(name,"disk0s1"),"generic HFS fallback did not use real BSD-created node name");
  REQUIRE(r141_major(dev)==14&&(unsigned)r141_minor(dev)==(unsigned)r.minorID,"generic HFS dev_t mismatch");
  IOMediaBSDClient *c=r.client;cleanup_plain(plain,wm,sl,c);
  pass(scn);return 0;
 }

 if(!strcmp(scn,"panic-withdrawn-before-pin")){
  World w;rcx.w=&w;rcx.mode=4;g_r143_wait_hook=root_hook;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started,"pair did not start");
  rf_set_internal_bootarg();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  (void)rf_call(name,sizeof(name),&dev,&flags);
  printf("FAIL %s expected-panic-not-reached\n",scn);return 1;
 }

 if(!strcmp(scn,"matching-alloc-failure-panic")){
  rf_set_internal_bootarg();
  g_r143_osalloc_fail=true;
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  (void)rf_call(name,sizeof(name),&dev,&flags);
  printf("FAIL %s expected-panic-not-reached\n",scn);return 1;
 }

 printf("FAIL %s unknown-scenario\n",scn);return 1;
}
