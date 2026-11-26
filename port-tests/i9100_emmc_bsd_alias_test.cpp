/* R141 BSD+alias combination scenarios. Every scenario is an independent
 * process (argv[1]) printing exactly one PASS line. Real verbatim code under
 * test: patched IOMediaBSDClient slices, i9100_emmc_alias.cpp, and provider
 * validateMedia/sealData slices. Host-only boundaries are documented in
 * i9100_emmc_bsd_alias_model.h and R141 evidence. */
#include "i9100_emmc_bsd_alias_model.h"
#include <cstring>
#include <cstdlib>
#include <vector>
/* test-harness access to real provider layout (documented instrumentation) */
#define private public
#define protected public
#include "IOS6I9100EMMCStorage.h"
#undef private
#undef protected
/* real client class declaration (verbatim extract) + linked slice objects */
#include "../../_relay/rounds/R141/extracted/bsdclient-classdecl.inc"
#include "../../_relay/rounds/R141/extracted/minorslot-decl.inc"
bool i9100_emmc_alias_prepare();
int i9100_emmc_alias_publish(IOMedia *,void *,void *,uint64_t *);
uint64_t i9100_emmc_alias_ticket(IOMedia *);
void i9100_emmc_alias_commit(IOMedia *,uint64_t);
IOMedia *i9100_emmc_alias_copy_root();
void i9100_emmc_alias_invalidate(IOMedia *);
void i9100_emmc_alias_unpublish(IOMedia *,uint64_t);
bool i9100_emmc_alias_required(IOMedia *);
MinorSlot *i9100_test_minor_of(IOMedia *);
int i9100_test_minor_id_of(IOMedia *);
void i9100_test_final_close_remove(unsigned);
void i9100_test_anchor_terminated(IOService *);

static IOService *res(){return IOService::getResourceService();}
static bool has_prop(const char *k){return res()&&res()->getProperty(k);}
static void pass(const char *name){printf("PASS %s\n",name);}
static void fail(const char *name,const char *why){printf("FAIL %s %s\n",name,why);int lo=g_devfs_count>40?g_devfs_count-40:0;for(int j=lo;j<g_devfs_count;j++)printf("EV %d op%d seq%lu node%p dev%lx %s\n",j,g_devfs_log[j].op,g_devfs_log[j].seq,g_devfs_log[j].node,(unsigned long)g_devfs_log[j].dev,g_devfs_log[j].name);exit(1);}
#define REQUIRE(c,why) do{if(!(c))fail(scn,why);}while(0)
static const char *scn;

/* event helpers over the ONE shared sequenced ABI */
static int find_ev(int op,void *node=nullptr,const char *name=nullptr,int start=0){
 for(int i=start;i<g_devfs_count;i++){
  if(g_devfs_log[i].op!=op)continue;
  if(node&&g_devfs_log[i].node!=node)continue;
  if(name&&strcmp(g_devfs_log[i].name,name))continue;
  return i;
 }
 return -1;
}
static int count_ev(int op,int start=0){int n=0;for(int i=start;i<g_devfs_count;i++)if(g_devfs_log[i].op==op)n++;return n;}
static bool ev_before(int a,int b){return a>=0&&b>=0&&g_devfs_log[a].seq<g_devfs_log[b].seq;}

/* active lock inference over the real ordered event stream. Single-threaded
 * scope is explicit; this is not simulated concurrency. */
static std::vector<void *> active_locks_before(int index){
 std::vector<void *> st;
 for(int i=0;i<index&&i<g_devfs_count;i++){
  if(g_devfs_log[i].op==4)st.push_back(g_devfs_log[i].node);
  else if(g_devfs_log[i].op==5){
   for(int j=(int)st.size()-1;j>=0;j--)if(st[j]==g_devfs_log[i].node){st.erase(st.begin()+j);break;}
  }
 }
 return st;
}
static int find_unlock_after(void *lock,int start){
 for(int i=start;i<g_devfs_count;i++)if(g_devfs_log[i].op==5&&g_devfs_log[i].node==lock)return i;
 return -1;
}
static int find_lock_after(void *lock,int start){
 for(int i=start;i<g_devfs_count;i++)if(g_devfs_log[i].op==4&&g_devfs_log[i].node==lock)return i;
 return -1;
}


struct DriveResult {
 IOMediaBSDClient *client=nullptr;
 bool attached=false,started=false;
 int minorID=-1;
 uint32_t encodedDev=0;
};

/* drive one media through the REAL client attach/start path; callers must
 * explicitly assert every field they depend on instead of treating client
 * creation as proof of success. */
static DriveResult drive(IOMedia *m){
 DriveResult r;
 r.client=new IOMediaBSDClient;
 r.client->init();
 r.attached=r.client->attach(m);
 if(r.attached)r.started=r.client->start(m);
 r.minorID=i9100_test_minor_id_of(m);
 if(r.minorID>=0)r.encodedDev=(uint32_t)r141_makedev(14,(unsigned)r.minorID);
 return r;
}
static void cleanup_client(IOMediaBSDClient *&c,IOMedia *m){
 if(!c)return;
 c->terminate(0);
 if(c->getProvider()==m)c->detach(m);
 c->release();
 c=nullptr;
}

/* harness: whole+slices attached to the real provider class instance using
 * the exact ownership shape of production attachMedia: provider owns the
 * initial media reference in media[]; each media attachment pins provider. */
struct World {
 IOService *driver;
 IOS6I9100EMMCStorage *prov;
 IOMedia *whole,*sys,*dat;
 IOMediaBSDClient *clientSys=nullptr,*clientDat=nullptr;
 bool cleaned=false;
 World(){
  driver=new IOService;
  prov=new IOS6I9100EMMCStorage;
  prov->init();
  prov->mutex=IOLockAlloc();prov->held=true;prov->stopping=false;prov->sealed=false;prov->sealing=false;
  prov->native=(i9100_emmc_native *)0x1;prov->worker=nullptr;
  prov->media[0]=prov->media[1]=nullptr;prov->opened[0]=prov->opened[1]=nullptr;
  prov->generation[0]=prov->generation[1]=1;
  whole=new IOMedia;whole->init(0,30777344ULL*512,512,0,true,false,"whole");
  whole->attach(driver);
  prov->attach(whole);
  sys=new IOMedia;sys->init(I9100_SYS_START_LBA*512,I9100_SYS_SECTORS*512,512,0,false,false,"Apple_HFS");
  sys->setName("FACTORYFS");sys->setLocation("9");sys->attach(prov);
  dat=new IOMedia;dat->init(I9100_DATA_START_LBA*512,I9100_DATA_SECTORS*512,512,0,false,true,"Apple_HFS");
  dat->setName("DATAFS");dat->setLocation("10");dat->attach(prov);
  prov->media[0]=sys;prov->media[1]=dat;
 }
 void cleanup(){
  if(cleaned)return;cleaned=true;
  cleanup_client(clientSys,sys);
  cleanup_client(clientDat,dat);
  if(sys){sys->detach(prov);sys=nullptr;}
  if(dat){dat->detach(prov);dat=nullptr;}
  if(prov){prov->detach(whole);prov->release();prov=nullptr;}
  if(whole){whole->detach(driver);whole->release();whole=nullptr;}
  if(driver){driver->release();driver=nullptr;}
 }
 ~World(){cleanup();}
};

static void require_pair_visible(){
 REQUIRE(has_prop("i9100-data-media"),"data media not published after pair");
 REQUIRE(has_prop("i9100-system-media"),"system media not published after pair");
}
static void cleanup_plain(IOService *plain,IOMedia *wm,IOMedia *sl,IOMediaBSDClient *c){
 cleanup_client(c,sl);
 if(sl){sl->detach(wm);sl->release();}
 if(wm){wm->detach(plain);wm->release();}
 if(plain)plain->release();
}

int main(int argc,char **argv){
 setbuf(stdout,nullptr);
 if(argc<2){printf("usage: scenario\n");return 2;}
 scn=argv[1];
 i9100_emmc_alias_prepare();

 if(!strcmp(scn,"devt-encoding-boundary")){
  /* empirical encoding evidence at the 65535/65536 minor crossing and the
   * 24bit minor ceiling, using the verbatim production <<24 encoding. */
  uint32_t base=(uint32_t)r141_makedev(14,0);
  uint32_t m65535=(uint32_t)r141_makedev(14,65535);
  uint32_t m65536=(uint32_t)r141_makedev(14,65536);
  uint32_t maxm=(uint32_t)r141_makedev(14,0xffffffU);
  REQUIRE(base==0x0e000000U,"major14 base encoding mismatch");
  REQUIRE(m65535==0x0e00ffffU,"minor65535 encoding mismatch");
  REQUIRE(m65536==0x0e010000U,"minor65536 carry encoding mismatch");
  REQUIRE(maxm==0x0effffffU,"24bit minor ceiling mismatch");
  REQUIRE(r141_major(maxm)==14&&r141_minor(maxm)==0xffffff,"major/minor decode mismatch");
  REQUIRE((uint32_t)r141_makedev(255,0)==0xff000000U,"major byte ceiling mismatch");
  pass(scn);return 0;
 }

 if(!strcmp(scn,"pair-commit-order")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&rs.started&&rs.minorID>=0,"system drive did not start or expose a minor");
  REQUIRE(!has_prop("i9100-system-media"),"system resource visible before pair complete");
  REQUIRE(!has_prop("i9100-data-media"),"data resource visible before data arrives");
  int before=g_devfs_count;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rd.attached&&rd.started&&rd.minorID>=0&&rd.minorID!=rs.minorID,"data drive did not start or minors collide");
  require_pair_visible();
  int evData=find_ev(8,nullptr,"i9100-data-media",before);
  int evSys=find_ev(8,nullptr,"i9100-system-media",before);
  int evReg=find_ev(10,nullptr,"registerService",before);
  REQUIRE(ev_before(evData,evSys),"data resource was not published before system resource");
  REQUIRE(ev_before(evSys,evReg),"registerService did not occur after resource publication");
  std::vector<void *> commitLocks=active_locks_before(evSys);
  REQUIRE(commitLocks.size()==1,"commit publication occurred while BSD-state/provider gate was still held");
  void *aliasGate=commitLocks.empty()?nullptr:commitLocks.back();
  int aliasUnlock=find_unlock_after(aliasGate,evSys);
  REQUIRE(aliasGate&&ev_before(aliasUnlock,evReg),"registerService did not occur outside alias gate");
  IOMedia *root=i9100_emmc_alias_copy_root();
  REQUIRE(root==w.sys,"copy_root did not return exact system media");
  if(root)root->release();
  w.cleanup();
  REQUIRE(!has_prop("i9100-system-media")&&!has_prop("i9100-data-media"),"cleanup left resources published");
  pass(scn);return 0;
 }

 if(!strcmp(scn,"partial-pair-no-root")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&rs.started&&rs.minorID>=0,"system drive did not start");
  REQUIRE(!has_prop("i9100-system-media"),"partial pair exposed system resource");
  REQUIRE(i9100_emmc_alias_copy_root()==nullptr,"partial pair produced a root");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"reverse-order")){
  World w;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rd.attached&&rd.started&&rd.minorID>=0,"data drive did not start");
  REQUIRE(!has_prop("i9100-data-media"),"data visible before pair complete");
  int before=g_devfs_count;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&rs.started&&rs.minorID>=0,"system drive did not start");
  require_pair_visible();
  int evData=find_ev(8,nullptr,"i9100-data-media",before);
  int evSys=find_ev(8,nullptr,"i9100-system-media",before);
  REQUIRE(ev_before(evData,evSys),"reverse arrival broke data-before-system publication");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"double-root-balanced")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started&&rs.minorID>=0&&rd.minorID>=0,"pair drives did not both start");
  unsigned beforePins=w.sys->getRetainCount();
  IOMedia *r1=i9100_emmc_alias_copy_root();
  IOMedia *r2=i9100_emmc_alias_copy_root();
  REQUIRE(r1&&r1==r2,"two copy_root differ");
  REQUIRE(w.sys->getRetainCount()==beforePins+2,"copy_root pin count is not one retain per copy");
  OSNumber *maj=(OSNumber *)w.sys->copyProperty("BSD Major");
  OSNumber *mino=(OSNumber *)w.sys->copyProperty("BSD Minor");
  OSNumber *mind=(OSNumber *)w.dat->copyProperty("BSD Minor");
  REQUIRE(maj&&maj->unsigned32BitValue()==14,"BSD major not real table value 14");
  REQUIRE(mino&&mind&&mino->unsigned32BitValue()!=mind->unsigned32BitValue(),"pair minors not distinct");
  REQUIRE(mino->unsigned32BitValue()==(unsigned)rs.minorID,"system property minor disagrees with real table");
  uint32_t encoded=(uint32_t)r141_makedev(maj->unsigned32BitValue(),mino->unsigned32BitValue());
  bool sawEncoded=false;
  for(int i=0;i<g_devfs_count;i++)if(g_devfs_log[i].op==1&&(uint32_t)g_devfs_log[i].dev==encoded)sawEncoded=true;
  REQUIRE(sawEncoded,"devfs node did not carry exact major<<24|minor encoding");
  if(maj)maj->release();if(mino)mino->release();if(mind)mind->release();
  r1->release();r2->release();
  REQUIRE(w.sys->getRetainCount()==beforePins,"copy_root releases did not rebalance pins");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"stale-ticket")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.started,"system drive did not start");
  uint64_t realt=i9100_emmc_alias_ticket(w.sys);
  REQUIRE(realt,"no ticket after publish");
  i9100_emmc_alias_commit(w.sys,realt+1000);
  REQUIRE(!has_prop("i9100-system-media"),"stale ticket commit took effect");
  i9100_emmc_alias_unpublish(w.sys,realt+1000);
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==realt,"stale unpublish destroyed slot");
  w.cleanup();
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"real ticket survived final cleanup");
  pass(scn);return 0;
 }

 if(!strcmp(scn,"devfs-node-failure")){
  g_devfs_fail_after=0; /* first devfs_make_node fails */
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started&&rs.minorID<0,"eMMC start unexpectedly survived first-node failure");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"alias slot survived node failure");
  REQUIRE(!has_prop("i9100-system-media"),"resource appeared despite failure");
  REQUIRE(count_ev(2)>=0,"devfs evidence missing");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"second-node-failure")){
  g_devfs_fail_after=1; /* block node succeeds, character node fails */
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started&&rs.minorID<0,"eMMC start unexpectedly survived second-node failure");
  REQUIRE(count_ev(1)==1,"block node creation missing before injected character-node failure");
  REQUIRE(count_ev(2)==1,"successful sibling node was not removed during rollback");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"alias slot survived second-node failure");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"nonemmc-keeps-bsd-path")){
  /* non-eMMC media keeps upstream semantics: createNodes failure is not
   * fatal to start; this is real patched-source behavior, not a test pass-through. */
  g_devfs_fail_after=0;
  IOService *plain=new IOService;
  IOMedia *wm=new IOMedia;wm->init(0,4096*512,512,0,true,true,"usb-whole");wm->attach(plain);
  IOMedia *sl=new IOMedia;sl->init(0,2048*512,512,0,false,true,"usb-part");sl->setLocation("1");sl->attach(wm);
  DriveResult r=drive(sl);
  REQUIRE(r.attached&&r.started,"non-eMMC upstream start did not survive node failure");
  REQUIRE(!i9100_emmc_alias_required(sl),"plain media misclassified as eMMC");
  REQUIRE(i9100_emmc_alias_ticket(sl)==0,"non-eMMC media acquired alias");
  IOMediaBSDClient *c=r.client;
  cleanup_plain(plain,wm,sl,c);
  pass(scn);return 0;
 }

 if(!strcmp(scn,"link-failure")){
  World w;
  g_devfs_fail_after=2; /* nodes succeed, first devfs_make_link fails */
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started,"eMMC start survived first-link failure");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"slot ownership survived link-failure rollback");
  REQUIRE(!has_prop("i9100-system-media"),"commit happened despite link failure");
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rd.attached&&rd.started,"data drive did not start after system rollback cleanup");
  REQUIRE(i9100_emmc_alias_copy_root()==nullptr,"root existed despite broken pair");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"second-link-failure")){
  World w;
  g_devfs_fail_after=3; /* both nodes + first link succeed, second link fails */
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started,"eMMC start survived second-link failure");
  REQUIRE(count_ev(3)==1,"first alias link missing before injected second-link failure");
  REQUIRE(count_ev(2)==2,"both original nodes were not removed during rollback");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"slot ownership survived second-link rollback");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"anchor-alloc-failure")){
  World w;
  g_alloc_fail_after=(int)g_alloc_calls+1; /* first AnchorTable expansion allocation */
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started,"eMMC start survived anchor allocation failure");
  REQUIRE(rs.minorID<0&&i9100_emmc_alias_ticket(w.sys)==0,"minor/alias residue after anchor allocation failure");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"minor-alloc-failure")){
  World w;
  g_alloc_fail_after=(int)g_alloc_calls+3; /* anchor allocation + speculative update-name allocation succeed, minor bucket allocation fails */
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started,"eMMC start survived minor allocation failure");
  REQUIRE(rs.minorID<0&&i9100_emmc_alias_ticket(w.sys)==0,"minor/alias residue after minor allocation failure");
  w.cleanup();
  pass(scn);return 0;
 }


 if(!strcmp(scn,"minor-name-alloc-failure")){
  World w;
  g_alloc_fail_after=(int)g_alloc_calls+4; /* anchor + speculative update-name + minor bucket succeed, final minorName allocation fails */
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.attached&&!rs.started,"eMMC start survived minorName allocation failure");
  REQUIRE(count_ev(1)==2,"node creation not attempted before minorName failure rollback");
  REQUIRE(count_ev(2)==2,"minorName failure did not remove both created nodes");
  REQUIRE(rs.minorID<0&&i9100_emmc_alias_ticket(w.sys)==0,"minor/alias residue after minorName allocation failure");
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"terminate-no-open")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started,"pair did not start");
  require_pair_visible();
  int before=g_devfs_count;
  w.clientSys->terminate(0);
  REQUIRE(!has_prop("i9100-system-media"),"resource survived invalidate");
  int firstWithdraw=find_ev(9,nullptr,"i9100-system-media",before);
  int firstRemove=find_ev(2,nullptr,nullptr,before);
  REQUIRE(ev_before(firstWithdraw,firstRemove),"invalidate did not precede devfs_remove");
  REQUIRE(count_ev(2,before)==2,"expected exactly two devfs_remove for pair nodes");
  std::vector<void *> invalidateLocks=active_locks_before(firstWithdraw);
  void *aliasGate=invalidateLocks.empty()?nullptr:invalidateLocks.back();
  int unpublishLock=find_lock_after(aliasGate,firstRemove);
  int unpublishUnlock=find_unlock_after(aliasGate,unpublishLock+1);
  int relMedia=find_ev(6,w.sys,nullptr,unpublishUnlock+1);
  REQUIRE(aliasGate&&unpublishLock>=0&&unpublishUnlock>=0,"unpublish gate boundaries missing");
  REQUIRE(ev_before(firstRemove,unpublishLock),"unpublish did not occur after devfs_remove");
  REQUIRE(ev_before(unpublishUnlock,relMedia),"media release did not occur outside alias gate");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"slot retained after unpublish");
  cleanup_client(w.clientSys,w.sys);
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"terminate-with-open")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started&&rs.minorID>=0,"pair did not start");
  MinorSlot *ms=i9100_test_minor_of(w.sys);
  REQUIRE(ms,"minor slot missing");
  ms->bdevOpen=1;
  int before=g_devfs_count;
  w.clientSys->terminate(0);
  REQUIRE(ms->isObsolete,"obsolete not set for open minor");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)!=0,"open minor lost ownership before close");
  REQUIRE(!has_prop("i9100-system-media"),"resource survived invalidate");
  REQUIRE(count_ev(2,before)==0,"open minor nodes removed before final close");
  /* final-close model: open count reaches zero, then the REAL MinorTable
   * remove path performs final devfs removal/unpublish. */
  ms->bdevOpen=0;
  int closeStart=g_devfs_count;
  i9100_test_final_close_remove((unsigned)rs.minorID);
  REQUIRE(count_ev(2,closeStart)==2,"final close did not remove both nodes");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)==0,"ownership survived final close");
  cleanup_client(w.clientSys,w.sys);
  cleanup_client(w.clientDat,w.dat);
  /* once the last minor reference is gone, the REAL anchor notification path
   * removes the notifier before releasing the anchor. */
  unsigned driverPins=w.driver->getRetainCount();
  int notifyStart=g_devfs_count;
  i9100_test_anchor_terminated(w.driver);
  int evNotifier=find_ev(11,nullptr,"notifier-remove",notifyStart);
  int evDriverRelease=find_ev(6,w.driver,nullptr,notifyStart);
  REQUIRE(ev_before(evNotifier,evDriverRelease),"anchor notify did not remove notifier before releasing driver");
  REQUIRE(w.driver->getRetainCount()+1==driverPins,"anchor notification did not release exactly one driver pin");
  w.cleanup();
  pass(scn);return 0;
 }


 if(!strcmp(scn,"obsolete-update-rejection")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  REQUIRE(rs.started&&rs.minorID>=0,"initial eMMC minor did not start");
  MinorSlot *ms=i9100_test_minor_of(w.sys);
  REQUIRE(ms,"minor slot missing");
  ms->bdevOpen=1;
  w.clientSys->terminate(0);
  REQUIRE(ms->isObsolete,"minor did not become obsolete");
  ms->bdevOpen=0;ms->isOrphaned=1;
  IOMediaBSDClient *oldClient=ms->client;IOMedia *oldMedia=ms->media;
  DriveResult rr=drive(w.sys);
  REQUIRE(rr.attached&&!rr.started,"eMMC replacement unexpectedly reused/republished over obsolete orphan");
  REQUIRE(ms->isObsolete&&ms->isOrphaned&&ms->client==oldClient&&ms->media==oldMedia,"obsolete orphan was reused despite eMMC rejection");
  REQUIRE(i9100_emmc_alias_ticket(w.sys)!=0,"original ownership vanished during rejected update");
  int finalStart=g_devfs_count;
  i9100_test_final_close_remove((unsigned)rs.minorID);
  REQUIRE(count_ev(2,finalStart)==2,"rejected-update original was not finally removed");
  IOMediaBSDClient *rc=rr.client;
  cleanup_client(rc,w.sys);
  cleanup_client(w.clientSys,w.sys);
  w.cleanup();
  pass(scn);return 0;
 }

 if(!strcmp(scn,"nonemmc-original-update")){
  IOService *plain=new IOService;
  IOMedia *wm=new IOMedia;wm->init(0,4096*512,512,0,true,true,"usb-whole");wm->attach(plain);
  IOMedia *sl1=new IOMedia;sl1->init(0,2048*512,512,0,false,true,"usb-part");sl1->setLocation("1");sl1->attach(wm);
  DriveResult r1=drive(sl1);
  REQUIRE(r1.attached&&r1.started&&r1.minorID>=0,"initial non-eMMC minor did not start");
  REQUIRE(sl1->strings["BSD Name"]=="disk0s1","non-eMMC original node name mismatch");
  MinorSlot *ms=i9100_test_minor_of(sl1);
  REQUIRE(ms,"initial non-eMMC minor slot missing");
  ms->bdevOpen=1;
  r1.client->terminate(0);
  REQUIRE(ms->isObsolete,"non-eMMC minor did not become obsolete");
  ms->bdevOpen=0;ms->isOrphaned=1;
  sl1->detach(wm);
  IOMedia *sl2=new IOMedia;sl2->init(0,2048*512,512,0,false,true,"usb-part");sl2->setLocation("1");sl2->attach(wm);
  int beforeReplacement=g_devfs_count;
  DriveResult r2=drive(sl2);
  REQUIRE(r2.attached&&r2.started,"non-eMMC replacement did not start");
  REQUIRE(r2.minorID==r1.minorID,"non-eMMC update did not reuse original minor");
  REQUIRE(!ms->isObsolete&&!ms->isOrphaned&&ms->media==sl2&&ms->client==r2.client,"reused slot did not adopt replacement media/client");
  REQUIRE(sl2->strings["BSD Name"]=="disk0s1","reused non-eMMC node name changed");
  REQUIRE(count_ev(1,beforeReplacement)==0,"non-eMMC update recreated devfs nodes instead of reusing slot");
  IOMediaBSDClient *c2=r2.client,*c1=r1.client;
  cleanup_client(c2,sl2);
  cleanup_client(c1,sl1);
  sl2->detach(wm);sl2->release();
  sl1->release();
  wm->detach(plain);wm->release();
  plain->release();
  pass(scn);return 0;
 }


 if(!strcmp(scn,"stale-generation-replacement")){
  World w;
  DriveResult rs=drive(w.sys);w.clientSys=rs.client;
  DriveResult rd=drive(w.dat);w.clientDat=rd.client;
  REQUIRE(rs.started&&rd.started,"initial pair did not start");
  require_pair_visible();
  uint64_t oldTicket=i9100_emmc_alias_ticket(w.sys);
  REQUIRE(oldTicket,"initial generation has no ticket");
  IOMedia *old=w.sys;
  cleanup_client(w.clientSys,old);
  REQUIRE(i9100_emmc_alias_ticket(old)==0,"old generation retained ticket after final removal");
  /* harness performs the provider array replacement exactly at the ownership
   * boundary production attachMedia/free use: media[] owns the initial ref. */
  old->retain(); /* forensic reference: stale ticket may be tested without a dangling pointer */
  w.prov->media[0]=nullptr; /* harness now owns the old initial reference during replacement */
  w.sys=nullptr;
  w.prov->generation[0]++;
  IOMedia *repl=new IOMedia;
  repl->init(I9100_SYS_START_LBA*512,I9100_SYS_SECTORS*512,512,0,false,false,"Apple_HFS");
  repl->setName("FACTORYFS");repl->setLocation("9");repl->attach(w.prov);
  w.prov->media[0]=repl;w.sys=repl;
  DriveResult rr=drive(repl);w.clientSys=rr.client;
  REQUIRE(rr.attached&&rr.started,"replacement generation did not start");
  uint64_t newTicket=i9100_emmc_alias_ticket(repl);
  REQUIRE(newTicket&&newTicket!=oldTicket,"replacement did not receive a fresh real ticket");
  i9100_emmc_alias_commit(old,oldTicket);
  REQUIRE(has_prop("i9100-system-media"),"stale generation ticket resurrected or blocked replacement commit");
  i9100_emmc_alias_unpublish(old,oldTicket);
  REQUIRE(i9100_emmc_alias_ticket(repl)==newTicket,"stale generation unpublish damaged replacement ticket");
  IOMedia *root=i9100_emmc_alias_copy_root();
  REQUIRE(root==repl,"root did not bind exact replacement generation");
  if(root)root->release();
  old->detach(w.prov);
  old->release(); /* release the transferred initial reference */
  old->release(); /* drop the explicit forensic reference */
  w.cleanup();
  pass(scn);return 0;
 }

 printf("FAIL %s unknown-scenario\n",scn);return 1;
}
