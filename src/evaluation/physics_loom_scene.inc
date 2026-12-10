void RectangleEvaluator::apply_loom_rope_scene(const GenerateModifierIntent& loom,std::vector<DrawItem>& items,bool visible) {
  std::vector<DrawItem> output;
  for(const auto& rest:physics_loom_rest_)if(rest.source==loom.id&&rest.loom_strand) {
    const auto key=loom.id.text()+"/loom/"+std::to_string(*rest.loom_strand);
    const auto path=physics_deformed_paths_.find(key);if(path==physics_deformed_paths_.end())continue;
    // Topology is the simulation-start topology; compatible current strands still
    // supply sampled paint. A mode/ID change cannot drop a simulated strand.
    const auto current=std::ranges::find(items,rest.loom_strand,&DrawItem::loom_strand);
    auto item=current==items.end()?rest:*current;
    auto geometry=std::make_shared<CanonicalPath>(*path->second);
    if(loom.selection_outputs.first_and_last&&!geometry->elements.empty()) {
      geometry->selections.push_back({{loom.id,"generated/first_and_last"},0,1});
      geometry->selections.push_back({{loom.id,"generated/first_and_last"},geometry->elements.size()-1,geometry->elements.size()});
    }
    if(loom.selection_outputs.all_points)select_path(*geometry,loom.id,"generated/all_points");
    item.path=std::move(geometry);item.local_bounds=item.path->bounds;
    item.world_matrix=rest.world_matrix;item.transform=rest.transform;item.paint_visible=visible;
    item.transformed_bounds=transformed_bounds(item.local_bounds,item.world_matrix);
    item.visual_bounds=padded(item.transformed_bounds,1.0);update_appearance_visual_bounds(item);
    output.push_back(std::move(item));
  }
  if(!output.empty())items=std::move(output);
}
