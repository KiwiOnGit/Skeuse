/* septool load|bag : the seploader's steps run one at a time; never starts keybagd */
#define main seploader_main
#include "skeuse_seploader.c"
#undef main
int main(int c,char**v){
  setvbuf(stdout,0,_IONBF,0);
  if(c<2)return 2;
  if(v[1][0]=='b'){init_system_keybag();return 0;}
  if(v[1][0]!='l'&&v[1][0]!='r')return 2; int sel=v[1][0]=='r'?8:7;
  size_t n=0;void*b=read_file_all(c>2?v[2]:"/usr/standalone/firmware/sep-firmware.img4",&n);if(!b){printf("no file\n");return 1;}
  io_service_t s=IOServiceGetMatchingService(0,IOServiceMatching("AppleSEPManager"));printf("read %zu, service %x\n",n,s);if(!s)return 1;
  io_connect_t k=0;kern_return_t r=IOServiceOpen(s,mach_task_self_,0,&k);printf("open %x\n",r);
  if(!r){r=IOConnectCallStructMethod(k,sel,b,n,0,0);printf("loadSEP %x\n",r);IOServiceClose(k);}
  return r!=0;}
