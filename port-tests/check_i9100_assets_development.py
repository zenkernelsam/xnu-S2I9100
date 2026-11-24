#!/usr/bin/env python3
"""Actual scoped query helper with modeled user copies; no device or policy."""
import json,os,subprocess,sys,hashlib
from pathlib import Path
from datetime import datetime
if os.environ.get("I9100_CPU_CAPPED")!="1":
 os.execvpe("taskset",["taskset","-c","0-13","nice","-n10","ionice","-c2","-n7",sys.executable,"-B",__file__],dict(os.environ,I9100_CPU_CAPPED="1"))
repo=Path(__file__).resolve().parents[1];out=repo/"out"/("assets-dev-check-"+datetime.now().strftime("%Y%m%d-%H%M%S"));out.mkdir()
code=r'''
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include "i9100_assets_development.h"
struct model{uint32_t words[12];const char *name,*path;unsigned reads,strings,writes,fail,unterminated;uint64_t decision;};
static int rd(void *c,uint32_t a,void *p,unsigned n){
 struct model *m=c;m->reads++;assert(a==0x1100 && n==48);
 if(m->fail==1)return 14;memcpy(p,m->words,n);return 0;}
static int st(void *c,uint32_t a,char *p,unsigned n){
 struct model *m=c;m->strings++;assert(a==0x1300 || a==0x1400);
 if(m->fail==2 || (m->fail==3 && a==0x1400))return 14;
 if(m->unterminated){memset(p,'a',n);return 0;}
 const char *s=a==0x1300?m->name:m->path;if(strlen(s)>=n)return 63;
 memcpy(p,s,strlen(s)+1);return 0;}
static int wr(void *c,uint32_t a,const void *p,unsigned n){
 struct model *m=c;m->writes++;assert(a==0x1200 && n==8);
 if(m->fail==4)return 14;memcpy(&m->decision,p,8);return 0;}
static struct model base(void){
 struct model m={0};m.words[0]=0x1200;m.words[2]=42;m.words[4]=0x1300;
 m.words[6]=1;m.words[8]=0x1400;m.words[10]=1;
 m.name="file-write-data";m.path="/var/mobile/Media/PhotoData/Photos.sqlite";m.decision=0xabcdef0123456789ULL;return m;}
static int call(struct model *m,const char *caller,const char *policy,int op,unsigned providers,int enabled,int error){
 struct i9100_assets_query_io io={m,rd,st,wr};return i9100_assets_query_development(caller,policy,op,providers,enabled,error,42,0x1100,&io);}
int main(void){
 const char *accepted[]={"/var/mobile/Media/PhotoData","/var/mobile/Media/PhotoData/Photos.sqlite",
  "/var/mobile/Media/PhotoData/Photos.sqlite.aside","/var/mobile/Media/PhotoData/Photos.sqlite-wal",
  "/var/mobile/Media/PhotoData/sub/file"};
 for(unsigned n=0;n<5;n++){struct model m=base();m.path=accepted[n];assert(!call(&m,"assetsd","Sandbox",2,0,1,103) && m.writes==1 && m.decision==0);}
 const char *rejected[]={"/var/mobile/Media/PhotoDataX","/var/mobile/Media/PhotoData/../Library",
  "/var/mobile/Media/PhotoData/./Photos.sqlite","/var/mobile/Media/PhotoData//Photos.sqlite",
  "/var/mobile/Media/PhotoData/","/var/mobile/Media/CameraRoll","/AppleInternal"};
 for(unsigned n=0;n<7;n++){struct model m=base();m.path=rejected[n];assert(call(&m,"assetsd","Sandbox",2,0,1,103)==103 && !m.writes);}
 for(unsigned n=0;n<9;n++){
  struct model m=base();const char *caller="assetsd",*policy="Sandbox";int op=2,enabled=1,error=103;unsigned providers=0;
  if(n==0)caller="SpringBoard";if(n==1)policy="Other";if(n==2)op=1;
  if(n==3)enabled=0;if(n==4)enabled=2;if(n==5)providers=1;
  if(n==6)error=13;if(n==7)caller=0;if(n==8)policy=0;
  assert(call(&m,caller,policy,op,providers,enabled,error)==error && !m.reads && !m.writes);
 }
 for(unsigned n=0;n<10;n++){
  struct model m=base();
  if(n<6)m.words[n*2+1]=1;
  if(n==6)m.words[2]=43;if(n==7)m.words[6]=2;
  if(n==8)m.words[10]=0;if(n==9)m.words[0]=0x3ffffff9;
  assert(call(&m,"assetsd","Sandbox",2,0,1,103)==103 && !m.writes);
 }
 for(unsigned n=1;n<=4;n++){
  struct model m=base();m.fail=n;int r=call(&m,"assetsd","Sandbox",2,0,1,103);
  assert(r==(n==4?14:103));assert(m.decision==0xabcdef0123456789ULL && m.writes==(n==4));
 }
 {struct model m=base();m.unterminated=1;assert(call(&m,"assetsd","Sandbox",2,0,1,103)==103 && !m.writes);}
 {struct model m=base();m.name="file-read-data";assert(call(&m,"assetsd","Sandbox",2,0,1,103)==103 && !m.writes);}
 puts("PASS 37 scoped/no-provider/ABI/path/copy decisions; rejected calls never publish allow, copyout errors preserved");
 return 0;
}
'''
(out/"check.c").write_text(code)
commands=[["clang","-O1","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all",
 "-I"+str(repo/"security"),str(out/"check.c"),"-o",str(out/"check")],[str(out/"check")]]
for n,command in enumerate(commands):
 r=subprocess.run(command,text=True,capture_output=True);(out/f"command-{n}.log").write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
(out/"result.json").write_text(json.dumps(dict(result="PASS",hardware=False,cases=37,
 source_sha256=hashlib.sha256((repo/"security/i9100_assets_development.h").read_bytes()).hexdigest()),indent=2)+"\n")
print("EVIDENCE",out)
