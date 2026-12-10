#include "external_bridge.hpp"
#include "vecto_paint.hpp"
#include "renderer/linux/solid_vulkan_interop.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include <cstdlib>
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/core/SkPaint.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include <array>
#include <algorithm>
#include <atomic>
#include <thread>
#include <cstring>
#include <cstdio>
namespace vecto::gltf_probe {
using namespace bluevk;
namespace {
constexpr auto usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;
void ownership(VkCommandBuffer command, VkImage image, uint32_t from, uint32_t to, bool acquire) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask=acquire ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask=acquire ? VK_ACCESS_TRANSFER_WRITE_BIT : 0;
    b.oldLayout=b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex=from; b.dstQueueFamilyIndex=to; b.image=image;
    b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
}
}
struct ExternalBridge::State {
    std::shared_ptr<renderer::linux_platform::SharedVulkanContext> context;
    std::unique_ptr<renderer::linux_platform::SolidPresentRing> ring;
    struct Slot { Image image; VkSemaphore ready{}, released{}; std::atomic<bool> pending{}; bool discard{}; uint64_t epoch{}; };
    std::array<Slot,3> slots;
    VkDevice device{};
    uint32_t family{};
    bool imports_destroyed{}, defer_retirement{};
    VkExtent2D extent{};
    uint64_t accepted{}, consumed{};
    const std::thread::id owner=std::this_thread::get_id();
    sk_sp<SkSurface> retained, composition;
    std::unique_ptr<VectoPaint> paint;
    void draw() {
        SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
        composition->getCanvas()->drawImage(retained->makeImageSnapshot(),0,0,SkSamplingOptions(),&copy);
        paint->draw(*composition->getCanvas(),context->context.get(),extent.width);
        context->context->flush();
        require(context->context->submit(GrSyncCpu::kNo),"Submit production canvas composition");
    }
};
ExternalBridge::ExternalBridge(VkExtent2D extent,const std::function<std::shared_ptr<void>(VkDeviceSize)>& reserve)
    : state_(std::make_unique<State>()) {
    auto& s=*state_; s.extent=extent;
    std::string error;
    s.context=renderer::linux_platform::shared_canvas_context(error);
    require(bool(s.context),error.c_str());
    s.ring=renderer::linux_platform::SolidPresentRing::create(extent.width,extent.height,error,reserve);
    require(bool(s.ring),error.c_str());
    auto info=SkImageInfo::Make(int(extent.width),int(extent.height),kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr);
    s.retained=SkSurfaces::RenderTarget(s.context->context.get(),skgpu::Budgeted::kYes,info);
    s.composition=SkSurfaces::RenderTarget(s.context->context.get(),skgpu::Budgeted::kYes,info);
    require(s.retained && s.composition,"Production canvas F16 surfaces unavailable");
    s.paint=std::make_unique<VectoPaint>(std::getenv("VECTO_GLTF_PROBE_SCENE")!=nullptr);
}
ExternalBridge::~ExternalBridge() = default;
void ExternalBridge::import(VkPhysicalDevice physical,VkDevice device,uint32_t family) {
    auto& s=*state_; s.device=device; s.family=family;
    require(device!=s.context->device,"External probe requires distinct logical devices");
    VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2}; props.pNext=&id;
    vkGetPhysicalDeviceProperties2(physical,&props);
    VkPhysicalDeviceIDProperties host{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES}; props.pNext=&host;
    vkGetPhysicalDeviceProperties2(s.context->physical,&props);
    require(!std::memcmp(id.deviceUUID,host.deviceUUID,VK_UUID_SIZE) && !std::memcmp(id.driverUUID,host.driverUUID,VK_UUID_SIZE),"External device/driver UUID mismatch");
    VkPhysicalDeviceExternalImageFormatInfo external{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    external.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkPhysicalDeviceImageFormatInfo2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2};
    query.pNext=&external; query.format=VK_FORMAT_R16G16B16A16_SFLOAT; query.type=VK_IMAGE_TYPE_2D;
    query.tiling=VK_IMAGE_TILING_OPTIMAL; query.usage=usage;
    VkExternalImageFormatProperties properties{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 formats{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2}; formats.pNext=&properties;
    checked(vkGetPhysicalDeviceImageFormatProperties2(physical,&query,&formats),"Query external F16 compatibility");
    const auto features=properties.externalMemoryProperties.externalMemoryFeatures;
    require((features&(VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT|VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT))==(VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT|VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT),"External F16 not importable/exportable");
    VkPhysicalDeviceExternalSemaphoreInfo sem_query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
    sem_query.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
    VkExternalSemaphoreProperties sem_props{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
    vkGetPhysicalDeviceExternalSemaphoreProperties(physical,&sem_query,&sem_props);
    require((sem_props.externalSemaphoreFeatures&3)==3,"External semaphore not importable/exportable");
    const auto import_sem=reinterpret_cast<PFN_vkImportSemaphoreFdKHR>(vkGetDeviceProcAddr(device,"vkImportSemaphoreFdKHR"));
    require(import_sem,"Semaphore FD import entry point unavailable");
    for (unsigned n=0;n<3;++n) {
        auto exported=s.ring->export_slot(n); require(bool(exported),"Export production ring slot");
        auto& slot=s.slots[n];
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image.pNext=&ext; image.imageType=VK_IMAGE_TYPE_2D; image.format=query.format;
        image.extent={s.extent.width,s.extent.height,1}; image.mipLevels=image.arrayLayers=1;
        image.samples=VK_SAMPLE_COUNT_1_BIT; image.tiling=query.tiling; image.usage=usage;
        checked(vkCreateImage(device,&image,nullptr,&slot.image.image),"Create imported F16 image");
        VkMemoryRequirements requirements{}; vkGetImageMemoryRequirements(device,slot.image.image,&requirements);
        require(requirements.size==exported->image.bytes,"External allocation size mismatch");
        VkPhysicalDeviceMemoryProperties memory{}; vkGetPhysicalDeviceMemoryProperties(physical,&memory);
        uint32_t type=~0u;
        // Same UUID and exact create info: reproduce the production exporter's first local type.
        for (uint32_t i=0;i<memory.memoryTypeCount && type==~0u;++i)
            if ((requirements.memoryTypeBits&(1u<<i)) && (memory.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) type=i;
        require(type!=~0u,"External local memory unavailable");
        VkImportMemoryFdInfoKHR fd{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
        fd.handleType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT; fd.fd=exported->image.memory_fd;
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        dedicated.pNext=&fd; dedicated.image=slot.image.image;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.pNext=&dedicated; allocation.allocationSize=requirements.size; allocation.memoryTypeIndex=type;
        checked(vkAllocateMemory(device,&allocation,nullptr,&slot.image.memory),"Import production F16 memory");
        checked(vkBindImageMemory(device,slot.image.image,slot.image.memory,0),"Bind imported F16 memory");
        slot.image.reservation=exported->image.allocation;
        for (auto pair:{std::pair{&slot.ready,exported->ready_fd},std::pair{&slot.released,exported->released_fd}}) {
            VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            checked(vkCreateSemaphore(device,&create,nullptr,pair.first),"Create imported semaphore");
            VkImportSemaphoreFdInfoKHR sem{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
            sem.semaphore=*pair.first; sem.handleType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT; sem.fd=pair.second;
            checked(import_sem(device,&sem),"Import permanent binary semaphore");
        }
    }
    std::printf("External bridge: matching device/driver UUID, distinct VkDevices, F16 and semaphore FD compatibility verified; production canvas queue untouched by producer\n");
}
void ExternalBridge::record(VkCommandBuffer command,VkImage source,unsigned n) {
    auto& s=*state_; auto image=s.slots[n].image.image;
    ownership(command,image,VK_QUEUE_FAMILY_EXTERNAL,s.family,true);
    VkImageCopy copy{}; copy.srcSubresource=copy.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    copy.extent={s.extent.width,s.extent.height,1};
    vkCmdCopyImage(command,source,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,image,VK_IMAGE_LAYOUT_GENERAL,1,&copy);
    ownership(command,image,s.family,VK_QUEUE_FAMILY_EXTERNAL,false);
}
VkSemaphore ExternalBridge::released(unsigned n) const { return state_->slots[n].released; }
VkSemaphore ExternalBridge::ready(unsigned n) const { return state_->slots[n].ready; }
void ExternalBridge::publish(unsigned n,bool discard,uint64_t epoch) {
    auto& slot=state_->slots[n]; require(!slot.pending.load(),"External slot publication overlap");
    slot.discard=discard; slot.epoch=epoch; slot.pending.store(true);
}
bool ExternalBridge::pending(unsigned n) const { return state_->slots[n].pending.load(); }
void ExternalBridge::defer_to_retirement() { state_->defer_retirement=true; }
void ExternalBridge::consume(uint64_t epoch) {
    auto& s=*state_;
    require(s.owner==std::this_thread::get_id(),"Production Ganesh consumed outside UI owner");
    if (s.defer_retirement) return;
    for (unsigned n=0;n<3;++n) {
        auto& slot=s.slots[n]; if (!slot.pending) continue;
        require(s.ring->wait_ready(n),"Wait external producer readiness");
        if (!slot.discard && slot.epoch==epoch) {
            SkPaint copy; copy.setBlendMode(SkBlendMode::kSrc);
            s.retained->getCanvas()->drawImage(s.ring->image(n),0,0,SkSamplingOptions(),&copy);
            s.draw(); s.accepted=epoch;
        }
        require(s.ring->release(n),"Release external slot after composition");
        s.consumed=std::max(s.consumed,slot.epoch); slot.pending=false;
    }
}
void ExternalBridge::destroy_imports() {
    auto& s=*state_;
    for (auto& slot:s.slots) {
        require(!slot.pending || s.defer_retirement,"External frame not consumed before destruction");
        vkDestroySemaphore(s.device,slot.ready,nullptr); vkDestroySemaphore(s.device,slot.released,nullptr);
        destroy_image(s.device,slot.image);
    }
    s.imports_destroyed=true;
}
bool ExternalBridge::imports_destroyed() const { return state_->imports_destroyed; }
void ExternalBridge::retire(bool wait) {
    auto& s=*state_; require(s.imports_destroyed,"Retire exporter before importer completion"); s.paint.reset(); s.composition.reset(); s.retained.reset();
    std::vector<unsigned> written;
    for (unsigned n=0;n<3;++n) if (s.slots[n].pending) written.push_back(n);
    require(!s.defer_retirement || written.size()==1,"Unconsumed retirement fixture did not publish exactly one frame");
    s.ring->retire(written); s.ring.reset();
    s.context->context->flushAndSubmit(wait ? GrSyncCpu::kYes : GrSyncCpu::kNo);
    std::printf("External bridge retired: imported handles destroyed, production finished callback %s, unconsumed_ready_waits=%zu\n",wait ? "drained" : "queued",written.size());
}
sk_sp<SkImage> ExternalBridge::composed_image(bool edit) {
    auto& s=*state_; require(s.owner==std::this_thread::get_id(),"Native composition outside UI owner");
    if (!s.accepted) return {};
    if (edit) s.paint->edit();
    s.draw(); return s.composition->makeImageSnapshot();
}
uint64_t ExternalBridge::accepted_request() const { return state_->accepted; }
uint64_t ExternalBridge::consumed_request() const { return state_->consumed; }
void ExternalBridge::verify_paint_cache() const { state_->paint->verify_cache(); }
std::vector<uint16_t> ExternalBridge::capture() {
    auto& s=*state_; std::vector<uint16_t> result(size_t(s.extent.width)*s.extent.height*4);
    const auto info=SkImageInfo::Make(int(s.extent.width),int(s.extent.height),kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr);
    require(s.composition->readPixels(info,result.data(),size_t(s.extent.width)*8,0,0),"Offline external composition capture");
    return result;
}
void ExternalBridge::verify_cached_paint() {
    auto& s=*state_; const auto before=capture(); s.paint->edit(); s.draw(); const auto after=capture();
    require(before!=after,"External cached paint edit had no effect");
    for (unsigned n=0;n<120;++n) s.draw();
    require(after==capture(),"External retained redraw changed pixels"); s.paint->verify_cache();
    std::printf("Cached Vecto paint verified: external production canvas, one tile edit and 120 retained redraws\n");
}
}
