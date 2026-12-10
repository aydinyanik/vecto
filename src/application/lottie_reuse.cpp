#include "lottie_reuse.hpp"
#include "../evaluation/coherent_path_fit.hpp"
#include "../evaluation/dependency_index.hpp"
#include "../evaluation/sampled_appearance_invalidation.hpp"

namespace vecto::application {
std::size_t LottieReuse::bytes() const noexcept {
  std::size_t total{};
  for(const auto& [id,branch]:branches) {
    total+=id.size();for(const auto& member:branch.members)total+=member.size();
  }
  for(const auto& [owner,fits]:deformations)for(const auto& fit:fits)
    total+=fit.shape.json.size()+(fit.path?fit.path->elements.size()*sizeof(core::PathElement):0);
  for(const auto& [owner,list]:rasters)for(const auto& raster:list)
    if(raster.pixels)total+=raster.pixels->rgba.size()*sizeof(raster.pixels->rgba[0]);
  for(const auto& [owner,fit]:topology) {
    total+=fit.reason.size();for(const auto& span:fit.spans)total+=span.shape.json.size();
  }
  total+=occurrence_frames.size()*sizeof(double)+occurrence_limits.size()/8;
  for(const auto& [host,list]:occurrences)for(const auto& occurrence:list)
    total+=sizeof(occurrence)+occurrence.matrices.size()*sizeof(core::AffineTransform)+
        occurrence.coverage.size()*sizeof(double)+occurrence.present.size();
  for(const auto& [key,fit]:gradient_events)total+=key.size()+fit.events.size()*sizeof(fit.events[0]);
  return total;
}
std::size_t lottie_reuse_bytes(const LottieReuse& reuse) noexcept {return reuse.bytes();}
} // namespace vecto::application

namespace vecto::application::lottie_detail {
namespace {
// Couplings the dependency index does not describe; any of them converts every branch.
std::string coupled(const Document& document) {
  if(!document.physics.fluids().empty() || !document.physics.rigid_bodies().empty() || !document.physics.ropes().empty())
    return "Physics simulations couple their participants across branches; every branch was converted.";
  if(!document.object_constraints.all().empty())
    return "Constraint tags couple their targets across branches; every branch was converted.";
  if(!document.masks.all().empty())return "Mask objects couple the artwork they mask; every branch was converted.";
  if(document.has_node_graphs() || appearance_reads_other_nodes(document) ||
      std::ranges::any_of(document.effectors(),[](const auto& effector){return effector.kind==EffectorKind::sampler;}) ||
      std::ranges::any_of(document.generate_modifiers(),[](const auto& generate){return generate.kind==GenerateModifierKind::halftone;}))
    return "Appearance sampled from other objects couples branches; every branch was converted.";
  return {};
}
} // namespace
std::string Planner::branch_of(const Uuid& id) const {
  std::optional<Uuid> top;
  for(auto node=std::optional{id};node;node=document.parent_of(*node))top=node;
  return top?top->text():std::string{};
}
ReusePlan plan_lottie_reuse(const OutputSnapshot& snapshot,const LottieReuse::Settings& settings,const LottieReuse* previous,
    const std::map<std::string,int>& density,const std::set<std::string>& excluded) {
  ReusePlan plan;plan.record=std::make_shared<LottieReuse>();
  auto& record=*plan.record;record.settings=settings;record.revision=snapshot.source_revision;
  const auto& document=snapshot.document;
  const auto* board=document.find_artboard(snapshot.artboard);
  if(!board)return plan;
  for(const auto& child:board->children) {
    auto& branch=record.branches[child.text()];
    const auto visit=[&](auto&& self,const Uuid& id)->void {
      branch.members.push_back(id.text());
      if(const auto found=density.find(id.text());found!=density.end())branch.density.insert(*found);
      if(excluded.contains(id.text()))branch.excluded.push_back(id.text());
      if(const auto* children=document.children_of(id))for(const auto& next:*children)self(self,next);
    };
    visit(visit,child);std::ranges::sort(branch.members);std::ranges::sort(branch.excluded);
  }
  if(!previous)return plan;
  if(!(previous->settings==settings)) {plan.note="Output settings differ from the previous analysis; every branch was converted.";return plan;}
  // Changed nodes, plus every node that consumes one through the evaluator's dependency
  // edges (a consumer re-evaluates when its target, an ancestor or a descendant changes).
  const auto changes=document.changes_since(previous->revision);
  if(!changes || changes->unattributed) {
    plan.note="The change history since the previous analysis is incomplete or names no objects; every branch was converted.";return plan;
  }
  if(auto note=coupled(document);!note.empty()) {plan.note=std::move(note);return plan;}
  NodeSet affected(changes->nodes);
  for(const auto& id:affected)if(!document.object_of(id) && !document.find_artboard(id)) {
    plan.note="A deleted source or a shared resource changed; every branch was converted.";return plan;
  }
  DependencyIndex index;index.sync(document);index.propagate(document,affected,[](const Uuid&){});
  if(affected.contains(snapshot.artboard)) {plan.note="The artboard changed; every branch was converted.";return plan;}
  for(const auto& [id,branch]:record.branches) {
    const auto old=previous->branches.find(id);
    if(old==previous->branches.end() || !(old->second==branch) ||
        std::ranges::any_of(branch.members,[&](const std::string& member){return affected.contains(Uuid{member});}))continue;
    plan.unchanged.insert(id);
  }
  return plan;
}
const LottieReuse::Deformed* reusable_deformation(const Planner& plan,const DrawItem& item,const std::vector<Uuid>& chain,
    std::size_t ordinal,std::uint64_t geometry_samples,std::uint64_t probe_samples) {
  if(!plan.previous || !item.path || !plan.unchanged.contains(plan.branch_of(item.owner)))return nullptr;
  const auto found=plan.previous->deformations.find(item.owner.text());
  if(found==plan.previous->deformations.end() || ordinal>=found->second.size())return nullptr;
  const auto& fit=found->second[ordinal];
  if(fit.chain!=chain || !(fit.world==item.world_matrix) || !(*fit.source==*item.path))return nullptr;
  // A replay that would cross a shared budget refits, failing exactly where a full run fails.
  if(geometry_samples+fit.geometry_samples>core::kCoherentFitGeometryLimit ||
      probe_samples+fit.probe_samples>core::kCoherentFitProbeLimit)return nullptr;
  return &fit;
}
const LottieReuse::Topology* reusable_topology(const Planner& plan,const DrawItem& item,const AffineTransform& world) {
  if(!plan.previous || !item.path || !plan.unchanged.contains(plan.branch_of(item.owner)))return nullptr;
  const auto found=plan.previous->topology.find(item.owner.text());
  if(found==plan.previous->topology.end() || !(found->second.world==world) || !(*found->second.source==*item.path))return nullptr;
  return &found->second;
}
const LottieReuse::Raster* reusable_raster(const Planner& plan,const AppearanceImage& image,const Rect& rect,int density,std::size_t ordinal) {
  if(!plan.previous || !plan.unchanged.contains(plan.branch_of(image.owner)))return nullptr;
  const auto found=plan.previous->rasters.find(image.owner.text());
  if(found==plan.previous->rasters.end() || ordinal>=found->second.size())return nullptr;
  const auto& raster=found->second[ordinal];
  return raster.pixels && raster.rect==rect && raster.density==density && raster.items==image.end-image.begin?&raster:nullptr;
}
} // namespace vecto::application::lottie_detail
