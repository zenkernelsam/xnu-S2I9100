#ifndef I9100_NOTES_BACKGROUND_H
#define I9100_NOTES_BACKGROUND_H
/* The original Notes draws its 320pt top-bar image at a point despite a
 * measured 360pt navigation bar. Use its received bounds with UIImage's
 * original rectangle API. Only the verified ARM32 Notes startup is patched. */
volatile uint32_t i9100_notes_background_diag[20]={2};
static volatile UInt32 i9100_notes_background_guard;
#include "i9100_notes_keyboard_width.h"
static void i9100_notes_background_mov(uint8_t *out,unsigned reg,uint32_t value)
{
 for(unsigned n=0;n<2;n++){
  unsigned v=(value>>(n*16))&65535U;
  uint16_t pair[2]={(uint16_t)((n?0xf2c0U:0xf240U)|((v>>12)&15U)|(((v>>11)&1U)<<10)),
   (uint16_t)((((v>>8)&7U)<<12)|(reg<<8)|(v&255U))};
  memcpy(out+n*4,pair,4);
 }
}
#include "i9100_notes_keyboard_transform.h"
static void i9100_notes_background_code(uint8_t out[64],uint32_t header,uint32_t slide)
{
 /* Independent encoding: port-tests/notes-navbar-template.s. Original
  * method prologue retains incoming width/height at r7+8/+12. */
 static const uint8_t bytes[64]={
  0x84,0xb0,0xd7,0xf8,0x08,0xc0,0xcd,0xf8,0x00,0xc0,0xd7,0xf8,0x0c,0xc0,0xcd,0xf8,
  0x04,0xc0,0x11,0x20,0x02,0x90,0x4f,0xf0,0x7e,0x50,0x03,0x90,0x20,0x46,0x40,0xf2,
  0x00,0x01,0xc0,0xf2,0x00,0x01,0x00,0x22,0x00,0x23,0x40,0xf2,0x00,0x0c,0xc0,0xf2,
  0x00,0x0c,0xe0,0x47,0x04,0xb0,0x40,0xf2,0x00,0x0c,0xc0,0xf2,0x00,0x0c,0x60,0x47};
 memcpy(out,bytes,64);
 i9100_notes_background_mov(out+30,1,0x333addf1U+slide);
 i9100_notes_background_mov(out+42,12,header+0x2df84U);
 i9100_notes_background_mov(out+54,12,header+0x1bb77U);
}
static void i9100_notes_artwork_code(uint8_t out[104],uint32_t slide)
{
 static const uint8_t bytes[104]={
  0x2d,0xe9,0xff,0x5f,0xef,0xf3,0x00,0x8c,0x82,0xb0,0xcd,0xf8,0x00,0xc0,0x2d,0xed,
  0x10,0x0b,0x6d,0xed,0x20,0x0b,0x82,0xb0,0xf1,0xee,0x10,0xca,0xcd,0xf8,0x00,0xc0,
  0x40,0xf2,0x00,0x00,0xc0,0xf2,0x00,0x00,0x40,0xf2,0x00,0x01,0xc0,0xf2,0x00,0x01,
  0x4f,0xf0,0x80,0x42,0x40,0xf2,0x00,0x0c,0xc0,0xf2,0x00,0x0c,0xe0,0x47,0xdd,0xf8,
  0x00,0xc0,0xe1,0xee,0x10,0xca,0x02,0xb0,0xfd,0xec,0x20,0x0b,0xbd,0xec,0x10,0x0b,
  0xdd,0xf8,0x00,0xc0,0x02,0xb0,0x8c,0xf3,0x00,0x8c,0xbd,0xe8,0xff,0x5f,0x10,0x46,
  0xdf,0xf8,0x00,0xf0,0,0,0,0};
 memcpy(out,bytes,104);
 i9100_notes_background_mov(out+32,0,0x397e78b0U+slide);
 i9100_notes_background_mov(out+40,1,0x333ae22cU+slide);
 i9100_notes_background_mov(out+52,12,0x3310e9c5U+slide);
 uint32_t target=0x32f4db31U+slide;memcpy(out+100,&target,4);
}
static int i9100_notes_background_prepare(proc_t p,unsigned pc,unsigned cpsr)
{
 static const uint8_t uuid[16]={0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d};
 static const uint8_t expected[8]={0x42,0xf2,0x8a,0x60,0x4f,0xf0,0x7e,0x55};
 static const uint8_t prologue[8]={0xb0,0xb5,0x02,0xaf,0x82,0xb0,0x42,0xf2};
 int canvas=0,native=0,abi=0;
 if(!p || !p->task || strcmp(p->p_comm,"MobileNotes") || memcmp(p->p_uuid,uuid,16) ||
    (cpsr&31U)!=16 || pc<4096 || pc>=0x40000000U ||
    current_task()!=p->task || current_map()!=get_task_map(p->task) || get_task_numacts(p->task)!=1 ||
    ml_at_interrupt_context() || !ml_get_interrupts_enabled() || get_preemption_level()!=0 ||
    !PE_parse_boot_argn("i9100uicanvas",&canvas,4) || canvas!=360 ||
    !PE_parse_boot_argn("i9100setupnative",&native,4) || native!=1 ||
    !PE_parse_boot_argn("i9100hidabi",&abi,4) || abi!=6)return 0;
 if(!OSCompareAndSwap(0,1,&i9100_notes_background_guard))return 0;
 volatile uint32_t *d=i9100_notes_background_diag;
 if(d[2]==(uint32_t)p->p_pid && d[3]==(uint32_t)(uintptr_t)p->task &&
    d[4]==(uint32_t)p->p_idversion){i9100_notes_background_guard=0;return 0;}
 d[1]=1;d[2]=p->p_pid;d[3]=(uint32_t)(uintptr_t)p->task;d[4]=p->p_idversion;
 for(unsigned n=5;n<20;n++)d[n]=0;
 uint32_t dyld[21],image[3],mh[7],lc[2],header=0,slide=0,site=0,page=0;
 uint32_t art_site=0,art_page=0;
 uint8_t original[8],art_original[8],check[8],image_uuid[16],code[168];char selector[29];
 task_dyld_info_data_t info={0};mach_msg_type_number_t count=TASK_DYLD_INFO_COUNT;
 vm_map_t map=current_map();vm_map_offset_t address=4096;
 unsigned allocated=0,touched=0;int error=0;
 if(task_info(current_task(),TASK_DYLD_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS ||
    count!=TASK_DYLD_INFO_COUNT || info.all_image_info_format!=TASK_DYLD_ALL_IMAGE_INFO_32 ||
    info.all_image_info_addr<4096 || info.all_image_info_addr>0x3fffffacU ||
    info.all_image_info_size<84 || copyin(info.all_image_info_addr,dyld,84) ||
    dyld[0]<12 || dyld[0]>15 || !dyld[1] || dyld[1]>512 || dyld[2]<4096 ||
    dyld[2]>0x3ffffff4U || (dyld[20]&4095U) || dyld[20]>0x0375b000U ||
    copyin(dyld[2],image,sizeof(image))){d[8]=1;goto done;}
 header=image[0];slide=dyld[20];d[5]=header;d[6]=slide;
 if(header<4096 || (header&4095U) || header>0x40000000U-0x3c000U ||
    copyin(header,mh,28) || mh[0]!=0xfeedfaceU || mh[1]!=12 || mh[3]!=2 ||
    mh[4]>128 || mh[5]<24 || mh[5]>16384){d[8]=2;goto done;}
 unsigned at=header+28,end=at+mh[5],matched=0;
 for(unsigned n=0;n<mh[4];n++){
  if(at>end-8 || copyin(at,lc,8) || lc[1]<8 || lc[1]>end-at){d[8]=2;goto done;}
  if(lc[0]==27 && lc[1]==24){
   if(copyin(at+8,image_uuid,16) || memcmp(image_uuid,uuid,16)){d[8]=2;goto done;}
   matched=1;break;
  }
  at+=lc[1];
 }
 if(!matched || copyin(header+0x1ba94U,check,8) || memcmp(check,prologue,8) ||
    copyin(0x333addf1U+slide,selector,26) ||
    memcmp(selector,"drawInRect:blendMode:alpha:",26)){d[8]=3;goto done;}
 site=header+0x1bb4aU;page=site&~4095U;d[7]=site;
 if(copyin(site,original,8) || memcmp(original,expected,8)){d[8]=3;goto done;}
 /* Match the exact public UIImage setter and original kitImageNamed
  * entry. The COW patch affects this Notes task only, not the shared cache. */
 static const uint8_t art_expected[8]={0x10,0x46,0xc7,0xf7,0x4b,0xbe,0x00,0xbf};
 static const uint8_t setter_expected[8]={0x10,0x46,0x79,0xf6,0x87,0xbf,0x00,0xbf};
 if(copyin(0x3310e9c4U+slide,check,8) || memcmp(check,setter_expected,8) ||
    copyin(0x333ae22cU+slide,selector,29) || memcmp(selector,"setPreferredSharedImageScale:",29)){
  d[8]=10;goto done;
 }
 art_site=0x32f85e94U+slide;art_page=art_site&~4095U;d[13]=art_site;
 if(copyin(art_site,art_original,8) || memcmp(art_original,art_expected,8)){d[8]=10;goto done;}
 kern_return_t kr=vm_map_enter(map,&address,4096,0,VM_FLAGS_ANYWHERE,VM_OBJECT_NULL,0,FALSE,
    VM_PROT_READ|VM_PROT_WRITE,VM_PROT_ALL,VM_INHERIT_COPY);
 d[9]=kr;if(kr!=KERN_SUCCESS){d[8]=4;goto done;}allocated=1;
 if(address<4096 || address>0x3ffff000U){d[8]=4;goto done;}
 d[10]=(uint32_t)address;i9100_notes_background_code(code,header,slide);
 d[14]=(uint32_t)address+64U;
 i9100_notes_artwork_code(code+64,slide);
 if(copyout(code,address,sizeof(code))){d[8]=5;goto done;}
 flush_dcache(address,sizeof(code),FALSE);invalidate_icache(address,sizeof(code),FALSE);
 kr=vm_map_protect(map,address,address+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
 d[9]=kr;if(kr!=KERN_SUCCESS){d[8]=6;goto done;}
 kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
 d[9]=kr;if(kr!=KERN_SUCCESS){d[8]=7;goto done;}
 /* Thumb PC-relative loads align PC+4 down to four bytes. This verified
  * site is halfword-aligned at +2; add two to reach the literal at site+4. */
 uint32_t branch[2]={0xf002f8dfU,(uint32_t)address+1U};touched=1;
 if(copyout(branch,site,8)){d[8]=8;goto restore;}
 flush_dcache(site,8,FALSE);invalidate_icache(site,8,FALSE);
 kr=vm_map_protect(map,page,page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);d[9]=kr;
 if(kr!=KERN_SUCCESS){d[8]=9;goto restore;}
 kr=vm_map_protect(map,art_page,art_page+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
 d[9]=kr;if(kr!=KERN_SUCCESS){d[8]=11;goto restore;}
 branch[0]=0xf000f8dfU;branch[1]=(uint32_t)address+65U;touched|=2U;
 if(copyout(branch,art_site,8)){d[8]=12;goto restore;}
 flush_dcache(art_site,8,FALSE);invalidate_icache(art_site,8,FALSE);
 kr=vm_map_protect(map,art_page,art_page+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);d[9]=kr;
 if(kr!=KERN_SUCCESS){d[8]=13;goto restore;}
 d[11]=d[15]=1;OSMemoryBarrier();d[1]=2;
 error=i9100_notes_keyboard_width_prepare(p,slide);
 if(!error)error=i9100_notes_keyboard_transform_prepare(p,slide);
 i9100_notes_background_guard=0;return error;
restore:
 for(unsigned n=0;n<2;n++)if(touched&(1U<<n)){
  unsigned target=n?art_site:site,pg=n?art_page:page;
  const uint8_t *saved=n?art_original:original;
  kr=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY,FALSE);
  if(kr==KERN_SUCCESS)kr=copyout(saved,target,8);
  if(kr==KERN_SUCCESS)touched&=~(1U<<n);else{d[12]=kr;error=EIO;}
  flush_dcache(target,8,FALSE);invalidate_icache(target,8,FALSE);
  kr=vm_map_protect(map,pg,pg+4096,VM_PROT_READ|VM_PROT_EXECUTE,FALSE);
  if(kr!=KERN_SUCCESS){d[12]=kr;error=EIO;}
 }
done:
 if(allocated && !touched)vm_map_remove(map,address,address+4096,0);
 OSMemoryBarrier();d[1]=3;i9100_notes_background_guard=0;return error;
}
#endif
