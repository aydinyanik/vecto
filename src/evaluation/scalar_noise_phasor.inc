// Weighting and normalization adapted from Phacelle Noise.
// Copyright (c) 2025 Rune Skovbo Johansen
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
// Reference: https://www.shadertoy.com/view/t3KczR
double phasor_noise(Noise3 p,const ScalarNoiseSettings& n,int seed,bool volume) {
  const int x=int(std::floor(p.x)),y=int(std::floor(p.y)),z=volume?int(std::floor(p.z)):0;
  const int r=gabor_radius(n);
  const double angle=n.gabor_angle*kPi/180,c=std::cos(angle),s=std::sin(angle);
  const double phase_offset=std::remainder(n.phasor_phase,1.0);
  double real{},imag{},weight_sum{};
  // Weight is zero outside the anisotropic support ellipse(oid).
  const auto extent=gabor_extent(n,c,s);const double depth=kGaborSupport*n.gabor_bandwidth*(1+1e-9);
  const auto xs=cell_span(p.x,extent.x,x,r),ys=cell_span(p.y,extent.y,y,r);
  const auto zs=volume?cell_span(p.z,depth,z,r):CellSpan{};
  kernel_features(p,depth,xs,ys,zs,volume,seed,[&](int i,int j,int k,Noise3 d) {
    const double along=c*d.x+s*d.y,across=-s*d.x+c*d.y;
    const double radius_squared=(along*along+across*across*n.gabor_anisotropy*n.gabor_anisotropy+d.z*d.z)/
        (n.gabor_bandwidth*n.gabor_bandwidth);
    if(radius_squared>=9)return;
    // At the default bandwidth this is Phacelle's broad exp(-2*d*d)
    // bell, reaching zero at distance 1.5 instead of switching cells abruptly.
    const double weight=std::max(0.0,std::exp(-.5*radius_squared)-std::exp(-4.5));
    if(weight==0)return;
    const double phase=kTwoPi*(n.gabor_frequency*along+unit3(i,j,k,seed,0x967a889bu)+phase_offset);
    real+=weight*std::cos(phase);imag+=weight*std::sin(phase);weight_sum+=weight;
  });
  // Weight-normalized amplitude keeps weak/cancelling regions soft. One means
  // full phase normalization; zero retains the unnormalized blended waves.
  const double denominator=std::max((1-n.phasor_normalization)*weight_sum,std::hypot(real,imag));
  return denominator>1e-12?real/denominator:0;
}
