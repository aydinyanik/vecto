#include "vecto/core/editor_core.hpp"
#include "vecto/core/creation_commands.hpp"

namespace vecto::core {
ActionResult CreationCommands::create_point_generator(CreationMode mode) {
  return create_node(NodeKind::point_generator, mode);
}
ActionResult CreationCommands::create_editable_point_cloud(const Uuid& id) {
  if (editor_.session_.transaction || !editor_.session_.document_open) return {false,"Finish the active edit before creating an editable copy"};
  const auto* source=editor_.session_.document.find_point_generator(id);
  const auto* board=editor_.session_.document.owning_artboard(id);
  if(!source || !board)return {false,"Select a Point Generator"};
  editor_.evaluate();
  const auto found=editor_.evaluation_.evaluator().scene().point_sources.find(id);
  if(found==editor_.evaluation_.evaluator().scene().point_sources.end() || found->second->warning)
    return {false,"Point Generator has no valid evaluated output"};
  if(found->second->points.size()>kMaximumPointCloudPoints)
    return {false,"Reduce the population to 100000 points before creating an editable copy"};
  const auto before=editor_.snapshot();Document candidate=editor_.session_.document;
  const auto* siblings=source->parent?editor_.session_.document.children_of(*source->parent):&board->children;
  const auto position=std::ranges::find(*siblings,id);
  const auto created=candidate.create_point_cloud({board->id,source->parent,
      static_cast<std::size_t>(position-siblings->begin())+1},source->transform);
  const auto* cloud=candidate.find_point_cloud(created);
  if(!cloud)return {false,"Editable copy could not be created"};
  auto copy=*cloud;copy.name=source->name+" Editable";
  copy.display_color=source->display_color;copy.display_size=source->display_size;
  copy.opacity=source->opacity;copy.show_orientation=source->show_orientation;copy.points=found->second->points;
  for(auto& point:copy.points)point.id=make_uuid_v7();
  if(!candidate.replace_point_cloud(created,std::move(copy)))return {false,"Editable copy is invalid"};
  editor_.session_.document=std::move(candidate);editor_.session_.selection.ordered={created};editor_.session_.selection.primary=created;editor_.session_.selection.range_anchor=created;
  editor_.evaluate();editor_.push_history("Create Editable Point Cloud",before);return {true,{}};
}
}
