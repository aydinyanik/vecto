namespace {
class PhysicsGraphForceSampler final {
 public:
  PhysicsGraphForceSampler(std::shared_ptr<const Document> document,std::set<std::string> owners,std::vector<Uuid> ids)
      :document_(std::move(document)),owners_(std::move(owners)),ids_(std::move(ids)) {
    for(const auto& track:document_->raw_only_animation_tracks())if(track.enabled&&!track.keys.empty())animated_.push_back(track.owner);
  }
  PhysicsForceBatch sample(const PhysicsDefinition& rest,double frame,std::stop_token stop) {
    PhysicsForceBatch result;
    auto document=sample_document(frame,stop,result.warning);
    if(result.warning.empty())compile_physics_forces(document,rest,result.forces,result.warning);
    // Compilation omits disabled/ineligible inputs. Restore stable slots so an
    // animated enable, mode or target change never refires an already used event.
    auto compiled=std::move(result.forces);result.forces.reserve(ids_.size());
    for(const auto& id:ids_) {
      const auto found=std::ranges::find(compiled,id,[](const auto& force){return force.intent.id;});
      if(found!=compiled.end())result.forces.push_back(std::move(*found));
      else {PhysicsForce disabled;disabled.intent.id=id;disabled.intent.enabled=false;result.forces.push_back(std::move(disabled));}
    }
    std::size_t history{};
    for(const auto& force:result.forces) {
      std::vector<FieldAssignment> layers;
      for(const auto& field:force.fields)layers.push_back(field.assignment);
      history=std::max(history,field_echo_history_frames(layers,{}));
    }
    if(history>kMaxFieldHistoryFrames)throw std::runtime_error("Graph Force Field history exceeds the shared history budget");
    for(std::size_t age=1;age<=history;++age) {
      std::string warning;auto past=sample_document(frame-double(age),stop,warning);
      if(!warning.empty())throw std::runtime_error(warning);
      for(auto& force:result.forces) {
        if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
        if(force.fields.empty())continue;
        const auto* source=past.physics.find_physics_force(force.intent.id);
        std::vector<PhysicsForceField> fields;
        if(!source||!compile_physics_fields(past,rest.world.artboard,source->fields,"physics.force.influence",fields,!force.particles.empty()))
          throw std::runtime_error("Graph Force Field history has an invalid source");
        force.field_history.push_back(std::move(fields));
      }
      check_budget(result);
    }
    check_budget(result);
    if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
    return result;
  }
 private:
  std::shared_ptr<const Document> document_;
  std::set<std::string> owners_;
  std::vector<Uuid> ids_,animated_;
  GraphEvaluationCache cache_;
  std::uint64_t revision_{};
  std::size_t graph_bytes_{};
  Document sample_document(double frame,std::stop_token stop,std::string& warning) {
    if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
    // Noise evolution remains the shared Force/Field sampler's responsibility.
    // Animation runs first, graph writers then override that sampled intent.
    auto sampled=sampled_document_at_frame(*document_,frame,++revision_,animated_,false).scratch();
    auto graph=evaluate_node_graphs(sampled,frame,document_.get(),&cache_,{}, {},
        [&](const Uuid& owner){return owners_.contains(owner.text());});
    if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
    graph_bytes_=cache_.program.capacity()*sizeof(GraphEvaluationCache::ProgramNode)+cache_.index.bytes()+
        cache_.values.size()*(sizeof(GraphEvaluationCache::Value)+4*sizeof(void*));
    std::set<const void*> resources;
    const auto account=[&](const GraphValue& value) {
      if(const auto* geometry=std::get_if<GraphGeometryPtr>(&value);geometry&&*geometry&&resources.insert(geometry->get()).second) {
        graph_bytes_+=sizeof(GraphGeometry)+(*geometry)->members.capacity()*sizeof(GraphGeometry::Member);
        for(const auto& member:(*geometry)->members)if(member.path&&resources.insert(member.path.get()).second)
          graph_bytes_+=sizeof(CanonicalPath)+member.path->elements.capacity()*sizeof(PathElement);
      }
      if(const auto* field=std::get_if<GraphFieldPtr>(&value);field&&*field&&(*field)->document&&resources.insert((*field)->document.get()).second)
        graph_bytes_+=8*DocumentCodec::encode(*(*field)->document).size();
      if(const auto* text=std::get_if<std::string>(&value))graph_bytes_+=text->capacity();
    };
    for(const auto& [key,value]:cache_.values) {
      if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
      graph_bytes_+=key.capacity()+value.inputs.capacity()*sizeof(GraphValue);
      for(const auto& input:value.inputs)account(input);
      if(value.result)account(*value.result);
    }
    if(graph_bytes_>kPhysicsDefinitionBudgetBytes)throw std::runtime_error("Graph Force cache exceeds the shared physics budget");
    for(const auto& diagnostic:graph.diagnostics) {
      if(!warning.empty())warning+='\n';
      warning+="Force graph: "+diagnostic.message;
    }
    // The shared evaluator rejects writer cycles and per-particle feedback. A
    // rejected program never silently falls back to a partially written Force.
    if(warning.empty())apply_graph_writes(sampled,graph.writes,revision_,animated_);
    for(const auto& track:document_->raw_only_animation_tracks()) {
      if(stop.stop_requested())throw std::runtime_error("Graph Force sampling cancelled");
      if(track.enabled)(void)sampled.set_animation_track_enabled(track.id,false);
    }
    return sampled;
  }
  void check_budget(PhysicsForceBatch& batch) const {
    batch.retained_bytes=graph_bytes_+sampled_physics_force_bytes(batch.forces)+batch.warning.capacity();
    if(batch.retained_bytes>kPhysicsDefinitionBudgetBytes)
      throw std::runtime_error("Graph Force query batch exceeds the shared physics budget");
  }
};
}
void append_physics_force_graph_input(const Document& authored,PhysicsDefinition& definition,std::stop_token stop) {
  if(definition.particles.empty()||!authored.has_node_graphs())return;
  std::set<std::string> owners;
  std::vector<Uuid> identities;
  for(const auto& force:authored.physics.physics_forces()) {
    const auto* board=authored.owning_artboard(force.id);
    if(!board||board->id!=definition.world.artboard)continue;
    identities.push_back(force.id);
    // Reuse the dependency walker for remote writers, graph instances/groups,
    // Field references and inherited transforms, including initially disabled tags.
    const particle_cache_detail::Dependencies dependencies(authored,force.id,definition.world,stop);
    for(const auto& [owner,graphs]:dependencies.graphs)if(!graphs.empty())owners.insert(owner);
  }
  if(owners.empty())return;
  if(identities.size()>kMaxPhysicsForcesPerWorld)throw std::runtime_error("Graph Force world exceeds the Force identity budget");
  std::ranges::sort(identities,{},&Uuid::text);
  const auto bytes=DocumentCodec::encode(authored).size();
  if(bytes>kPhysicsDefinitionBudgetBytes/8)throw std::runtime_error("Graph Force snapshot exceeds the shared physics budget");
  auto& input=definition.force_graph_input;input.identities=identities;
  input.source_key=std::make_shared<const std::string>(physics_graph_force_source_key(authored,definition.world,stop));
  input.retained_bytes=bytes*8+sizeof(std::string)+2*sizeof(void*)+input.source_key->capacity()+1;
  for(const auto& owner:owners)input.retained_bytes+=sizeof(std::string)+owner.capacity()+4*sizeof(void*);
  for(const auto& id:identities)input.retained_bytes+=sizeof(Uuid)+id.text().capacity();
  if(input.retained_bytes>kPhysicsDefinitionBudgetBytes)
    throw std::runtime_error("Graph Force snapshot and dependency key exceed the shared physics budget");
  input.make_sampler=[snapshot=std::make_shared<const Document>(authored),owners=std::move(owners),identities=std::move(identities)] {
    auto state=std::make_shared<PhysicsGraphForceSampler>(snapshot,owners,identities);
    return PhysicsForceSampler{[state](const PhysicsDefinition& rest,double frame,std::stop_token token){return state->sample(rest,frame,token);}};
  };
}
