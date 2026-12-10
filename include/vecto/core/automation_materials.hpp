#pragma once
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/image_intent.hpp"
namespace vecto::core {
struct EditorServices;
struct MaterialEditRequest final {
  std::string kind,name;
  std::vector<Uuid> targets;
  Uuid material;
  std::optional<SurfaceSlot> slot;
  std::uint32_t output_size{};  // kind "output_size": Material objects' Output Size (MAT-013)
  std::uint32_t preview_size{};  // kind "preview_size": their Preview Size (0: the Output Size)
};
struct MaterialEditReceipt final {
  AutomationState state;
  std::optional<LifecycleRefusal> refusal;
  Uuid created;
  bool history_recorded{};
};
MaterialEditReceipt edit_materials(EditorServices&,const AutomationState&,const MaterialEditRequest&);
struct MaterialDescribeResult final {
  AutomationState state;
  std::optional<LifecycleRefusal> refusal;
  std::vector<SurfaceMaterial> materials;
  std::vector<SurfaceMaterialTag> tags;
  bool truncated{};
};
}
