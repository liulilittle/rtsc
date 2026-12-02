#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>
#include "resample.h"
using namespace rtsc::client::detail;
static double T(int sw,int sh,int dw,int dh,int reps){
  std::vector<uint8_t> src(static_cast<size_t>(sw)*sh*4);
  for(size_t i=0;i<src.size();++i) src[i]=static_cast<uint8_t>(i*2654435761u>>24);
  std::vector<uint8_t> dst(static_cast<size_t>(dw)*dh*4,0);
  ScaleRect r; r.sw=sw;r.sh=sh;r.dw=dw;r.dh=dh;r.x1=dw;r.y1=dh;
  ResampleArea(src.data(),r,dst.data(),dw);
  double best=1e9;
  for(int k=0;k<5;++k){auto t0=std::chrono::steady_clock::now();
    for(int i=0;i<reps;++i) ResampleArea(src.data(),r,dst.data(),dw);
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count()/reps;
    if(ms<best)best=ms;}
  return best;
}
int main(){
  struct C{int sw,sh,dw,dh;const char*label;};
  static const C cs[]={
    {1280,1024,1904,1021,"real 1.4875x/0.997x"},
    {1280,1024,1904,1024,"mixed y 1:1"},
    {1920,1080,1536,864,"0.8x"},
    {3840,2160,1536,864,"0.4x 4K"},
    {1920,1080,2560,1075,"grow x shrink y"},
    {1280,1024,1904,1524,"both grow"},
  };
  for(const C&c:cs) std::printf("%-24s %4dx%-4d -> %4dx%-4d  %7.3f ms\n",c.label,c.sw,c.sh,c.dw,c.dh,T(c.sw,c.sh,c.dw,c.dh,5));
  return 0;
}
