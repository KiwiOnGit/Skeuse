typedef unsigned int u32; typedef unsigned long long u64;
extern int printf(const char*,...); extern void*dlopen(const char*,int); extern void*dlsym(void*,const char*); extern u64 mach_absolute_time(void);
static volatile u32 n; static u64 first,last;
static void cb(void*fb,u64 a,u64 b,u64 c,u64 d,void*ctx){u64 t=mach_absolute_time();if(!n)first=t;last=t;n++;}
int main(void){void*h=dlopen("/System/Library/PrivateFrameworks/IOMobileFramebuffer.framework/IOMobileFramebuffer",2);
 #define F(x) void*x=dlsym(h,"IOMobileFramebuffer" #x); printf("%s %d\n",#x,x!=0)
 F(GetMainDisplay);F(EnableVSyncNotifications);F(DisableVSyncNotifications);F(GetVSyncRunLoopSource);
 if(!GetMainDisplay||!EnableVSyncNotifications)return 1; void*fb=0;int r=((int(*)(void**))GetMainDisplay)(&fb);printf("main %x fb %p\n",r,fb);if(r||!fb)return 1;
 void*D=(void*)-2;void*(*cur)(void)=dlsym(D,"CFRunLoopGetCurrent");void(*add)(void*,void*,void*)=dlsym(D,"CFRunLoopAddSource");int(*run)(void*,double,int)=dlsym(D,"CFRunLoopRunInMode");void**m=dlsym(D,"kCFRunLoopDefaultMode");
 if(GetVSyncRunLoopSource){void*s=((void*(*)(void*))GetVSyncRunLoopSource)(fb);printf("source %p\n",s);if(s)add(cur(),s,*m);}
 r=((int(*)(void*,void*,void*))EnableVSyncNotifications)(fb,cb,0);printf("enable %x\n",r);
 for(int i=0;i<2;i++){run(*m,1.0,0);printf("after %ds: %u vsyncs\n",i+1,n);}
 if(DisableVSyncNotifications)printf("disable %x\n",((int(*)(void*))DisableVSyncNotifications)(fb)); return 0;}
