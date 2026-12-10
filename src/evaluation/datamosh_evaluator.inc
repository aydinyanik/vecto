// Included in the evaluator namespace, after the temporal source helpers.
#include "datamosh_replay_registry.inc"

std::shared_ptr<const std::vector<AffineTransform>> DatamoshSweep::path(
    std::span<const Uuid> owners,double frame,const Probe& probe) {
  const double offset=std::floor(frame-start_);
  if (offset<0) return {};
  const auto count=std::size_t(offset)+1;
  auto result=std::make_shared<std::vector<AffineTransform>>();
  std::lock_guard lock(mutex_);
  for (const auto& owner:owners) {
    const auto now=probe(owner,frame);
    const auto back=now ? inverse(*now) : std::nullopt;
    if (!back) continue;
    auto& worlds=worlds_[owner];
    while (worlds.size()<count) worlds.push_back(probe(owner,start_+double(worlds.size())));
    for (std::size_t i=0;i<count;++i)
      if (const auto& world=worlds[i]) {
        const auto moved=compose(*world,*back);
        if (result->empty() || result->back()!=moved) result->push_back(moved);
      }
  }
  return result;
}

// Block motion estimation depends on raster resolution, so the simulation is
// resolution-dependent. It runs at one document-space scale and source quality
// for every quality tier, zoom, playback-cache lane and export: a paused/scrubbed
// frame is the frame playback showed, and all of them share replay checkpoints.
// The renderer caps the scale further only by object size (checkpoint budget).
constexpr double kDatamoshSimulationScale=1;
constexpr EvaluationQuality kDatamoshSourceQuality=EvaluationQuality::preview;

struct DatamoshEvaluationState final {
  struct Entry {
    DrawItem identity;
    Uuid effect, tag;
    bool layer{};
    std::shared_ptr<const EvaluatedDatamoshSource> source;
    std::uint64_t pass{};
  };
  std::uint64_t revision{};
  Uuid document_id;
  std::uint64_t pass{1};
  std::shared_ptr<const DatamoshReplayKey> key;
  std::function<std::shared_ptr<RectangleEvaluator>()> evaluator;
  // Bucketed by datamosh_stream_hash: Per Object clones bind every frame.
  std::unordered_map<std::size_t, std::vector<Entry>> entries;
};

namespace {
// Replay owns an exact decoder lane rather than seeking the UI's held preview.
// A source without an optional lane still exposes its serialized exact-render path.
class DatamoshVideoReader final : public VideoFrameReader {
 public:
  explicit DatamoshVideoReader(std::shared_ptr<VideoFrameSource> source)
      : source_(std::move(source)) {}
  std::shared_ptr<const ImagePixels> frame(double seconds) override {
    try {
      // Lanes reserve playback RAM; open one only for videos replay samples.
      std::call_once(opened_,[this] {reader_=source_->make_cache_reader();});
      if (reader_) return reader_->frame(seconds);
      bool exact{};
      auto pixels=source_->render_frame(seconds,true,&exact);
      return exact ? pixels : nullptr;
    } catch (const std::exception&) { return {}; }
  }
 private:
  std::shared_ptr<VideoFrameSource> source_;
  std::shared_ptr<VideoFrameReader> reader_;
  std::once_flag opened_;
};

DrawItem datamosh_identity(const DrawItem& item) {
  DrawItem result;
  result.owner=item.owner; result.source=item.source; result.artboard_owner=item.artboard_owner;
  result.generated_instance=item.generated_instance; result.instance_index=item.instance_index;
  result.instance_source_index=item.instance_source_index; result.member_index=item.member_index;
  result.member_count=item.member_count; result.instance_source_root=item.instance_source_root;
  result.member_draw_order = item.member_draw_order;
  result.clone_occurrences=item.clone_occurrences; result.role=item.role;
  result.expansion_path=item.expansion_path;
  result.continuous_blend_parameter=item.continuous_blend_parameter;
  return result;
}
}

void RectangleEvaluator::bind_datamosh_history(const Document& document, DrawItem& owner,
    EvaluatedEffect& effect, const EvaluatedPaintScope* scope, double frame) {
  DatamoshReplayKey inputs;
  inputs.fonts=font_environment_generation_;
  inputs.images=image_pixels_; inputs.audio=sound_audio_; inputs.comparing=effect_compare_targets_;
  for (const auto& image:document.raster.images())
    if (image.video && image.video_source) inputs.videos.emplace_back(image.id,image.video_source);
  const bool same_inputs=datamosh_state_ && datamosh_state_->document_id==document.artboard().id &&
      datamosh_state_->key->same_inputs(inputs);
  std::shared_ptr<const DatamoshReplayKey> interned;
  if (!same_inputs || datamosh_state_->revision!=document.mutation_revision()) {
    // Equal serialized intent (an unrelated mutation, an undo, or another
    // evaluator such as a cache lane) interns to the same key and recipes.
    inputs.snapshot=std::make_shared<const std::string>(DocumentCodec::encode(document));
    inputs.hash=std::hash<std::string>{}(*inputs.snapshot);
    interned=DatamoshReplayRegistry::instance().intern(std::move(inputs));
    if (same_inputs && interned==datamosh_state_->key) datamosh_state_->revision=document.mutation_revision();
  }
  if (!same_inputs || datamosh_state_->revision!=document.mutation_revision()) {
    auto state=std::make_shared<DatamoshEvaluationState>();
    state->document_id=document.artboard().id;
    state->revision=document.mutation_revision();
    state->key=std::move(interned);
    auto bypass=effect_compare_targets_;
    for (const auto& definition:document.appearance.style_definitions()) for (const auto& fx:definition.effects)
      if (temporal_effect(fx.type, fx.auto_gain.use_reference_frame)) bypass.push_back({definition.id,fx.id});
    state->evaluator=[images=image_pixels_, trace=image_trace_cache_, audio=sound_audio_, fonts=output_fonts_,
        families=available_font_families_, generation=font_environment_generation_, bypass=std::move(bypass),
         videos=state->key->videos]() {
      auto result=std::make_shared<RectangleEvaluator>();
      result->mask_temporal_capture_=false; result->set_effect_compare_targets(bypass);
      result->image_pixels_=images; result->image_trace_cache_=trace; result->sound_audio_=audio; result->output_fonts_=fonts;
      result->available_font_families_=families; result->font_environment_generation_=generation;
      for (const auto& binding:videos) if (!result->playback_video_readers_.contains(binding.second))
        result->playback_video_readers_.emplace(binding.second,std::make_shared<DatamoshVideoReader>(binding.second));
      result->set_quality(kDatamoshSourceQuality); (void)result->set_view_scale(kDatamoshSimulationScale);
      return result;
    };
    datamosh_state_=std::move(state);
  }
  auto& state=*datamosh_state_;
  const auto* group=scope ? document.find_group(scope->owner) : nullptr;
  const bool per_object=group && group->filter_layer==FilterLayerMode::per_object &&
      scope->begin<scope->end;
  const auto identity=datamosh_identity(per_object ? scene_.items[scope->begin] : owner);
  const auto stream=datamosh_stream_hash(state.key.get(),effect.effect,effect.tag,bool(scope),identity);
  auto& bucket=state.entries[stream];
  const auto found=std::ranges::find_if(bucket,[&](const auto& e) {
    return e.effect==effect.effect && e.tag==effect.tag && e.layer==bool(scope) && matching_echo_item(e.identity,identity);
  });
  auto source=found==bucket.end() ? nullptr : found->source;
  if (found!=bucket.end()) found->pass=state.pass;
  const auto& timeline=document.timeline(owner.artboard_owner);
  if (!source) source=DatamoshReplayRegistry::instance().acquire(stream,state.key.get(),
      effect.effect,effect.tag,bool(scope),identity,[&] {
    auto recipe=std::make_shared<EvaluatedDatamoshSource>();
    recipe->start_frame=timeline.playback_start; recipe->end_frame=timeline.playback_end;
    recipe->fps=timeline.fps;
    recipe->raster_scale=kDatamoshSimulationScale; recipe->source_quality=kDatamoshSourceQuality;
    recipe->snapshot=state.key->snapshot;
    if (effect.type==EffectType::ink_bleed) recipe->sweep=std::make_shared<DatamoshSweep>(recipe->start_frame);
    EvaluatedEffect target; target.type=effect.type; target.effect=effect.effect; target.tag=effect.tag;
    // An FX Graph member replays only the nodes feeding it (fx-graph.md, section 16).
    target.group=effect.group; target.fx_graph_input=effect.fx_graph_input;
    Uuid definition;
    for (const auto& style:owner.style_program) if (style.tag==effect.tag) {definition=style.definition;break;}
    // The recipe keeps its key alive; the registry releases the cursor with it.
    recipe->open=[key=state.key, make_evaluator=state.evaluator, target, definition, identity, layer=bool(scope),
        per_object, layer_owner=owner.owner, board=owner.artboard_owner]() -> EvaluatedDatamoshSource::Sample {
      auto replay=DatamoshReplayRegistry::instance().replay(key.get());
      const auto& snapshot=key->snapshot; const auto& videos=key->videos;
      {
        std::lock_guard lock(replay->mutex);
        if (!replay->cursor) {
          auto cursor=std::make_shared<DatamoshCursor>();
          if (!DocumentCodec::decode(*snapshot,cursor->document).ok) return {};
          // Codec snapshots contain authored clip metadata, never decoder handles.
          for (const auto& [id,video]:videos)
            if (auto* image=cursor->document.mutable_find<ImageIntent>(id)) image->video_source=video;
          cursor->evaluator=make_evaluator();
          replay->cursor=std::move(cursor);
        }
      }
      return [replay,target,definition,identity,layer,per_object,layer_owner,board](double time)
          -> std::optional<EvaluatedEffect::DatamoshFrame> {
        std::lock_guard lock(replay->mutex);
        auto& cursor=*replay->cursor;
        auto& evaluator=*cursor.evaluator;
        if (replay->time!=time || replay->board!=board) {
          replay->time.reset();
          const auto result=evaluator.evaluate_frame(cursor.document,time,board);
          if (result.warning && result.warning->stale_cache) return std::nullopt;
          replay->time=time; replay->board=board;
        }
        const auto& scene=evaluator.scene();
        const auto& sampled=evaluator.frame_document() ? *evaluator.frame_document() : cursor.document;
        EvaluatedEffect::DatamoshFrame step; step.source.frame=time; step.enabled=false;
        const auto* entries=sampled.effects.effect_entries(definition);
        if (!entries) return step;
        const auto intent=std::ranges::find(*entries,target.effect,&EffectEntry::id);
        if (intent==entries->end()) return step;
        step.settings=intent->datamosh; step.enabled=intent->enabled;
        step.organic_flow=intent->organic_flow; step.ink_bleed=intent->ink_bleed;
        step.reaction_diffusion=intent->reaction_diffusion;
        step.lenia=intent->lenia;
        std::shared_ptr<DrawItem> input;
        if (layer) {
          const auto at=std::ranges::find_if(scene.paint_scopes,[&](const auto& candidate) {
            return candidate.filter_layer && candidate.owner==layer_owner && candidate.begin<candidate.end &&
                (!per_object || matching_echo_item(identity,scene.items[candidate.begin]));
          });
          if (at!=scene.paint_scopes.end()) input=std::make_shared<DrawItem>(historical_filter_input(
              scene,std::size_t(at-scene.paint_scopes.begin()),target));
        } else {
          const auto at=std::ranges::find_if(scene.items,[&](const auto& item) {return matching_echo_item(identity,item);});
          if (at!=scene.items.end() && at->paint_visible) input=std::make_shared<DrawItem>(*at);
        }
        if (!input) return step;
        auto parameters=target; parameters.datamosh=step.settings; parameters.organic_flow=step.organic_flow; parameters.ink_bleed=step.ink_bleed;
        parameters.reaction_diffusion=step.reaction_diffusion;
        parameters.lenia=step.lenia;
        for (const auto& style:input->style_program) for (const auto& fx:style.effects)
          if (fx.effect==target.effect && fx.tag==target.tag) {
            parameters.noise_object_mapping=fx.noise_object_mapping;
            // The evaluated Evolution includes Timeline Speed; the sampled intent shows the keyed one.
            if (target.type==EffectType::reaction_diffusion) {
              step.reaction_diffusion.evolution=fx.reaction_diffusion.evolution;
              parameters.reaction_diffusion.evolution=fx.reaction_diffusion.evolution;
            }
            if (target.type==EffectType::lenia) {
              step.lenia.evolution=fx.lenia.evolution;
              parameters.lenia.evolution=fx.lenia.evolution;
            }
          }
        step.organic_world=parameters.noise_object_mapping ? inverse(*parameters.noise_object_mapping).value_or(input->world_matrix) : input->world_matrix;
        if (!truncate_echo_input(*input,target)) return step;
        const auto pending=[](const auto& item) {return item.image_pending;};
        if (input->image_pending || (input->filter_input &&
            std::ranges::any_of(input->filter_input->items.view(),pending))) return std::nullopt;
        step.source.source.to_owner=input->world_matrix;
        step.source.source.owner_bounds=input->visual_bounds;
        step.organic_source_bounds=input->local_bounds;
        EvaluatedPaintScope fields; fields.input_bounds=input->visual_bounds;
        EvaluatedStyleProgram style; style.definition=definition; style.tag=target.tag;
        style.effects.push_back(std::move(parameters)); fields.filters.push_back(std::move(style));
        if (target.type==EffectType::organic_flow || target.type==EffectType::ink_bleed ||
            is_grid_simulation(target.type)) {
          // Include possible outward deformation or bleed in the simulated region.
          bind_effect_fields(evaluator.eval_context(),sampled,fields,evaluator.quality_,false);
          fields.input_bounds=effect_visual_bounds(input->visual_bounds,fields.filters.front().effects.front(),input->world_matrix);
          step.source.source.owner_bounds=fields.input_bounds;
        }
        bind_effect_fields(evaluator.eval_context(),sampled,fields,evaluator.quality_,true);
        step.parameter_maps=std::move(fields.filters.front().effects.front().parameter_maps);
        step.source.source.item=std::move(input);
        return step;
      };
    };
    return recipe;
  });
  if (found==bucket.end()) bucket.push_back({identity,effect.effect,effect.tag,bool(scope),source,state.pass});
  effect.datamosh_world=owner.world_matrix;
  effect.temporal_frame=std::clamp(frame,double(timeline.playback_start),double(timeline.playback_end));
  effect.datamosh_path.reset();
  if (source->sweep) {
    // A layer's stain follows its group and every member's own motion.
    std::vector<Uuid> owners{owner.owner};
    if (scope) for (auto i=scope->begin;i<scope->end && i<scene_.items.size();++i)
      if (std::ranges::find(owners,scene_.items[i].owner)==owners.end()) owners.push_back(scene_.items[i].owner);
    const auto& authored=eval_context().authored ? *eval_context().authored : document;
    effect.datamosh_path=source->sweep->path(owners,effect.temporal_frame,[&](const Uuid& id,double at) {
      return keyed_world_at(authored,id,at);
    });
  }
  effect.datamosh_source=std::move(source);
  effect.temporal_identity=std::make_shared<const std::uint8_t>(0);
  effect.temporal_ready=true;
}
