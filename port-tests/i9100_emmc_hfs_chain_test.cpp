/* SPDX-License-Identifier: BSD-2-Clause */
/* R149 unified host chain test. The complete reviewed R146 rootchain harness
 * is included unchanged with its original main renamed; this file adds only
 * the opaque C++ side of the VFS bridge and independent R149 scenarios. */
#include "i9100_emmc_rootchain_test_r149.inc"
#include <errno.h>
enum: unsigned {I9100_STORAGE_REBOOT_OFF=0,I9100_STORAGE_REBOOT_PREPARING=1,I9100_STORAGE_REBOOT_READY=2,I9100_STORAGE_REBOOT_FAILED=3};

/* Opaque C ABI implemented by the generated current-round extracted VFS TU. */
extern "C" void r149_c_configure(unsigned,unsigned,unsigned,unsigned);
extern "C" void r149_c_reset_model(void);
extern "C" int r149_c_bootstrap(void);
extern "C" unsigned r149_c_diag(unsigned);
extern "C" unsigned r149_c_lookup_calls(void);
extern "C" unsigned r149_c_fs_mounts(void);
extern "C" unsigned r149_c_unmounts(void);
extern "C" unsigned r149_c_closed(void);
extern "C" unsigned r149_c_work_enqueued(void);
extern "C" unsigned r149_c_shutdowns(void);
extern "C" unsigned r149_c_suspends(void);
extern "C" unsigned r149_c_mounts(void);
extern "C" unsigned r149_c_copyins(void);
extern "C" unsigned r149_c_maintenance(void);
extern "C" unsigned r149_c_thread_allocs(void);
extern "C" unsigned r149_c_timeout_calls(void);
extern "C" void r149_c_set_root_rw(void);
extern "C" void r149_c_set_var_nonempty(void);
extern "C" void r149_c_set_var_symlink(void);
extern "C" void r149_c_set_wrong_data_node(void);
extern "C" void r149_c_set_wrong_root_node(void);
extern "C" void r149_c_set_journal_missing(void);
extern "C" void r149_c_set_unmount_error(unsigned);
extern "C" void r149_c_set_suspend_error(unsigned);
extern "C" void r149_c_shutdown_request(unsigned);
extern "C" void r149_c_shutdown_poll(void);
extern "C" void r149_c_shutdown_worker(void);
extern "C" int r149_c_validate_journal_disable(void);
extern "C" unsigned r149_c_escape_armed(void);
extern "C" void r149_c_escape_now(void);
extern "C" unsigned r149_c_mounted_here(void);
extern "C" unsigned r149_c_device_opens(void);
extern "C" unsigned r149_c_shutdown_diag(unsigned);
extern "C" volatile uint32_t i9100_storage_reboot_gate;
extern "C" volatile uint32_t i9100_storage_reboot_ready;
extern "C" volatile uint32_t i9100_storage_reboot_request;
extern "C" void fixture_fault(unsigned);
extern "C" void fixture_clear_fault(void);
extern "C" unsigned r146_worker_pending(void *);
extern "C" unsigned r146_worker_callbacks_active(void *);
extern "C" uintptr_t r146_storage_worker(void *);

extern "C" void r149_chain_event(const char *tag){pe_host_event(tag);}

/* Linker boundary wraps: they only record/order the call and invoke the real
 * production implementation. No success value is fabricated. */
extern "C" int __real_i9100_emmc_alias_devices(uint32_t[4],uint64_t[2]);
extern "C" int __wrap_i9100_emmc_alias_devices(uint32_t n[4],uint64_t t[2])
{pe_host_event("alias-devices-before");int rc=__real_i9100_emmc_alias_devices(n,t);
 pe_host_event(rc?"alias-devices-error":"alias-devices-ok");return rc;}
extern "C" int __real_i9100_emmc_alias_seal_data(const uint32_t[4],const uint64_t[2]);
extern "C" int __wrap_i9100_emmc_alias_seal_data(const uint32_t n[4],const uint64_t t[2])
{pe_host_event("alias-seal-data-before");int rc=__real_i9100_emmc_alias_seal_data(n,t);
 pe_host_event(rc?"alias-seal-data-error":"alias-seal-data-ok");return rc;}
extern "C" void __real_i9100_usbcdc_set_root_state(unsigned int);
extern "C" void __wrap_i9100_usbcdc_set_root_state(unsigned int state)
{pe_host_event((std::string("usb-root-state-")+std::to_string(state)).c_str());__real_i9100_usbcdc_set_root_state(state);}
extern "C" void __real_IOSleep(unsigned);
extern "C" void __wrap_IOSleep(unsigned ms)
{
 if(ms==5000&&r149_c_escape_armed()){
  pe_host_event("vfs-maintenance-escape");
  r149_c_escape_now(); /* pure leaf escape; no C++ RAII frame is crossed */
 }
 __real_IOSleep(ms);
}

/* Real C++ storage bridge used by the C vnode facet. */
extern "C" int r149_storage_open_data_rw(void)
{
 IOMedia *data=chain_role_media("10");
 if(!chain.storage||!data)return ENXIO;
 bool ok=chain.storage->open(data,0,kIOStorageAccessReaderWriter);
 return ok?0:EIO;
}
extern "C" int r149_storage_close_data(void)
{
 IOMedia *data=chain_role_media("10");
 if(!chain.storage||!data||!chain.storage->isOpen(data))return EIO;
 chain.storage->close(data);
 return chain.storage->isOpen(data)?EIO:0;
}

static std::mutex r149_xfer_lock;static std::condition_variable r149_xfer_cv;
static unsigned r149_xfer_callbacks;static IOReturn r149_xfer_error;static uint64_t r149_xfer_bytes;
static std::atomic<IOMemoryDescriptor *> r149_active_buffer{nullptr};
static std::atomic<bool> r149_transfer_pause_mode{false};
static std::mutex r149_pause_lock;static std::condition_variable r149_pause_cv;
static bool r149_pause_entered=false,r149_pause_release=false;
static uint64_t r149_last_actual_bytes;static uint8_t r149_last_prefix[8];static unsigned r149_last_callbacks;
static std::vector<IOMemoryDescriptor *> r149_retained_buffers;
static void r149_transfer_completed(void *,void *,IOReturn e,UInt64 bytes)
{
 {std::lock_guard<std::mutex> lock(r149_xfer_lock);r149_xfer_error=e;r149_xfer_bytes=bytes;r149_xfer_callbacks++;r149_xfer_cv.notify_all();}
 if(r149_transfer_pause_mode.load()){
  std::unique_lock<std::mutex> lock(r149_pause_lock);r149_pause_entered=true;r149_pause_cv.notify_all();
  r149_pause_cv.wait(lock,[]{return r149_pause_release;});
 }
}
static IOStorageCompletion r149_transfer_complete={nullptr,r149_transfer_completed,nullptr};
static int r149_transfer(bool writing,IOMedia *media,uint64_t start,size_t bytes)
{
 IOMemoryDescriptor *buffer=new IOMemoryDescriptor;buffer->payload.resize(bytes);buffer->direction=writing?kIODirectionOut:kIODirectionIn;
 for(size_t i=0;i<bytes;i++)buffer->payload[i]=(uint8_t)(i*17U+5U);
 {std::lock_guard<std::mutex> lock(r149_xfer_lock);r149_xfer_callbacks=0;r149_xfer_bytes=UINT64_MAX;r149_xfer_error=-1000;}
 r149_active_buffer.store(buffer);
 if(writing)chain.storage->write(media,start,buffer,nullptr,&r149_transfer_complete);
 else chain.storage->read(media,start,buffer,nullptr,&r149_transfer_complete);
 {std::unique_lock<std::mutex> lock(r149_xfer_lock);
  if(!r149_xfer_cv.wait_for(lock,std::chrono::seconds(5),[]{return r149_xfer_callbacks==1;})){
   r149_retained_buffers.push_back(buffer);r149_active_buffer.store(nullptr);return -1001;}}
 bool returned=false;
 for(unsigned n=0;n<2000;n++){
  if(buffer->refs==1&&!buffer->prepared){returned=true;break;}
  std::this_thread::sleep_for(std::chrono::milliseconds(1));
 }
 if(!returned){
  r149_retained_buffers.push_back(buffer);r149_active_buffer.store(nullptr);
  pe_host_event("transfer-buffer-release-timeout");return -1002;
 }
 pe_host_event("transfer-buffer-refs-returned-one");
 r149_last_actual_bytes=r149_xfer_bytes;r149_last_callbacks=r149_xfer_callbacks;
 memset(r149_last_prefix,0,sizeof(r149_last_prefix));
 if(!writing&&buffer->payload.size()>=8)memcpy(r149_last_prefix,buffer->payload.data(),8);
 int result=r149_xfer_error;
 delete buffer;r149_active_buffer.store(nullptr);
 return result;
}
extern "C" int r149_storage_write_data_once(void)
{
 IOMedia *data=chain_role_media("10");if(!chain.storage||!data)return ENXIO;
 return r149_transfer(true,data,3489792ULL*512U,512);
}
extern "C" int r149_storage_read_system_once(void)
{
 IOMedia *sys=chain_role_media("9");if(!chain.storage||!sys)return ENXIO;
 return r149_transfer(false,sys,(344064ULL+2ULL)*512U,512);
}

struct R149Chain {
 PEWorld *world=nullptr;
 IOMedia *system=nullptr,*data=nullptr;
 uint32_t numbers[4]={0,0,0,0};
 uint64_t tickets[2]={0,0};
 int sysminor=-1,datminor=-1;
};
static R149Chain start_internal_chain()
{
 R149Chain out;
 args_on();arg_bootdata.present=1;arg_bootdata.value=1;internal_selected();reset_chain_state();
 const char *source=getenv("I9100_EMMC_HISTORICAL_SOURCE");assert(source);
 i9100_emmc_boot_contract contract;uint8_t wire[256];
 attempt(source,&contract);assert(!i9100_emmc_boot_encode(&contract,wire));
 chosen_set_contract(wire);
 out.world=drive_pe_new();
 check_tail(false,false);
 pump_registry();
 require_chain_complete();
 require_exact_parent_identity();
 require_exact_consumer_media_ledger();
 out.system=chain_role_media("9");out.data=chain_role_media("10");
 assert(out.system&&out.data);
 char name[128]={0};dev_t dev=0;u_int32_t flags=0;
 assert(IOFindBSDRoot(name,sizeof(name),&dev,&flags)==kIOReturnSuccess);
 require_rootfind_system(name,dev,flags);
 out.sysminor=i9100_test_minor_id_of(out.system);
 out.datminor=i9100_test_minor_id_of(out.data);
 assert(out.sysminor>=0&&out.datminor>=0&&out.sysminor!=out.datminor);
 assert(!i9100_emmc_alias_devices(out.numbers,out.tickets));
 assert(out.numbers[0]==14&&out.numbers[2]==14);
 assert(out.numbers[1]==(uint32_t)out.sysminor&&out.numbers[3]==(uint32_t)out.datminor);
 assert(out.numbers[1]!=out.numbers[3]&&out.tickets[0]&&out.tickets[1]&&out.tickets[0]!=out.tickets[1]);
 assert(chain.storage->open(out.system,0,kIOStorageAccessReader));
 r149_c_configure(out.numbers[0],out.numbers[1],out.numbers[2],out.numbers[3]);
 r149_c_reset_model();
 pe_host_event("r149-chain-ready-actual-alias");
 return out;
}
static void finish_internal(R149Chain &ctx)
{
 chosen_clear_contract();
 retained_world=ctx.world;
 retain_boot_debt();
}
static void finish_nointernal(PEWorld *w)
{
 teardown_world(w);
 quiet();
}
static int finish_process(const char *scenario)
{
 if(const char *dump=getenv("I9100_PE_EVENT_DUMP")){
  FILE *f=fopen(dump,"wb");
  if(f){
   for(auto &e:pe_events)fprintf(f,"EV %s\n",e.c_str());
   for(auto &l:pe_logs)fprintf(f,"LOG %s\n",l.c_str());
   fclose(f);
  }
 }
 printf("PASS emmc-hfs-chain %s\n",scenario);
 int leaks=__lsan_do_recoverable_leak_check();
 fprintf(stderr,"R149_EXPLICIT_LSAN=%d\n",leaks);
 fflush(stdout);fflush(stderr);_exit(leaks?86:0);
}
static void require_mount_success_shape()
{
 assert(r149_c_diag(1)==2&&r149_c_diag(7)==1);
 assert(r149_c_fs_mounts()==1&&r149_c_copyins()==0&&r149_c_mounts()==1);
 assert(r149_c_mounted_here()&&r149_c_device_opens()==1);
 assert(r149_c_thread_allocs()==1);
 IOMedia *data=chain_role_media("10");
 assert(data&&chain.storage->isOpen(data));
 assert(evidx("vfs-open-data-before")>=0&&evidx("vfs-open-data-ok")>evidx("vfs-open-data-before"));
 pe_host_event("r149-vfs-request-validated-hfs-disk-facet");
}
static void scenario_maintenance(const char *name,unsigned expected)
{
 R149Chain ctx=start_internal_chain();
 if(!strcmp(name,"maint-root-rw"))r149_c_set_root_rw();
 else if(!strcmp(name,"maint-var-nonempty"))r149_c_set_var_nonempty();
 else if(!strcmp(name,"maint-var-symlink"))r149_c_set_var_symlink();
 else if(!strcmp(name,"maint-wrong-data-node"))r149_c_set_wrong_data_node();
 else if(!strcmp(name,"maint-rootdev-mismatch"))r149_c_set_wrong_root_node();
 else if(!strcmp(name,"maint-journal-missing"))r149_c_set_journal_missing();
 else if(!strcmp(name,"maint-data-minor-drift")){
  ctx.data->setProperty("BSD Minor",(uint64_t)ctx.datminor+1U,32);
 }else if(!strcmp(name,"maint-ticket-invalidate")){
  i9100_emmc_alias_invalidate(ctx.data);
 }
 unsigned writes_before=fixture_sector_writes();
 int rc=r149_c_bootstrap();
 assert(rc==(int)expected);
 assert(fixture_sector_writes()==writes_before);
 assert(r149_c_diag(1)==3&&r149_c_diag(2)==expected);
 assert(r149_c_fs_mounts()==0||!strcmp(name,"maint-journal-missing"));
 assert(i9100_storage_reboot_gate!=I9100_STORAGE_REBOOT_READY);
 assert(evidx("vfs-maintenance-escape")>=0);
 pe_host_event((std::string("maintenance-errno-")+std::to_string(rc)).c_str());
 finish_internal(ctx);
}

int main(int argc,char **argv)
{
 alarm(40);
 if(argc>1){
  const char *legacy[]={"pe-default","pe-explicit-sd","pe-rootdev-fallback","pe-parent-zero","pe-parent-illegal","pe-parent-on-first","pe-shared-illegal","pe-single-missing","pe-internal-root","chain-internal-root","chain-delayed-root","chain-driver-attach-fail","chain-storage-attach-fail","chain-devfs-node-fail","chain-revoke-stale-ticket","chain-duplicate-publish-rejected","chain-iomalloc-failure","chain-negative-matrix","pe-internal-leading-star","pe-internal-wrongcase","pe-internal-no-contract","pe-internal-wrong-class","pe-internal-wrong-length","pe-internal-nonreviewed","pe-internal-corrupt","pe-internal-gate-zero","pe-internal-gate-missing","pe-boot-once","pe-observer-selfrefuse","pe-observer-ignored-default","chain-lsan-negative-control"};
  for(const char *x:legacy)if(!strcmp(argv[1],x))return r146_original_rootchain_main(argc,argv);
 }
 assert(argc>1);const char *sc=argv[1];
 m.interrupts=true;assert(i9100_emmc_alias_prepare());
 static std::mutex *retained_gate=host_locks.begin()->second;assert(retained_gate);
 m.locks=0;m.count=0;reset_args();reset_chain_state();

 if(!strcmp(sc,"sd-default-nointernal")){
  rd_present=1;strcpy(root_rd,"disk0s1");
  const char *source=getenv("I9100_EMMC_HISTORICAL_SOURCE");assert(source);
  i9100_emmc_boot_contract contract;attempt(source,&contract);
  PEWorld *w=drive_pe_new();check_tail(true,true);
  r149_c_configure(14,0,14,1);r149_c_reset_model();
  int rc=r149_c_bootstrap();assert(rc==0);
  assert(r149_c_lookup_calls()==0&&r149_c_fs_mounts()==0&&r149_c_unmounts()==0);
  assert(r149_c_diag(7)==0&&i9100_storage_reboot_gate==0);
  finish_nointernal(w);
 }
 else if(!strcmp(sc,"internal-mount-success")){
  R149Chain ctx=start_internal_chain();
  int rc=r149_c_bootstrap();assert(rc==0);
  require_mount_success_shape();
  assert(i9100_storage_reboot_gate==I9100_STORAGE_REBOOT_READY);
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"internal-shutdown-success")){
  R149Chain ctx=start_internal_chain();
  assert(r149_c_bootstrap()==0);require_mount_success_shape();
  unsigned flush0=fixture_flushes();unsigned writes0=fixture_sector_writes();
  r149_c_shutdown_request(2);r149_c_shutdown_poll();
  assert(r149_c_work_enqueued()==1&&r149_c_shutdowns()==0&&r149_c_unmounts()==0);
  assert(fixture_flushes()==flush0&&fixture_sector_writes()==writes0);
  assert(i9100_storage_reboot_ready==I9100_STORAGE_REBOOT_PREPARING);
  r149_c_shutdown_worker();
  assert(r149_c_shutdowns()==1&&r149_c_suspends()==1);
  assert(r149_c_unmounts()==1&&r149_c_closed()==1&&r149_c_device_opens()==0);
  assert(i9100_storage_reboot_ready==I9100_STORAGE_REBOOT_READY);
  assert(IOService::getResourceService()->getProperty("i9100-system-media")==nullptr);
  assert(IOService::getResourceService()->getProperty("i9100-data-media")==nullptr);
  assert(fixture_flushes()>flush0);
  assert(evidx("vfs-close-data-before")>=0&&evidx("vfs-close-data-ok")>evidx("vfs-close-data-before"));
  assert(evidx("alias-seal-data-before")>evidx("vfs-close-data-ok"));
  assert(evidx("alias-seal-data-ok")>evidx("alias-seal-data-before"));
  unsigned enq=r149_c_work_enqueued();r149_c_shutdown_poll();assert(r149_c_work_enqueued()==enq);
  int write_rc=r149_storage_write_data_once();
  assert(write_rc!=0&&fixture_sector_writes()==writes0);
  assert(r149_last_actual_bytes==0&&r149_last_callbacks==1);
  i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
  uint8_t one[512]={0};
  assert(i9100_emmc_native_write_data(native,3489792ULL,1,one)==I9100_EMMC_DIRTY);
  assert(fixture_sector_writes()==writes0);
  assert(r149_storage_read_system_once()==0);
  assert(r149_last_actual_bytes==512&&r149_last_callbacks==1);
  assert(r149_last_prefix[0]=='H'&&r149_last_prefix[1]=='X');
  pe_host_event("r149-shutdown-seal-writeblocked-systemread-verified");
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"transfer-paused-release")){
  R149Chain ctx=start_internal_chain();
  IOMedia *sys=chain_role_media("9");assert(sys);
  r149_transfer_pause_mode.store(true);
  {std::lock_guard<std::mutex> lock(r149_pause_lock);r149_pause_entered=false;r149_pause_release=false;}
  std::atomic<bool> returned{false};int rc=-999;
  std::thread helper([&](){rc=r149_transfer(false,sys,(344064ULL+2ULL)*512U,512);returned=true;});
  {std::unique_lock<std::mutex> lock(r149_pause_lock);
   assert(r149_pause_cv.wait_for(lock,std::chrono::seconds(5),[]{return r149_pause_entered;}));}
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  assert(!returned.load());
  IOMemoryDescriptor *held=r149_active_buffer.load();assert(held&&held->refs==2&&!held->prepared);
  uintptr_t wp=r146_storage_worker(chain.storage);assert(wp);
  assert(r146_worker_pending((void *)wp)==1&&r146_worker_callbacks_active((void *)wp)==1);
  pe_host_event("paused-release-helper-held-verified");
  {std::lock_guard<std::mutex> lock(r149_pause_lock);r149_pause_release=true;r149_pause_cv.notify_all();}
  helper.join();r149_transfer_pause_mode.store(false);
  assert(returned.load()&&rc==0);
  assert(r149_last_actual_bytes==512&&r149_last_callbacks==1);
  assert(r149_last_prefix[0]=='H'&&r149_last_prefix[1]=='X');
  assert(evidx("transfer-buffer-refs-returned-one")>=0);
  pe_host_event("paused-release-caller-return-verified");
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"seal-busy-data-open")){
  R149Chain ctx=start_internal_chain();
  assert(r149_c_bootstrap()==0);require_mount_success_shape();
  uint32_t n[4];uint64_t t[2];assert(!i9100_emmc_alias_devices(n,t));
  int rc=i9100_emmc_alias_seal_data(n,t);
  assert(rc==I9100_EMMC_BUSY);
  assert(i9100_storage_reboot_ready!=I9100_STORAGE_REBOOT_READY);
  assert(IOService::getResourceService()->getProperty("i9100-system-media")==ctx.system);
  pe_host_event("direct-seal-busy-data-open-verified");
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"validator-journal-disable")){
  R149Chain ctx=start_internal_chain();
  int rc=r149_c_validate_journal_disable();
  assert(rc==EPERM);
  assert(r149_c_fs_mounts()==0&&r149_c_mounts()==0);
  pe_host_event("validator-journal-disable-rejected");
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"shutdown-unmount-fail")||!strcmp(sc,"shutdown-suspend-fail")||!strcmp(sc,"shutdown-native-flush-fail")){
  R149Chain ctx=start_internal_chain();
  assert(r149_c_bootstrap()==0);require_mount_success_shape();
  if(!strcmp(sc,"shutdown-unmount-fail"))r149_c_set_unmount_error(1);
  if(!strcmp(sc,"shutdown-suspend-fail"))r149_c_set_suspend_error(1);
  if(!strcmp(sc,"shutdown-native-flush-fail"))fixture_fault(3);
  r149_c_shutdown_request(2);r149_c_shutdown_poll();
  assert(r149_c_work_enqueued()==1);
  r149_c_shutdown_worker();
  assert(i9100_storage_reboot_ready==I9100_STORAGE_REBOOT_FAILED);
  assert(i9100_storage_reboot_gate==I9100_STORAGE_REBOOT_FAILED);
  assert(r149_c_shutdown_diag(1)==7&&r149_c_shutdown_diag(2)!=0);
  unsigned enq=r149_c_work_enqueued();r149_c_shutdown_poll();assert(r149_c_work_enqueued()==enq);
  pe_host_event((std::string(sc)+"-resetblocked-verified").c_str());
  fixture_clear_fault();
  finish_internal(ctx);
 }
 else if(!strcmp(sc,"maint-root-rw")||!strcmp(sc,"maint-var-nonempty")||!strcmp(sc,"maint-var-symlink")||!strcmp(sc,"maint-wrong-data-node")||!strcmp(sc,"maint-rootdev-mismatch")||!strcmp(sc,"maint-journal-missing")||!strcmp(sc,"maint-data-minor-drift")||!strcmp(sc,"maint-ticket-invalidate")){
  unsigned expected=EIO;
  if(!strcmp(sc,"maint-root-rw"))expected=EROFS;
  else if(!strcmp(sc,"maint-rootdev-mismatch"))expected=EXDEV;
  else if(!strcmp(sc,"maint-var-nonempty"))expected=ENOTEMPTY;
  else if(!strcmp(sc,"maint-var-symlink"))expected=EBUSY;
  else if(!strcmp(sc,"maint-wrong-data-node"))expected=EXDEV;
  else if(!strcmp(sc,"maint-journal-missing"))expected=EINVAL;
  else expected=(!strcmp(sc,"maint-ticket-invalidate")?ENXIO:EXDEV);
  scenario_maintenance(sc,expected);
 }
 else {fprintf(stderr,"unknown scenario %s\n",sc);return 2;}
 return finish_process(sc);
}
