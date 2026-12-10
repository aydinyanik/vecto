#include "particles_3d_texels.hpp"
#include "vecto/image_io/texture_pixels.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace vecto::renderer::particles3d {
namespace {
constexpr std::uint32_t kMaximumTextureSide=8192; // As the material renderers accept.
std::uint32_t byte(float encoded) {return std::uint32_t(std::lround(std::clamp(encoded,0.f,1.f)*255.f));}
std::uint32_t encode(float linear) {
  const float c=std::clamp(linear,0.f,1.f);
  return byte(c<=.0031308f?12.92f*c:1.055f*std::pow(c,1/2.4f)-.055f);
}
std::uint32_t pack(std::uint32_t r,std::uint32_t g,std::uint32_t b,std::uint32_t a) {return r|g<<8|b<<16|a<<24;}
// Inherit Color textures as the material renderers read them (gltf_material_transport.cpp): an
// imported image's encoded sRGB values, or a document image's colour interpretation re-encoded.
std::shared_ptr<core::Particle3DTexels> decode(std::span<const std::uint8_t> encoded,bool document_image,unsigned input_space,
    unsigned alpha) {
  try {
    const auto size=image_io::inspect_texture(encoded);
    if(!size.width || !size.height || size.width>kMaximumTextureSide || size.height>kMaximumTextureSide)return nullptr;
    auto result=std::make_shared<core::Particle3DTexels>();
    result->width=size.width;result->height=size.height;result->words.reserve(std::size_t(size.width)*size.height);
    if(document_image) {
      const auto decoded=image_io::decode_color_texture(encoded,static_cast<image_io::InputSpace>(input_space),
          static_cast<image_io::InputAlpha>(alpha));
      result->width=decoded.size.width;result->height=decoded.size.height;
      for(const auto& p:decoded.rgba)result->words.push_back(pack(encode(p[0]),encode(p[1]),encode(p[2]),byte(p[3])));
    } else image_io::decode_texture_rows(encoded,[&](std::uint32_t,std::span<const std::array<float,4>> row) {
      for(const auto& p:row)result->words.push_back(pack(byte(p[0]),byte(p[1]),byte(p[2]),byte(p[3])));
    });
    return result;
  } catch(const std::exception&) {return nullptr;}
}
const bool installed=[] {core::set_particle_3d_texture_decoder(decode);return true;}();
} // namespace
std::optional<std::uint32_t> TexelPool::first_word(const core::Particle3DTexels* texels) const {
  const auto found=std::ranges::find_if(blocks,[&](const auto& block){return block.first.get()==texels;});
  return found==blocks.end()?std::nullopt:std::optional{found->second};
}

std::shared_ptr<const TexelPool> TexelPools::acquire(VulkanDevices gpu,const std::shared_ptr<solid::RenderBudget>& budget,
    const std::vector<std::shared_ptr<const core::Particle3DTexels>>& needed,VkCommandBuffer command,std::unique_ptr<Buffer>& staging) {
  const auto holds=[&](const TexelPool& pool) {
    return std::ranges::all_of(needed,[&](const auto& texels){return pool.first_word(texels.get()).has_value();});
  };
  for(auto it=pools_.begin();it!=pools_.end();++it) {
    if(!holds(**it))continue;
    std::rotate(pools_.begin(),it,std::next(it));
    return pools_.front();
  }
  // Only what this submission samples; textures no retained pool holds are released.
  auto pool=std::make_shared<TexelPool>();
  std::size_t words{};
  for(const auto& texels:needed) {
    if(!texels || texels->words.empty())continue;
    if(words>UINT32_MAX-texels->words.size())return nullptr;
    pool->blocks.push_back({texels,std::uint32_t(words)});words+=texels->words.size();
  }
  const auto bytes=std::max<std::size_t>(words,1)*sizeof(std::uint32_t);
  pool->bytes=bytes;
  const auto allocate=[&] {
    staging=std::make_unique<Buffer>();pool->buffer=std::make_unique<Buffer>();
    return staging->allocate(gpu,bytes,true,budget) && pool->buffer->allocate(gpu,bytes,false,budget);
  };
  if(!allocate()) {
    // The budget refuses it: retained pools go first, then one retry.
    if(pools_.empty())return nullptr;
    pools_.clear();
    if(!allocate())return nullptr;
  }
  void* target{};
  if(vkMapMemory(gpu.device,staging->memory,0,VK_WHOLE_SIZE,0,&target)!=VK_SUCCESS)return nullptr;
  auto* out=static_cast<std::uint32_t*>(target);
  for(const auto& [texels,first]:pool->blocks)std::memcpy(out+first,texels->words.data(),texels->words.size()*sizeof(std::uint32_t));
  vkUnmapMemory(gpu.device,staging->memory);
  const VkBufferCopy copy{0,0,bytes};
  vkCmdCopyBuffer(command,staging->buffer,pool->buffer->buffer,1,&copy);
  VkMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&barrier,0,nullptr,0,nullptr);
  pools_.insert(pools_.begin(),pool);
  // A texture only retained pools still own was replaced (an edited source decodes anew; the
  // decoder's store keeps weak references): a pool of such textures can never be hit again.
  const auto retained_owners=[&](const core::Particle3DTexels* texels) {
    return std::ranges::count_if(pools_,[&](const auto& retained){return retained->first_word(texels).has_value();});
  };
  std::erase_if(pools_,[&](const auto& retained) {
    return retained!=pool && std::ranges::all_of(retained->blocks,[&](const auto& block) {
      return block.first.use_count()<=retained_owners(block.first.get());
    });
  });
  constexpr std::size_t kRetainedPools=8, kRetainedBytes=std::size_t{128}<<20;
  std::size_t retained=pool->bytes,kept=1;
  while(kept<pools_.size() && kept<kRetainedPools && retained+pools_[kept]->bytes<=kRetainedBytes)retained+=pools_[kept++]->bytes;
  pools_.resize(kept);
  return pool;
}
} // namespace vecto::renderer::particles3d
