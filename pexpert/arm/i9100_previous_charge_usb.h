#ifndef I9100_PREVIOUS_CHARGE_USB_H
#define I9100_PREVIOUS_CHARGE_USB_H
#include <stdint.h>

/* Copy only the two existing charger records from the already mapped
 * retention page. Keep invalid/old bytes for diagnosis; do not grant the
 * serial reader access to excluded physical RAM or modify the original. */
#define I9100_PREVIOUS_CHARGE_USB_WORDS 68U
static inline void i9100_previous_charge_usb_capture(uint32_t out[68],
                                                    const volatile uint32_t *page)
{
 out[0]=1;out[1]=0;out[2]=page?1U:0U;out[3]=0;
 for(unsigned n=4;n<68;n++)out[n]=0;
 if(page){
  for(unsigned record=0;record<2;record++){
   const volatile uint32_t *slot=page+(record?0x400U:0x300U)/4U;
   uint32_t magic=slot[0],sequence=slot[3],checksum=slot[31];
   __sync_synchronize();
   for(unsigned n=0;n<32;n++)out[4+record*32+n]=slot[n];
   __sync_synchronize();
   if(magic==0x55533949U && sequence && slot[0]==magic &&
      slot[3]==sequence && slot[31]==checksum &&
      out[4+record*32]==magic && out[7+record*32]==sequence &&
      out[35+record*32]==checksum)out[3]|=1U<<record;
  }
 }
 __sync_synchronize();out[1]=1;__sync_synchronize();
}
#endif
