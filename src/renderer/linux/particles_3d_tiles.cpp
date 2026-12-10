#include "particles_3d_tiles.hpp"
#include "particles_3d_materials.hpp"
#include "particles_3d_sprites.hpp"
#include "particles_3d_aperture.hpp"
#include "particles_3d_dof_lut.hpp"
#include "particles_3d_lighting.hpp"
#include "particles_3d_trails.hpp"
#include "particles_3d_kaleidoscope.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
namespace vecto::renderer::particles3d {
VkDeviceSize TilePlan::bytes() const {return metadata_bytes+pair_bytes+partial_bytes+pixel_bytes+connect_bytes;}
namespace {
// Offsets and sizes of a plan whose sources, record words, pair capacity and motion are known.
std::optional<TilePlan> finish_plan(const core::Particle3DFrame& frame,const DepthLayers& plan_layers,std::uint32_t sources,
    std::uint32_t width,std::uint32_t height,std::uint32_t source_words,std::uint64_t pairs,bool motion,
    std::uint32_t samples,bool split) {
  const auto* layers=&plan_layers;
  const std::uint64_t tiles=layers->tiles,chunks=pairs/4096+std::min(tiles,pairs);
  const std::uint64_t particle_blocks=(std::uint64_t(sources)+255)/256,tile_blocks=(tiles+255)/256,pair_blocks=(pairs+255)/256;
  const bool aperture=layers->coc_scale>0 && frame.camera.lens.bokeh==core::CameraBokeh::aperture;
  const std::uint64_t projected=40+16*layers->layers.size()+(motion?64:0)+4*std::uint64_t(samples)+(aperture?kApertureWords:0),block_sums=projected+source_words*std::uint64_t(sources),ranges=block_sums+particle_blocks;
  const std::uint64_t descriptors=ranges+4*tiles,tile_sums=descriptors+3*chunks,hist=tile_sums+tile_blocks,streaks=hist+16*pair_blocks;
  const std::uint64_t words=streaks+(motion?2*std::uint64_t(sources):0);
  // All shader offsets, including packed output and chunk pixels, use uint32.
  if(pairs>UINT32_MAX/2 || tiles>UINT32_MAX || words>UINT32_MAX ||
      (chunks*256+std::uint64_t(layers->pixels)+(samples?std::uint64_t(width)*height:0))*(split?9:5)>UINT32_MAX || std::uint64_t(width)*height>UINT32_MAX/(split?8:4))return {};
  TilePlan result;result.width=width;result.height=height;result.sources=sources;result.source_words=source_words;
  result.pairs=std::uint32_t(pairs);result.tiles=std::uint32_t(tiles);result.chunks=std::uint32_t(chunks);
  result.offsets={std::uint32_t(projected),std::uint32_t(block_sums),std::uint32_t(ranges),std::uint32_t(descriptors)};
  result.extra={std::uint32_t(hist),std::uint32_t(tile_sums),std::uint32_t(pair_blocks),std::uint32_t(tile_blocks)};
  result.layers=*layers;result.samples=samples;result.split=split;
  result.soft_intersection=split?float(std::clamp(frame.soft_intersection,0.,10.)):0.f;
  // Aperture points: the R2 sequence (Roberts) through the concentric disc map, or for
  // Aperture bokeh through the iris's area-uniform map. Shutter fractions are the stratum
  // centres, so the per-sample streaks tile the exposure. One sample is the lens centre at
  // the frame time.
  const auto shape=aperture_shape(frame.camera.lens);
  if(aperture) {const auto block=aperture_block(shape);result.aperture.assign(block.begin(),block.end());}
  const std::optional<ApertureSampler> iris=aperture && samples>1?std::optional<ApertureSampler>(shape):std::nullopt;
  for(std::uint32_t k=0;k<samples;++k) {
    constexpr double g=1.3247179572447460;
    const auto at=[&](int power){const double v=.5+double(k)/std::pow(g,power);return float(v-std::floor(v));};
    const float a=2*at(1)-1,b=2*at(2)-1;float x{},y{};
    if(iris) {const auto point=iris->point(at(1),at(2));x=point[0];y=point[1];}
    else if(a!=0 || b!=0) {
      constexpr float quarter=float(std::numbers::pi/4);
      const bool wide=std::abs(a)>std::abs(b);const float r=wide?a:b,angle=wide?quarter*(b/a):2*quarter-quarter*(a/b);
      x=r*std::cos(angle);y=r*std::sin(angle);
    }
    result.sample_table.insert(result.sample_table.end(),{x,y,float((k+.5)/samples),0.f});
  }
  if(motion) {
    result.motion_offset=std::uint32_t(streaks);result.shutter=float(frame.shutter);result.shutter_offset=float(frame.shutter_offset);
    for(std::size_t side=0;side<2;++side) {
      const auto& camera=frame.shutter_cameras[side];
      const bool usable=camera.width>0 && camera.height>0 && std::isfinite(camera.width) && std::isfinite(camera.height);
      std::array<std::array<float,16>,2> rows{
          projection_rows(usable?camera:frame.camera,frame.shutter_output_from_world[side]),
          projection_rows(usable?camera:frame.camera,frame.shutter_output_from_local[side])};
      // A degenerate shutter camera keeps particle motion under the current camera.
      if(!std::ranges::all_of(rows[0],[](float v){return std::isfinite(v);}) ||
          !std::ranges::all_of(rows[1],[](float v){return std::isfinite(v);}))
        rows={projection_rows(frame.camera,frame.output_from_world),projection_rows(frame.camera,frame.output_from_local)};
      std::ranges::copy(rows[0],result.shutter_rows.begin()+32*side);
      std::ranges::copy(rows[1],result.shutter_rows.begin()+32*side+16);
    }
  }
  result.metadata_bytes=words*4;result.pair_bytes=pairs*16;
  // Connect searches per particle slot; `sources` counts every Kaleidoscope copy (8.10).
  const auto particles=sources/kaleidoscope_plan(frame).copies;
  if(const auto slots=connect_slots(frame);slots && particles) {
    result.connect_objects=std::uint32_t(frame.connects.size());
    result.connect_buckets=std::max(256U,std::bit_ceil(std::min(particles,1U<<24)));
    const auto connect_words=4+std::uint64_t(result.connect_buckets)+(5+std::uint64_t(slots))*particles;
    if(connect_words>UINT32_MAX)return {};
    result.connect_bytes=connect_words*4;
  }
  // Sampled output adds a full-resolution float E/coverage/T accumulator.
  const std::uint64_t words_per_partial=result.partial_words();
  result.partial_bytes=(chunks*256*words_per_partial+(layers->coc_scale>0 || samples?std::uint64_t(layers->pixels)*words_per_partial:0)+
      (samples?std::uint64_t(width)*height*words_per_partial:0))*4;
  // A split plan packs the behind slab's image pair after the front pair.
  result.pixel_bytes=std::uint64_t(width)*height*(split?32:16);return result;
}
}  // namespace
std::optional<TilePlan> tile_plan(const core::Particle3DFrame& frame,std::uint32_t sources,
    std::uint32_t width,std::uint32_t height,bool points,std::uint32_t samples,std::uint64_t trail_pairs,bool split) {
  if(!width || !height || !(frame.camera.width>0 && frame.camera.height>0) ||
      !std::isfinite(frame.camera.width) || !std::isfinite(frame.camera.height))return {};
  const bool shutter=!points && frame.shutter>0 && std::isfinite(float(frame.shutter)) &&
      std::ranges::any_of(frame.looks,&core::Particle3DLook::motion_blur);
  // Final-quality samples replace the analytic approximations only where a lens or
  // shutter exists; otherwise the sharp single-pass plan is already exact.
  if(points || !(shutter || (frame.camera.lens.depth_of_field && frame.camera.clip_depth)))samples=0;
  samples=std::min(samples,kMaximumOutputSamples);
  const auto layers=depth_layers(frame,width,height,points,samples);if(!layers)return {};
  // Use shader-precision inputs, round outward, include every LUT extremum and
  // worst fractional tile alignment. Interpolating LUTs cannot exceed their extrema.
  // Streaks also bound their capsule: the largest half length and radius plus pixel filter.
  double support{},streak_half{},streak_width{};bool valid=true;
  const float raster_scale=std::sqrt(float(width/frame.camera.width)*float(height/frame.camera.height));
  if(!std::isfinite(raster_scale) || raster_scale<=0)return {};
  const auto up=[](float value){return double(std::nextafter(value,std::numeric_limits<float>::infinity()));};
  const auto include=[&](double size,core::Particle3DShape shape,float life_size,double streak_limit=0) {
    if(!std::isfinite(size) || !std::isfinite(life_size) || !std::isfinite(streak_limit) || size<0 || life_size<0 || streak_limit<0){valid=false;return;}
    float radius=.5f*float(size)*life_size*raster_scale;
    if(shape==core::Particle3DShape::streak) {
      // The shader caps the segment at Max Length (tiles.comp streakHalf); zero-length
      // Streaks take the square bound of their radius plus the pixel filter.
      const float half=.5f*float(streak_limit)*raster_scale,width=radius+1;
      if(!std::isfinite(half) || !std::isfinite(width)){valid=false;return;}
      streak_half=std::max(streak_half,up(half)*(1+1e-5));streak_width=std::max(streak_width,up(width));
      support=std::max(support,up(width));return;
    }
    // Card and Sprite half axes never exceed their radius (card.glsl), so corners stay within 2r.
    // Sprites at most a pixel across draw as Points (tiles.comp), whose support can be wider.
    const bool square=shape==core::Particle3DShape::card || core::particle_3d_textured(shape);
    const float point=std::sqrt(radius*radius+2.25f);
    // A camera-facing Sprite's half axes are its radius turned in the image plane, so they
    // stay orthogonal and reach at most sqrt(2) r along an axis; Cards and Oriented Sprites
    // can be sheared by perspective.
    const float reach=shape==core::Particle3DShape::sprite?radius*std::numbers::sqrt2_v<float>+1:2*radius+1;
    // A Splat look's footprint has no a-priori bound (its inherited covariance): its pairs are
    // planned like trail segments (splat_look_pairs); particles without one draw as Points.
    radius=shape==core::Particle3DShape::point || shape==core::Particle3DShape::splat?point:(shape==core::Particle3DShape::disc?radius+.5f:
        core::particle_3d_textured(shape)?std::max(reach,point):square?reach:radius);
    if(!std::isfinite(radius) || radius<0){valid=false;return;}
    support=std::max(support,up(radius));
  };
  if(points)support=std::nextafter(std::sqrt(3.25f),std::numeric_limits<float>::infinity());
  else {
    if(frame.looks.empty())include(frame.size,core::Particle3DShape::glow,1);
    for(const auto& look:frame.looks)for(const auto& life:look.life)
      include(look.size*(1+look.size_variation),look.shape,life.size,look.streak_max_length);
  }
  // Motion-blurred Streaks sweep their whole circular support along the shutter segment.
  const bool capsules=streak_width>0;
  if(capsules && shutter)support=std::max(support,streak_half+streak_width);
  if(!valid || !std::isfinite(support))return {};
  const bool motion=shutter;
  std::uint64_t touched{};
  for(const auto& layer:layers->layers) {
    // Source records pack tile rectangle corners in 16 bits (tiles.comp stage 0).
    if(layer.tiles_x>0xffff || (layer.height+15)/16>0xffff)return {};
    const double extent=(support+3*double(layer.maximum_sigma))*layer.inverse_scale;
    const auto span=std::min(double(UINT32_MAX),std::ceil(2*extent/16)+2);
    const double rows=(layer.height+15)/16;
    auto count=std::uint64_t(std::min(double(layer.tiles_x),span))*std::uint64_t(std::min(rows,span));
    if(motion) {
      // Shader streaks enumerate tile bands along their dominant axis. A band
      // spans at most |major|+2R; inside one band the minor extent is at most
      // 16+4R. One pixel of slack covers float rounding of the capped length.
      const double length=double(kMotionStreakLimit)*layer.inverse_scale*(1+1e-5)+1;
      const double major=std::max(double(layer.tiles_x),rows);
      const double bands=std::min(major,std::floor((length+2*extent)/16)+2);
      const double minor=std::min(major,std::floor((17+4*extent)/16)+2);
      count=std::max(count,std::min(std::uint64_t(layer.tiles_x)*std::uint64_t(rows),std::uint64_t(bands)*std::uint64_t(minor)));
    }
    if(capsules) {
      // Unblurred Streaks enumerate tile bands along their segment, as motion streaks do.
      const double width=(streak_width+3*double(layer.maximum_sigma))*layer.inverse_scale;
      const double length=2*streak_half*layer.inverse_scale+1;
      const double major=std::max(double(layer.tiles_x),rows);
      const double bands=std::min(major,std::floor((length+2*width)/16)+2);
      const double minor=std::min(major,std::floor((17+4*width)/16)+2);
      count=std::max(count,std::min(std::uint64_t(layer.tiles_x)*std::uint64_t(rows),std::uint64_t(bands)*std::uint64_t(minor)));
    }
    touched=std::max(touched,count);
  }
  // Cards, Sprites and Streaks add their half axes to each source record; Sprites also
  // their sampling setup (tiles.comp). The last two words are the camera depth and the
  // particle's radius in depth units (split plans).
  const auto any=[&](const auto& test){return !points && std::ranges::any_of(frame.looks,test);};
  const std::uint32_t source_words=2+(any([](const core::Particle3DLook& look){return core::particle_3d_textured(look.shape);})?32:
      any([](const core::Particle3DLook& look){return look.shape==core::Particle3DShape::card || look.shape==core::Particle3DShape::streak ||
          look.shape==core::Particle3DShape::splat;})?24:20)+
      // A lit system's records carry its sphere lobe before the depth words (particle_lighting.glsl).
      (particle_lit(frame)?2:0)+
      // Kaleidoscope copies cut by planes carry two pixel half-planes (tiles.comp kClipWords).
      (kaleidoscope_plan(frame).clips?6:0);
  if(sources>UINT32_MAX/source_words || (touched && sources>(UINT32_MAX/2)/touched))return {};
  // Trail segments have no a-priori screen bound: the caller plans the pairs a frame reported.
  const std::uint64_t pairs=std::uint64_t(sources)*touched+(points?0:trail_pairs);
  return finish_plan(frame,*layers,sources,width,height,source_words,pairs,motion,samples,split);
}
bool splat_look_pairs(const core::Particle3DFrame& frame) {
  return frame.splat_births && std::ranges::any_of(frame.looks,[](const core::Particle3DLook& look) {
    return look.shape==core::Particle3DShape::splat;
  });
}
std::optional<TilePlan> splat_tile_plan(const core::Particle3DFrame& frame,std::uint32_t splats,
    std::uint32_t width,std::uint32_t height,std::uint64_t pairs,std::uint32_t samples,bool split) {
  if(!frame.splats || !splats || !width || !height || !(frame.camera.width>0 && frame.camera.height>0) ||
      !std::isfinite(frame.camera.width) || !std::isfinite(frame.camera.height))return {};
  // Final-quality samples only where a lens exists; splat motion blur is analytic.
  if(!(frame.camera.lens.depth_of_field && frame.camera.clip_depth))samples=0;
  samples=std::min(samples,kMaximumOutputSamples);
  const auto layers=depth_layers(frame,width,height,false,samples);if(!layers)return {};
  for(const auto& layer:layers->layers)if(layer.tiles_x>0xffff || (layer.height+15)/16>0xffff)return {};
  // Splat records use the Card record size: their conic and extent take the axes words.
  constexpr std::uint32_t source_words=26;
  if(splats>UINT32_MAX/source_words)return {};
  // The depth sort reuses the pair buffer, so it holds every splat at least.
  auto plan=finish_plan(frame,*layers,splats,width,height,source_words,std::max<std::uint64_t>(pairs,splats),false,samples,split);
  if(plan)plan->splats=true;
  return plan;
}
TileScratch::~TileScratch(){if(descriptors)vkDestroyDescriptorPool(device,descriptors,nullptr);}
void TileRenderer::retain(std::unique_ptr<TileScratch> scratch) {
  if(scratch && scratch->device==gpu_.device)retained_=std::move(scratch);
}
void TileRenderer::submitted(const Slot& slot) {
  // Cache::rendered is called only after successful submission on gpu_.queue.
  if(slot.pending && slot.tiles && slot.tiles->dof_upload)dof_submitted_=true;
}
std::array<std::size_t,2> TileRenderer::initialization_bytes() const {
  return {dof_table_?0:dof_lut().size_bytes(),dof_submitted_?0:dof_lut().size_bytes()};
}
TileRenderer::~TileRenderer(){
  material_pipeline_.reset();
  if(output_pipeline_)vkDestroyPipeline(gpu_.device,output_pipeline_,nullptr);
  if(output_layout_)vkDestroyPipelineLayout(gpu_.device,output_layout_,nullptr);
  if(output_pass_)vkDestroyRenderPass(gpu_.device,output_pass_,nullptr);
  if(pipeline_)vkDestroyPipeline(gpu_.device,pipeline_,nullptr);
  if(layout_)vkDestroyPipelineLayout(gpu_.device,layout_,nullptr);
  if(bindings_)vkDestroyDescriptorSetLayout(gpu_.device,bindings_,nullptr);
  if(sprite_sampler_)vkDestroySampler(gpu_.device,sprite_sampler_,nullptr);
  if(depth_sampler_)vkDestroySampler(gpu_.device,depth_sampler_,nullptr);
}
bool TileRenderer::initialize(VulkanDevices gpu){
  if(pipeline_)return gpu_.device==gpu.device;
  if(gpu_.device)return false;
  gpu_=gpu;
  VkPhysicalDeviceProperties limits{};vkGetPhysicalDeviceProperties(gpu.physical,&limits);
  if(limits.limits.maxPerStageDescriptorStorageBuffers<12 || limits.limits.maxDescriptorSetStorageBuffers<12 ||
      !supports_ballots(gpu))return false;
  std::array<VkDescriptorSetLayoutBinding,15> binding{};
  for(std::uint32_t i=0;i<10;++i)binding[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  binding[7].stageFlags|=VK_SHADER_STAGE_FRAGMENT_BIT; // Composed pixels, read by the output pass.
  // Sprite artwork: one mip-mapped image array per edge class, trilinear, transparent outside.
  binding[10]={10,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,kSpriteClasses,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  binding[11]={11,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}; // Trail histories.
  // Surface depth of a split plan (packed bits, read with texelFetch); a sprite image otherwise.
  binding[12]={12,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  // The 3D Layer's particle shadow grid (particle_shadow_grid.glsl), or a zero header.
  binding[13]={13,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  // Connect line search (connect.glsl).
  binding[14]={14,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  VkSamplerCreateInfo sampling{};sampling.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sampling.magFilter=sampling.minFilter=VK_FILTER_LINEAR;sampling.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
  sampling.addressModeU=sampling.addressModeV=sampling.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  sampling.borderColor=VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;sampling.maxLod=VK_LOD_CLAMP_NONE;
  if(vkCreateSampler(gpu.device,&sampling,nullptr,&sprite_sampler_)!=VK_SUCCESS)return false;
  sampling.magFilter=sampling.minFilter=VK_FILTER_NEAREST;sampling.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;sampling.maxLod=0;
  sampling.addressModeU=sampling.addressModeV=sampling.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if(vkCreateSampler(gpu.device,&sampling,nullptr,&depth_sampler_)!=VK_SUCCESS)return false;
  VkDescriptorSetLayoutCreateInfo descriptor{};descriptor.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  descriptor.bindingCount=std::uint32_t(binding.size());descriptor.pBindings=binding.data();
  if(vkCreateDescriptorSetLayout(gpu.device,&descriptor,nullptr,&bindings_)!=VK_SUCCESS)return false;
  VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Push)};
  VkPipelineLayoutCreateInfo layout{};layout.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout.setLayoutCount=1;layout.pSetLayouts=&bindings_;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&constants;
  if(vkCreatePipelineLayout(gpu.device,&layout,nullptr,&layout_)!=VK_SUCCESS)return false;
  const auto code=kernel_spirv(Kernel::tiles);VkShaderModuleCreateInfo shader{};shader.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  shader.codeSize=code.size_bytes();shader.pCode=code.data();VkShaderModule module{};
  if(vkCreateShaderModule(gpu.device,&shader,nullptr,&module)!=VK_SUCCESS)return false;
  VkComputePipelineCreateInfo pipeline{};pipeline.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  pipeline.layout=layout_;pipeline.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  pipeline.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pipeline.stage.module=module;pipeline.stage.pName="main";
  const auto status=vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&pipeline,nullptr,&pipeline_);
  vkDestroyShaderModule(gpu.device,module,nullptr);
  if(status!=VK_SUCCESS || !output_pipeline()) {
    if(pipeline_)vkDestroyPipeline(gpu.device,pipeline_,nullptr);
    pipeline_={};return false;
  }
  material_pipeline_.start(gpu.device,layout_,Kernel::tiles);
  return true;
}
bool TileRenderer::output_pipeline() {
  // Every pixel is overwritten, so earlier contents are discarded.
  VkAttachmentDescription attachment{};attachment.format=VK_FORMAT_R16G16B16A16_SFLOAT;attachment.samples=VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;attachment.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  const std::array attachments{attachment,attachment};
  const std::array<VkAttachmentReference,2> references{{{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},{1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}}};
  VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=2;subpass.pColorAttachments=references.data();
  std::array<VkSubpassDependency,2> dependencies{};
  // Earlier readers of the recycled targets, and the compute stages writing the pixels.
  dependencies[0].srcSubpass=VK_SUBPASS_EXTERNAL;dependencies[0].dstSubpass=0;
  dependencies[0].srcStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  dependencies[0].dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[0].srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  dependencies[0].dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].srcSubpass=0;dependencies[1].dstSubpass=VK_SUBPASS_EXTERNAL;
  dependencies[1].srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;dependencies[1].dstStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  dependencies[1].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;dependencies[1].dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
  VkRenderPassCreateInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  pass.attachmentCount=2;pass.pAttachments=attachments.data();pass.subpassCount=1;pass.pSubpasses=&subpass;
  pass.dependencyCount=std::uint32_t(dependencies.size());pass.pDependencies=dependencies.data();
  if(vkCreateRenderPass(gpu_.device,&pass,nullptr,&output_pass_)!=VK_SUCCESS)return false;
  VkPushConstantRange constants{VK_SHADER_STAGE_FRAGMENT_BIT,0,12}; // Extent, then the packed image pair's base.
  VkPipelineLayoutCreateInfo layout{};layout.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout.setLayoutCount=1;layout.pSetLayouts=&bindings_;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&constants;
  if(vkCreatePipelineLayout(gpu_.device,&layout,nullptr,&output_layout_)!=VK_SUCCESS)return false;
  std::array<VkShaderModule,2> modules{};
  const std::array kernels{Kernel::tile_output_vertex,Kernel::tile_output_fragment};
  std::array<VkPipelineShaderStageCreateInfo,2> stages{};
  bool built=true;
  for(std::size_t i=0;i<2;++i) {
    const auto code=kernel_spirv(kernels[i]);VkShaderModuleCreateInfo shader{};shader.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader.codeSize=code.size_bytes();shader.pCode=code.data();
    built=built && vkCreateShaderModule(gpu_.device,&shader,nullptr,&modules[i])==VK_SUCCESS;
    stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stages[i].pName="main";stages[i].module=modules[i];
  }
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
  VkPipelineVertexInputStateCreateInfo vertices{};vertices.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};assembly.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};viewport.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;viewport.viewportCount=1;viewport.scissorCount=1;
  VkPipelineRasterizationStateCreateInfo raster{};raster.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
  VkPipelineMultisampleStateCreateInfo multisample{};multisample.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;multisample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState write{};write.colorWriteMask=0xf;
  const std::array writes{write,write};
  VkPipelineColorBlendStateCreateInfo blending{};blending.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;blending.attachmentCount=2;blending.pAttachments=writes.data();
  const std::array<VkDynamicState,2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount=std::uint32_t(dynamic_states.size());dynamic.pDynamicStates=dynamic_states.data();
  VkGraphicsPipelineCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.stageCount=std::uint32_t(stages.size());info.pStages=stages.data();info.pVertexInputState=&vertices;info.pInputAssemblyState=&assembly;
  info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisample;info.pColorBlendState=&blending;
  info.pDynamicState=&dynamic;info.layout=output_layout_;info.renderPass=output_pass_;
  built=built && vkCreateGraphicsPipelines(gpu_.device,VK_NULL_HANDLE,1,&info,nullptr,&output_pipeline_)==VK_SUCCESS;
  for(const auto module:modules)if(module)vkDestroyShaderModule(gpu_.device,module,nullptr);
  return built;
}
bool TileRenderer::record(Slot& slot,const Push& draw,const TilePlan& plan,VkImage emission,VkImage coverage,
    const std::shared_ptr<solid::RenderBudget>& budget,
    const std::shared_ptr<BufferPool>& recycler,const SplitTargets& split){
  if(!pipeline_ || (plan.split && (!split.emission || !split.coverage || !split.depth)))return false;
  const std::array<VkDeviceSize,5> wanted{plan.metadata_bytes,plan.pair_bytes,plan.partial_bytes,plan.pixel_bytes,plan.connect_bytes};
  const auto fits=[&](TileScratch& kept) {
    const std::array<Buffer*,5> buffers{&kept.metadata,&kept.pairs,&kept.partials,&kept.pixels,&kept.connect};
    for(std::size_t i=0;i<buffers.size();++i)if(buffers[i]->capacity<((std::max<VkDeviceSize>(wanted[i],4)+3)&~VkDeviceSize(3)))return false;
    return true;
  };
  if(retained_ && fits(*retained_)) {
    // Reused like a pooled buffer, sized to this plan, without a clear: every stage writes
    // what it reads except the counters and tile ranges, which record() clears below
    // (2026-10-29: a poison fill instead of zeros left every benchmark image identical).
    slot.tiles=std::move(retained_);auto& kept=*slot.tiles;kept.dof_upload.reset();
    const std::array<Buffer*,5> buffers{&kept.metadata,&kept.pairs,&kept.partials,&kept.pixels,&kept.connect};
    for(std::size_t i=0;i<buffers.size();++i)buffers[i]->size=std::max<VkDeviceSize>(wanted[i],4);
    vkResetDescriptorPool(gpu_.device,kept.descriptors,0);kept.set={};
  } else {
    retained_.reset();
    slot.tiles=std::make_unique<TileScratch>();auto& scratch=*slot.tiles;scratch.device=gpu_.device;
    if(!scratch.metadata.allocate(gpu_,plan.metadata_bytes,false,budget,recycler,slot.command) ||
        !scratch.pairs.allocate(gpu_,plan.pair_bytes,false,budget,recycler,slot.command) ||
        !scratch.partials.allocate(gpu_,plan.partial_bytes,false,budget,recycler,slot.command) ||
        !scratch.pixels.allocate(gpu_,plan.pixel_bytes,false,budget,recycler,slot.command) ||
        !scratch.connect.allocate(gpu_,std::max<VkDeviceSize>(plan.connect_bytes,16),false,budget,recycler,slot.command) ||
        !scratch.status.allocate(gpu_,16,true,budget,recycler,slot.command))return false;
  }
  auto& scratch=*slot.tiles;
  const bool dof=plan.layers.coc_scale>0;
  if(dof && !dof_table_) {
    auto table=std::make_unique<Buffer>();
    if(!table->allocate(gpu_,dof_lut().size_bytes(),false,budget))return false;
    dof_table_=std::move(table);
  }
  if(dof && !dof_submitted_) {
    scratch.dof_upload=std::make_unique<Buffer>();
    if(!scratch.dof_upload->allocate(gpu_,dof_lut().size_bytes(),true,budget,recycler) ||
        !scratch.dof_upload->write(dof_lut().data(),dof_lut().size_bytes()))return false;
  }
  if(!slot.sprite_atlas)return false;
  const std::array<VkDescriptorPoolSize,2> size{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,13},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,kSpriteClasses+1}}};
  VkDescriptorPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1;pool.poolSizeCount=std::uint32_t(size.size());pool.pPoolSizes=size.data();
  if(!scratch.descriptors && vkCreateDescriptorPool(gpu_.device,&pool,nullptr,&scratch.descriptors)!=VK_SUCCESS)return false;
  VkDescriptorSetAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool=scratch.descriptors;allocation.descriptorSetCount=1;allocation.pSetLayouts=&bindings_;
  if(vkAllocateDescriptorSets(gpu_.device,&allocation,&scratch.set)!=VK_SUCCESS)return false;
  // Binding 11: trail histories, or the channels when the system has no Trail.
  const std::array<const Buffer*,11> buffers{&slot.state->channels,slot.forces.get(),slot.live.get(),&slot.state->batches,
      &scratch.metadata,&scratch.pairs,&scratch.partials,&scratch.pixels,dof?dof_table_.get():&scratch.status,&slot.sprite_atlas->header,
      slot.state->trails.buffer?&slot.state->trails:&slot.state->channels};
  std::array<VkDescriptorBufferInfo,11> infos{};std::array<VkWriteDescriptorSet,15> writes{};
  for(std::uint32_t i=0;i<buffers.size();++i){
    infos[i]={buffers[i]->buffer,0,buffers[i]->size};writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet=scratch.set;writes[i].dstBinding=i<10?i:11;writes[i].descriptorCount=1;
    writes[i].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[i].pBufferInfo=&infos[i];
  }
  std::array<VkDescriptorImageInfo,kSpriteClasses> sprite_images{};
  for(std::uint32_t i=0;i<kSpriteClasses;++i)
    sprite_images[i]={sprite_sampler_,slot.sprite_atlas->images[i]->view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  writes[11].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;writes[11].dstSet=scratch.set;writes[11].dstBinding=10;
  writes[11].descriptorCount=kSpriteClasses;writes[11].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[11].pImageInfo=sprite_images.data();
  // Unsplit plans never read binding 12; it still needs a 2D view: the atlas's first texel.
  VkImageView surface=split.depth;
  if(!plan.split) {
    if(!slot.depth_view) {
      VkImageViewCreateInfo blank{};blank.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;blank.viewType=VK_IMAGE_VIEW_TYPE_2D;
      blank.image=slot.sprite_atlas->images[0]->image;blank.format=VK_FORMAT_R16G16B16A16_SFLOAT;
      blank.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
      if(vkCreateImageView(gpu_.device,&blank,nullptr,&slot.depth_view)!=VK_SUCCESS)return false;
    }
    surface=slot.depth_view;
  }
  const VkDescriptorImageInfo depth{depth_sampler_,surface,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  writes[12]=writes[11];writes[12].dstBinding=12;writes[12].descriptorCount=1;writes[12].pImageInfo=&depth;
  // Binding 13: the particle shadow grid this draw reads, else a zero header (no lights).
  if(!no_shadows_) {
    auto empty=std::make_unique<Buffer>();
    const std::array<std::uint32_t,8> zero{};
    if(!empty->allocate(gpu_,sizeof(zero),true,budget) || !empty->write(zero.data(),sizeof(zero)))return false;
    no_shadows_=std::move(empty);
  }
  const Buffer& shadows=slot.particle_shadows?*slot.particle_shadows:*no_shadows_;
  const VkDescriptorBufferInfo shadow_info{shadows.buffer,0,shadows.size};
  writes[13]=writes[0];writes[13].dstBinding=13;writes[13].pBufferInfo=&shadow_info;
  const VkDescriptorBufferInfo connect_info{scratch.connect.buffer,0,scratch.connect.size};
  writes[14]=writes[0];writes[14].dstBinding=14;writes[14].pBufferInfo=&connect_info;
  vkUpdateDescriptorSets(gpu_.device,std::uint32_t(writes.size()),writes.data(),0,nullptr);
  const auto cmd=slot.command;
  if(scratch.dof_upload) {
    // The slot pins staging until its fence. Mark initialized only after submit;
    // abandoning a recorded draw must not leave a never-uploaded table cached.
    VkBufferCopy copy{0,0,dof_lut().size_bytes()};
    vkCmdCopyBuffer(cmd,scratch.dof_upload->buffer,dof_table_->buffer,1,&copy);
  }
  VkMemoryBarrier memory{};memory.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
  const auto barrier=[&]{vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,1,&memory,0,nullptr,0,nullptr);};
  // Word 27: shutter centre offset (Shutter Phase, seconds). Words 28-31 (sampled output):
  // sample table offset and count, aperture CoC scale, accumulator offset in partials.
  const auto shutter_rows=plan.motion_offset?64U:0U;
  const std::array<std::uint32_t,5> sampling{std::bit_cast<std::uint32_t>(plan.shutter_offset),
      std::uint32_t(40+16*plan.layers.layers.size())+shutter_rows,plan.samples,
      std::bit_cast<std::uint32_t>(plan.layers.lens_scale),(plan.chunks*256+plan.layers.pixels)*plan.partial_words()};
  vkCmdFillBuffer(cmd,scratch.metadata.buffer,0,27*4,0);
  vkCmdUpdateBuffer(cmd,scratch.metadata.buffer,27*4,sizeof(sampling),sampling.data());
  std::vector<std::uint32_t> layer_words(8+16*plan.layers.layers.size()+shutter_rows+plan.sample_table.size()+plan.aperture.size());
  const auto bits=[](float value){return std::bit_cast<std::uint32_t>(value);};
  layer_words[0]=std::uint32_t(plan.layers.layers.size());layer_words[1]=bits(plan.layers.focus);
  layer_words[2]=bits(plan.layers.coc_scale);layer_words[3]=plan.layers.perspective?1:0;
  layer_words[4]=plan.chunks*256*plan.partial_words();layer_words[5]=plan.motion_offset;
  layer_words[6]=bits(plan.shutter);layer_words[7]=bits(kMotionStreakLimit);
  if(shutter_rows)for(std::size_t i=0;i<64;++i)layer_words[8+16*plan.layers.layers.size()+i]=bits(plan.shutter_rows[i]);
  for(std::size_t i=0;i<plan.sample_table.size();++i)layer_words[8+16*plan.layers.layers.size()+shutter_rows+i]=bits(plan.sample_table[i]);
  const std::size_t aperture_at=8+16*plan.layers.layers.size()+shutter_rows+plan.sample_table.size();
  for(std::size_t i=0;i<plan.aperture.size();++i)layer_words[aperture_at+i]=bits(plan.aperture[i]);
  for(std::size_t i=0;i<plan.layers.layers.size();++i) {
    const auto& layer=plan.layers.layers[i];auto* o=layer_words.data()+8+16*i;
    o[0]=bits(layer.near_depth);o[1]=bits(layer.far_depth);o[2]=bits(layer.inverse_scale);
    o[4]=layer.width;o[5]=layer.height;o[6]=layer.tiles_x;o[7]=layer.tile_offset;o[8]=layer.pixel_offset;
  }
  // Layer 0's spare word 9 (tiles.comp splitActive): a split plan.
  layer_words[8+9]=plan.split?1:0;layer_words[8+10]=bits(plan.soft_intersection);
  // Spare word 11 (tiles.comp word 51, splat.glsl splatMode): a Gaussian Splat plan.
  layer_words[8+11]=plan.splats?1:0;
  // Spare word 13 (tiles.comp word 53, aperture.glsl): the iris block's offset, 0 for Gaussian bokeh.
  layer_words[8+13]=plan.aperture.empty()?0:std::uint32_t(32+aperture_at);
  vkCmdUpdateBuffer(cmd,scratch.metadata.buffer,32*4,layer_words.size()*4,layer_words.data());
  vkCmdFillBuffer(cmd,scratch.metadata.buffer,VkDeviceSize(plan.offsets[2])*4,VkDeviceSize(plan.tiles)*16,0);
  // Connect header: word 0 counts particles whose line search reached its visit limit.
  vkCmdFillBuffer(cmd,scratch.connect.buffer,0,16,0);barrier();
  auto push=draw;push.ids[3]=slot.table_ticks;
  push.x=std::bit_cast<std::array<float,4>>(std::array{plan.sources,plan.pairs,plan.tiles,plan.chunks});
  push.y=std::bit_cast<std::array<float,4>>(plan.offsets);
  push.w=std::bit_cast<std::array<float,4>>(std::array{plan.width,plan.height,(plan.width+15)/16,(plan.sources+255)/256});
  push.depth=std::bit_cast<std::array<float,4>>(plan.extra);
  // A frame with a Material on particles uses the Material variant (shader-graph.md SG-005).
  const bool materials=slot.state && slot.state->frame && particle_materials(*slot.state->frame);
  // A variant that failed to compile falls back to the plain kernel: the look's own colors.
  const auto variant=materials?material_pipeline_.ready():VK_NULL_HANDLE;
  const auto kernel=variant?variant:pipeline_;
  vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,kernel);
  vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout_,0,1,&scratch.set,0,nullptr);
  const auto constants=[&](unsigned stage){push.look[2]=float(stage);vkCmdPushConstants(cmd,layout_,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(push),&push);};
  const auto dispatch=[&](unsigned stage,std::uint32_t groups){constants(stage);
    vkCmdDispatch(cmd,std::min(65535u,groups),(groups+65534u)/65535u,1);barrier();};
  const auto indirect=[&](unsigned stage,VkDeviceSize offset){constants(stage);vkCmdDispatchIndirect(cmd,scratch.metadata.buffer,offset);barrier();};
  // Sampled output repeats the pipeline once per sample and accumulates each composed
  // E/coverage/T image; the overflow flag (word 24) persists across passes.
  for(std::uint32_t sample=0;sample<std::max(1U,plan.samples);++sample) {
    if(sample) {
      // The previous pass must finish reading counters and ranges before they clear.
      VkMemoryBarrier clear{};clear.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      clear.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;clear.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
      vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,
          VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&clear,0,nullptr,0,nullptr);
      vkCmdFillBuffer(cmd,scratch.metadata.buffer,0,24*4,0);
      vkCmdFillBuffer(cmd,scratch.metadata.buffer,VkDeviceSize(plan.offsets[2])*4,VkDeviceSize(plan.tiles)*16,0);barrier();
    }
    push.emission[2]=float(sample);push.emission[3]=float(plan.source_words);
    if(plan.splats) {
      // Cull and key, compact (stage 1 scans the visible counts), sort far to near over the
      // full 32-bit depth key, then project in that order (splat_stages.glsl).
      dispatch(13,(plan.sources+255)/256);dispatch(1,1);dispatch(14,(plan.sources+255)/256);
      for(std::uint32_t digit=0;digit<8;++digit){push.ids[2]=digit;indirect(3,0);dispatch(4,16);indirect(5,0);}
      dispatch(15,(plan.sources+255)/256);
    } else {
      // Connect (connect.glsl): per object, clear the bucket heads, link each member into its
      // cell's bucket, then pick each member's nearest neighbours into its line slots.
      if(plan.connect_buckets)
        for(std::uint32_t object=0;object<plan.connect_objects;++object) {
          push.ids[2]=object;
          dispatch(16,plan.connect_buckets/256);dispatch(17,(plan.sources+255)/256);dispatch(18,(plan.sources+255)/256);
        }
      dispatch(0,(plan.sources+255)/256);
    }
    dispatch(1,1);dispatch(2,(plan.sources+255)/256);
    // Stable LSD passes over the 4-bit digits tile ids can use; an even count leaves the
    // sorted pairs in the first half, where the range stage reads them.
    const auto digits=std::max(2U,(unsigned(std::bit_width(std::max(1U,plan.tiles)-1))+7)/8*2);
    for(std::uint32_t digit=0;digit<digits;++digit){push.ids[2]=digit;indirect(3,0);dispatch(4,16);indirect(5,0);}
    indirect(6,0);dispatch(7,plan.extra[3]);dispatch(8,1);dispatch(9,plan.extra[3]);indirect(10,20*4);dispatch(11,plan.tiles);
    if(plan.layers.coc_scale>0 || plan.samples)dispatch(12,(plan.width*plan.height+255)/256);
  }
  memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
  // Overflow flag, then (word 26) the tile pairs a frame with Trails needs.
  const VkBufferCopy status_copy{24*4,0,12};
  vkCmdCopyBuffer(cmd,scratch.metadata.buffer,scratch.status.buffer,1,&status_copy);
  // Word 3: particles whose Connect search reached its visit limit.
  const VkBufferCopy connect_copy{0,12,4};
  vkCmdCopyBuffer(cmd,scratch.connect.buffer,scratch.status.buffer,1,&connect_copy);
  VkMemoryBarrier host{};host.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
  vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,nullptr,0,nullptr);
  // Output pass: the targets were requested with discarded contents (initial layout undefined).
  // A split plan writes the behind slab's pair from the second packed block the same way.
  const auto output=[&](VkImage emission_target,VkImage coverage_target,VkImageView& emission_view,
      VkImageView& coverage_view,VkFramebuffer& target,std::uint32_t base) {
    VkImageViewCreateInfo view{};view.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;view.viewType=VK_IMAGE_VIEW_TYPE_2D;
    view.format=VK_FORMAT_R16G16B16A16_SFLOAT;view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    view.image=emission_target;if(vkCreateImageView(gpu_.device,&view,nullptr,&emission_view)!=VK_SUCCESS)return false;
    view.image=coverage_target;if(vkCreateImageView(gpu_.device,&view,nullptr,&coverage_view)!=VK_SUCCESS)return false;
    const std::array views{emission_view,coverage_view};
    VkFramebufferCreateInfo framebuffer{};framebuffer.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebuffer.renderPass=output_pass_;framebuffer.attachmentCount=2;framebuffer.pAttachments=views.data();
    framebuffer.width=plan.width;framebuffer.height=plan.height;framebuffer.layers=1;
    if(vkCreateFramebuffer(gpu_.device,&framebuffer,nullptr,&target)!=VK_SUCCESS)return false;
    VkRenderPassBeginInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass=output_pass_;pass.framebuffer=target;pass.renderArea.extent={plan.width,plan.height};
    vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,output_pipeline_);
    const VkViewport viewport{0,0,float(plan.width),float(plan.height),0,1};const VkRect2D scissor{{0,0},{plan.width,plan.height}};
    vkCmdSetViewport(cmd,0,1,&viewport);vkCmdSetScissor(cmd,0,1,&scissor);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,output_layout_,0,1,&scratch.set,0,nullptr);
    const std::array constants{plan.width,plan.height,base};
    vkCmdPushConstants(cmd,output_layout_,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),constants.data());
    vkCmdDraw(cmd,3,1,0,0);
    vkCmdEndRenderPass(cmd);
    return true;
  };
  if(!output(emission,coverage,slot.view,slot.coverage_view,slot.framebuffer,0))return false;
  if(plan.split && !output(split.emission,split.coverage,slot.behind_view,slot.behind_coverage_view,slot.behind_framebuffer,
      plan.width*plan.height*4))return false;
  return true;
}
} // namespace vecto::renderer::particles3d
