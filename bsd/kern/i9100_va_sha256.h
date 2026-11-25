#ifndef I9100_VA_SHA256_H
#define I9100_VA_SHA256_H
#include <stdint.h>
#include <string.h>
/* FIPS 180-4 SHA-256 for bounded decoded-file integrity. No global crypto
 * provider is available at this early iOS6 load point. Local state only,
 * no allocation, hardware assumptions, file IO or authentication claims. */
static uint32_t i9100_va_sha_rotr(uint32_t x,unsigned n)
{return (x>>n)|(x<<(32U-n));}
static void i9100_va_sha_block(uint32_t h[8],const uint8_t block[64])
{
 static const uint32_t k[64]={
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
  0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
  0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
  0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
  0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
  0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
 uint32_t w[64];
 for(unsigned n=0;n<16;n++)w[n]=((uint32_t)block[n*4]<<24)|
  ((uint32_t)block[n*4+1]<<16)|((uint32_t)block[n*4+2]<<8)|block[n*4+3];
 for(unsigned n=16;n<64;n++){
  uint32_t a=w[n-15],b=w[n-2];
  w[n]=w[n-16]+(i9100_va_sha_rotr(a,7)^i9100_va_sha_rotr(a,18)^(a>>3))+
   w[n-7]+(i9100_va_sha_rotr(b,17)^i9100_va_sha_rotr(b,19)^(b>>10));
 }
 uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],j=h[7];
 for(unsigned n=0;n<64;n++){
  uint32_t t1=j+(i9100_va_sha_rotr(e,6)^i9100_va_sha_rotr(e,11)^i9100_va_sha_rotr(e,25))+
   ((e&f)^((~e)&g))+k[n]+w[n];
  uint32_t t2=(i9100_va_sha_rotr(a,2)^i9100_va_sha_rotr(a,13)^i9100_va_sha_rotr(a,22))+
   ((a&b)^(a&c)^(b&c));
  j=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
 }
 h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=j;
}
static int i9100_va_sha256(const uint8_t *bytes,unsigned size,uint8_t digest[32])
{
 if(!bytes || !digest || size>65536U)return 0;
 uint32_t h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
  0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
 unsigned at=0;
 while(size-at>=64){i9100_va_sha_block(h,bytes+at);at+=64;}
 uint8_t tail[128]={0};unsigned left=size-at;
 memcpy(tail,bytes+at,left);tail[left]=0x80;
 unsigned blocks=left<56?1U:2U;
 uint64_t bits=(uint64_t)size*8U;
 for(unsigned n=0;n<8;n++)tail[blocks*64-1U-n]=(uint8_t)(bits>>(n*8U));
 i9100_va_sha_block(h,tail);
 if(blocks==2)i9100_va_sha_block(h,tail+64);
 for(unsigned n=0;n<8;n++)for(unsigned b=0;b<4;b++)digest[n*4+b]=(uint8_t)(h[n]>>(24U-b*8U));
 return 1;
}
#endif
