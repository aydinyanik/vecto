  // A paint edit changes authored history, not the solver history. Stage pointer
  // replacements for every retained view; published copies remain immutable.
  struct ParticleArtworkKey final {
    double birth_time{};
    std::string_view stream;
    const ParticlePrototype* prototype{};
    bool operator<(const ParticleArtworkKey& other) const {
      if(std::tie(birth_time,stream)!=std::tie(other.birth_time,other.stream))
        return std::tie(birth_time,stream)<std::tie(other.birth_time,other.stream);
      return std::less<const ParticlePrototype*>{}(prototype,other.prototype);
    }
  };
  struct ParticleArtworkReplacement final {
    std::shared_ptr<const ParticlePrototype> prototype;
    std::vector<std::shared_ptr<const ParticlePrototype>*> slots;
  };
  struct ParticleSamplerRefresh final {
    std::size_t index{};
    ParticleSystemState* state{};
    ParticleSystemDefinition source;
    ParticleTickSampler sampler;
    std::map<ParticleArtworkKey,ParticleArtworkReplacement> artwork;
    std::size_t sampled_bytes{};
  };
  struct ParticleArtworkPair final {
    const ParticlePrototype *old{},*sampled{};
    bool operator<(const ParticleArtworkPair& other) const {
      const std::less<const ParticlePrototype*> less;
      return old!=other.old?less(old,other.old):less(sampled,other.sampled);
    }
  };
  static bool same_particle_birth_paint(const ParticleSystemDefinition& a,const ParticleSystemDefinition& b) {
    return a.birth_appearance_key==b.birth_appearance_key ||
        (a.birth_appearance_key&&b.birth_appearance_key&&*a.birth_appearance_key==*b.birth_appearance_key);
  }
  static bool same_particle_geometry(const ParticlePrototype& a,const ParticlePrototype& b,std::stop_token stop) {
    if(a.source!=b.source||a.circle_radius!=b.circle_radius||a.unit_inertia!=b.unit_inertia||
        a.collision_pieces!=b.collision_pieces||bool(a.items)!=bool(b.items))return false;
    if(!a.items)return true;
    if(a.items->size()!=b.items->size())return false;
    const auto same_path=[](const auto& x,const auto& y){return x==y||(x&&y&&*x==*y);};
    for(std::size_t i=0;i<a.items->size();++i) {
      if(stop.stop_requested())return false;
      const auto& x=(*a.items)[i];const auto& y=(*b.items)[i];
      if(x.source!=y.source||x.owner!=y.owner||x.world_matrix!=y.world_matrix||x.role!=y.role||
          x.canonical_filled_region!=y.canonical_filled_region||x.local_clip!=y.local_clip||
          !same_path(x.path,y.path)||!same_path(x.local_clip_path,y.local_clip_path))return false;
    }
    return true;
  }
  bool refresh_particle_samplers(const PhysicsDefinition& latest,std::stop_token stop,std::stop_token seek) {
    bool changed{};
    for(std::size_t i=0;i<latest.particles.size();++i) {
      const auto& source=latest.particles[i];const auto& previous=definition.particles[i];
      changed|=source.source_key!=previous.source_key||source.retained_bytes!=previous.retained_bytes||
          !same_particle_birth_paint(source,previous);
    }
    if(!changed)return !stop.stop_requested()&&!seek.stop_requested();
    std::stop_source cancellation;
    std::stop_callback stopped(stop,[&]{cancellation.request_stop();});
    std::stop_callback superseded(seek,[&]{cancellation.request_stop();});
    const auto token=cancellation.get_token();
    try {
      std::size_t bytes=particle_bytes();
      bytes+=tick_storage;
      for(const auto& frame:particle_ends)bytes+=frame.retained_bytes;
      if(b2World_IsValid(id))bytes+=b2World_GetCounters(id).byteCount;
      bytes=std::max(bytes,retained_memory);
      const auto check=[&](std::size_t extra) {
        if(bytes>session_budget||extra>session_budget-bytes)
          throw std::runtime_error("Particle artwork refresh exceeds the shared 2 GiB session budget");
      };
      const auto charge=[&](std::size_t extra){check(extra);bytes+=extra;};
      std::vector<ParticleSamplerRefresh> changes;
      charge(latest.particles.size()*sizeof(ParticleSamplerRefresh));changes.reserve(latest.particles.size());
      for(std::size_t i=0;i<latest.particles.size();++i) {
        if(token.stop_requested())return false;
        const auto& source=latest.particles[i];const auto& previous=definition.particles[i];
        const bool paint_changed=!same_particle_birth_paint(source,previous);
        if(source.source_key==previous.source_key&&source.retained_bytes==previous.retained_bytes&&!paint_changed)continue;
        charge(2*(sizeof(source)+source.retained_bytes+source.owner.text().capacity()));
        if(source.birth_appearance_key)charge(sizeof(std::string)+source.birth_appearance_key->capacity());
        const auto state=std::ranges::find(particle_systems,source.owner,&ParticleSystemState::owner);
        if(state==particle_systems.end())throw std::runtime_error("Particle refresh lost its system identity");
        changes.push_back({i,&*state,source,source.make_sampler(),{}});
        auto& change=changes.back();
        if(!change.sampler)throw std::runtime_error("Particle system returned an empty refreshed tick sampler");
        if(!paint_changed)continue;
        const auto add=[&](double birth_time,const Uuid& stream,std::shared_ptr<const ParticlePrototype>& prototype) {
          if(!prototype)throw std::runtime_error("Particle refresh lost its birth prototype");
          const ParticleArtworkKey key{birth_time,stream.text(),prototype.get()};
          auto found=change.artwork.find(key);
          if(found==change.artwork.end()) {
            charge(sizeof(decltype(change.artwork)::value_type)+4*sizeof(void*));
            found=change.artwork.try_emplace(key).first;
          }
          auto& slots=found->second.slots;
          if(slots.size()==slots.capacity()) {
            const auto capacity=std::max<std::size_t>(1,2*slots.capacity());
            check(capacity*sizeof(slots[0])); // both buffers coexist during growth
            charge((capacity-slots.capacity())*sizeof(slots[0]));slots.reserve(capacity);
          }
          slots.push_back(&prototype);
        };
        const auto collect=[&](std::span<Particle> particles) {
          for(auto& p:particles) {if(token.stop_requested())return;add(p.birth_time,p.id.stream(),p.prototype);}
        };
        collect(state->runtime.particles());
        for(auto& [identity,body]:state->bodies)add(body.birth_time,identity.stream(),body.prototype);
        const auto collect_frames=[&](std::vector<ParticleFrame>& frames) {
          // Detach shared history before taking slots: published snapshots keep their templates.
          for(auto& frame:frames)if(frame.owner==source.owner)collect(frame.particles.edit());
        };
        collect_frames(particle_ends);
        for(auto& sample:ticks) {collect_frames(sample.particles);collect_frames(sample.particle_ends);}
        std::optional<double> sampled_birth;
        ParticleTickInput input;
        std::size_t sampler_bytes{};
        // Retain sampled identities until staging completes; the sampler itself
        // only caches its latest time. Static artwork stays shared across births.
        using PrototypePair=std::pair<std::shared_ptr<const ParticlePrototype>,std::shared_ptr<const ParticlePrototype>>;
        std::map<ParticleArtworkPair,PrototypePair> templates;
        for(auto& [key,replacement]:change.artwork) {
          if(token.stop_requested())return false;
          if(sampled_birth!=key.birth_time) {
            // No begin_tick/integration: animation is evaluated at ORIGINAL birth.
            auto next=change.sampler(definition.world.start_frame+key.birth_time*definition.fps,token);
            if(token.stop_requested())return false;
            if(next.owner!=source.owner)throw std::runtime_error("Particle sampler changed its owner identity");
            if(next.retained_bytes>sampler_bytes) {
              charge(2*(next.retained_bytes-sampler_bytes));sampler_bytes=next.retained_bytes;
            }
            change.sampled_bytes=2*sampler_bytes;
            input=std::move(next);sampled_birth=key.birth_time;
          }
          const auto stream=std::ranges::find_if(input.streams,[&](const auto& value) {
            if(!value.source_identity)return value.id.text()==key.stream;
            return std::ranges::any_of(value.geometry,[&](const auto& geometry){return geometry&&geometry->source.text()==key.stream;});
          });
          if(stream==input.streams.end())throw std::runtime_error("Particle refresh could not find its birth stream");
          const auto candidate=std::ranges::find_if(stream->prototypes,[&](const auto& value){return value&&value->source==key.prototype->source;});
          if(candidate==stream->prototypes.end())throw std::runtime_error("Particle refresh could not find its chosen prototype");
          const ParticleArtworkPair pair{key.prototype,candidate->get()};
          if(const auto cached=templates.find(pair);cached!=templates.end()) {
            replacement.prototype=cached->second.second;continue;
          }
          if(!same_particle_geometry(*key.prototype,**candidate,token)) {
            if(token.stop_requested())return false;
            throw std::runtime_error("Particle artwork edit changed birth geometry without invalidating motion");
          }
          const auto old_art=key.prototype->items?particle_artwork_retained_bytes(*key.prototype->items):0;
          const auto new_art=(*candidate)->items?particle_artwork_retained_bytes(*(*candidate)->items):0;
          const auto retained=key.prototype->retained_bytes-old_art+new_art;
          charge(retained+(*candidate)->retained_bytes+sizeof(decltype(templates)::value_type)+4*sizeof(void*));
          auto prototype=std::make_shared<ParticlePrototype>(*key.prototype);
          if((*candidate)->items) {
            auto items=std::make_shared<std::vector<DrawItem>>(*(*candidate)->items);
            for(std::size_t item=0;item<items->size();++item) {
              (*items)[item].path=(*key.prototype->items)[item].path;
              (*items)[item].local_clip_path=(*key.prototype->items)[item].local_clip_path;
            }
            prototype->items=std::move(items);
          }
          prototype->retained_bytes=retained;replacement.prototype=std::move(prototype);
          templates.emplace(pair,PrototypePair{*candidate,replacement.prototype});
        }
      }
      // Reprice immutable tick views before committing. One old shared template
      // can split into several birth-time paints, even when its byte size is equal.
      std::vector<std::pair<ParticleFrame*,std::size_t>> frame_sizes;
      const bool has_artwork=std::ranges::any_of(changes,[](const auto& change){return !change.artwork.empty();});
      const auto frame_count=has_artwork?particle_ends.size()+2*ticks.size()*particle_systems.size():0;
      charge(frame_count*sizeof(decltype(frame_sizes)::value_type));frame_sizes.reserve(frame_count);
      const auto reprice=[&](std::vector<ParticleFrame>& frames) {
        for(auto& frame:frames) {
          if(token.stop_requested())return;
          const auto change=std::ranges::find_if(changes,[&](const auto& value){return value.source.owner==frame.owner&&!value.artwork.empty();});
          if(change==changes.end())continue;
          check(2*frame.particles.size()*(sizeof(void*)+4*sizeof(void*)));
          std::set<const ParticlePrototype*> old_templates,new_templates;
          std::size_t size=frame.retained_bytes;
          for(const auto& p:frame.particles) {
            if(token.stop_requested())return;
            const auto* replacement=change->artwork.at({p.birth_time,p.id.stream().text(),p.prototype.get()}).prototype.get();
            if(old_templates.insert(p.prototype.get()).second)size-=p.prototype->retained_bytes;
            if(new_templates.insert(replacement).second)size+=replacement->retained_bytes;
          }
          if(size>frame.retained_bytes)charge(size-frame.retained_bytes);
          frame_sizes.emplace_back(&frame,size);
        }
      };
      if(has_artwork) {
        reprice(particle_ends);
        for(auto& sample:ticks){reprice(sample.particles);reprice(sample.particle_ends);}
      }
      if(token.stop_requested())return false;
      // From here every operation is nonthrowing. In particular body.prototype is
      // updated alongside the runtime pointer: the next tick keeps its fixtures,
      // mass, contacts and warm starts, with no Box2D mutation during this refresh.
      for(auto& change:changes) {
        for(auto& [key,replacement]:change.artwork)
          for(auto* slot:replacement.slots)*slot=replacement.prototype;
        auto& previous=definition.particles[change.index];
        if(!change.state->retired_snapshot_bytes)change.state->retired_snapshot_bytes=previous.retained_bytes;
        std::swap(previous,change.source);change.state->sampler=std::move(change.sampler);
        change.state->refreshed_sampler_bytes=change.sampled_bytes;
      }
      for(const auto& [frame,size]:frame_sizes)frame->retained_bytes=size;
      if(!frame_sizes.empty())recount_ticks();  // stored ticks were re-priced
      return true;
    } catch(...) {
      if(token.stop_requested())return false;
      throw;
    }
  }
