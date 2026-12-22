#pragma once
#include <array>
#include <algorithm>
#include <cmath>

namespace golgo::host {
// Fourth-order Butterworth low-pass for replacement FM music only. Applying
// it at the chip clock also suppresses treble before host-rate resampling.
// The flat passband preserves bass and note envelopes without resonance.
class FmToneFilter {
public:
 using State=std::array<double,4>;
 void configure(unsigned sample_rate) {
  const double cutoff=std::min(4500.0,sample_rate*.4);
  const double k=std::tan(3.14159265358979323846*cutoff/sample_rate);
  constexpr double quality[]{0.541196100146197,1.306562964876377};
  for(unsigned i=0;i<2;++i) {
   const double norm=1/(1+k/quality[i]+k*k);
   coefficients_[i]={k*k*norm,2*(k*k-1)*norm,(1-k/quality[i]+k*k)*norm};
  }
  state_={};
 }
 double sample(double value) {
  for(unsigned i=0;i<2;++i) {
   const auto& c=coefficients_[i];auto& a=state_[2*i];auto& b=state_[2*i+1];
   const double output=c[0]*value+a;
   a=2*c[0]*value-c[1]*output+b;b=c[0]*value-c[2]*output;value=output;
  }
  return value;
 }
 State& state() {return state_;}
private:
 std::array<std::array<double,3>,2> coefficients_{};
 State state_{};
};
}
