#include "particles_3d_sprites.hpp"
#include "../skia_scene_draw.hpp"
#include "../skia_working_color.hpp"
#include "vecto/core/evaluator.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace vecto::renderer::particles3d {
namespace {
// A few large animated sprites must not exhaust video memory: beyond this the largest
// edges halve (one level of the mip chain each).
constexpr std::uint64_t kAtlasBytes=192ULL<<20;
constexpr std::uint32_t kHeaderWords=4,kSlotWords=8,kMinimumEdge=8,kMaximumEdge=1024,kMaximumSlots=2000;
bool same_artwork(const core::Particle3DSprite& a,const core::Particle3DSprite& b) {
  if(&a==&b)return true;
  if(!(a.bounds==b.bounds) || a.frames.size()!=b.frames.size())return false;
  for(std::size_t i=0;i<a.frames.size();++i)
    if(a.frames[i]!=b.frames[i] &&
        !std::ranges::equal(a.frames[i]->items.view(),b.frames[i]->items.view(),core::same_draw_item))return false;
  return true;
}
std::uint32_t level_count(std::uint32_t edge){return std::uint32_t(std::countr_zero(edge))+1;}
// Words of one frame: every level down to one texel, two words per texel.
std::uint64_t frame_words(std::uint32_t edge) {
  std::uint64_t words{};
  for(auto size=edge;size>0;size/=2)words+=2ULL*size*size;
  return words;
}
// Level `level` of the frame cell at (column, row) of a slot's surface: level 0 on the
// left, the smaller levels stacked down a column of half the edge on its right.
SkIRect level_rect(std::uint32_t edge,std::uint32_t column,std::uint32_t row,std::uint32_t level) {
  const int x=int(column*(edge+edge/2)),y=int(row*edge);
  if(level==0)return SkIRect::MakeXYWH(x,y,int(edge),int(edge));
  int below=0;for(std::uint32_t l=1;l<level;++l)below+=int(edge>>l);
  return SkIRect::MakeXYWH(x+int(edge),y+below,int(edge>>level),int(edge>>level));
}
std::uint32_t columns(std::size_t frames){return std::max(1U,std::uint32_t(std::ceil(std::sqrt(double(frames)))));}
void memory_barrier(VkCommandBuffer command,VkPipelineStageFlags source,VkAccessFlags from,
    VkPipelineStageFlags target,VkAccessFlags to) {
  VkMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;barrier.srcAccessMask=from;barrier.dstAccessMask=to;
  vkCmdPipelineBarrier(command,source,target,0,1,&barrier,0,nullptr,0,nullptr);
}
void image_barrier(VkCommandBuffer command,VkImage image,VkImageLayout from,VkImageLayout to,VkAccessFlags source,VkAccessFlags target,
    std::uint32_t levels=1,std::uint32_t layers=1) {
  VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout=from;barrier.newLayout=to;barrier.srcAccessMask=source;barrier.dstAccessMask=target;
  barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
  barrier.image=image;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,levels,0,layers};
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&barrier);
}
constexpr VkPipelineStageFlags kReaders=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|
    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
std::uint32_t edge_class(std::uint32_t edge){return std::uint32_t(std::countr_zero(edge))-std::uint32_t(std::countr_zero(kMinimumEdge));}
} // namespace

SpriteImage::~SpriteImage() {
  if(view)vkDestroyImageView(device,view,nullptr);
  if(image)vkDestroyImage(device,image,nullptr);
  if(memory)vkFreeMemory(device,memory,nullptr);
}
bool SpriteImage::allocate(VulkanDevices gpu,std::uint32_t edge,std::uint32_t layers,
    const std::shared_ptr<solid::RenderBudget>& budget) {
  device=gpu.device;
  VkImageCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  info.imageType=VK_IMAGE_TYPE_2D;info.format=VK_FORMAT_R16G16B16A16_SFLOAT;info.extent={edge,edge,1};
  info.mipLevels=level_count(edge);info.arrayLayers=layers;info.samples=VK_SAMPLE_COUNT_1_BIT;
  info.tiling=VK_IMAGE_TILING_OPTIMAL;info.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;info.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
  if(vkCreateImage(device,&info,nullptr,&image)!=VK_SUCCESS)return false;
  VkMemoryRequirements requirements{};vkGetImageMemoryRequirements(device,image,&requirements);
  try {reservation=budget->reserve(solid::RenderAllocation::bodies,std::size_t(requirements.size));}
  catch(const solid::RenderBudgetExceeded&) {return false;}
  VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(gpu.physical,&properties);
  std::uint32_t type=properties.memoryTypeCount;
  for(std::uint32_t i=0;i<properties.memoryTypeCount;++i)
    if((requirements.memoryTypeBits&(1U<<i)) && (properties.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {type=i;break;}
  if(type==properties.memoryTypeCount)return false;
  VkMemoryAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=type;
  if(vkAllocateMemory(device,&allocation,nullptr,&memory)!=VK_SUCCESS || vkBindImageMemory(device,image,memory,0)!=VK_SUCCESS)
    return false;
  VkImageViewCreateInfo view_info{};view_info.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  view_info.image=image;view_info.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;view_info.format=info.format;
  view_info.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,info.mipLevels,0,layers};
  return vkCreateImageView(device,&view_info,nullptr,&view)==VK_SUCCESS;
}

std::shared_ptr<SpriteImage> SpriteAtlases::blank(VulkanDevices gpu,VkCommandBuffer command,
    const std::shared_ptr<solid::RenderBudget>& budget) {
  if(!blank_) {
    auto image=std::make_shared<SpriteImage>();
    if(!image->allocate(gpu,1,1,budget))return nullptr;
    blank_=std::move(image);
  }
  // Cleared in every recording (one texel): an abandoned first submission never leaves it undefined.
  image_barrier(command,blank_->image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
      VK_ACCESS_SHADER_READ_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
  const VkClearColorValue clear{};const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  vkCmdClearColorImage(command,blank_->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&range);
  image_barrier(command,blank_->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
      VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
  return blank_;
}

std::shared_ptr<SpriteAtlas> SpriteAtlases::empty(VulkanDevices gpu,VkCommandBuffer command,
    const std::shared_ptr<solid::RenderBudget>& budget) {
  auto texel=blank(gpu,command,budget);
  if(!texel)return nullptr;
  if(!empty_) {
    auto atlas=std::make_shared<SpriteAtlas>();
    if(!atlas->header.allocate(gpu,16,false,budget))return nullptr;
    atlas->images.fill(texel);empty_=std::move(atlas);
  }
  // Earlier submissions may still read it; the fill keeps it valid even when the
  // submission that first cleared it was abandoned.
  memory_barrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
  vkCmdFillBuffer(command,empty_->header.buffer,0,16,0);
  memory_barrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,kReaders,VK_ACCESS_SHADER_READ_BIT);
  return empty_;
}

std::size_t sprite_first_slot(std::span<const core::Particle3DLookSprite* const> slots,const core::Particle3DLook& look) {
  const auto count=look.sprites.size();
  if(!core::particle_3d_textured(look.shape) || !count)return slots.size();
  for(std::size_t first=0;first+count<=slots.size();++first)
    if(std::ranges::equal(look.sprites,slots.subspan(first,count),[](const auto& a,const auto* b){return a==*b;}))return first;
  return slots.size();
}

std::vector<const core::Particle3DLookSprite*> sprite_slots(const core::Particle3DFrame& frame) {
  std::vector<const core::Particle3DLookSprite*> slots;
  for(const auto& look:frame.looks)
    if(core::particle_3d_textured(look.shape) && sprite_first_slot(slots,look)==slots.size())
      for(const auto& sprite:look.sprites)slots.push_back(&sprite);
  return slots;
}

std::shared_ptr<SpriteAtlas> SpriteAtlases::prepare(GrDirectContext& context,VulkanDevices gpu,VkCommandBuffer command,
    const core::Particle3DFrame& frame,float raster_scale,const std::shared_ptr<solid::RenderBudget>& budget,
    std::vector<sk_sp<SkSurface>>& pinned,std::string& diagnostic) {
  pending_.reset();pending_entries_.clear();
  const auto write_barrier=[&]{memory_barrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_SHADER_READ_BIT,
      VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);};
  const auto read_barrier=[&]{memory_barrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,kReaders,VK_ACCESS_SHADER_READ_BIT);};
  const auto slots=sprite_slots(frame);
  if(slots.empty())return empty(gpu,command,budget);
  if(slots.size()>kMaximumSlots){diagnostic="Too many Sprite objects in one 3D Particle System; use at most 2000.";return nullptr;}
  // One texel per target pixel of the largest footprint (Size, its variation and largest
  // life multiplier), a power of two.
  std::vector<double> diameters(slots.size());
  for(const auto& look:frame.looks) {
    const auto first=sprite_first_slot(slots,look);
    if(first==slots.size())continue;
    float life{};for(const auto& sample:look.life)life=std::max(life,sample.size);
    const auto diameter=look.size*(1+look.size_variation)*double(life)*double(raster_scale);
    for(std::size_t k=0;k<look.sprites.size();++k)diameters[first+k]=std::max(diameters[first+k],diameter);
  }
  std::vector<Entry> wanted;
  for(std::size_t k=0;k<slots.size();++k) {
    auto edge=kMinimumEdge;
    while(edge<kMaximumEdge && double(edge)<diameters[k])edge*=2;
    wanted.push_back({slots[k]->sprite,edge});
  }
  const auto bytes=[&] {
    std::uint64_t total{};for(const auto& entry:wanted)total+=4*entry.sprite->frames.size()*frame_words(entry.edge);
    return total;
  };
  const auto limit=std::uint64_t(std::max(0,context.maxRenderTargetSize()));
  const auto fits=[&](const Entry& entry) {
    const auto across=columns(entry.sprite->frames.size()),down=std::uint32_t((entry.sprite->frames.size()+across-1)/across);
    return std::uint64_t(across)*(entry.edge+entry.edge/2)<=limit && std::uint64_t(down)*entry.edge<=limit;
  };
  for(auto& entry:wanted)while(!fits(entry) && entry.edge>kMinimumEdge)entry.edge/=2;
  while(bytes()>kAtlasBytes) {
    const auto largest=std::ranges::max_element(wanted,{},&Entry::edge);
    if(largest->edge<=kMinimumEdge)break;
    largest->edge/=2;
  }
  if(bytes()>kAtlasBytes || !std::ranges::all_of(wanted,fits)) {
    diagnostic="Sprite artwork has too many frames for the 192 MiB sprite atlas; use fewer frames or a smaller Size.";return nullptr;
  }
  // Header: per slot edge class, frame count, edge, levels, timing, frame rate, first layer
  // in its class image.
  const auto header_words=(kHeaderWords+kSlotWords*std::uint32_t(wanted.size())+1)&~1U;
  std::vector<std::uint32_t> header(header_words);
  header[0]=std::uint32_t(wanted.size());
  std::array<std::uint32_t,kSpriteClasses> layers{};
  for(std::size_t k=0;k<wanted.size();++k) {
    const auto& entry=wanted[k];
    const auto image=edge_class(entry.edge);
    auto* slot=header.data()+kHeaderWords+kSlotWords*k;
    slot[0]=image;slot[1]=std::uint32_t(entry.sprite->frames.size());slot[2]=entry.edge;
    slot[3]=level_count(entry.edge);slot[4]=std::uint32_t(slots[k]->timing);
    slot[5]=std::bit_cast<std::uint32_t>(float(slots[k]->rate));slot[6]=layers[image];
    layers[image]+=std::uint32_t(entry.sprite->frames.size());
  }
  const auto write_header=[&](const SpriteAtlas& atlas) {
    write_barrier();
    vkCmdUpdateBuffer(command,atlas.header.buffer,0,header.size()*sizeof(std::uint32_t),header.data());
    read_barrier();
  };
  if(atlas_ && std::ranges::equal(entries_,wanted,[](const Entry& a,const Entry& b){
      return a.edge==b.edge && same_artwork(*a.sprite,*b.sprite);})) {
    entries_=std::move(wanted);write_header(*atlas_);return atlas_;
  }
  auto texel=blank(gpu,command,budget);
  auto atlas=std::make_shared<SpriteAtlas>();
  if(!texel || !atlas->header.allocate(gpu,header.size()*sizeof(std::uint32_t),false,budget)) {
    diagnostic="Sprite atlas header allocation failed.";return nullptr;
  }
  VkPhysicalDeviceProperties limits{};vkGetPhysicalDeviceProperties(gpu.physical,&limits);
  for(std::uint32_t image=0;image<kSpriteClasses;++image) {
    if(!layers[image]){atlas->images[image]=texel;continue;}
    if(layers[image]>limits.limits.maxImageArrayLayers) {
      diagnostic="Sprite artwork has more frames of one size than this GPU's "+
          std::to_string(limits.limits.maxImageArrayLayers)+" image layers; use fewer frames.";return nullptr;
    }
    auto target=std::make_shared<SpriteImage>();
    if(!target->allocate(gpu,kMinimumEdge<<image,layers[image],budget)) {
      diagnostic="Sprite atlas needs memory the render budget cannot provide; use fewer frames or a smaller Size.";
      return nullptr;
    }
    atlas->images[image]=std::move(target);
  }
  // Rasterize every frame at every level, then copy them all after one flush.
  std::vector<sk_sp<SkSurface>> surfaces;std::vector<GrBackendTexture> textures;
  core::CanvasProjection projection;projection.scale=1;projection.device_scale=1;
  SceneDrawOverrides overrides;overrides.same_frame=true;
  for(const auto& entry:wanted) {
    const auto& sprite=*entry.sprite;
    const auto across=columns(sprite.frames.size()),down=std::uint32_t((sprite.frames.size()+across-1)/across);
    const int width=int(across*(entry.edge+entry.edge/2)),height=int(down*entry.edge);
    auto surface=SkSurfaces::RenderTarget(&context,skgpu::Budgeted::kNo,working_info(width,height),0,kTopLeft_GrSurfaceOrigin,nullptr);
    if(!surface){diagnostic="Sprite atlas surface allocation failed.";return nullptr;}
    auto& canvas=*surface->getCanvas();canvas.clear(SK_ColorTRANSPARENT);
    for(std::size_t f=0;f<sprite.frames.size();++f)
      for(std::uint32_t level=0;level<level_count(entry.edge);++level) {
        const auto rect=level_rect(entry.edge,std::uint32_t(f%across),std::uint32_t(f/across),level);
        const auto scale=float(double(rect.width())/sprite.bounds.width);
        canvas.save();canvas.clipIRect(rect);canvas.translate(float(rect.x()),float(rect.y()));canvas.scale(scale,scale);
        canvas.translate(-float(sprite.bounds.x),-float(sprite.bounds.y));
        (void)draw_evaluated_scene(canvas,*sprite.frames[f],std::uint32_t(width),std::uint32_t(height),{},width,height,1,
            nullptr,nullptr,nullptr,false,&projection,&overrides);
        canvas.restore();
      }
    textures.push_back(SkSurfaces::GetBackendTexture(surface.get(),SkSurfaces::BackendHandleAccess::kFlushRead));
    surfaces.push_back(std::move(surface));
  }
  context.flushAndSubmit();
  std::vector<GrVkImageInfo> images(textures.size());
  for(std::size_t k=0;k<textures.size();++k)
    if(!GrBackendTextures::GetVkImageInfo(textures[k],&images[k]) || images[k].fFormat!=VK_FORMAT_R16G16B16A16_SFLOAT ||
        !(images[k].fImageUsageFlags&VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) {
      diagnostic="Sprite atlas surfaces cannot be copied on this GPU.";return nullptr;
    }
  vkCmdUpdateBuffer(command,atlas->header.buffer,0,header.size()*sizeof(std::uint32_t),header.data());
  for(std::uint32_t image=0;image<kSpriteClasses;++image)
    if(layers[image])image_barrier(command,atlas->images[image]->image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0,VK_ACCESS_TRANSFER_WRITE_BIT,level_count(kMinimumEdge<<image),layers[image]);
  for(std::size_t k=0;k<wanted.size();++k) {
    const auto& entry=wanted[k];const auto across=columns(entry.sprite->frames.size());
    const auto* slot=header.data()+kHeaderWords+kSlotWords*k;
    std::vector<VkImageCopy> regions;
    for(std::size_t f=0;f<entry.sprite->frames.size();++f)
      for(std::uint32_t level=0;level<level_count(entry.edge);++level) {
        const auto rect=level_rect(entry.edge,std::uint32_t(f%across),std::uint32_t(f/across),level);
        VkImageCopy region{};region.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.srcOffset={rect.x(),rect.y(),0};
        region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,level,slot[6]+std::uint32_t(f),1};
        region.extent={std::uint32_t(rect.width()),std::uint32_t(rect.height()),1};
        regions.push_back(region);
      }
    image_barrier(command,images[k].fImage,images[k].fImageLayout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    vkCmdCopyImage(command,images[k].fImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,atlas->images[slot[0]]->image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,std::uint32_t(regions.size()),regions.data());
    image_barrier(command,images[k].fImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_SHADER_READ_BIT);
    GrBackendTextures::SetVkImageLayout(&textures[k],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
  for(std::uint32_t image=0;image<kSpriteClasses;++image)
    if(layers[image])image_barrier(command,atlas->images[image]->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,
        level_count(kMinimumEdge<<image),layers[image]);
  read_barrier();
  pinned.insert(pinned.end(),surfaces.begin(),surfaces.end());
  pending_=atlas;pending_entries_=std::move(wanted);
  return atlas;
}

void SpriteAtlases::submitted(const std::shared_ptr<SpriteAtlas>& atlas) {
  if(!pending_ || atlas!=pending_)return;
  atlas_=std::move(pending_);entries_=std::move(pending_entries_);pending_entries_.clear();
}
} // namespace vecto::renderer::particles3d
