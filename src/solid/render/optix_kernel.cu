#include <optix_device.h>
#include "optix_launch.hpp"
using namespace vecto::solid;
// Only traversal is runtime-compiled by OptiX. Material evaluation, path state,
// denoiser preparation and display run in build-time native CUDA code.
extern "C" __global__ void __closesthit__solid() {
  optixSetPayload_0(__float_as_uint(optixGetRayTmax()));
  optixSetPayload_1(optixGetPrimitiveIndex());
  optixSetPayload_2(optixGetInstanceId());
  const auto barycentric=optixGetTriangleBarycentrics();
  optixSetPayload_3(__float_as_uint(barycentric.x));
  optixSetPayload_4(__float_as_uint(barycentric.y));
}
extern "C" __global__ void __miss__solid() {optixSetPayload_1(~0u);}
extern "C" __global__ void __miss__shadow() {optixSetPayload_0(~0u);}
extern "C" __global__ void __anyhit__primary() {
  const auto& data=*reinterpret_cast<const RaygenData*>(optixGetSbtDataPointer());
  const auto& p=*data.parameters;
  const auto& instance=p.instances[optixGetInstanceId()];
  if (instance.primary_region!=p.primary_region || instance.participant==~0u || instance.light_index!=~0u) {
    optixIgnoreIntersection();return;
  }
  const auto offset=std::size_t(optixGetPayload_5())*p.primary_capacity;
  for (unsigned n=0;n<optixGetPayload_6();++n)
    if (p.contributions[offset+n].participant==instance.participant) {optixIgnoreIntersection();return;}
}
extern "C" __global__ void __raygen__solid() {
  const auto index=optixGetLaunchIndex().x;
  // The raygen SBT record owns a stable pointer to mutable frame state shared
  // with the native CUDA shading stages.
  const auto& data=*reinterpret_cast<const RaygenData*>(optixGetSbtDataPointer());
  const auto& p=*data.parameters;
  // The outgoing counter is independent of every query's incoming counter.
  // All traversal threads finish before the following CUDA stage uses it.
  if (!index) {
    const auto outgoing=data.incoming^1u;
    p.counters[1+outgoing]=0;p.counters[4+outgoing]=0;
    p.counters[7+3*outgoing]=0;p.counters[8+3*outgoing]=0;p.counters[9+3*outgoing]=0;
  }
  const auto position=queue_position(p,data.incoming,index);
  if (position==~0u) return;
  const auto ray=p.queries[position];
  Hit hit;
  if (ray.limit>1e-5f) {
    const auto o=ray.origin,d=ray.direction;
    if (ray.opaque_visibility) {
      // Constant trace flags and one payload: only the shadow miss program runs.
      unsigned triangle=0;
      optixTrace(p.traversable,make_float3(o.x,o.y,o.z),make_float3(d.x,d.y,d.z),
          1e-5f,ray.limit,0,ray.visibility_mask,
          OPTIX_RAY_FLAG_DISABLE_ANYHIT | OPTIX_RAY_FLAG_TERMINATE_ON_FIRST_HIT | OPTIX_RAY_FLAG_DISABLE_CLOSESTHIT,
          0,0,1,triangle);
      hit.triangle=triangle;
    } else {
      unsigned distance=__float_as_uint(ray.limit),triangle=~0u,instance=~0u,u=0,v0=0;
      unsigned slot=ray.primary_slot,count=ray.primary_count;
      optixTrace(p.traversable,make_float3(o.x,o.y,o.z),make_float3(d.x,d.y,d.z),
          1e-5f,ray.limit,0,ray.visibility_mask,slot==~0u ? OPTIX_RAY_FLAG_DISABLE_ANYHIT : OPTIX_RAY_FLAG_NONE,
          0,1,0,distance,triangle,instance,u,v0,slot,count);
      hit={__uint_as_float(distance),triangle,instance,__uint_as_float(u),__uint_as_float(v0)};
    }
  }
  const auto slot=shade_slot(p,data.incoming,index,ray,hit);
  p.shade_order[slot]=position;
  if (slot<p.path_count) p.hits[slot]=hit;
}
