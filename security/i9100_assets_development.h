#ifndef I9100_ASSETS_DEVELOPMENT_H
#define I9100_ASSETS_DEVELOPMENT_H
/* Explicit development compatibility for the original iOS6 pathname query.
 * No Seatbelt implementation or capability is created. Only assetsd's own
 * PhotoData write query is covered when the entire MAC policy table is empty.
 * File permissions, protection and TCC remain separate from this query. */
struct i9100_assets_query_io {
 void *cookie;
 int (*read)(void *,uint32_t,void *,unsigned);
 int (*string)(void *,uint32_t,char *,unsigned);
 int (*write)(void *,uint32_t,const void *,unsigned);
};
static int i9100_assets_query_terminated(const char *text,unsigned bytes)
{
 for(unsigned n=0;n<bytes;n++)if(!text[n])return 1;
 return 0;
}
static int i9100_assets_query_path(const char *path)
{
 static const char base[]="/var/mobile/Media/PhotoData";
 if(!path || strncmp(path,base,sizeof(base)-1))return 0;
 const char *p=path+sizeof(base)-1;
 if(*p && *p!='/')return 0;
 while(*p){
  if(*p++!='/')return 0;
  const char *start=p;
  while(*p && *p!='/')p++;
  unsigned n=(unsigned)(p-start);
  if(!n || (n==1 && start[0]=='.') ||
     (n==2 && start[0]=='.' && start[1]=='.'))return 0;
 }
 return 1;
}
static int i9100_assets_query_development(const char *caller,const char *policy,
 int operation,unsigned providers,int enabled,int original,unsigned pid,
 uint32_t address,const struct i9100_assets_query_io *io)
{
 if(enabled!=1 || providers || original!=103 || operation!=2 || !pid ||
    !caller || strcmp(caller,"assetsd") || !policy || strcmp(policy,"Sandbox") ||
    !io || !io->read || !io->string || !io->write ||
    address<0x1000U || address>0x3fffffd0U)return original;
 uint32_t w[12]={0};char name[64]={0},path[256]={0};
 if(io->read(io->cookie,address,w,sizeof(w)))return original;
 /* Six u64 fields: decision pointer, target pid, operation, pathname
  * filter, path pointer, NO_REPORT. High words must not be truncated. */
 if(w[1] || w[3] || w[5] || w[7] || w[9] || w[11] ||
    w[2]!=pid || w[6]!=1U || w[10]!=1U ||
    w[0]<0x1000U || w[0]>0x3ffffff8U ||
    w[4]<0x1000U || w[4]>=0x40000000U ||
    w[8]<0x1000U || w[8]>=0x40000000U)return original;
 if(io->string(io->cookie,w[4],name,sizeof(name)) ||
    io->string(io->cookie,w[8],path,sizeof(path)))return original;
 if(!i9100_assets_query_terminated(name,sizeof(name)) ||
    !i9100_assets_query_terminated(path,sizeof(path)) ||
    strcmp(name,"file-write-data") || !i9100_assets_query_path(path))return original;
 uint64_t decision=0;
 return io->write(io->cookie,w[0],&decision,sizeof(decision));
}
#endif
