#include "particles_3d_vulkan.hpp"
#include "particles_3d_compact.hpp"
#include "particles_3d_sort.hpp"
#include "particles_3d_tiles.hpp"
#include "particles_3d_dof_lut.hpp"
#include "particles_3d_sprites.hpp"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <atomic>
#include <chrono>
namespace vecto::renderer::particles3d {
namespace {
std::atomic<int> active_preparations{};
}
bool pipelines_preparing() noexcept {return active_preparations.load(std::memory_order_relaxed)>0;}
Cache::Cache() = default;
Slot::Slot() = default;
Slot::~Slot() = default;
void Cache::release(Slot& slot) {
  if (slot.framebuffer) vkDestroyFramebuffer(gpu.device, slot.framebuffer, nullptr);
  if (slot.view) vkDestroyImageView(gpu.device, slot.view, nullptr);
  if(slot.coverage_view)vkDestroyImageView(gpu.device,slot.coverage_view,nullptr);
  if(slot.behind_framebuffer)vkDestroyFramebuffer(gpu.device,slot.behind_framebuffer,nullptr);
  for(auto* view:{&slot.behind_view,&slot.behind_coverage_view,&slot.depth_view}){if(*view)vkDestroyImageView(gpu.device,*view,nullptr);*view={};}
  slot.behind_framebuffer={};slot.behind_output.reset();slot.behind_coverage.reset();slot.depth.reset();
  slot.framebuffer = {}; slot.view = {}; slot.coverage_view={};slot.output.reset();slot.coverage.reset();
  slot.image_reservation.reset();slot.sort.reset();slot.sprite_atlas.reset();slot.sprite_surfaces.clear();
  if(tiles_)tiles_->retain(std::move(slot.tiles));
  slot.tiles.reset();
  // The set's pool is reset, not destroyed: the next simulation reuses it.
  if(slot.descriptors)vkResetDescriptorPool(gpu.device,slot.descriptors,0);
  slot.set={};slot.state.reset();slot.previous.reset();slot.forces.reset();slot.scratch.reset();slot.grid.reset();
  slot.birth_inputs.reset();slot.free_slots.reset();slot.live.reset();slot.counter.reset();slot.count_snapshot.reset();
  slot.texels.reset();slot.texel_staging.reset();slot.splat_capture.reset();slot.splat_staging.reset();
  slot.surfaces.reset();slot.surface_staging.reset();
  slot.shadow_grid.reset();slot.particle_shadows.reset();slot.staged=0;
  if(slot.shadow_descriptors)vkResetDescriptorPool(gpu.device,slot.shadow_descriptors,0);
  if(slot.particle_shadow_descriptors)vkResetDescriptorPool(gpu.device,slot.particle_shadow_descriptors,0);
  slot.shadow_buffers.clear();slot.shadow_states.clear();slot.shadow_uploads.clear();
  slot.solid_shadow_inputs.clear();
  if(slot.solid_shadow_descriptors)vkResetDescriptorPool(gpu.device,slot.solid_shadow_descriptors,0);
}
Cache::~Cache() {
  if(preparing_.valid())preparing_.wait(); // The worker writes the members released below.
  if(material_preparing_.valid())material_preparing_.wait();
  for (auto& slot : slots_) {
    if (slot->pending) (void)vkWaitForFences(gpu.device,1,&slot->fence,VK_TRUE,UINT64_MAX);
    release(*slot);
    if (slot->timing) vkDestroyQueryPool(gpu.device,slot->timing,nullptr);
    if (slot->fence) vkDestroyFence(gpu.device,slot->fence,nullptr);
  }
  states_.clear();texels_.clear();surfaces_.clear();shadow_grids_.clear();particle_shadow_grids_.clear();solid_shadow_layers_.clear();solid_geometries_.clear();
  for(auto& slot:slots_)if(slot->descriptors)vkDestroyDescriptorPool(gpu.device,slot->descriptors,nullptr);
  for(auto& slot:slots_)if(slot->shadow_descriptors)vkDestroyDescriptorPool(gpu.device,slot->shadow_descriptors,nullptr);
  for(auto& slot:slots_)
    if(slot->particle_shadow_descriptors)vkDestroyDescriptorPool(gpu.device,slot->particle_shadow_descriptors,nullptr);
  for(auto& slot:slots_)
    if(slot->solid_shadow_descriptors)vkDestroyDescriptorPool(gpu.device,slot->solid_shadow_descriptors,nullptr);
  if(pool_)pool_->close();
  if(sort_pipeline)vkDestroyPipeline(gpu.device,sort_pipeline,nullptr);
  if(schedule)vkDestroyPipeline(gpu.device,schedule,nullptr);
  if(trails_pipeline)vkDestroyPipeline(gpu.device,trails_pipeline,nullptr);
  if(grid_pipeline)vkDestroyPipeline(gpu.device,grid_pipeline,nullptr);
  if(neighbours_pipeline)vkDestroyPipeline(gpu.device,neighbours_pipeline,nullptr);
  if(avoid_pipeline)vkDestroyPipeline(gpu.device,avoid_pipeline,nullptr);
  if(surface_bake_pipeline)vkDestroyPipeline(gpu.device,surface_bake_pipeline,nullptr);
  if(fields_pipeline)vkDestroyPipeline(gpu.device,fields_pipeline,nullptr);
  if(splat_shadow_pipeline)vkDestroyPipeline(gpu.device,splat_shadow_pipeline,nullptr);
  if(particle_shadow_pipeline)vkDestroyPipeline(gpu.device,particle_shadow_pipeline,nullptr);
  particle_shadow_material_pipeline.reset();
  if(solid_shadow_pipeline)vkDestroyPipeline(gpu.device,solid_shadow_pipeline,nullptr);
  if(solid_depth_pipeline)vkDestroyPipeline(gpu.device,solid_depth_pipeline,nullptr);
  if(object_export_pipeline)vkDestroyPipeline(gpu.device,object_export_pipeline,nullptr);
  if(events_pipeline)vkDestroyPipeline(gpu.device,events_pipeline,nullptr);
  if(compact_pipeline)vkDestroyPipeline(gpu.device,compact_pipeline,nullptr);
  if(noise)vkDestroyPipeline(gpu.device,noise,nullptr);
  if(forces)vkDestroyPipeline(gpu.device,forces,nullptr);
  if(compute)vkDestroyPipeline(gpu.device,compute,nullptr);
  if (pipeline) vkDestroyPipeline(gpu.device,pipeline,nullptr);
  if (material_pipeline) vkDestroyPipeline(gpu.device,material_pipeline,nullptr);
  if (render_pass) vkDestroyRenderPass(gpu.device,render_pass,nullptr);
  if (layout) vkDestroyPipelineLayout(gpu.device,layout,nullptr);
  if(bindings)vkDestroyDescriptorSetLayout(gpu.device,bindings,nullptr);
  if (commands) vkDestroyCommandPool(gpu.device,commands,nullptr);
}
VkShaderModule Cache::module(Kernel kernel) const {
  const auto code=kernel_spirv(kernel);
  VkShaderModuleCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize=code.size_bytes();info.pCode=code.data();VkShaderModule result{};
  if(vkCreateShaderModule(gpu.device,&info,nullptr,&result)!=VK_SUCCESS) return {};
  return result;
}
Cache::Readiness Cache::prepare(VulkanDevices devices,std::shared_ptr<solid::RenderBudget> budget,bool wait) {
  if(!budget)budget=devices.render_budget;
  if(preparing_.valid()) {
    if(!wait && preparing_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return Readiness::preparing;
    if(!preparing_.get())return Readiness::failed;
  }
  // Already prepared (or initialized directly): render_tiles() completes the tile renderer.
  if(pipeline || gpu.device)return initialize(devices,std::move(budget))?Readiness::ready:Readiness::failed;
  active_preparations.fetch_add(1,std::memory_order_relaxed);
  try {
    preparing_ = std::async(std::launch::async, [this, devices, budget]() mutable {
      struct Done final {
        ~Done() {
          active_preparations.fetch_sub(1, std::memory_order_relaxed);
        }
      } done;
      // The tile kernel is the other slow compile: build it beside the simulation kernels.
      tiles_ = std::make_unique<TileRenderer>();
      auto tiles = std::async(std::launch::async, [this, devices] {
        return tiles_->initialize(devices);
      });
      const bool initialized = initialize(devices, std::move(budget));
      return tiles.get() && initialized;
    });
  } catch (...) {
    // A rejected launch has no worker to retire the preparation count.
    active_preparations.fetch_sub(1, std::memory_order_relaxed);
    throw;
  }
  if(!wait)return Readiness::preparing;
  return preparing_.get()?Readiness::ready:Readiness::failed;
}
bool Cache::initialize(VulkanDevices devices, std::shared_ptr<solid::RenderBudget> budget) {
  if(!budget)budget=devices.render_budget;
  if(!budget)return false;
  if (pipeline) return gpu.device == devices.device && budget_ == budget;
  if (gpu.device) return false;
  budget_=std::move(budget);
  // Idle pooled memory sits outside the budget: keep it a small share of it.
  pool_=std::make_shared<BufferPool>(devices.device,std::min<std::size_t>(512ULL<<20,
      (budget_->limit(solid::RenderAllocation::bodies)+budget_->limit(solid::RenderAllocation::staging))/8));
  gpu = devices;
  VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(gpu.physical,&properties);
  // All fourteen bindings are visible to compute/vertex in the shared layout.
  // Reject unsupported devices through the existing renderer-failure status.
  if(properties.limits.maxPerStageDescriptorStorageBuffers<14 ||
      properties.limits.maxDescriptorSetStorageBuffers<14 || properties.limits.maxPerStageResources<14)return false;
  std::uint32_t families{};vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical,&families,nullptr);
  std::vector<VkQueueFamilyProperties> queues(families);
  vkGetPhysicalDeviceQueueFamilyProperties(gpu.physical,&families,queues.data());
  const auto bits=gpu.family<families?queues[gpu.family].timestampValidBits:0;
  if(bits && properties.limits.timestampComputeAndGraphics) {
    timestamp_period=properties.limits.timestampPeriod;
    timestamp_mask=bits>=64?UINT64_MAX:(std::uint64_t(1)<<bits)-1;
  }
  std::array<VkDescriptorSetLayoutBinding,14> binding{};
  for(std::uint32_t i=0;i<binding.size();++i)
    binding[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_VERTEX_BIT,nullptr};
  VkDescriptorSetLayoutCreateInfo descriptor{};descriptor.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  descriptor.bindingCount=std::uint32_t(binding.size());descriptor.pBindings=binding.data();
  if(vkCreateDescriptorSetLayout(gpu.device,&descriptor,nullptr,&bindings)!=VK_SUCCESS)return false;
  VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Push)};
  VkPipelineLayoutCreateInfo info{}; info.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  info.pushConstantRangeCount=1; info.pPushConstantRanges=&constants;
  info.setLayoutCount=1;info.pSetLayouts=&bindings;
  if(vkCreatePipelineLayout(gpu.device,&info,nullptr,&layout)!=VK_SUCCESS) return false;
  const auto create_compute=[&](Kernel kernel,VkPipeline& result) {
    const auto shader=module(kernel);if(!shader)return false;
    VkComputePipelineCreateInfo simulation{};simulation.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    simulation.layout=layout;simulation.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    simulation.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;simulation.stage.module=shader;simulation.stage.pName="main";
    const auto status=vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&simulation,nullptr,&result);
    vkDestroyShaderModule(gpu.device,shader,nullptr);return status==VK_SUCCESS;
  };
  const std::array<std::pair<Kernel,VkPipeline*>,17> kernels{{
      {Kernel::simulate,&compute},{Kernel::noise,&noise},{Kernel::forces,&forces},
      {Kernel::compact,&compact_pipeline},{Kernel::schedule,&schedule},{Kernel::trails,&trails_pipeline},
      {Kernel::grid,&grid_pipeline},{Kernel::neighbours,&neighbours_pipeline},{Kernel::avoid_grid,&avoid_pipeline},
      {Kernel::surface_bake,&surface_bake_pipeline},{Kernel::events,&events_pipeline},
      {Kernel::fields,&fields_pipeline},{Kernel::splat_shadow,&splat_shadow_pipeline},
      {Kernel::particle_shadow,&particle_shadow_pipeline},{Kernel::solid_shadow,&solid_shadow_pipeline},
      {Kernel::solid_depth,&solid_depth_pipeline},{Kernel::object_export,&object_export_pipeline}}};
  // Without a driver cache entry, creating a pipeline compiles its kernel: seconds for the
  // large ones, 28 s for all of them in a row on an RTX 4090. Compile them concurrently
  // (pipeline creation is thread-safe), so the wait is the slowest kernel, not the sum.
  std::vector<std::future<bool>> created;
  created.reserve(kernels.size());
  for(const auto& [kernel,result]:kernels)
    created.push_back(std::async(std::launch::async,[&create_compute,kernel,result] {
      return create_compute(kernel,*result);
    }));
  bool all_created=true;
  for(auto& pipeline:created)all_created=pipeline.get() && all_created;
  if(!all_created)return false;
  particle_shadow_material_pipeline.start(gpu.device,layout,Kernel::particle_shadow);
  VkCommandPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=gpu.family;
  if(vkCreateCommandPool(gpu.device,&pool,nullptr,&commands)!=VK_SUCCESS) return false;
  VkFormatProperties format{};vkGetPhysicalDeviceFormatProperties(gpu.physical,VK_FORMAT_R16G16B16A16_SFLOAT,&format);
  if(!(format.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) || !supports_ballots(gpu)) return false;
  VkAttachmentDescription attachment{};attachment.format=VK_FORMAT_R16G16B16A16_SFLOAT;attachment.samples=VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;attachment.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  const std::array attachments{attachment,attachment};
  const std::array<VkAttachmentReference,2> references{{{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},{1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}}};
  VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=2;subpass.pColorAttachments=references.data();
  std::array<VkSubpassDependency,2> dependencies{};
  dependencies[0].srcSubpass=VK_SUBPASS_EXTERNAL;dependencies[0].dstSubpass=0;
  dependencies[0].srcStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;dependencies[0].dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[0].srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;dependencies[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].srcSubpass=0;dependencies[1].dstSubpass=VK_SUBPASS_EXTERNAL;
  dependencies[1].srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;dependencies[1].dstStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  dependencies[1].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;dependencies[1].dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
  VkRenderPassCreateInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  pass.attachmentCount=2;pass.pAttachments=attachments.data();pass.subpassCount=1;pass.pSubpasses=&subpass;
  pass.dependencyCount=static_cast<std::uint32_t>(dependencies.size());pass.pDependencies=dependencies.data();
  if(vkCreateRenderPass(gpu.device,&pass,nullptr,&render_pass)!=VK_SUCCESS) return false;
  return create_compute(Kernel::sort,sort_pipeline) && graphics_pipeline();
}
Cache::Readiness Cache::prepare_materials(bool wait) {
  if(materials_prepared_)return Readiness::ready;
  if(!material_preparing_.valid()) {
    active_preparations.fetch_add(1,std::memory_order_relaxed);
    try {
      material_preparing_=std::async(std::launch::async,[this] {
        struct Done final {
          ~Done() {active_preparations.fetch_sub(1,std::memory_order_relaxed);}
        } done;
        auto tiles=std::async(std::launch::async,[this]{return tiles_ && tiles_->prepare_material();});
        auto shadows=std::async(std::launch::async,[this]{return particle_shadow_material_pipeline.get()!=VK_NULL_HANDLE;});
        const bool quad=quad_material_pipeline()!=pipeline;
        return tiles.get() && shadows.get() && quad;
      });
    } catch(...) {
      active_preparations.fetch_sub(1,std::memory_order_relaxed);
      throw;
    }
  }
  if(!wait && material_preparing_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return Readiness::preparing;
  // A variant that failed leaves its kernel's plain pipeline in use (look colors), not an error.
  (void)material_preparing_.get();
  materials_prepared_=true;
  return Readiness::ready;
}
VkPipeline Cache::quad_material_pipeline() {
  // Created by the first frame with a Material (shader-graph.md SG-005): without a driver cache
  // entry the interpreter in the vertex stage takes a while to compile.
  if(!material_pipeline_attempted_) {
    material_pipeline_attempted_=true;
    if(!graphics_pipeline(true))material_pipeline=VK_NULL_HANDLE;
  }
  return material_pipeline?material_pipeline:pipeline;
}
bool Cache::graphics_pipeline(bool material) {
  const auto vertex=module(Kernel::vertex),fragment=module(Kernel::fragment);
  if(!vertex || !fragment) {
    if(vertex) vkDestroyShaderModule(gpu.device,vertex,nullptr);
    if(fragment) vkDestroyShaderModule(gpu.device,fragment,nullptr);
    return false;
  }
  std::array<VkPipelineShaderStageCreateInfo,2> stages{};
  for(auto& stage:stages) {stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stage.pName="main";}
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex;
  stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment;
  VkPipelineVertexInputStateCreateInfo vertices{};vertices.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};assembly.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};viewport.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;viewport.viewportCount=1;viewport.scissorCount=1;
  VkPipelineRasterizationStateCreateInfo raster{};raster.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
  VkPipelineMultisampleStateCreateInfo multisample{};multisample.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;multisample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend{};blend.blendEnable=VK_TRUE;
  blend.srcColorBlendFactor=blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
  blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  // Both targets carry absorption in A. Coverage is independently accumulated in
  // target 1 R: Add emits coverage without absorbing, Normal attenuates prior coverage.
  blend.colorBlendOp=VK_BLEND_OP_ADD;blend.alphaBlendOp=VK_BLEND_OP_ADD;blend.colorWriteMask=0xf;
  const std::array blends{blend,blend};
  VkPipelineColorBlendStateCreateInfo blending{};blending.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;blending.attachmentCount=2;blending.pAttachments=blends.data();
  const std::array<VkDynamicState,2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount=static_cast<std::uint32_t>(dynamic_states.size());dynamic.pDynamicStates=dynamic_states.data();
  VkGraphicsPipelineCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.stageCount=static_cast<std::uint32_t>(stages.size());info.pStages=stages.data();info.pVertexInputState=&vertices;info.pInputAssemblyState=&assembly;
  info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisample;info.pColorBlendState=&blending;
  info.pDynamicState=&dynamic;info.layout=layout;info.renderPass=render_pass;
  // The Material variant (shader-graph.md SG-005): kParticleMaterial on in the vertex stage.
  const VkBool32 on=VK_TRUE;
  const VkSpecializationMapEntry entry{0,0,sizeof(VkBool32)};
  VkSpecializationInfo specialization{};
  specialization.mapEntryCount=1;specialization.pMapEntries=&entry;
  specialization.dataSize=sizeof(on);specialization.pData=&on;
  if(material)stages[0].pSpecializationInfo=&specialization;
  const auto result=vkCreateGraphicsPipelines(gpu.device,VK_NULL_HANDLE,1,&info,nullptr,material?&material_pipeline:&pipeline);
  vkDestroyShaderModule(gpu.device,vertex,nullptr);vkDestroyShaderModule(gpu.device,fragment,nullptr);
  return result==VK_SUCCESS;
}
bool Cache::recycle(Slot& slot) {
  if(slot.replay_held) return false;
  if(slot.pending && vkGetFenceStatus(gpu.device,slot.fence)!=VK_SUCCESS) return false;
  if(slot.pending)collect_live_counter(slot);
  if(last_render_==&slot)last_render_=nullptr;
  slot.render_timed=false;slot.blocking_wait_ms=0;slot.blocking_waits=0;slot.pending=false;release(slot);
  return true;
}
void Cache::retain_only(std::span<const std::uint64_t> owners) {
  if(preparing())return; // Nothing retained yet; the worker owns the members.
  std::erase_if(states_,[&](const auto& state){return std::ranges::find(owners,state->frame->owner.handle())==owners.end();});
  std::erase_if(records_,[&](const auto& entry){return std::ranges::find(owners,entry.first)==owners.end();});
  if(owners.empty()){splats_.clear();shadow_grids_.clear();particle_shadow_grids_.clear();solid_shadow_layers_.clear();solid_geometries_.clear();}else retain_splats();
  for(auto& slot:slots_)(void)recycle(*slot);
  if(owners.empty()){if(pool_)pool_->clear();if(tiles_)tiles_->release_retained();texels_.clear();surfaces_.clear();}
}
Slot* Cache::acquire() {
  Slot* available{};
  for(auto& slot:slots_) if(recycle(*slot) && !available) available=slot.get();
  if(available) {
    if(vkResetFences(gpu.device,1,&available->fence)!=VK_SUCCESS ||
        vkResetCommandBuffer(available->command,0)!=VK_SUCCESS)return nullptr;
    return available;
  }
  // A 3D Layer's shadow pass holds one slot per casting system until its draw (at most
  // kMaximumParticleShadowCasters) besides the slots of other draws in flight.
  if(slots_.size()>=16) return nullptr;
  // Adopt the completed slot without allocating after native handles are created.
  slots_.reserve(slots_.size() + 1);
  auto slot=std::make_unique<Slot>();
  VkCommandBufferAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  allocation.commandPool=commands;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
  if(vkAllocateCommandBuffers(gpu.device,&allocation,&slot->command)!=VK_SUCCESS) return nullptr;
  VkFenceCreateInfo fence{};fence.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if(vkCreateFence(gpu.device,&fence,nullptr,&slot->fence)!=VK_SUCCESS) {
    vkFreeCommandBuffers(gpu.device,commands,1,&slot->command);return nullptr;
  }
  if(timestamp_period>0) {
    VkQueryPoolCreateInfo query{};query.sType=VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    query.queryType=VK_QUERY_TYPE_TIMESTAMP;query.queryCount=3;
    if(vkCreateQueryPool(gpu.device,&query,nullptr,&slot->timing)!=VK_SUCCESS)slot->timing={};
  }
  slots_.push_back(std::move(slot));return slots_.back().get();
}
void Cache::poll_counters() {
  if(preparing())return;
  for(auto& slot:slots_)if(slot->pending && slot->count_snapshot &&
      vkGetFenceStatus(gpu.device,slot->fence)==VK_SUCCESS)collect_live_counter(*slot);
}
bool Cache::sort_depth(Slot& slot,const Push& p) {return record_depth_sort(*this,slot,p,budget_);}
std::size_t Cache::available_image_bytes() const {return budget_->available(solid::RenderAllocation::bodies);}
std::size_t Cache::available_staging_bytes() const {return budget_->available(solid::RenderAllocation::staging);}
std::array<std::size_t,2> Cache::tile_initialization_bytes(const TilePlan& plan) const {
  if(!(plan.layers.coc_scale>0))return {};
  return tiles_?tiles_->initialization_bytes():std::array{dof_lut().size_bytes(),dof_lut().size_bytes()};
}
bool Cache::prepare_sprites(Slot& slot,GrDirectContext& context,const core::Particle3DFrame& frame,float raster_scale,
    std::string& diagnostic) {
  if(!sprites_)sprites_=std::make_unique<SpriteAtlases>();
  slot.sprite_atlas=sprites_->prepare(context,gpu,slot.command,frame,raster_scale,budget_,slot.sprite_surfaces,diagnostic);
  return bool(slot.sprite_atlas);
}
bool Cache::render_tiles(Slot& slot,const Push& push,const TilePlan& plan,VkImage emission,VkImage coverage,const SplitTargets& split) {
  if(!tiles_)tiles_=std::make_unique<TileRenderer>();
  // Callers that never prepared sprites draw no artwork: bind the empty atlas.
  if(!slot.sprite_atlas) {
    if(!sprites_)sprites_=std::make_unique<SpriteAtlases>();
    slot.sprite_atlas=sprites_->empty(gpu,slot.command,budget_);
  }
  return tiles_->initialize(gpu) && tiles_->record(slot,push,plan,emission,coverage,budget_,pool_,split);
}
void Cache::rendered(Slot& slot) {
  last_render_=&slot;
  if(tiles_)tiles_->submitted(slot);
  if(sprites_)sprites_->submitted(slot.sprite_atlas);
}
std::optional<FrameTiming> Cache::completed_timing() const {
  const auto* slot=last_render_;
  if(!slot || !slot->render_timed || !slot->timing || vkGetFenceStatus(gpu.device,slot->fence)!=VK_SUCCESS)return {};
  std::array<std::uint64_t,3> stamps{};
  if(vkGetQueryPoolResults(gpu.device,slot->timing,0,3,sizeof(stamps),stamps.data(),sizeof(std::uint64_t),VK_QUERY_RESULT_64_BIT)!=VK_SUCCESS)return {};
  const auto ms=[&](unsigned first,unsigned last){return double((stamps[last]-stamps[first])&timestamp_mask)*timestamp_period*1e-6;};
  return FrameTiming{ms(0,1),ms(1,2),slot->blocking_wait_ms,slot->simulated_ticks,slot->blocking_waits};
}
CounterSnapshot Cache::completed_counter() const {
  return last_render_ && last_render_->count_snapshot?*last_render_->count_snapshot:CounterSnapshot{};
}
std::size_t Cache::peak_bytes() const {return budget_?budget_->peak_bytes():0;}
std::size_t Cache::checkpoint_count() const {return states_.size();}
bool Cache::admit_images(Slot& slot,std::size_t bytes) {
  try {
    if(slot.image_reservation)slot.image_reservation->resize(bytes);
    else slot.image_reservation=budget_->reserve(solid::RenderAllocation::bodies,bytes);
    return true;
  } catch(const solid::RenderBudgetExceeded&) {return false;}
}
} // namespace vecto::renderer::particles3d
