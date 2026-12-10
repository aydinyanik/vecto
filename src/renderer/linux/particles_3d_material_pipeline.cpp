#include "particles_3d_material_pipeline.hpp"
namespace vecto::renderer::particles3d {
VkPipeline create_particle_kernel(VkDevice device,VkPipelineLayout layout,Kernel kernel,bool material) {
  const auto code=kernel_spirv(kernel);
  VkShaderModuleCreateInfo shader{};
  shader.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  shader.codeSize=code.size_bytes();
  shader.pCode=code.data();
  VkShaderModule module{};
  if(vkCreateShaderModule(device,&shader,nullptr,&module)!=VK_SUCCESS)return VK_NULL_HANDLE;
  const VkBool32 value=material?VK_TRUE:VK_FALSE;
  const VkSpecializationMapEntry entry{0,0,sizeof(VkBool32)};
  VkSpecializationInfo specialization{};
  specialization.mapEntryCount=1;
  specialization.pMapEntries=&entry;
  specialization.dataSize=sizeof(value);
  specialization.pData=&value;
  VkComputePipelineCreateInfo info{};
  info.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  info.layout=layout;
  info.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  info.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
  info.stage.module=module;
  info.stage.pName="main";
  info.stage.pSpecializationInfo=&specialization;
  VkPipeline pipeline{};
  const auto status=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipeline);
  vkDestroyShaderModule(device,module,nullptr);
  return status==VK_SUCCESS?pipeline:VK_NULL_HANDLE;
}
MaterialPipeline::~MaterialPipeline() {
  reset();
}
void MaterialPipeline::reset() {
  if(pipeline_)vkDestroyPipeline(device_,pipeline_,nullptr);
  pipeline_=VK_NULL_HANDLE;
  done_.store(false,std::memory_order_release);
}
void MaterialPipeline::start(VkDevice device,VkPipelineLayout layout,Kernel kernel) {
  device_=device;
  layout_=layout;
  kernel_=kernel;
}
VkPipeline MaterialPipeline::get() {
  if(!attempted_ && device_) {
    attempted_=true;
    pipeline_=create_particle_kernel(device_,layout_,kernel_,true);
    done_.store(true,std::memory_order_release);
  }
  return pipeline_;
}
} // namespace vecto::renderer::particles3d
