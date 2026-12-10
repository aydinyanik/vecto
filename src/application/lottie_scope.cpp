#include "lottie_internal.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "output_capture.hpp"
#include <stdexcept>

namespace vecto::application::lottie_detail {
bool in_subtree(const Document& document,const Uuid& node,const Uuid& root) {
  if(const auto* board=document.owning_artboard(node);board && board->id==root)return true;
  for(auto id=std::optional{node};id;id=document.parent_of(*id))if(*id==root)return true;
  return false;
}
bool excluded_by(const Document& document,const std::set<std::string>& excluded,const Uuid& id) {
  if(excluded.empty())return false;
  for(auto node=std::optional{id};node;node=document.parent_of(*node))if(excluded.contains(node->text()))return true;
  return false;
}
bool Planner::excluded_output(const Uuid& id) const {return excluded_by(document,excluded,id);}
void keep_lottie_items(EvaluatedScene& scene,const std::function<bool(const DrawItem&)>& keep,std::stop_token stop) {
  std::vector<std::size_t> offsets(scene.items.size()+1);std::vector<bool> kept(scene.items.size());
  for(std::size_t i=0;i<scene.items.size();++i) {check(stop);kept[i]=keep(scene.items[i]);offsets[i+1]=offsets[i]+kept[i];}
  if(offsets.back()==scene.items.size())return;
  std::size_t index{};std::erase_if(scene.items.edit(),[&](const auto&){return !kept[index++];});
  for(auto& scope:scene.paint_scopes) {scope.begin=offsets.at(scope.begin);scope.end=offsets.at(scope.end);}
  std::erase_if(scene.paint_scopes,[](const auto& scope){return scope.begin==scope.end;});
}
void isolate_lottie_scene(Planner& plan,EvaluatedScene& scene) {
  const bool scoped=plan.result.root!=plan.result.artboard;
  if(!scoped && plan.excluded.empty())return;
  // Dependencies remain in the evaluator's private document. Only the selected and
  // included contribution is emitted; ancestors still supply transforms and composition.
  keep_lottie_items(scene,[&](const DrawItem& item) {
    return (!scoped || in_subtree(plan.document,item.owner,plan.result.root)) && !plan.excluded_output(item.owner);
  },plan.stop);
  if(!scoped)return;
  scene.artboard_color={0.,0.,0.,0.};
  for(auto& board:scene.artboards)board.color=scene.artboard_color;
  if(scene.items.empty())throw std::runtime_error("Empty selection scope: this root has no visible vector contribution in the playback range.");
}
void describe_exclusions(Planner& plan) {
  for(auto& row:plan.result.rows) {
    if(row.tag || row.id!=row.source.text() || !plan.excluded_output(row.source))continue;
    row.excluded=true;std::string owner;
    for(auto node=std::optional{row.source};node;node=plan.document.parent_of(*node))
      if(plan.excluded.contains(node->text())) {owner=*node==row.source?std::string{}:std::string(plan.document.name_of(*node));break;}
    const auto note=owner.empty()?std::string("Excluded from output by the recipe; generators, masks and references that consume it still read it."):
        "Excluded from output with ‘"+owner+"’; consumers still read it.";
    if(row.status==LottieStatus::not_in_output)row.reason=note;
    else if(row.reason.find(note)==std::string::npos)row.reason+=(row.reason.empty()?"":"\n")+note+" It still needs conversion because a consumer reads it.";
  }
}
} // namespace vecto::application::lottie_detail

namespace vecto::application {
namespace {
// A captured Lottie scope; the recipe-dependent fields keep their defaults.
LottieSnapshot scope_snapshot(OutputSnapshot output,core::Uuid root) {
  return {.output=std::move(output),.root=root,.rasterizer={},.appearance_probe={},
      .raster_density={},.excluded={},.previous={}};
}
}  // namespace
LottieSnapshot capture_lottie(const core::EditorServices& editor,core::Uuid root) {
  using namespace lottie_detail;
  if(!editor.session.document_open())throw std::runtime_error("Open a document before previewing Lottie.");
  if(editor.session.transaction_active() || editor.session.text_edit())throw std::runtime_error("Finish or cancel the active edit before previewing Lottie.");
  const auto& document=editor.session.document();
  if(document.find_artboard(root))return scope_snapshot(capture_replay_output(editor,root,RasterExportPreset{}),root);
  const auto* board=document.owning_artboard(root);
  if(!board || !document.object_of(root))throw std::runtime_error("Select an artboard or an editable object to preview in Skottie.");
  for(auto parent=document.parent_of(root);parent && *parent!=board->id;parent=document.parent_of(*parent))
    if(!document.find_group(*parent))throw std::runtime_error("Cannot isolate a child of a consuming hierarchy processor. Select the generator or modifier output instead.");
  // Final modifier output can depend on reference paths, Fields, node graphs or
  // simulation participants outside the selected hierarchy. Keep the captured
  // artboard dependencies; isolate only the emitted contribution, not its inputs.
  const auto contains=[&](const auto& values) {return std::ranges::any_of(values,[&](const auto& value){return in_subtree(document,value.id,root);});};
  if(contains(document.bends()) || contains(document.generate_modifiers()) || contains(document.booleans()) || contains(document.blends()) ||
      !document.physics.fluids().empty() || !document.physics.rigid_bodies().empty() || !document.physics.ropes().empty())
    return scope_snapshot(capture_replay_output(editor,board->id,RasterExportPreset{}),root);
  OutputSnapshot output;
  output.document=document;
  output.artboard=board->id;
  output.source_revision=document.mutation_revision();
  output.frame=editor.timeline.current_frame();
  output.size=output_size(board->width,board->height,1);
  LottieCandidate candidate;candidate.artboard=board->id;candidate.root=root;
  Planner plan{document,candidate,{}};
  prepare_visibility(plan,output);plan.scan();
  // Discard the visibility bind pose; analysis prepares it again in the worker.
  output.document=document;
  std::vector<Uuid> omitted;
  const auto prune=[&](auto&& self,const Uuid& id)->void {
    if(!plan.dependencies.contains(id.text())) {omitted.push_back(id);return;}
    if(const auto* children=document.children_of(id))for(const auto& child:*children)self(self,child);
  };
  for(const auto& other:document.artboards()) {
    if(other.id!=board->id) {
      if(plan.dependencies.contains(other.id.text()))
        throw std::runtime_error("This selection depends on another artboard; cross-artboard Lottie scope mapping is not qualified.");
      if(!output.document.erase_artboard(other.id))throw std::runtime_error("Unable to isolate the Lottie scope artboard.");
    } else for(const auto& child:other.children)prune(prune,child);
  }
  if(!omitted.empty() && !output.document.erase_nodes(omitted))throw std::runtime_error("Unable to isolate the Lottie dependency scope.");
  pin_output_resources(editor,output);
  return scope_snapshot(std::move(output),std::move(root));
}
} // namespace vecto::application
