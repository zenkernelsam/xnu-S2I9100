#ifndef I9100_RTC_TIME_H
#define I9100_RTC_TIME_H
#include <stdint.h>
/* MAX8997 RTC @0x06, observed CONTROL BCD_EN bit0 / MODEL24 bit1.
 * Accept binary 12/24-hour and packed-BCD 24-hour data without rewriting
 * the clock, mode, alarm, UPDATE, WTSR or SMPL. Actual binary12 hours are
 * 1..12 plus PM bit6; 12 AM is 0 and 12 PM is 12 after conversion.
 * Samsung's legacy low-nibble-plus-PM decoder omits that boundary; BCD12 is unqualified
 * and remains rejected. Local epoch is RTC seconds since 2000. */
static inline int i9100_rtc_number(unsigned raw,unsigned bcd,unsigned *number)
{
 if(bcd){
  if((raw&15U)>9U || (raw>>4)>9U)return 0;
  raw=(raw>>4)*10U+(raw&15U);
 }
 *number=raw;return 1;
}
static inline int i9100_rtc_decode(const uint8_t data[7],unsigned control,uint64_t *seconds)
{
 if(!data || !seconds || (control&3U)==1U ||
    !data[3] || data[3]>64U || (data[3]&(data[3]-1U)))return 0;
 unsigned bcd=control&1U,second,minute,hour,month,year,day;
 unsigned mode24=control&2U,hour_mask=mode24?(bcd?0x3fU:0x1fU):0x0fU;
 if(data[2]&~(hour_mask|0x40U))return 0;
 if(!i9100_rtc_number(data[0],bcd,&second) || second>=60U ||
    !i9100_rtc_number(data[1],bcd,&minute) || minute>=60U ||
    !i9100_rtc_number(data[2]&hour_mask,bcd,&hour) ||
    (mode24?hour>=24U:(!hour || hour>12U)) ||
    !i9100_rtc_number(data[4],bcd,&month) || !month || month>12U ||
    !i9100_rtc_number(data[5],bcd,&year) || year>(bcd?99U:127U) ||
    !i9100_rtc_number(data[6],bcd,&day) || !day)return 0;
 if(!mode24){if(hour==12U)hour=0;if(data[2]&0x40U)hour+=12U;}
 year+=2000U;
 const unsigned lengths[12]={31,28,31,30,31,30,31,31,30,31,30,31};
 unsigned leap=year%4U==0U && (year%100U!=0U || year%400U==0U);
 if(day>lengths[month-1U]+(month==2U && leap))return 0;
 uint64_t days=0;
 for(unsigned y=2000;y<year;y++)days+=365U+(y%4U==0U && (y%100U!=0U || y%400U==0U));
 for(unsigned m=1;m<month;m++)days+=lengths[m-1U]+(m==2U && leap);
 days+=day-1U;*seconds=((days*24U+hour)*60U+minute)*60U+second;return 1;
}
/* Unix epoch offset for 2000-01-01 00:00:00 UTC (10957 days * 86400s). */
#define I9100_RTC_UNIX_EPOCH_2000 946684800ULL
/* Wave 125F: Encode seconds since 2000-01-01 00:00:00 UTC into MAX8997 RTC
 * binary 24-hour 7-byte register layout (0x10..0x16). Supports 2000..2127. */
static inline int i9100_rtc_encode(uint64_t seconds_since_2000,uint8_t data[7])
{
 if(!data || seconds_since_2000>4039286399ULL)return 0;
 uint32_t s=(uint32_t)seconds_since_2000;
 uint32_t days=s/86400U;
 uint32_t rem=s%86400U;
 uint32_t hour=rem/3600U;rem%=3600U;
 uint32_t minute=rem/60U;
 uint32_t second=rem%60U;
 /* 2000-01-01 was Saturday (dow=6 in Sun=0..Sat=6). */
 uint32_t dow=(days+6U)%7U;
 uint32_t year=2000U;
 for(;;){
  uint32_t leap=(year%4U==0U && (year%100U!=0U || year%400U==0U))?1U:0U;
  uint32_t ydays=365U+leap;
  if(days<ydays)break;
  days-=ydays;year++;
  if(year>2127U)return 0;
 }
 const uint32_t lengths[12]={31,28,31,30,31,30,31,31,30,31,30,31};
 uint32_t leap=(year%4U==0U && (year%100U!=0U || year%400U==0U))?1U:0U;
 uint32_t month=1U;
 for(;month<=12U;month++){
  uint32_t mdays=lengths[month-1U]+((month==2U && leap)?1U:0U);
  if(days<mdays)break;
  days-=mdays;
 }
 if(month>12U)return 0;
 data[0]=(uint8_t)second;
 data[1]=(uint8_t)minute;
 data[2]=(uint8_t)hour;
 data[3]=(uint8_t)(1U<<dow);
 data[4]=(uint8_t)month;
 data[5]=(uint8_t)(year-2000U);
 data[6]=(uint8_t)(days+1U);
 return 1;
}
#endif
