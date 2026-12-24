/* surf: list global IOSurfaces; write each >=600x900 one as half-size PPM /private/var/tmp/s<ID>.ppm */
typedef unsigned int u32; typedef unsigned char u8;
extern int printf(const char*,...); extern int sprintf(char*,const char*,...); extern void*dlopen(const char*,int); extern void*dlsym(void*,const char*);
extern int open(const char*,int,...); extern long write(int,const void*,u32); extern int close(int);
static u8 row[4096];
int main(void){void*h=dlopen("/System/Library/PrivateFrameworks/IOSurface.framework/IOSurface",2);
#define S(r,n,a) r(*n)a=dlsym(h,"IOSurface" #n)
 S(void*,Lookup,(u32));S(u32,GetWidth,(void*));S(u32,GetHeight,(void*));S(u32,GetBytesPerRow,(void*));S(u32,GetPixelFormat,(void*));S(void*,GetBaseAddress,(void*));S(int,Lock,(void*,u32,u32*));S(int,Unlock,(void*,u32,u32*));S(u32,GetUseCount,(void*));S(u32,GetSeed,(void*));
 int saved=0;
 for(u32 id=1;id<1500;id++){void*s=Lookup(id);if(!s)continue;u32 w=GetWidth(s),H=GetHeight(s),b=GetBytesPerRow(s),f=GetPixelFormat(s);
  int full=w>=600&&H>=900&&b>=w*4&&saved<6;int r=Lock(s,1,0);u8*p=GetBaseAddress(s);u32 nz=0,n=0;
  if(!r&&p)for(u32 y=0;y<H;y+=8)for(u32 x=0;x+4<=b;x+=64){n++;if(*(u32*)(p+y*b+x)&0xffffff)nz++;}
  printf("id %u %ux%u bpr %u fmt %c%c%c%c use %u seed %u nonblack %u/%u\n",id,w,H,b,f>>24,f>>16&255,f>>8&255,f&255,GetUseCount?GetUseCount(s):0,GetSeed?GetSeed(s):0,nz,n);
  if(full&&!r&&p){char q[64];sprintf(q,"/private/var/tmp/s%u.ppm",id);int fd=open(q,0x601,0644);char t[32];int l=sprintf(t,"P6\n%u %u\n255\n",w/2,H/2);write(fd,t,l);
   for(u32 y=0;y+1<H;y+=2){for(u32 x=0;x<w/2;x++){u8*c=p+y*b+x*8;row[x*3]=c[2];row[x*3+1]=c[1];row[x*3+2]=c[0];}write(fd,row,w/2*3);}close(fd);saved++;}
  if(!r)Unlock(s,1,0);}
 return 0;}
