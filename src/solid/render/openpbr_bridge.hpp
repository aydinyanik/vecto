#pragma once
// The published equations/LUTs are unchanged; the generated CUDA include tree
// adds missing device declaration qualifiers. GLM supplies shared arithmetic.
#ifndef GLM_FORCE_CTOR_INIT // Normally a target-wide definition (cmake/solid.cmake).
#define GLM_FORCE_CTOR_INIT
#endif
#include <glm/glm.hpp>
// Dispersion is not exposed, so every RGB channel shares one IOR and the scalar
// Fresnel/half-vector path is exact. The default toggle triples that work per lobe.
#define OPENPBR_SOLID_EnableDispersion false
#define OPENPBR_SOLID_EnableSheenAndCoat true
#define OPENPBR_SOLID_EnableTranslucency true
#define OPENPBR_SOLID_EnableMetallic true
#define OPENPBR_GET_SPECIALIZATION_CONSTANT(name) OPENPBR_SOLID_##name
#include <cstdint>
#if defined(__CUDACC__)
#include "openpbr_cuda_luts.hpp"
#define OPENPBR_USE_CUSTOM_VEC_TYPES 1
using glm::vec2; using glm::vec3; using glm::vec4;
using glm::abs; using glm::acos; using glm::clamp; using glm::cos;
using glm::exp; using glm::floor; using glm::log; using glm::max;
using glm::min; using glm::pow; using glm::sin; using glm::smoothstep; using glm::sqrt;
#define equal(a,b) glm::equal(a,b)
#define notEqual(a,b) glm::notEqual(a,b)
#define greaterThan(a,b) glm::greaterThan(a,b)
#define greaterThanEqual(a,b) glm::greaterThanEqual(a,b)
#define all(a) glm::all(a)
#define any(a) glm::any(a)
#define OPENPBR_MAYBE_CONSTEXPR_GLOBAL static __device__ constexpr
#define OPENPBR_MAYBE_CONSTEXPR_FUNCTION static __device__ constexpr
#include <interop/openpbr_interop.h>
#undef OPENPBR_INLINE_FUNCTION
#define OPENPBR_INLINE_FUNCTION __device__ __forceinline__
#undef OPENPBR_CONSTEXPR_GLOBAL
#undef OPENPBR_CONSTEXPR_FUNCTION
#define OPENPBR_CONSTEXPR_GLOBAL static __device__ constexpr
#define OPENPBR_CONSTEXPR_FUNCTION static __device__ constexpr
#endif
#include <openpbr.h>
#if defined(__CUDACC__)
#undef equal
#undef notEqual
#undef greaterThan
#undef greaterThanEqual
#undef all
#undef any
#undef mix
#define SOLID_DEVICE __device__
// Inlined like the OpenPBR code it wraps: an outlined call at the kernel's register
// limit saves and restores live registers through local memory.
#define SOLID_INLINE __device__ __forceinline__
// A separately allocated subroutine: inlining the whole transport into the shading
// kernel exceeds its register limit and spills.
#define SOLID_OUTLINED __device__ __noinline__
// Keeps one copy of a loop body that inlines large shading code.
#define SOLID_NO_UNROLL _Pragma("unroll 1")
#else
#define SOLID_DEVICE
#define SOLID_INLINE inline
#define SOLID_OUTLINED inline
#define SOLID_NO_UNROLL
#endif
