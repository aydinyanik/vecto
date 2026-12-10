// SPDX-FileCopyrightText: 2011-2022 Blender Foundation
// SPDX-License-Identifier: Apache-2.0
// Adapted for Vecto's shared CPU/CUDA transport from Cycles' sobol_burley.h,
// sample/util.h and tables.h. License: licenses/Cycles-Sampling-LICENSE.txt.
// Burley, "Practical Hash-based Owen Scrambling", JCGT 9(4), 2020:
// https://jcgt.org/published/0009/04/01/ . Four-dimensional padding, shuffled
// indices and Owen scrambling preserve progressive power-of-two stratification.
#pragma once
#include <cstdint>

#if defined(__CUDACC__)
#define SOLID_SAMPLE_FN __device__ __forceinline__
#else
#define SOLID_SAMPLE_FN constexpr inline
#endif

namespace vecto::solid {
SOLID_SAMPLE_FN std::uint32_t sample_reverse(std::uint32_t n) {
#if defined(__CUDACC__)
  return __brev(n);
#else
  n=((n>>1)&0x55555555u)|((n&0x55555555u)<<1);
  n=((n>>2)&0x33333333u)|((n&0x33333333u)<<2);
  n=((n>>4)&0x0f0f0f0fu)|((n&0x0f0f0f0fu)<<4);
  n=((n>>8)&0x00ff00ffu)|((n&0x00ff00ffu)<<8);
  return (n>>16)|(n<<16);
#endif
}
SOLID_SAMPLE_FN std::uint32_t sample_sobol_transform(std::uint32_t n,unsigned dimension) {
  // Exact GF(2) factorizations of Cycles' first four direction matrices. Fixed
  // shifts/XORs replace the per-set-bit loop and lane-divergent constant loads.
  // Each mask eliminates one upper diagonal, in increasing shift order. Tests
  // check every basis vector against the original table, proving all 32-bit
  // indices equivalent; no sequence-length mask or additional state is needed.
  if (dimension==1) {
    n^=(n>>1)&0x55555555u;
    n^=(n>>2)&0x33333333u;
    n^=(n>>4)&0x0f0f0f0fu;
    n^=(n>>8)&0x00ff00ffu;
    n^=n>>16;
  } else if (dimension==2) {
    n^=(n>>1)&0x33333333u;
    n^=(n>>2)&0x3c3c3c3cu;
    n^=(n>>3)&0x0f0f0f0fu;
    n^=(n>>4)&0x0af50af5u;
    n^=(n>>5)&0x06060606u;
    n^=(n>>6)&0x00ff00ffu;
    n^=(n>>7)&0x00ff00ffu;
    n^=(n>>8)&0x0005fffau;
    n^=(n>>9)&0x00330033u;
    n^=(n>>10)&0x000f000fu;
    n^=(n>>11)&0x000f000fu;
    n^=(n>>12)&0x0009fff6u;
    n^=(n>>13)&0x00020002u;
    n^=(n>>14)&0x0003fffcu;
    n^=(n>>15)&0x0000ffffu;
    n^=(n>>16)&0x0000af55u;
    n^=(n>>17)&0x00006666u;
    n^=(n>>18)&0x00000f0fu;
    n^=(n>>19)&0x00000f0fu;
    n^=(n>>20)&0x000009f6u;
    n^=(n>>21)&0x00000202u;
    n^=(n>>22)&0x000003fcu;
    n^=(n>>23)&0x000000ffu;
    n^=(n>>24)&0x00000035u;
    n^=(n>>25)&0x00000075u;
    n^=(n>>26)&0x0000002cu;
    n^=(n>>28)&0x00000003u;
    n^=(n>>29)&0x00000006u;
    n^=(n>>30)&0x00000001u;
  } else if (dimension==3) {
    n^=(n>>1)&0x49249249u;
    n^=(n>>2)&0x0e38e38eu;
    n^=(n>>3)&0x04104104u;
    n^=(n>>4)&0x0f03f03fu;
    n^=(n>>5)&0x0406c06cu;
    n^=(n>>6)&0x01009009u;
    n^=(n>>7)&0x00012012u;
    n^=(n>>8)&0x0000aff5u;
    n^=(n>>9)&0x000076dcu;
    n^=(n>>10)&0x00001925u;
    n^=(n>>11)&0x00001493u;
    n^=(n>>12)&0x00000492u;
    n^=(n>>13)&0x00000249u;
    n^=(n>>14)&0x00000249u;
    n^=(n>>16)&0x0000ff50u;
    n^=(n>>17)&0x00005b1cu;
    n^=(n>>18)&0x00002db5u;
    n^=(n>>19)&0x0000048eu;
    n^=(n>>20)&0x00000dbcu;
    n^=(n>>21)&0x000006deu;
    n^=(n>>22)&0x000002dau;
    n^=(n>>23)&0x000001feu;
    n^=(n>>24)&0x00000024u;
    n^=(n>>25)&0x0000005bu;
  }
  return n;
}
SOLID_SAMPLE_FN std::uint32_t sample_hash(std::uint32_t n) {
  // PCG permutation used only to hash pixel/domain identities, never sample ordinals.
  n=n*747796405u+2891336453u;
  n=((n>>((n>>28u)+4u))^n)*277803737u;
  return (n>>22u)^n;
}
SOLID_SAMPLE_FN std::uint32_t sample_owen_reversed(std::uint32_t n,std::uint32_t seed) {
  n^=n*0x3d20adeau;n+=seed;n*=(seed>>16)|1u;
  n^=n*0x05526c56u;n^=n*0x53a22864u;
  return n;
}
struct SobolSampleGroup {
  std::uint32_t reversed_index{},seed{};
  SOLID_SAMPLE_FN std::uint32_t bits(unsigned dimension) const {
    const auto result=sample_sobol_transform(sample_reverse(reversed_index),dimension);
    const auto scramble=dimension==0 ? 0x39468210u : dimension==1 ? 0xe9d8a845u :
        dimension==2 ? 0x5f32b482u : 0x1524cc56u;
    return sample_reverse(sample_owen_reversed(result,seed^scramble));
  }
  SOLID_SAMPLE_FN float value(unsigned dimension) const {
    // Exactly [0,1), with the same 24-bit grid as HDR alias thresholds.
    return float(bits(dimension)>>8)*(1.f/16777216.f);
  }
  SOLID_SAMPLE_FN unsigned integer(unsigned dimension,unsigned count) const {
    // Unbiased integer mapping retains all 32 bits for large HDR alias tables.
    auto product=std::uint64_t(bits(dimension))*count;
    if (std::uint32_t(product)<count) {
      const auto threshold=(0u-count)%count;
      for (unsigned retry=1;std::uint32_t(product)<threshold;++retry) {
        // A rejection owns its own padded group, never another decision's dimension.
        const auto retry_seed=seed^sample_hash(retry);
        const SobolSampleGroup alternative{sample_owen_reversed(reversed_index,retry_seed),retry_seed};
        product=std::uint64_t(alternative.bits(dimension))*count;
      }
    }
    return unsigned(product>>32);
  }
};
// Each domain owns a 4D set. Pair/triple/quad components stay jointly stratified;
// sets are decorrelated by shuffled indices, not by hashing each sample separately.
enum class SampleDomain : unsigned {
  camera,coverage,ambient_occlusion,emitter,environment,area_illumination,area_appearance,
  shadow_illumination,shadow_appearance,bsdf,volume,roulette,
  // Material graph Bevel probes (shader_bevel_probe.hpp); occurrence = probe sample.
  bevel
};
struct PathSamples {
  std::uint32_t index{},pixel_seed{},segment{};
  SOLID_SAMPLE_FN SobolSampleGroup group(SampleDomain domain,unsigned occurrence=0) const {
    const auto salt=sample_hash((unsigned(domain)+1u)*0x9e3779b9u+
        segment*0x85ebca6bu+occurrence*0xc2b2ae35u);
    const auto seed=pixel_seed^salt;
    return {sample_owen_reversed(sample_reverse(index),seed^0xc2c1a055u),seed};
  }
  SOLID_SAMPLE_FN bool covered(float opacity,SampleDomain domain=SampleDomain::coverage,unsigned occurrence=0) const {
    // Immutable addresses let fully opaque/empty coverage skip sampling entirely.
    return opacity>=1 || (opacity>0 && group(domain,occurrence).value(0)<opacity);
  }
};
}
#undef SOLID_SAMPLE_FN
