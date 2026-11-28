#ifndef I9100_PREVIOUS_CHARGE_CLOCK_H
#define I9100_PREVIOUS_CHARGE_CLOCK_H
#include "i9100_charge_clock_record.h"

/* Passive boot copy only. The serial reader receives this bounded BSS copy,
 * never the excluded page. Keep raw invalid bytes and leave retention intact. */
#define I9100_PREVIOUS_CHARGE_CLOCK_WORDS (4U+I9CR_PAIRS*2U*I9CR_WORDS)
static inline void i9100_previous_charge_clock_capture(
 uint32_t out[I9100_PREVIOUS_CHARGE_CLOCK_WORDS],const volatile uint32_t *page)
{
 out[0]=1;out[1]=0;out[2]=page?1U:0U;out[3]=0;
 for(unsigned n=4;n<I9100_PREVIOUS_CHARGE_CLOCK_WORDS;n++)out[n]=0;
 if(page)for(unsigned pair=0;pair<I9CR_PAIRS;pair++)for(unsigned kind=0;kind<2;kind++){
  unsigned index=pair*2U+kind;const volatile uint32_t *slot=page+i9cr_word_offset(pair,kind);
  uint32_t *copy=out+4U+index*I9CR_WORDS;
  for(unsigned n=0;n<I9CR_WORDS;n++)copy[n]=slot[n];__sync_synchronize();
  unsigned stable=1;
  for(unsigned n=0;n<I9CR_WORDS;n++)if(copy[n]!=slot[n])stable=0;
  struct I9100ChargeClockRecord record;memcpy(&record,copy,sizeof(record));
  if(stable && i9cr_valid(&record,kind) &&
     ((record.flags&I9CR_SLOT_MASK)>>I9CR_SLOT_SHIFT)==pair)out[3]|=1U<<index;
 }
 __sync_synchronize();out[1]=1;__sync_synchronize();
}
#endif
