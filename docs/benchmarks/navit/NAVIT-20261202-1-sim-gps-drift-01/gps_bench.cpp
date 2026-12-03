#include "navigation/GpsDriftModel.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>
int main(){
  using namespace p1::navigation; std::vector<double> perRun;
  for(int run=0;run<7;++run){ GpsDriftModel m(20261202+run); GpsFix f; double sink=0;
    auto t0=std::chrono::steady_clock::now();
    for(int i=0;i<200000;++i){ m.sample(30.593+i*1e-7,114.305,1.0,f); sink+=f.latitudeDeg; }
    auto t1=std::chrono::steady_clock::now();
    perRun.push_back(std::chrono::duration<double,std::nano>(t1-t0).count()/200000); if(sink==0)return 1; }
  std::vector<double> s=perRun; std::sort(s.begin(),s.end());
  std::printf("runs=%zu warmup=0 samples/run=200000 median_ns=%.1f min_ns=%.1f max_ns=%.1f\n",s.size(),s[s.size()/2],s.front(),s.back());
}
