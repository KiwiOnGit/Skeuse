/* skstack <pid>...: print every thread's call stack (raw addresses) of a 32-bit process. Read only. */
typedef unsigned int u32;
extern int printf(const char*,...); extern int atoi(const char*);
extern u32 mach_task_self_; extern int task_for_pid(u32,int,u32*);
extern int task_threads(u32,u32**,u32*); extern int thread_get_state(u32,int,u32*,u32*);
extern int vm_read_overwrite(u32,u32,u32,u32,u32*); extern int task_info(u32,int,u32*,u32*);
extern const void*_dyld_get_image_header(u32); extern const char*_dyld_get_image_name(u32); extern u32 _dyld_image_count(void);
static int rd(u32 t,u32 a,void*b,u32 n){u32 o=n;return vm_read_overwrite(t,a,n,(u32)b,&o);}
int main(int c,char**v){
  for(u32 i=0;i<_dyld_image_count();i++){const char*n=_dyld_get_image_name(i);u32 h=(u32)_dyld_get_image_header(i);if(h>=0x30000000)printf("cacheimg %x %s\n",h,n);}
  for(int k=1;k<c;k++){u32 t=0,*th,n=0;int r=task_for_pid(mach_task_self_,atoi(v[k]),&t);
    printf("== pid %s tfp=%d\n",v[k],r); if(r)continue;
    u32 di[8]={0},dc=5; if(!task_info(t,17,di,&dc)){u32 a[4]; if(!rd(t,di[0],a,16))for(u32 i=0;i<a[1]&&i<600;i++){u32 e[3];char p[200];if(rd(t,a[2]+12*i,e,12))break;if(e[0]>=0x30000000&&e[0]<0x40000000)continue;p[0]=0;for(int j=0;j<199;j++){if(rd(t,e[1]+j,p+j,1)){p[j]=0;break;}if(!p[j])break;}p[199]=0;printf("img %x %s\n",e[0],p);}}
    if(task_threads(t,&th,&n))continue;
    for(u32 i=0;i<n;i++){u32 s[17],sc=17;if(thread_get_state(th[i],1,s,&sc))continue;
      printf("T%u pc %x lr %x r0 %x r1 %x r2 %x r3 %x r12 %x bt",i,s[15],s[14],s[0],s[1],s[2],s[3],s[12]);
      u32 f=s[7];for(int d=0;d<48&&f&&!(f&3);d++){u32 w[2];if(rd(t,f,w,8))break;printf(" %x",w[1]);if(w[0]<=f)break;f=w[0];}
      printf("\n");}}
  return 0;}
