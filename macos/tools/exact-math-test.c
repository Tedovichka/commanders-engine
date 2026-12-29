// The arm64 instructions that wwmath.h takes in place of gamemath's software paths (WWMath_Exact_Sqrtf, _Sqrt, _Lrintf,
// _Lrint) against those paths, bit for bit: 30 million random bit patterns of each, the special values, and the
// quarters around the halves. Built against the libgm.a of a build of the app:
//   xcrun clang -O2 -arch arm64 macos/tools/exact-math-test.c build/macos/gamemath/libgm.a -o /tmp/exact-math-test
// The last line is the count of the differences, 0 on an Apple Silicon Mac (17 Nov 2026).
#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
float gm_sqrtf(float); double gm_sqrt(double); long gm_lrintf(float); long gm_lrint(double);
static uint64_t s=0x9E3779B97F4A7C15ull; static uint64_t rnd(void){ s^=s<<13; s^=s>>7; s^=s<<17; return s; }
static uint32_t fb(float f){uint32_t u;memcpy(&u,&f,4);return u;} static uint64_t db(double d){uint64_t u;memcpy(&u,&d,8);return u;}
int main(void){
  long bad=0; const long N=30000000;
  const uint32_t edge[]={0,0x80000000u,1,0x007fffff,0x00800000,0x3f800000,0x3effffff,0x3f000000,0x3f000001,0x3fc00000,0x40200000,0xbf000000,0xbfc00000,0x7f7fffff,0xff7fffff,0x7f800000,0xff800000,0x7fc00000,0xffc00000,0x7f800001,0x5f000000,0xdf000000,0x5effffff,0x4f000000,0xcf000000,0x4b000000,0x4b000001,0x4a7fffff};
  for(long i=0;i<N+(long)(sizeof edge/sizeof *edge);i++){
    uint32_t u = i<N ? (uint32_t)rnd() : edge[i-N]; float f; memcpy(&f,&u,4);
    float a=gm_sqrtf(f), b=__builtin_sqrtf(f);
    int nanA=(fb(a)&0x7fffffff)>0x7f800000, nanB=(fb(b)&0x7fffffff)>0x7f800000;
    if(!(nanA&&nanB) && fb(a)!=fb(b)){ if(bad++<10) printf("sqrtf %08x: %08x %08x\n",u,fb(a),fb(b)); }
    long la=gm_lrintf(f), lb=vcvtnd_s64_f64((double)f);
    if(la!=lb){ if(bad++<10) printf("lrintf %08x: %ld %ld\n",u,la,lb); }
    uint64_t v = i<N ? rnd() : ((uint64_t)edge[i-N]<<32)|edge[i-N]; double d; memcpy(&d,&v,8);
    if(i<N && (i&3)==0){ d=(double)f*1.0000001; }  // doubles near floats too
    double da=gm_sqrt(d), dc=__builtin_sqrt(d);
    int nA=(db(da)&0x7fffffffffffffffull)>0x7ff0000000000000ull, nB=(db(dc)&0x7fffffffffffffffull)>0x7ff0000000000000ull;
    if(!(nA&&nB) && db(da)!=db(dc)){ if(bad++<10) printf("sqrt %016llx: %016llx %016llx\n",(unsigned long long)db(d),(unsigned long long)db(da),(unsigned long long)db(dc)); }
    long ma=gm_lrint(d), mb=vcvtnd_s64_f64(d);
    if(ma!=mb){ if(bad++<10) printf("lrint %016llx: %ld %ld\n",(unsigned long long)db(d),ma,mb); }
  }
  // the fractions around the halves, where the rounding to the even integer shows
  for(int k=-2000000;k<=2000000;k++){ float f=k*0.25f; if(gm_lrintf(f)!=vcvtnd_s64_f64((double)f)){ if(bad++<10) printf("lrintf quarter %g\n",f);} double d=k*0.25; if(gm_lrint(d)!=vcvtnd_s64_f64(d)){ if(bad++<10) printf("lrint quarter %g\n",d);} }
  printf("%ld differences in %ld values of each\n",bad,N); return bad!=0; }
