#ifndef I9100_SCALED_FRAME_H
#define I9100_SCALED_FRAME_H
#include <stdint.h>
/* Exact 4/3 output mapping for an integer 360x600 BGRA render canvas.
 * Physical FIMD remains 480x800. Interpolate packed channels with weights/16;
 * no floating point, allocation, source writes or unbounded input footprint. */
static inline uint32_t i9100_blend4(uint32_t a,uint32_t b,uint32_t c,uint32_t d,
 unsigned wx,unsigned wy)
{
 unsigned wa=(4U-wx)*(4U-wy),wb=wx*(4U-wy),wc=(4U-wx)*wy,wd=wx*wy;
 uint32_t rb=((a&0x00ff00ffU)*wa+(b&0x00ff00ffU)*wb+(c&0x00ff00ffU)*wc+(d&0x00ff00ffU)*wd+0x00080008U);
 uint32_t ga=(((a>>8)&0x00ff00ffU)*wa+((b>>8)&0x00ff00ffU)*wb+((c>>8)&0x00ff00ffU)*wc+((d>>8)&0x00ff00ffU)*wd+0x00080008U);
 return ((rb>>4)&0x00ff00ffU)|((ga<<4)&0xff00ff00U);
}
static inline uint32_t i9100_blend2h(uint32_t a,uint32_t b,unsigned wx)
{
 unsigned wa=(4U-wx)*4U,wb=wx*4U;
 uint32_t rb=((a&0x00ff00ffU)*wa+(b&0x00ff00ffU)*wb+0x00080008U);
 uint32_t ga=(((a>>8)&0x00ff00ffU)*wa+((b>>8)&0x00ff00ffU)*wb+0x00080008U);
 return ((rb>>4)&0x00ff00ffU)|((ga<<4)&0xff00ff00U);
}
static inline int i9100_expand_canvas(volatile uint32_t *destination,const uint8_t *source,
 uint32_t bytes,uint32_t stride)
{
 if(!destination || !source || (((uintptr_t)destination|(uintptr_t)source)&3U) || stride<1440U || (stride&3U) ||
    (uint64_t)stride*599U+1440U>bytes)return 0;
 uintptr_t dest=(uintptr_t)destination,src=(uintptr_t)source;
 uint64_t span=(uint64_t)stride*599U+1440U;
 if(span>UINTPTR_MAX-src || 1536000U>UINTPTR_MAX-dest ||
    (src<dest+1536000U && dest<src+span))return 0;
 /* Compute each 480-pixel row into cacheable stack RAM with 4-pixel unrolled
  * 4:3 fixed weights (0, 3, 2, 1)/4, then burst-copy to WTHRU framebuffer.
  * Bit-exact with the scalar i9100_blend4 formula for all 384,000 pixels. */
 uint32_t line[480];
 for(unsigned y=0;y<800;y++){
  unsigned py=y*3U,sy=py>>2,wy=py&3U,ny=sy<599?sy+1:sy;
  const uint32_t *a=(const uint32_t *)(source+(uint64_t)sy*stride);
  const uint32_t *b=(const uint32_t *)(source+(uint64_t)ny*stride);
  uint32_t *out=line;
  if(wy==0U){
   for(unsigned s=0;s<357U;s+=3U,out+=4U){
    uint32_t a0=a[s],a1=a[s+1U],a2=a[s+2U],a3=a[s+3U];
    out[0]=a0;
    out[1]=i9100_blend2h(a0,a1,3U);
    out[2]=i9100_blend2h(a1,a2,2U);
    out[3]=i9100_blend2h(a2,a3,1U);
   }
   uint32_t a0=a[357],a1=a[358],a2=a[359];
   out[0]=a0;
   out[1]=i9100_blend2h(a0,a1,3U);
   out[2]=i9100_blend2h(a1,a2,2U);
   out[3]=i9100_blend2h(a2,a2,1U);
  }else{
   for(unsigned s=0;s<357U;s+=3U,out+=4U){
    uint32_t a0=a[s],a1=a[s+1U],a2=a[s+2U],a3=a[s+3U];
    uint32_t b0=b[s],b1=b[s+1U],b2=b[s+2U],b3=b[s+3U];
    out[0]=i9100_blend4(a0,a1,b0,b1,0U,wy);
    out[1]=i9100_blend4(a0,a1,b0,b1,3U,wy);
    out[2]=i9100_blend4(a1,a2,b1,b2,2U,wy);
    out[3]=i9100_blend4(a2,a3,b2,b3,1U,wy);
   }
   uint32_t a0=a[357],a1=a[358],a2=a[359];
   uint32_t b0=b[357],b1=b[358],b2=b[359];
   out[0]=i9100_blend4(a0,a1,b0,b1,0U,wy);
   out[1]=i9100_blend4(a0,a1,b0,b1,3U,wy);
   out[2]=i9100_blend4(a1,a2,b1,b2,2U,wy);
   out[3]=i9100_blend4(a2,a2,b2,b2,1U,wy);
  }
  __builtin_memcpy((void *)(uintptr_t)(destination+y*480U),line,sizeof(line));
 }
 return 1;
}
#endif
