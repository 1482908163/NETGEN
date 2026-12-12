#ifndef NETGEN_MAPPING_POLICY_HPP
#define NETGEN_MAPPING_POLICY_HPP
#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace netgen {
struct MappingPlan { int threads; double gain; };

// Only the owner touches this record, outside the parallel region. Sample
// unsplit calls to learn whole-rule costs; never feed a split back into its
// own counterfactual. The other calls use a cached longest-first permutation.
struct MappingCostHistory {
  int threads=0, samples=0, trials=0, heavy=-1;
  unsigned calls=0, opportunities=0;
  std::vector<int> order;
  std::vector<double> cost;
  double whole=0, split=0, overhead=0, copy=0, total=0;
  double publish=0, validate=0;
  bool useful=false;
  void Start(int p,int n) {
    if(p!=threads || int(order.size())!=n) {
      *this=MappingCostHistory{};
      threads=p; order.resize(n); cost.assign(n,0);
      std::iota(order.begin(),order.end(),0);
    }
    ++calls;
  }
  bool Sample() const {return samples<3 || calls%16==0;}
  static double Smooth(double old,double x,int seen) {
    return seen ? old+0.25*(x-old) : x;
  }
  void Learn(const std::vector<double> &times,double wall,double gap,double copies) {
    if(!std::isfinite(wall+gap+copies) || wall<=0) return;
    total=0;
    for(int i:order) {
      cost[i]=Smooth(cost[i],times[i],samples);
      total+=cost[i];
    }
    std::sort(order.begin(),order.end(),[&](int i,int j) {
      return cost[i]!=cost[j] ? cost[i]>cost[j] : i<j;
    });
    whole=Smooth(whole,wall,samples);
    overhead=Smooth(overhead,gap,samples);
    copy=Smooth(copy,copies/threads,samples);
    ++samples;
    int leader=order.front();
    if(leader!=heavy) {
      heavy=leader; trials=0; useful=false; // keep the bucket's probe budget
      split=publish=validate=0;
    }
  }
  // Only a rule longer than a balanced worker load can justify splitting.
  // A losing bucket gets sparse re-probes instead of paying on every call.
  bool Split(bool &probe) {
    probe=false;
    if(samples<3 || heavy<0 || cost[heavy]<=total/threads+overhead+copy) return false;
    ++opportunities;
    if(useful && validate>publish && split<whole) return true;
    probe=(opportunities==1 || opportunities%32==0);
    return probe;
  }
  void Feedback(double wall,double jobs,double snapshot,double validation,int helped) {
    split=Smooth(split,wall,trials);
    publish=Smooth(publish,snapshot/std::max(1.0,jobs),trials);
    validate=Smooth(validate,validation/std::max(1.0,jobs),trials);
    ++trials;
    useful=helped>0 && validate>publish && split<whole;
  }
  // Simulate indivisible rules on the requested team. A single heavy rule
  // therefore cannot justify borrowing cores merely by raising total work.
  double Makespan(int p) const {
    std::vector<double> load(p,0.0);
    for(int i:order) *std::min_element(load.begin(),load.end())+=cost[i];
    return *std::max_element(load.begin(),load.end());
  }
  MappingPlan Choose(int current,int capacity,double restart,int faces) const {
    MappingPlan best{current,0};
    if(samples<3 || current!=threads || capacity<=current || faces<1) return best;
    // Bounded forecast, not a guarantee that all remaining faces are alike.
    const int horizon=std::min(128,faces);
    const double base=Makespan(current);
    for(int p=current+1;p<=std::min(capacity,int(cost.size()));++p) {
      double saving=base-Makespan(p)-(p-current)*copy-overhead;
      double net=horizon*saving-2*restart;
      if(net>best.gain) best={p,net};
    }
    return best;
  }
};
inline int MappingBucket(int tolerance,int points,int faces) {
  int p=0,f=0;
  while(points>1) {points>>=1;++p;}
  while(faces>1) {faces>>=1;++f;}
  return tolerance*1024+std::min(31,p)*32+std::min(31,f);
}
}
#endif
