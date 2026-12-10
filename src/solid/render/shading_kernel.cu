#include "optix_launch.hpp"
#include "film_path.hpp"
#include "primary_path.hpp"
#include "catcher_composite.hpp"
#include "artwork_conversion.hpp"
#include "micro_displacement.hpp"
#include <cuda_runtime.h>
#include <cstddef>
#include <new>
using namespace vecto::solid;

namespace {
constexpr unsigned path_chunks=(sizeof(FilmPath)+15)/16;
struct alignas(16) PathStorage {unsigned char bytes[path_chunks*16];};
// Chunk ranges of FilmPath's storage segments (see its field order). Boundary
// chunks belong to both neighbours; moving one twice is harmless.
constexpr std::size_t transport_offset=offsetof(FilmPath,transport);
constexpr std::size_t stage_offset=transport_offset+offsetof(TransportState,stage);
static_assert(offsetof(FilmPath,stage)+sizeof(FilmStage)<=transport_offset,"Pixel and film stage must precede the transport");
// Keep the original film sample across surface suspension (including DoF rays).
// The later origin/direction, query crossings and visibility remain reconstructible.
constexpr unsigned surface_core_last=(transport_offset+offsetof(TransportState,ray)+offsetof(CameraRay,origin)+15)/16;
static_assert(offsetof(TransportState,visibility_mask)+sizeof(std::uint8_t)<=offsetof(TransportState,ray),
    "Parent participation must be saved before the omitted ray tail");
constexpr unsigned core_last=(transport_offset+offsetof(TransportState,shadows)+15)/16;
// A suspended shadow query needs its own and any later contribution, and the next
// query's ray (shadow_rays[1]) and origin while one follows.
constexpr std::size_t shadows_offset=transport_offset+offsetof(TransportState,shadows);
constexpr unsigned shadow_first=shadows_offset/16;
static_assert(shadows_offset%16==0 && sizeof(TransportState::PendingShadow)==16,"Each pending shadow is one chunk");
constexpr unsigned next_ray_first=(transport_offset+offsetof(TransportState,shadow_rays)+sizeof(TransportState::ShadowRay))/16;
constexpr unsigned next_ray_last=(transport_offset+offsetof(TransportState,shadow_origin)+sizeof(Vec3)+15)/16;
constexpr std::size_t shadow_count_offset=transport_offset+offsetof(TransportState,shadow_count);
constexpr std::size_t shadow_index_offset=transport_offset+offsetof(TransportState,shadow_index);
constexpr unsigned surface_first=(transport_offset+offsetof(TransportState,material))/16;
constexpr unsigned surface_last=(transport_offset+offsetof(TransportState,query)+15)/16;
static_assert(offsetof(TransportState,visibility)+sizeof(float)==offsetof(TransportState,shadows),"The ray tail must end the core");
static_assert(offsetof(TransportState,shadow_origin)+sizeof(Vec3)==offsetof(TransportState,material) &&
    offsetof(TransportState,occlusion)+sizeof(float)==offsetof(TransportState,query),
    "The surface segment lies between the shadow segment and the query");
// A primary path's segments (FilmPath's field order): the walk, the participant being
// shaded, a receiver's estimates with the transport query its baseline keeps.
constexpr unsigned walk_first=offsetof(FilmPath,primary)/16;
constexpr unsigned walk_last=(offsetof(FilmPath,contribution)+15)/16;
constexpr unsigned participant_first=offsetof(FilmPath,contribution)/16;
constexpr unsigned participant_last=(offsetof(FilmPath,receiver_ray)+15)/16;
constexpr unsigned receiver_first=offsetof(FilmPath,receiver_ray)/16;
constexpr unsigned receiver_last=(offsetof(FilmPath,coverage_distance)+15)/16;
constexpr unsigned transport_query_first=(transport_offset+offsetof(TransportState,query))/16;
constexpr unsigned transport_query_last=(transport_offset+sizeof(TransportState)+15)/16;
static_assert(offsetof(FilmPath,primary)<offsetof(FilmPath,contribution) &&
    offsetof(FilmPath,contribution)<offsetof(FilmPath,receiver_ray) &&
    offsetof(FilmPath,receiver_ray)<offsetof(FilmPath,coverage_distance) &&
    offsetof(FilmPath,arena_slot)<offsetof(FilmPath,contribution) &&
    offsetof(FilmPath,next_primary)<offsetof(FilmPath,receiver_ray) &&
    offsetof(FilmPath,filtered_distance)<offsetof(FilmPath,coverage_distance),
    "Primary segments follow the walk, participant, receiver order");
static_assert(offsetof(TransportState,query)+sizeof(RayQuery)==sizeof(TransportState),"The query ends the transport");
static_assert(stage_offset+sizeof(TransportStage)<=surface_core_last*16 && shadow_count_offset<surface_core_last*16 &&
    shadow_index_offset<surface_core_last*16,"Stage and shadow progress must precede the ray tail");
}
extern "C" {
__device__ __constant__ std::uint64_t solid_path_bytes=sizeof(PathStorage);
// The launch parameter layout this module was compiled against (CudaWavefront checks it).
__device__ __constant__ std::uint64_t solid_launch_bytes=sizeof(LaunchParams);
__device__ __constant__ cudaTextureObject_t solid_openpbr_luts[8]{};
}

// Chunk k of queue position e lives at k*2*path_count+e: consecutive positions are
// contiguous, so each chunk of a warp's paths is one coalesced transaction. The
// transport then works on a private copy instead of field-by-field global access.
// Beauty paths move only the segments live at their suspension: pixel/stage and the
// transport core always (less its ray tail at a surface query, which the query
// repeats), unresolved shadows or the AO surface when suspended there.
// Their queries are reloaded from the queue. Catcher paths move everything.
// Every chunk of a segment is loaded before any is stored, with explicit global
// accesses: a generic load may alias the stack, so each one otherwise waited for the
// previous chunk's stack store, serializing a dozen DRAM round trips per resume.
// Path state is read once per launch, so it is cached in L2 only, leaving L1 to the
// stack. Bounds are compile-time constants to keep the chunks in registers.
template<unsigned first,unsigned last>
__device__ __forceinline__ void move_chunks(uint4* global,unsigned char* local,std::size_t stride,bool load) {
  uint4 chunk[last-first];
  if (load) {
    _Pragma("unroll") for (unsigned k=0;k<last-first;++k) chunk[k]=__ldcg(global+(first+k)*stride);
    _Pragma("unroll") for (unsigned k=0;k<last-first;++k) memcpy(local+16*(first+k),&chunk[k],16);
  } else {
    _Pragma("unroll") for (unsigned k=0;k<last-first;++k) memcpy(&chunk[k],local+16*(first+k),16);
    _Pragma("unroll") for (unsigned k=0;k<last-first;++k) __stcg(global+(first+k)*stride,chunk[k]);
  }
}
__device__ void live_segments(const LaunchParams& p,TransportStage stage,uint4* global,unsigned char* local,bool load) {
  const auto stride=std::size_t(2)*p.path_count;
  if (p.output==PreviewOutput::catcher) {
    move_chunks<0,path_chunks/2>(global,local,stride,load);
    move_chunks<path_chunks/2,path_chunks>(global,local,stride,load);
    return;
  }
  if (p.primary) {
    // A primary path walks its camera ray participant by participant. Waiting on a
    // crossing it is only that walk: the transport and the participant's record exist
    // while one is shaded, the receiver estimates while that participant is a catcher.
    move_chunks<0,1>(global,local,stride,load);
    move_chunks<walk_first,walk_last>(global,local,stride,load);
    FilmStage film;
    memcpy(&film,local+offsetof(FilmPath,stage),sizeof(film));
    if (film==FilmStage::primary_crossing) return;
    move_chunks<1,next_ray_last>(global,local,stride,load);
    move_chunks<participant_first,participant_last>(global,local,stride,load);
    if (film!=FilmStage::primary_surface) {
      move_chunks<receiver_first,receiver_last>(global,local,stride,load);
      move_chunks<transport_query_first,transport_query_last>(global,local,stride,load);
    }
    if (load) memcpy(&stage,local+stage_offset,sizeof(stage));
    if (stage==TransportStage::ao_wait) move_chunks<surface_first,surface_last>(global,local,stride,load);
    return;
  }
  move_chunks<0,surface_core_last>(global,local,stride,load);
  if (load) memcpy(&stage,local+stage_offset,sizeof(stage));
  if (stage==TransportStage::surface) return;
  move_chunks<surface_core_last,core_last>(global,local,stride,load);
  if (stage==TransportStage::shadow_wait) {
    const auto count=local[shadow_count_offset],index=local[shadow_index_offset];
    if (!index) move_chunks<shadow_first,shadow_first+1>(global,local,stride,load);
    if (count>1) move_chunks<shadow_first+1,shadow_first+2>(global,local,stride,load);
    if (index+1<count) move_chunks<next_ray_first,next_ray_last>(global,local,stride,load);
  }
  else if (stage==TransportStage::ao_wait) move_chunks<surface_first,surface_last>(global,local,stride,load);
}
// The loaded chunks are copied straight into storage that becomes the FilmPath (an
// implicit-lifetime aggregate). Copying into a FilmPath object instead stored all
// 648 bytes to the stack on every resume, since the loaded segments vary by stage.
__device__ FilmPath& load_path(const LaunchParams& p,unsigned position,PathStorage& storage) {
  live_segments(p,{},static_cast<uint4*>(p.paths)+position,storage.bytes,true);
  auto& path=*std::launder(reinterpret_cast<FilmPath*>(storage.bytes));
  if (p.primary) {
    // A participant's transport suspends on its own query. A receiver's baseline
    // advances the queue's copy past filtered objects, so it keeps the transport's.
    path.query=p.queries[position];
    if (path.stage==FilmStage::primary_surface) path.transport.query=path.query;
  } else if (p.output!=PreviewOutput::catcher) {
    path.query=path.transport.query=p.queries[position];
    // A surface query is the ray itself (transport_segment).
    if (path.transport.stage==TransportStage::surface) {
      path.transport.ray.origin=v(path.query.origin);path.transport.ray.direction=v(path.query.direction);
    }
  }
  return path;
}
__device__ void store_path(const LaunchParams& p,unsigned position,const FilmPath& path) {
  live_segments(p,path.transport.stage,static_cast<uint4*>(p.paths)+position,
      const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(&path)),false);
}
// A new beauty path waits at its camera query, so only the surface core is live and the
// queue holds the query. Its other 1.8 KB are never read before they are written:
// building and storing the whole FilmPath spent most of a camera path's start on dead state.
__device__ void begin_beauty_path(const LaunchParams& p,unsigned position,unsigned pixel) {
  const auto path=begin_film_path(p.camera,pixel,p.width,p.height,p.sample_counts[pixel],PreviewOutput::beauty);
  p.queries[position]=path.query;
  move_chunks<0,surface_core_last>(static_cast<uint4*>(p.paths)+position,
      const_cast<unsigned char*>(reinterpret_cast<const unsigned char*>(&path)),std::size_t(2)*p.path_count,false);
}
// A new primary path waits on its first crossing: only the walk is live. It owns the
// arena records of `slot`; a regenerated path inherits its finished predecessor's.
// Film counts change only at commit, so sample k of a batch is the pixel's count + k.
__device__ void begin_primary_path(const LaunchParams& p,unsigned position,unsigned slot,unsigned item) {
  const auto pixel=p.active_pixels[item%p.primary_pixels];
  p.slot_items[slot]=item;
  auto path=begin_film_path(p.camera,pixel,p.width,p.height,p.sample_counts[pixel]+item/p.primary_pixels,
      PreviewOutput::beauty);
  path.stage=FilmStage::primary_crossing;path.arena_slot=slot;path.query.primary_slot=slot;
  p.queries[position]=path.query;
  const auto global=static_cast<uint4*>(p.paths)+position;
  const auto local=reinterpret_cast<unsigned char*>(&path);
  move_chunks<0,1>(global,local,std::size_t(2)*p.path_count,false);
  move_chunks<walk_first,walk_last>(global,local,std::size_t(2)*p.path_count,false);
}
__device__ unsigned store_film(const LaunchParams& p,unsigned index,Pixel sample,const ReceiverLighting& incoming) {
  const auto count=++p.sample_counts[index];
  auto sum=count>1 ? p.film[index] : Pixel{};
  const bool catcher=p.output==PreviewOutput::catcher;
  auto receiver=catcher && count>1 ? p.receiver[index] : ReceiverLighting{};
  if (p.sampling.noise_threshold>0)
    observe_sample(p.moments[index],p.sampling,sum,sample,count,catcher ? &receiver : nullptr,&incoming);
  sum.r+=sample.r;sum.g+=sample.g;sum.b+=sample.b;sum.a+=sample.a;
  if (catcher) {
    receiver.baseline=pod(v(receiver.baseline)+v(incoming.baseline));
    receiver.with_objects=pod(v(receiver.with_objects)+v(incoming.with_objects));
    receiver.canvas=pod(v(receiver.canvas)+v(incoming.canvas));
    receiver.shaded=pod(v(receiver.shaded)+v(incoming.shaded));
    receiver.weight+=incoming.weight;receiver.alpha+=incoming.alpha;p.receiver[index]=receiver;
    p.display[index]=catcher_display(sum,receiver,count,p.to_rec709);
  } else p.display[index]=display_pixel(sum,count,p.to_rec709);
  p.film[index]=sum;
  return count;
}
__device__ void store_guide(const LaunchParams& p,unsigned index,unsigned count,DenoiserGuide guide) {
  if (!p.guide_film) return; // Denoising off: no guide pass.
  p.guide_film[index]=add_guides(count>1 ? p.guide_film[index] : DenoiserGuide{},guide);
  p.guides[index]=average_guide(p.guide_film[index],count);
}
__device__ Pixel receiver_backdrop_pixel(const LaunchParams& p,unsigned pixel) {
  if (p.receiver_backdrop==~0u) return {};
  const auto texture=p.textures[p.receiver_backdrop];
  const auto x=min(texture.width-1,(pixel%p.width)*texture.width/p.width);
  const auto y=min(texture.height-1,(pixel/p.width)*texture.height/p.height);
  return texture.pixels[std::size_t(y)*texture.width+x];
}
// With one sample per batch each pixel appears once, so a finished path commits its
// sample directly; sampling is keyed by pixel, never by slot or completion order.
__device__ void commit_primary(const LaunchParams& p,unsigned pixel,const ResolvedPrimarySample& value) {
  if (p.replay_counts) p.replay_counts[3*pixel+2]=1;
  const auto count=store_film(p,pixel,value.color,{});
  store_guide(p,pixel,count,value.guide);
  if (!p.artwork_film) return; // Only the primary denoise passes read it.
  auto sum=count>1 ? p.artwork_film[pixel] : Pixel{};
  sum.r+=value.artwork.r;sum.g+=value.artwork.g;sum.b+=value.artwork.b;sum.a+=value.artwork.a;
  p.artwork_film[pixel]=sum;
}
// An overflowing path commits nothing; its item is traced again in a narrower pass.
__device__ void retry_primary(const LaunchParams& p,unsigned item) {
  p.retry_items[atomicAdd(p.counters+6,1u)]=item;
}
__device__ void store_sample(const LaunchParams& p,const FilmPath& path) {
  if (p.primary) {
    const auto item=p.slot_items[path.arena_slot];
    if (path.contribution_overflow) {retry_primary(p,item);return;}
    Pixel prefix;
    if (p.primary_prefix!=~0u) {
      const auto texture=p.textures[p.primary_prefix];
      const auto x=min(texture.width-1,(path.pixel%p.width)*texture.width/p.width);
      const auto y=min(texture.height-1,(path.pixel/p.width)*texture.height/p.height);
      prefix=texture.pixels[std::size_t(y)*texture.width+x];
    }
    const auto offset=std::size_t(path.arena_slot)*p.primary_capacity;
    if (p.replay_counts) {
      if (path.contribution_count>p.replay_capacity || path.receiver_count>p.replay_capacity) {
        retry_primary(p,item);return;
      }
      const auto saved=std::size_t(path.pixel)*p.replay_capacity;
      for (unsigned n=0;n<path.contribution_count;++n) p.replay_records[saved+n]=p.contributions[offset+n];
      for (unsigned n=0;n<path.receiver_count;++n) p.replay_receivers[saved+n]=p.primary_receivers[offset+n];
      p.replay_counts[3*path.pixel]=path.contribution_count;
      p.replay_counts[3*path.pixel+1]=path.receiver_count;
    }
    const auto value=resolve_primary_records(prefix,p.contributions+offset,path.contribution_count,
        p.primary_receivers+offset,path.receiver_count,p.blend_space,p.to_rec709,p.from_rec709,
        receiver_backdrop_pixel(p,path.pixel));
    if (p.primary_samples==1) commit_primary(p,path.pixel,value);
    else p.resolved[item]=value;
    return;
  }
  const auto& value=path.result;
  store_guide(p,path.pixel,store_film(p,path.pixel,value.color,value.receiver),value.guide);
}
__device__ TransportScene transport_scene(const LaunchParams& p) {
  return {p.meshes,p.instances,p.materials,p.lights,p.light_count,p.environment_low,p.environment_high,
      p.environments,p.environment_count,p.textures,p.opaque_shadows,p.bounces,&p.camera,
      p.shader_words,p.shader_pool,p.shader_maps,p.particles};
}
extern "C" __global__ void solid_begin(const LaunchParams* launch) {
  const auto& p=*launch;
  const auto index=blockIdx.x*blockDim.x+threadIdx.x;
  const auto paths=p.primary ? p.path_count : min(p.path_count,p.counters[3]);
  if (!index) {
    p.counters[0]=paths;p.counters[1]=paths;p.counters[2]=0;
    p.counters[4]=0;p.counters[5]=0;
    for (unsigned n=6;n<queue_counter_count;++n) p.counters[n]=0;
  }
  if (index>=paths) return;
  if (p.primary) {begin_primary_path(p,index,index,p.primary_items ? p.primary_items[index] : index);return;}
  const auto pixel=p.active_pixels[index];
  if (p.output!=PreviewOutput::catcher) {begin_beauty_path(p,index,pixel);return;}
  const auto path=begin_film_path(p.camera,pixel,p.width,p.height,p.sample_counts[pixel],p.output);
  p.queries[index]=path.query;store_path(p,index,path);
}
// Queue claims (claim_queue) are per warp; pixel ownership remains unique and
// sampling is keyed by pixel, not queue position.
extern "C" __global__ void solid_select(const LaunchParams* launch) {
  const auto& p=*launch;
  const auto pixel=blockIdx.x*blockDim.x+threadIdx.x;
  if (pixel>=p.width*p.height) return;
  if (!p.sample) {
    p.sample_counts[pixel]=0;
    if (p.sampling.noise_threshold>0) p.moments[pixel]={};
  }
  if (p.sample && p.sampling.noise_threshold>0 && !sampling_active(p.moments,pixel,p.width,p.height)) return;
  p.active_pixels[claim_queue(p.counters+3)]=pixel;
}
// A replay film saves a primary path's records before each step. A path with more
// records than the replay keeps ends without a sample; store_sample retries its item.
__device__ bool save_replay_records(const LaunchParams& p,FilmPath& path) {
  if (!p.replay_counts) return true;
  if (path.contribution_count>p.replay_capacity || path.receiver_count>p.replay_capacity) {
    path.contribution_overflow=true;
    return false;
  }
  const auto offset=std::size_t(path.arena_slot)*p.primary_capacity;
  const auto saved=std::size_t(path.pixel)*p.replay_capacity;
  for (unsigned n=0;n<path.contribution_count;++n) p.replay_records[saved+n]=p.contributions[offset+n];
  for (unsigned n=0;n<path.receiver_count;++n) p.replay_receivers[saved+n]=p.primary_receivers[offset+n];
  p.replay_counts[3*path.pixel]=path.contribution_count;
  p.replay_counts[3*path.pixel+1]=path.receiver_count;
  return true;
}
// Path regeneration: the freed queue slot starts the pass's next item at once, so a
// long path delays only itself, not every path of a fixed tile.
__device__ void begin_next_primary(const LaunchParams& p,const FilmPath& path,unsigned parity) {
  const auto next=claim_queue(p.counters);
  if (next>=p.primary_count) return;
  begin_primary_path(p,parity*p.path_count+claim_queue(p.counters+1+parity),path.arena_slot,
      p.primary_items ? p.primary_items[next] : next);
}
// A primary walk whose crossing found nothing ends: it commits its sample and its slot
// begins the next item. Traversal lists these walks apart (shade_slot); outside
// solid_advance's register budget they run at full occupancy, where they were most
// of the background's lanes and waited on memory at two warps per scheduler.
extern "C" __global__ void solid_finish(const LaunchParams* launch,unsigned incoming) {
  const auto& p=*launch;
  const auto index=blockIdx.x*blockDim.x+threadIdx.x;
  if (index>=p.counters[9+3*incoming]) return;
  PathStorage storage;
  auto& path=load_path(p,p.shade_order[p.path_count+index],storage);
  if (save_replay_records(p,path)) path.stage=FilmStage::done;
  store_sample(p,path);
  begin_next_primary(p,path,incoming^1u);
}
// Two blocks per SM keep OpenPBR's prepared lobes in registers without spills.
// Measured on an RTX 4090, higher occupancy only thrashes L1 with local memory.
extern "C" __global__ __launch_bounds__(128,2) void solid_advance(const LaunchParams* launch,unsigned incoming) {
  const auto& p=*launch;
  const auto index=blockIdx.x*blockDim.x+threadIdx.x;
  // Ended primary walks leave a gap between the shading misses and hits (shade_slot).
  const auto* claims=p.counters+7+3*incoming;
  if (index>=claims[0] && index<p.counters[1+incoming]-claims[1]) return;
  if (queue_position(p,incoming,index)==~0u) return;
  const auto position=p.shade_order[index];
  const auto scene=transport_scene(p);
  const auto parity=incoming^1u;
  PathStorage storage;
  auto& path=load_path(p,position,storage);
  auto hit=p.hits[index];
  bool pending{};
  if (p.primary) {
    // Ordinary beauty paths do not load the primary-only tail of FilmPath.
    if (save_replay_records(p,path)) {
      const auto offset=std::size_t(path.arena_slot)*p.primary_capacity;
      pending=advance_primary_path(scene,path,hit,
          {p.contributions+offset,p.primary_receivers+offset,p.primary_capacity,p.primary_region,p.prefix_revision});
    }
  } else pending=advance_film_path(scene,path,hit);
  if (!pending) {
    store_sample(p,path);
    if (p.primary) {begin_next_primary(p,path,parity);return;}
    // Regeneration, as for primary paths (begin_next_primary).
    const auto next=claim_queue(p.counters);
    if (next>=p.counters[3]) return;
    const auto pixel=p.active_pixels[next];
    if (p.output!=PreviewOutput::catcher) {
      begin_beauty_path(p,parity*p.path_count+claim_queue(p.counters+1+parity),pixel);
      return;
    }
    path=begin_film_path(p.camera,pixel,p.width,p.height,p.sample_counts[pixel],p.output);
  }
  // AO resumes into full shading, so only shadow and coverage queries are light. A
  // primary path waiting on a crossing has no transport.
  const bool visibility=path.stage==FilmStage::coverage ||
      (path.stage!=FilmStage::primary_crossing && path.transport.stage==TransportStage::shadow_wait);
  const auto outgoing=parity*p.path_count+(visibility ?
      p.path_count-1-claim_queue(p.counters+4+parity) : claim_queue(p.counters+1+parity));
  p.queries[outgoing]=path.query;store_path(p,outgoing,path);
}
// A batch of several samples commits each pixel's samples in sample order, as
// consecutive single-sample batches would: the film sums and adaptive moments match
// the order every pixel was sampled in.
extern "C" __global__ void solid_commit_samples(const LaunchParams* launch) {
  const auto& p=*launch;
  const auto index=blockIdx.x*blockDim.x+threadIdx.x;
  if (index>=p.primary_pixels) return;
  const auto pixel=p.active_pixels[index];
  for (unsigned k=0;k<p.primary_samples;++k) commit_primary(p,pixel,p.resolved[std::size_t(k)*p.primary_pixels+index]);
}
extern "C" __global__ void solid_utility(const LaunchParams* launch) {
  const auto& p=*launch;
  const auto index=blockIdx.x*blockDim.x+threadIdx.x;
  if (index>=p.width*p.height) return;
  if (p.pass==KernelPass::replay_primary) {
    if (!p.replay_counts[3*index+2]) return;
    Pixel prefix;
    if (p.primary_prefix!=~0u) {
      const auto texture=p.textures[p.primary_prefix];
      const auto x=min(texture.width-1,(index%p.width)*texture.width/p.width);
      const auto y=min(texture.height-1,(index/p.width)*texture.height/p.height);
      prefix=texture.pixels[std::size_t(y)*texture.width+x];
    }
    const auto offset=std::size_t(index)*p.replay_capacity;
    const auto value=resolve_primary_records(prefix,p.replay_records+offset,p.replay_counts[3*index],
        p.replay_receivers+offset,p.replay_counts[3*index+1],p.blend_space,p.to_rec709,p.from_rec709,
        receiver_backdrop_pixel(p,index));
    const auto count=store_film(p,index,value.color,{});store_guide(p,index,count,value.guide);
    if (!p.artwork_film) return;
    auto art=count>1 ? p.artwork_film[index] : Pixel{};
    art.r+=value.artwork.r;art.g+=value.artwork.g;art.b+=value.artwork.b;art.a+=value.artwork.a;
    p.artwork_film[index]=art;
    return;
  }
  if (p.pass==KernelPass::prepare_denoise) {
    if (p.primary) {
      const auto sum=p.film[index],art=p.artwork_film[index];
      const float scale=1.f/float(p.sample_counts[index]),sign=p.denoise_layer ? -1.f : 1.f;
      p.denoiser_input[index]={fmaxf(0,sign*(sum.r-art.r)*scale),fmaxf(0,sign*(sum.g-art.g)*scale),
          fmaxf(0,sign*(sum.b-art.b)*scale),sum.a*scale};
      return;
    }
    // Denoise the colour of the covered samples (or a receiver estimate per unit of
    // receiver coverage); coverage alpha is copied, never filtered.
    auto sum=p.film[index];
    if (p.denoise_layer) {
      const auto value=p.denoise_layer==1 ? p.receiver[index].baseline : p.receiver[index].with_objects;
      sum={value.x,value.y,value.z,p.receiver[index].weight};
    }
    const auto divisor=sum.a>0 ? sum.a : 1.f;
    p.denoiser_input[index]={sum.r/divisor,sum.g/divisor,sum.b/divisor,sum.a/float(p.sample_counts[index])};
  } else if (p.pass==KernelPass::store_primary_positive) {
    p.positive_residual[index]=p.denoised[index];
  } else if (p.pass==KernelPass::store_receiver_denoised) {
    const auto pixel=p.denoised[index];
    auto& value=p.denoise_layer==1 ? p.denoised_receiver[index].baseline : p.denoised_receiver[index].with_objects;
    value={pixel.r*pixel.a,pixel.g*pixel.a,pixel.b*pixel.a};
  } else if (p.pass==KernelPass::display_denoised) {
    if (p.primary) {
      const auto positive=p.positive_residual[index],negative=p.denoised[index],art=p.artwork_film[index];
      const float scale=1.f/float(p.sample_counts[index]);
      const Pixel result{art.r*scale+positive.r-negative.r,art.g*scale+positive.g-negative.g,
          art.b*scale+positive.b-negative.b,p.film[index].a*scale};
      p.denoised[index]=result;p.display[index]=display_pixel(result,1,p.to_rec709);return;
    }
    const auto pixel=p.denoised[index];
    p.denoised[index]={pixel.r*pixel.a,pixel.g*pixel.a,pixel.b*pixel.a,pixel.a};
    if (p.output==PreviewOutput::catcher) {
      const auto& filtered=p.denoised_receiver[index];
      p.display[index]=catcher_display(p.denoised[index],average_receiver(p.receiver[index],p.sample_counts[index]),
          filtered.baseline,filtered.with_objects,p.to_rec709);
    } else p.display[index]=display_pixel(p.denoised[index],1,p.to_rec709);
  }
}
// Presenter artwork imported through Vulkan external memory (cuda_artwork.cpp).
extern "C" __global__ void solid_artwork(ArtworkConversion c) {
  const unsigned x=blockIdx.x*blockDim.x+threadIdx.x,y=blockIdx.y*blockDim.y+threadIdx.y;
  if (x>=c.width || y>=c.height) return;
  const float4 p=tex2D<float4>(c.source,float(x)+.5f,float(y)+.5f);
  if(c.raw_data) {c.target[y*c.width+x]={p.x,p.y,p.z,p.w};return;}
  Pixel out{};
  // Radiometric like host_artwork.cpp: HDR and signed wide-gamut colour is kept; only
  // coverage is clamped and non-finite texels become transparent.
  const float alpha=fminf(p.w,1.f);
  if ((alpha>0 || c.signed_prefix) && isfinite(p.x) && isfinite(p.y) && isfinite(p.z)) {
    const float rgb[3]{p.x,p.y,p.z};
    float channel[3];
    for (unsigned row=0;row<3;++row)
      channel[row]=c.to_rendering[row*3]*rgb[0]+c.to_rendering[row*3+1]*rgb[1]+c.to_rendering[row*3+2]*rgb[2];
    out={channel[0],channel[1],channel[2],alpha};
    if(c.mode)out={artwork_slot_channel(p.x,alpha,c.mode),artwork_slot_channel(p.y,alpha,c.mode),artwork_slot_channel(p.z,alpha,c.mode),alpha};
  }
  c.target[std::size_t(y)*c.width+x]=out;
}
extern "C" __global__ void solid_artwork_level(ArtworkLevel l) {
  const unsigned x=blockIdx.x*blockDim.x+threadIdx.x,y=blockIdx.y*blockDim.y+threadIdx.y;
  const unsigned width=(l.width+1)/2,height=(l.height+1)/2;
  if (x>=width || y>=height) return;
  Pixel sum{};
  for (unsigned dy=0;dy<2;++dy) for (unsigned dx=0;dx<2;++dx) {
    const auto p=l.source[std::size_t(min(2*y+dy,l.height-1))*l.width+min(2*x+dx,l.width-1)];
    sum.r+=p.r*.25f;sum.g+=p.g*.25f;sum.b+=p.b*.25f;sum.a+=p.a*.25f;
  }
  l.target[std::size_t(y)*width+x]=sum;
}
// Displacement (SG-007, micro_displacement.hpp): one thread per micro-triangle of a diced mesh,
// its micro-vertices and its patch from the CPU plan's records.
extern "C" __global__ void solid_dice_triangles(MicroDisplacement job) {
  const unsigned index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index < job.triangle_count) dice_micro_triangle(job, index);
}

// One thread per micro-vertex: its displaced position and normal. The displacement segment runs
// through run_program_segment, the one out-of-line interpreter of this module.
extern "C" __global__ void solid_displace_vertices(MicroDisplacement job) {
  const unsigned index = blockIdx.x * blockDim.x + threadIdx.x;
  if (index < job.vertex_count) displace_micro_vertex(job, index);
}
