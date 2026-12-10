// Initial geometry is cached independently of sampled paint and simulation poses.
void RectangleEvaluator::prepare_clone_rest(const Document& document) {
  physics_clone_rest_.clear();
  physics_loom_rest_.clear();
  const bool has_clones=std::ranges::any_of(document.physics.rigid_bodies(),[&](const auto& tag){
    const auto* g=document.find_generate_modifier(tag.owner);
    return g&&g->kind==GenerateModifierKind::cloner&&(tag.enabled||document.physics.physics_bake(tag.owner));
  });
  const bool has_looms=std::ranges::any_of(document.physics.ropes(),[&](const auto& r){return loom_rope_source(document,r.owner);});
  if(!has_clones&&!has_looms)return;
  const auto source=document.physics.physics_source_document();std::size_t bytes{};
  RectangleEvaluator geometry;
  for(const auto& world:document.physics.physics_worlds()) {
    auto start=sampled_document_at_frame(source,world.start_frame,0,{},true).scratch();
    prepare_loom_rope_sources(start,world.artboard);
    for(const auto& generator:source.generate_modifiers())if(generator.kind==GenerateModifierKind::cloner) {
      auto copy=*start.find_generate_modifier(generator.id);copy.cloner_viewport_display=ClonerViewportDisplay::full;
      (void)start.replace_generate_modifier(copy.id,copy);
    }
    const auto evaluated=geometry.evaluate(start,world.artboard,context_);if(!evaluated.scene)continue;
    for(const auto& item:evaluated.scene->items)if(item.artboard_owner==world.artboard&&
        (physical_clone_occurrence(start,item)||(item.loom_strand&&loom_rope_source(start,item.source)))) {
      bytes+=sizeof(item)+item.clone_occurrences.size()*sizeof(CloneOccurrence);
      if(item.path)bytes+=item.path->elements.size()*sizeof(item.path->elements.front());
      bytes+=item.appearance_program.size()*sizeof(EvaluatedAppearanceEntry);
      for(const auto& style:item.style_program)bytes+=sizeof(style)+style.entries.size()*sizeof(EvaluatedAppearanceEntry);
      if(bytes>kPhysicsDefinitionBudgetBytes) {
        physics_clone_rest_.clear();physics_loom_rest_.clear();physics_definition_warning_+="\nInitial physics geometry exceeds the shared scene cache budget";return;
      }
      if(item.loom_strand&&loom_rope_source(start,item.source))physics_loom_rest_.push_back(item);
      else physics_clone_rest_.push_back(item);
    }
  }
}

namespace {
void move_clone_item(DrawItem& item,const AffineTransform& delta) {
  item.world_matrix=compose(delta,item.world_matrix);
  for(auto& scope:item.composite_scopes)if(scope.clip || scope.shape_clip)scope.clip_to_world=compose(delta,scope.clip_to_world);
  for(auto& occurrence:item.clone_occurrences)occurrence.source_to_world=compose(delta,occurrence.source_to_world);
  for(auto& entry:item.appearance_program)entry.mapping_world=compose(delta,entry.mapping_world);
  for(auto& style:item.style_program)for(auto& entry:style.entries)entry.mapping_world=compose(delta,entry.mapping_world);
  for(auto& layer:item.appearance_layers)layer.mapping_world=compose(delta,layer.mapping_world);
  item.transform=decompose(item.world_matrix).value_or(TransformIntent{});
  item.transformed_bounds=transformed_bounds(item.local_bounds,item.world_matrix);
  item.visual_bounds=padded(item.transformed_bounds,1.0);
  if(item.appearance_resolved)update_appearance_visual_bounds(item);
}
}

void RectangleEvaluator::apply_clone_poses(const Document& document,std::vector<DrawItem>& items) {
  if(physics_clone_rest_.empty()&&!document.physics.physics_bakes().empty())prepare_clone_rest(document);
  for(const auto& bake:document.physics.physics_bakes())if(!bake.clones.empty()) {
    const auto frame=document.world_matrix(bake.owner);if(!frame)continue;
    for(const auto& clone:bake.clones)
      physics_clone_poses_[bake.owner.text()+"/clone/"+clone.path]=compose(*frame,affine_from(clone.base));
  }
  if(physics_clone_rest_.empty())return;
  std::unordered_map<std::string,std::vector<const DrawItem*>> rest,current;
  std::unordered_map<std::string,std::vector<std::string>> owners;
  for(const auto& item:physics_clone_rest_)if(const auto* occurrence=physical_clone_occurrence(document,item)) {
    const auto id=physical_clone_id(*occurrence).text();
    if(!physics_clone_poses_.contains(id))continue;
    if(!rest.contains(id))owners[item.owner.text()].push_back(id);
    rest[id].push_back(&item);
  }
  if(rest.empty())return;
  for(const auto& item:items)if(const auto* occurrence=physical_clone_occurrence(document,item))
    current[physical_clone_id(*occurrence).text()].push_back(&item);
  std::vector<DrawItem> output;output.reserve(items.size());std::unordered_set<std::string> emitted;
  const auto emit=[&](const std::string& id) {
    if(!emitted.insert(id).second)return;
    const auto found=rest.find(id);if(found==rest.end())return;
    const auto& paints=current[id];std::size_t index{};
    for(const auto* initial:found->second) {
      DrawItem item=*initial;
      if(index<paints.size()) {
        item=*paints[index];
        if(const auto inv=inverse(item.world_matrix))move_clone_item(item,compose(initial->world_matrix,*inv));
      }
      item.path=initial->path;item.local_bounds=initial->local_bounds;item.local_clip=initial->local_clip;
      item.local_clip_path=initial->local_clip_path;item.world_matrix=initial->world_matrix;
      item.clone_occurrences=initial->clone_occurrences;item.instance_index=initial->instance_index;
      if(const auto deformed=physics_deformed_paths_.find(id+"/part/"+std::to_string(index));deformed!=physics_deformed_paths_.end()) {
        item.path=deformed->second;item.local_bounds=item.path->bounds;
      }
      const auto* occurrence=physical_clone_occurrence(document,item);
      if(const auto broken=physics_clone_fractures_.find(id);broken!=physics_clone_fractures_.end()) {
        const auto key=id+"/part/"+std::to_string(index);
        const auto& leaves=broken->second->source->leaves;
        const auto leaf=std::ranges::find(leaves,key,&FractureSource::Leaf::key);
        const auto to_initial=inverse(initial->world_matrix);const auto to_pose=inverse(physics_clone_poses_.at(id));
        if(leaf!=leaves.end()&&to_initial&&to_pose) {
          item.path=fracture_leaf_path(*broken->second,std::size_t(leaf-leaves.begin()),
              compose(compose(*to_initial,occurrence->source_to_world),*to_pose));
          if(!item.path)item.path=std::make_shared<const CanonicalPath>();
          item.local_bounds=item.path->bounds;
        }
      }
      ++index;
      if(const auto inv=inverse(occurrence->source_to_world))move_clone_item(item,compose(physics_clone_poses_.at(id),*inv));
      output.push_back(std::move(item));
    }
  };
  for(std::size_t i=0;i<items.size();++i) {
    const auto& item=items[i];const auto* occurrence=physical_clone_occurrence(document,item);
    const auto id=occurrence?physical_clone_id(*occurrence).text():std::string{};
    if(rest.contains(id))emit(id);else output.push_back(item);
    if(i+1==items.size()||items[i+1].owner!=item.owner)
      if(const auto found=owners.find(item.owner.text());found!=owners.end())for(const auto& missing:found->second)emit(missing);
  }
  for(const auto& initial:physics_clone_rest_)if(const auto* occurrence=physical_clone_occurrence(document,initial))emit(physical_clone_id(*occurrence).text());
  items=std::move(output);
}
