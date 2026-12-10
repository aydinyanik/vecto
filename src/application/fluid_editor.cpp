#include "vecto/core/editor_core.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/fluid_intent.hpp"
namespace vecto::core {
ActionResult PhysicsCommands::add_fluids() { return add_fluid_tags(FluidMaterial::liquid); }
ActionResult PhysicsCommands::add_granular() { return add_fluid_tags(FluidMaterial::granular); }
ActionResult PhysicsCommands::add_fluid_tags(FluidMaterial material) {
  const std::string name(fluid_material_label(material));
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered) {
    const auto& document=editor_.session_.document;
    if(document.effective_lock(id,LockScope::full_branch)||document.effective_lock(id,LockScope::transform)||
        !document.physics.fluid_owner_kind(id)||document.physics.rigid_body(id)||document.physics.rope(id))continue;
    if(const auto* existing=candidate.physics.fluid(id)) {
      if(existing->material!=material)continue; // a tagged object keeps its material
    } else {
      const auto* board=candidate.owning_artboard(id);
      for(const auto& other:candidate.physics.fluids())if(other.material==material&&other.enabled&&candidate.owning_artboard(other.owner)==board)
        return {false,"Use one "+name+" tag per artboard; group the sources and tag their Group"};
      auto fluid=default_fluid_intent(material);fluid.owner=id;
      if(!candidate.physics.set_fluid(fluid))return {false,"Cannot add "+name};
    }
    ++count;
  }
  if(!count)return {false,"Select an unlocked Point Cloud, Point Generator, shape, particle system, or Group of sources"};
  if(candidate==editor_.session_.document)return {true,"Selected objects already have "+name};
  return editor_.structural_action("Add "+name,[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult PhysicsCommands::remove_fluids() {
  return editor_.structural_action("Remove FLIP Fluid",[&]{bool changed=false;
    for(const auto& id:editor_.session_.selection.ordered)if(!editor_.session_.document.effective_lock(id,LockScope::full_branch)&&!editor_.session_.document.effective_lock(id,LockScope::transform))
      changed=editor_.session_.document.physics.remove_fluid(id)||changed;
    return changed;});
}
} // namespace vecto::core
