/* Loads the A7 camera firmware, powers the ISP on, prints module parameters of both cameras, powers off. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdint.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <mach/mach.h>
typedef int (*scal_t)(unsigned,unsigned,const uint64_t*,unsigned,uint64_t*,unsigned*);
typedef int (*meth_t)(unsigned,unsigned,const uint64_t*,unsigned,const void*,size_t,uint64_t*,unsigned*,void*,size_t*);
#define P(...) do{printf(__VA_ARGS__);fflush(stdout);fsync(1);}while(0)
int main(int c,char**v){
 void*h=dlopen("/System/Library/Frameworks/IOKit.framework/IOKit",2);
 extern void*IOServiceMatching(const char*); extern unsigned IOServiceGetMatchingService(unsigned,void*); extern int IOServiceOpen(unsigned,unsigned,unsigned,unsigned*), IOServiceClose(unsigned);
 int(*op)(unsigned,unsigned,unsigned,unsigned*)=dlsym(h,"IOServiceOpen"); int(*cl)(unsigned)=dlsym(h,"IOServiceClose");
 scal_t S=dlsym(h,"IOConnectCallScalarMethod"); meth_t M=dlsym(h,"IOConnectCallMethod");
 unsigned s=IOServiceGetMatchingService(0,IOServiceMatching("AppleH6CamIn")),cn=0; P("service %x\n",s); if(!s) return 1;
 int r=IOServiceOpen(s,mach_task_self(),0,&cn); P("open %x\n",r); if(r) return 1;
 uint64_t in[4]={0},out[2]={0}; unsigned n;
 r=S(cn,0,in,1,0,0); P("sel0 open %x\n",r); if(r) goto end;
 r=S(cn,10,0,0,0,0); P("sel10 power #1 %x\n",r);
 if(r){ int f=open(v[1],O_RDONLY); struct stat st; if(f<0||fstat(f,&st)){P("no firmware\n");goto cls;} uint8_t*b=malloc(st.st_size); if(read(f,b,st.st_size)!=st.st_size) goto cls;
  in[0]=(uintptr_t)b; in[1]=st.st_size; in[2]=0; P("loading %d bytes\n",(int)st.st_size); r=S(cn,6,in,3,0,0); P("sel6 load %x\n",r); if(r) goto cls;
  r=S(cn,10,0,0,0,0); P("sel10 power #2 %x\n",r); if(r) goto cls; }
 for(int i=0;i<80;i++){ n=1; out[0]=0; r=S(cn,4,0,0,out,&n); if(out[0]) break; usleep(100000);} P("sel4 %x powered=%d\n",r,(int)out[0]);
 if(out[0]) for(int ch=0;ch<2;ch++){ uint8_t m[0x364]; memset(m,0,sizeof m); size_t l=sizeof m; in[0]=ch; r=M(cn,13,in,1,0,0,0,0,m,&l);
  P("ch%d sel13 %x len %x sensor=%04x mod=%04x var=%u\n  ",ch,r,(unsigned)l,m[6]|m[7]<<8,m[10]|m[11]<<8,*(unsigned*)(m+0x35c)); for(int i=0;i<48;i++) P("%02x",m[i]); P("\n"); }
 if(out[0]) for(int ch=0;ch<2;ch++){ const char*fn=ch?"OV9762_setfile_7152_01XX.bin":"IMX164_setfile_8121_01XX.bin"; int f=open(fn,O_RDONLY); struct stat st; if(f<0||fstat(f,&st)) continue; uint8_t*b=malloc(st.st_size); read(f,b,st.st_size); close(f);
  in[0]=(uintptr_t)b; in[1]=st.st_size; in[2]=ch; r=S(cn,7,in,3,0,0); P("ch%d setfile %x\n",ch,r);
  for(int i=0;i<16;i++){ uint32_t ci[0x74/4]={0}; size_t l=0x74; in[0]=ch; in[1]=i; r=M(cn,31,in,2,0,0,0,0,ci,&l); if(r){P("ch%d cfg%d err %x\n",ch,i,r); break;} P("ch%d cfg%d:",ch,i); for(int k=0;k<14;k++) P(" %u",ci[k]); P("\n"); } }
cls: ;
end: P("close %x\n",IOServiceClose(cn)); return 0; }
