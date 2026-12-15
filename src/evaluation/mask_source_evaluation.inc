// Capture source artwork with the production subtree evaluator. No pixels are
// read back: immutable source scenes are replayed by the renderer on the GPU.
void RectangleEvaluator::bind_mask_sources(const Document& evaluated_document, EvaluatedScene& scene,
                                           std::optional<EvaluationWarning>& warning) {
  const auto& document = mask_source_document_ ? *mask_source_document_ : evaluated_document;
  const bool publication_owner = !mask_pending_sources_;
  if (publication_owner) mask_pending_sources_ = std::make_shared<std::vector<MaskSourceCacheEntry>>();
  auto& next = *mask_pending_sources_;
  // `endpoint_input` captures what the endpoint receives (a viewer-only stage preview).
  // `channel`: a Material channel (section 9 of procedural-materials.md), the source showing
  // that output in place of its Main one; `viewer`: the source showing what the Viewer of
  // that graph tag shows (the 3D Preview panel's display, section 10).
  const auto capture_source = [&](const Uuid& source, MaskStage stage, bool uncomposited = false, const FxBranchSource* endpoint = nullptr,
                                  bool endpoint_input = false, std::string_view channel = {},
                                  const Uuid& viewer = {}) -> std::shared_ptr<const EvaluatedScene> {
    const bool channel_view = !channel.empty() || !viewer.empty();
    for (const auto& cached : next)
      if (cached.source == source && cached.stage == stage && cached.uncomposited == uncomposited && cached.channel == channel &&
          cached.viewer == viewer)
        return cached.scene;
    const auto* branch = endpoint ? endpoint : document.find_fx_branch_source(source);
    const auto owner = branch ? branch->owner : source;
    const auto* board = document.owning_artboard(owner);
    if (!board || !document.object_of(owner) || appearance_probe_depth_ >= 8 ||
        (branch && !valid_fx_branch_source(document, *branch))) return {};
    Document sampled = document;
    std::unordered_map<std::string, Uuid> input_definitions;
    // The effect whose output the capture keeps. A node of an FX Graph is captured through
    // its container, whose Output is moved to that node (fx-graph.md, section 13).
    Uuid capture_endpoint = branch ? branch->group : Uuid{};
    bool graph_node{};
    if (branch)
      if (const auto* entries = document.effects.effect_entries(branch->definition))
        if (const auto member = std::ranges::find(*entries, branch->group, &EffectEntry::id); member != entries->end())
          graph_node = fx_graph_container_of(*entries, *member) != nullptr;
    for (std::optional<Uuid> cursor{owner}; cursor; cursor = sampled.parent_of(*cursor))
      if (auto* object = sampled.mutable_object_of(*cursor)) object->visibility = Visibility::on;
    // A Mask on an ancestor masks the output this source is part of, not the source:
    // its capture leaves such output Masks out. Otherwise the render alpha of a Render
    // Passes group would be captured through the group's other Masks (a Cryptomatte
    // matte), or through itself (recursion).
    for (auto ancestor = document.parent_of(owner); ancestor; ancestor = document.parent_of(*ancestor))
      for (const auto* mask : document.masks.masks_of(*ancestor))
        if (!mask->component)
          if (auto* object = sampled.mutable_object_of(mask->id)) object->enabled = false;
    // A render's alpha (a Premultiplied-content Mask, PASS-001) applies at its owner's FX input,
    // where the renderer draws it: its source is captured as it lies inside that content, without
    // the FX of the groups holding it (else every FX of a Render Passes group ran twice per frame,
    // once more inside this capture). For a source that is not an FX branch, `uncomposited` asks
    // for exactly that.
    if (uncomposited && !branch)
      for (auto ancestor = document.parent_of(owner); ancestor; ancestor = document.parent_of(*ancestor))
        if (const auto* appearance = sampled.appearance.appearance_of(*ancestor))
          for (const auto& tag_id : appearance->style_tags)
            if (auto* tag = sampled.mutable_find<StyleTagIntent>(tag_id))
              if (const auto* definition = sampled.appearance.find_style_definition(tag->definition)) {
                auto input = *definition;
                // Repeated captures reuse the interned identity of this disposable stack.
                input.id = Uuid{definition->id.text() + "/mask-input/" + tag_id.text()};
                input.effects.clear();
                input_definitions.emplace(input.id.text(), definition->id);
                tag->definition = input.id;
                sampled.style_definitions_.push_back(std::move(input));
              }
    // Root Masks and FX Layer Masks act on what lies behind them, not on a source captured
    // on its own (an FX Layer reaching over the source would capture through itself).
    for (const auto& mask : document.masks.all()) {
      const auto parent = document.parent_of(mask.id);
      const auto* layer = parent ? document.find_group(*parent) : nullptr;
      if (!parent || (layer && layer->filter_layer))
        if (auto* object = sampled.mutable_object_of(mask.id)) object->enabled = false;
    }
    if (branch) {
      const auto plan = fx_branch_capture_plan(document, *branch, false);
      // The endpoint's input is the same branch without the endpoint. Leaving it out
      // (rather than disabling it) cannot be overridden by a keyed enabled track.
      std::vector<Uuid> left_out;
      if (endpoint_input && !graph_node)
        if (const auto* entries = document.effects.effect_entries(branch->definition)) {
          left_out.push_back(branch->group);
          for (bool grew = true; grew;) {
            grew = false;
            for (const auto& fx : *entries)
              if (fx.group && std::ranges::find(left_out, *fx.group) != left_out.end() &&
                  std::ranges::find(left_out, fx.id) == left_out.end()) { left_out.push_back(fx.id); grew = true; }
          }
        }
      auto* appearance = sampled.appearance.mutable_appearance_of(owner);
      if (!appearance) return {};
      bool reached{};
      std::erase_if(appearance->style_tags, [&](const Uuid& id) {
        if (reached) return true;
        auto* tag = sampled.mutable_find<StyleTagIntent>(id);
        if (!tag || tag->definition != branch->definition) return false;
        const auto* definition = sampled.appearance.find_style_definition(tag->definition);
        if (!definition) return false;
        auto isolated = *definition; isolated.id = make_uuid_v7();
        std::erase_if(isolated.effects, [&](const auto& fx) {
          return std::ranges::find(plan.effects, fx.id) == plan.effects.end() ||
                 std::ranges::find(left_out, fx.id) != left_out.end();
        });
        for (auto& fx : isolated.effects)
          if (std::ranges::find(plan.scaffold_groups, fx.id) != plan.scaffold_groups.end()) fx.group_input = EffectGroupInput::object_original;
        if (graph_node)
          if (const auto container = retarget_fx_graph_output(isolated.effects, branch->group, endpoint_input); !container.empty())
            capture_endpoint = container;
        input_definitions.emplace(isolated.id.text(), definition->id);
        tag->definition = isolated.id; sampled.style_definitions_.push_back(std::move(isolated));
        reached = true; return false;
      });
      if (!reached) return {};
      for (const auto* mask : document.masks.masks_of(owner))
        if (!mask->component || std::ranges::find(left_out, *mask->component) != left_out.end() ||
            (std::ranges::find(plan.mask_targets, *mask->component) == plan.mask_targets.end() &&
            std::ranges::find(*document.effects.effect_entries(branch->definition), *mask->component, &EffectEntry::id) != document.effects.effect_entries(branch->definition)->end()))
          if (auto* object = sampled.mutable_object_of(mask->id)) object->enabled = false;
    } else if (stage == MaskStage::pre_fx) {
      // Pre-FX is the source owner's styled input, including its evaluated
      // children. Remove only this owner's FX, retaining child-source intent.
      if (const auto* appearance = sampled.appearance.appearance_of(source))
        for (const auto& tag_id : appearance->style_tags)
          if (auto* tag = sampled.mutable_find<StyleTagIntent>(tag_id))
            if (const auto* definition = sampled.appearance.find_style_definition(tag->definition)) {
              // Isolate this use of a shared Style. Entry identities still name
              // their authored components in this disposable render snapshot.
              auto input = *definition; input.id = make_uuid_v7(); input.effects.clear();
              input_definitions.emplace(input.id.text(), definition->id);
              tag->definition = input.id; sampled.style_definitions_.push_back(std::move(input));
            }
      // Its own Mask objects are FX of that output too.
      for (const auto* mask : document.masks.masks_of(source))
        if (auto* object = sampled.mutable_object_of(mask->id)) object->enabled = false;
    }
    RectangleEvaluator capture;
    capture.quality_ = quality_; capture.image_pixels_ = image_pixels_; capture.sound_audio_ = sound_audio_; capture.data_tables_ = data_tables_;
    capture.trim_frame_ = trim_frame_; capture.available_font_families_ = available_font_families_;
    capture.font_environment_generation_ = font_environment_generation_; capture.output_fonts_ = output_fonts_;
    capture.appearance_probe_depth_ = appearance_probe_depth_ + 1;
    capture.mask_pending_sources_ = mask_pending_sources_;
    capture.mask_sources_ = mask_sources_;
    capture.mask_source_document_ = &document;
    capture.mask_temporal_capture_ = mask_temporal_capture_;
    capture.appearance_probe_renderer_ = appearance_probe_renderer_;
    if (channel_view) {
      capture.graph_channel_views_[source] = GraphChannelView{std::string(channel), viewer};
      // The capture draws the Material's graph from this frame's graph results (its Rasterize
      // geometry): a subtree rebuild does not evaluate graphs itself.
      capture.graph_evaluation_ = graph_evaluation_;
    }
    EvaluationMetrics metrics;
    std::optional<EvaluationWarning> fatal, nonfatal;
    std::optional<Rect> dirty;
    EvaluatedScene result;
    if (!capture.rebuild_scene(eval_context(), sampled, board->id, metrics, fatal, nonfatal, dirty,
                              &owner, nullptr, &result, nullptr) || fatal) return {};
    const auto bind_time = [&](auto& styles) {
      for (auto& style : styles) for (auto& fx : style.effects)
        if (fx.type == EffectType::dither) fx.dither_frame = evolving_dither(fx.dither) ? std::floor(trim_frame_) : 0;
    };
    for (auto& item : result.items) bind_time(item.style_program);
    for (auto& scope : result.paint_scopes) bind_time(scope.filters);
    if (mask_temporal_capture_) {
      capture.scene_ = std::move(result);
      EvaluationResult temporal{&capture.scene_};
      capture.bind_echo_history(sampled, trim_frame_, board->id, temporal);
      result = std::move(capture.scene_);
      if (temporal.warning && !warning) warning = temporal.warning;
    }
    result.artboard_color = {0,0,0,0};
    for (auto& artboard : result.artboards) artboard.color = {0,0,0,0};
    const auto restore = [&](auto& styles) {
      for (auto& style : styles) if (const auto found = input_definitions.find(style.definition.text()); found != input_definitions.end()) {
        style.definition = found->second;
        if (branch && style.definition == branch->definition)
          for (auto& effect : style.effects) {
            effect.branch_output = effect.effect == capture_endpoint;
            effect.branch_uncomposited = effect.branch_output && uncomposited;
          }
        for (auto& entry : style.entries) entry.definition = found->second;
      }
    };
    for (auto& item : result.items) {
      restore(item.style_program);
      if (branch && uncomposited) update_appearance_visual_bounds(item);
      for (auto& entry : item.appearance_program)
        if (const auto found = input_definitions.find(entry.definition.text()); found != input_definitions.end()) entry.definition = found->second;
    }
    for (auto& scope : result.paint_scopes) restore(scope.filters);
    // The capture publication retains the original document's support status,
    // including hidden layers outside this source. Cache comparison includes its
    // settings and non-painted transport participants through their revisions.
    std::shared_ptr<const EvaluatedScene> retained;
    for (const auto& cached : mask_sources_)
      if (cached.source == source && cached.stage == stage && cached.uncomposited == uncomposited && cached.channel == channel &&
          cached.viewer == viewer && cached.scene && same_reference_scene(*cached.scene, result) &&
          // A Material channel feeds a mesh texture: its graph's sources (a Rasterize fill) must match too.
          // The capture's evaluator is new every time, so an unchanged outline is a new allocation:
          // the outlines are compared by content above, never by identity.
          (!channel_view || std::ranges::equal(cached.scene->items, result.items, [](const DrawItem& a, const DrawItem& b) {
            return same_draw_item_besides_outlines(a, b);
          }))) {
        retained = cached.scene; break;
      }
    if (!retained) retained = std::make_shared<const EvaluatedScene>(std::move(result));
    next.push_back({source, stage, uncomposited, retained, std::string(channel), viewer});
    return retained;
  };
  // Cryptomatte: the source's Cryptomatte layer images draw the matte of the picked names
  // (computed on the GPU from the layer's resident ranks); other source artwork and the
  // layer images' own FX do not contribute. Null when the source holds no such layer.
  std::erase_if(cryptomatte_scenes_, [](const CryptomatteSceneEntry& entry) { return entry.base.expired(); });
  const auto cryptomatte_scene = [&](const std::shared_ptr<const EvaluatedScene>& base,
                                     const std::vector<std::string>& mattes,
                                     bool display) -> std::shared_ptr<const EvaluatedScene> {
    for (const auto& entry : cryptomatte_scenes_)
      if (entry.base.lock() == base && entry.mattes == mattes && entry.display == display) return entry.scene;
    auto matte = std::make_shared<EvaluatedScene>(*base);
    matte->items.clear();
    matte->paint_scopes.clear();
    bool layers = false;
    for (const auto& item : base->items) {
      const auto* layer = item.image_pixels ? cryptomatte_image(*item.image_pixels) : nullptr;
      // A layer still decoding covers nothing until it arrives.
      if (!layer) { layers = layers || (!item.image_key.empty() && !item.image_pixels); continue; }
      auto drawn = item;
      drawn.style_program = {};
      drawn.appearance_program = {};
      drawn.stale = false;
      drawn.scan_cleanup.reset();
      const auto ids = cryptomatte_ids(*layer->data(), mattes);
      drawn.image_pixels = cryptomatte_pixels(*item.image_pixels, display ? cryptomatte_display(layer->data(), ids)
                                                                          : cryptomatte_matte(layer->data(), ids));
      matte->items.push_back(std::move(drawn));
      layers = true;
    }
    if (!layers) return {};
    std::shared_ptr<const EvaluatedScene> result = std::move(matte);
    cryptomatte_scenes_.push_back({base, mattes, display, result});
    return result;
  };
  bool reference_bounds_changed{};
  // The object whose FX are being bound; Focus Blur's Auto depth source starts there.
  std::optional<Uuid> binding_owner;
  // An FX Graph socket wired into a side input replaces that picker's source: it is not captured.
  const auto wired = [](const EvaluatedEffect& effect, std::string_view property) {
    return fx_graph_side_wired(effect.fx_graph_side_inputs, effect.type, property);
  };
  const auto bind = [&](std::vector<EvaluatedStyleProgram>& styles, Rect bounds, AffineTransform world, DrawItem* item) {
    for (auto& style : styles) for (auto& effect : style.effects) {
      if (effect.type == EffectType::transition && wired(effect, "transition.luma_source")) {
        effect.transition_scene.reset();
        continue;
      }
      if (effect.type == EffectType::transition && effect.transition_luma_source &&
          document.find_fx_branch_source(*effect.transition_luma_source)) {
        effect.transition_scene = effect.enabled ? capture_source(*effect.transition_luma_source,MaskStage::final_output) : nullptr;
        if (effect.transition_scene) effect.warning.reset();
        else if (effect.enabled) effect.warning = "Transition FX branch source unavailable";
        continue;
      }
      if (effect.type==EffectType::delta_keyer) {
        const auto capture=[&](const auto& id,auto& captured,std::string_view property) {
          captured.reset();
          if (!effect.enabled || !id || wired(effect,property)) return;
          captured=capture_source(*id,MaskStage::final_output);
          if (!captured) {
            effect.warning="Delta Keyer source unavailable";
            if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
          }
        };
        capture(effect.keyer_clean_plate,effect.keyer_plate_scene,"delta_keyer.clean_plate");
        capture(effect.keyer_solid_source,effect.keyer_solid_scene,"delta_keyer.solid_source");
        capture(effect.keyer_garbage_source,effect.keyer_garbage_scene,"delta_keyer.garbage_source");
        continue;
      }
      // Object Image of another object (procedural-materials.md 4.1): that object before or
      // after its FX, kept at its document position in this owner's space.
      if (effect.type == EffectType::object_image && effect.object_image_source && binding_owner &&
          *effect.object_image_source != *binding_owner) {
        effect.image_source_scene.reset();
        effect.image_source_bounds = {};
        if (!effect.enabled) continue;
        const auto stage = effect.object_image.stage == ObjectImageStage::rendered ? MaskStage::final_output
                                                                                   : MaskStage::pre_fx;
        effect.image_source_scene = capture_source(*effect.object_image_source, stage, true);
        const auto local = inverse(world);
        if (!effect.image_source_scene || !local) {
          effect.warning = "Object Image source unavailable; it draws nothing";
          if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
          continue;
        }
        effect.image_source_to_owner = *local;
        Rect extent;
        for (const auto& source : effect.image_source_scene->items) extent = united(extent, source.visual_bounds);
        for (const auto& scope : effect.image_source_scene->paint_scopes) extent = united(extent, scope.visual_bounds);
        effect.image_source_bounds = extent.empty() ? extent : transformed_bounds(extent, *local);
        reference_bounds_changed = true;
        continue;
      }
      if (effect.type == EffectType::fx_reference) {
        effect.fx_reference_scene.reset(); effect.fx_reference_bounds = {};
        if (!effect.enabled || !effect.fx_reference_source) continue;
        effect.fx_reference_scene = capture_source(*effect.fx_reference_source, MaskStage::final_output, true);
        if (!effect.fx_reference_scene) {
          effect.warning = "FX Reference output unavailable; filter bypassed";
          if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
        } else if (const auto local = inverse(world)) {
          Rect extent;
          for (const auto& source : effect.fx_reference_scene->items) extent = united(extent, source.visual_bounds);
          for (const auto& scope : effect.fx_reference_scene->paint_scopes) extent = united(extent, scope.visual_bounds);
          effect.fx_reference_bounds = transformed_bounds(extent, *local); reference_bounds_changed = true;
        }
        continue;
      }
      if (effect.type == EffectType::focus_blur) {
        // The depth Image is captured unchanged and drawn pixel-aligned in this
        // owner's working frame, like an FX Reference source.
        effect.focus_blur_depth_scene.reset();
        effect.focus_blur_depth_bounds = {};
        if (!effect.enabled) continue;
        const auto depth = resolve_focus_blur_depth_source(document, effect.focus_blur_source, binding_owner);
        if (depth) effect.focus_blur_depth_scene = capture_source(*depth, MaskStage::final_output, true);
        const auto* depth_field = focus_blur_depth_ai_field(document, effect.focus_blur_source, binding_owner);
        bool depth_pending{};
        effect.focus_blur_depth_ai = depth_field != nullptr;
        if (depth_field) {
          // AI distance has no real unit. It reads as meters, whatever Depth Unit says for depth passes.
          effect.focus_blur.depth_unit = FocusBlurDepthUnit::meters;
          const bool wait = quality_ == EvaluationQuality::final || PlaybackCache::on_worker();
          // Depth follows the picture this frame draws, which can lag the clock during playback and scrubbing.
          const ImagePixels* shown{};
          for (const auto& drawn : scene.items)
            if (depth_field->image_reference && drawn.image_pixels &&
                (drawn.owner == *depth_field->image_reference || drawn.source == *depth_field->image_reference)) {
              shown = drawn.image_pixels.get();
              break;
            }
          const auto sample = depth_ai_focus_sample(document, *depth_field, trim_frame_, image_resolver(), wait, shown,
                                                    video_analysis_stop_);
          effect.focus_blur_depth_scene = depth_ai_focus_scene(document, sample);
          depth_pending = sample.pending;
          if (depth_pending) optical_flow_pending_.value = true;
        }
        if (!effect.focus_blur_depth_scene) {
          // Frames still being analyzed pass through without a warning.
          if (!depth_pending) {
            effect.warning = depth_field ? "Depth of Field: the Depth (AI) Field has no depth yet"
                                         : "Depth of Field needs an Image showing a depth pass, or a Depth (AI) Field";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
          }
        } else if (const auto local = inverse(world)) {
          Rect extent;
          for (const auto& source : effect.focus_blur_depth_scene->items) extent = united(extent, source.visual_bounds);
          effect.focus_blur_depth_bounds = transformed_bounds(extent, *local);
        }
        // The artwork aperture, framed on its own extent; the renderer fits its light to the lens.
        effect.lens_scene.reset();
        if (effect.lens_source && !wired(effect, "focus_blur.aperture_source")) {
          effect.lens_scene = capture_source(*effect.lens_source, MaskStage::final_output);
          Rect aperture_extent;
          if (effect.lens_scene) {
            for (const auto& source : effect.lens_scene->items) aperture_extent = united(aperture_extent, source.visual_bounds);
            for (const auto& scope : effect.lens_scene->paint_scopes) aperture_extent = united(aperture_extent, scope.visual_bounds);
          }
          if (aperture_extent.empty()) {
            effect.lens_scene.reset();
            effect.warning = "Depth of Field aperture artwork unavailable; using the iris";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
          } else {
            effect.lens_origin = {aperture_extent.x + aperture_extent.width * .5, aperture_extent.y + aperture_extent.height * .5};
            effect.lens.frame_size = std::max(aperture_extent.width, aperture_extent.height) * 1.02;
            effect.lens.rim = 0;
          }
        }
        continue;
      }
      if (is_procedural_texture(effect.type)) {
        effect.texture_scene.reset();
        if (!effect.enabled) continue;
        // An FX Graph socket wired into Source replaces the picker's source.
        if (fx_graph_side_wired(effect.fx_graph_side_inputs, effect.type, texture_source_property(effect.type))) continue;
        if (effect.texture_source) {
          effect.texture_scene = capture_source(*effect.texture_source, MaskStage::final_output);
        }
        if ((effect.texture_source || effect.type == EffectType::texture_blend) && !effect.texture_scene) {
          effect.warning = "Choose an available texture image, artwork, or FX group branch";
          if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
        }
        continue;
      }
      if (effect.type == EffectType::st_map) {
        effect.st_map_scene.reset();
        if (!effect.enabled) continue;
        if (fx_graph_side_wired(effect.fx_graph_side_inputs, effect.type, "st_map.source_object")) continue;
        if (effect.st_map_source) {
          effect.st_map_scene = capture_source(*effect.st_map_source, MaskStage::final_output);
          const auto* branch = document.find_fx_branch_source(*effect.st_map_source);
          const auto owner = branch ? branch->owner : *effect.st_map_source;
          if (const auto matrix = document.world_matrix(owner)) effect.st_map_origin = transform_point(*matrix, {});
        }
        if (effect.st_map_source && !effect.st_map_scene) {
          effect.warning = "ST Map needs an available UV image, video, or FX group branch";
          if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
        }
        continue;
      }
      if (effect.type == EffectType::surface_map) {
        effect.surface_scene.reset();effect.surface_reflection_scene.reset();
        if (!effect.enabled) continue;
        const auto capture=[&](const auto& id,auto& captured,Point& origin,std::string_view property) {
          if (!id || wired(effect,property)) return;
          captured=capture_source(*id,MaskStage::final_output);
          if (const auto matrix=document.world_matrix(*id)) origin=transform_point(*matrix,{});
          if (!captured) {
            effect.warning="Surface Map source unavailable";
            if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
          }
        };
        if (effect.surface_map.source==SurfaceMapSource::object)
          capture(effect.surface_source,effect.surface_scene,effect.surface_origin,"surface_map.source_object");
        if (effect.surface_map.mode==SurfaceMapMode::refraction)
          capture(effect.surface_reflection_source,effect.surface_reflection_scene,effect.surface_reflection_origin,
                  "surface_map.reflection_object");
        if (effect.surface_map.source==SurfaceMapSource::object && !effect.surface_source &&
            !wired(effect,"surface_map.source_object")) {
          effect.warning="Surface Map needs a source image or live object";
          if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
        }
        continue;
      }
      if (effect.type == EffectType::light_wrap) {
        effect.light_wrap_scene.reset();effect.light_wrap_point_local.reset();
        if (!effect.enabled) continue;
        const auto warn=[&](const char* message) {
          effect.warning=message;if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
        };
        if (effect.light_wrap.source==LightWrapSource::object && !wired(effect,"light_wrap.source_object")) {
          if (effect.light_wrap_source) effect.light_wrap_scene=capture_source(*effect.light_wrap_source,MaskStage::final_output);
          if (!effect.light_wrap_scene)
            warn(effect.light_wrap_source ? "Light Wrap source unavailable" : "Light Wrap needs a light source image or live object");
        }
        if (effect.light_wrap.direction==LightWrapDirection::toward_point) {
          const auto target=effect.light_wrap_point ? document.world_matrix(*effect.light_wrap_point) : std::nullopt;
          const auto owner=inverse(world);
          if (target && owner) effect.light_wrap_point_local=transform_point(*owner,transform_point(*target,{}));
          else warn("Toward Point needs a light point object; wrapping all edges");
        }
        continue;
      }
      if (effect.type == EffectType::tone) {
        effect.tone_matte_scene.reset();effect.tone_light_point_local.reset();
        std::erase_if(effect.parameter_maps, [](const auto& map) { return map.property == "tone.matte"; });
        if (!effect.enabled) continue;
        const auto warn=[&](const char* message) {
          effect.warning=message;if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
        };
        if (effect.tone.matte==ToneMatte::source && wired(effect,"tone.matte_source")) {
          // The wired matte is drawn by the renderer.
        } else if (effect.tone.matte==ToneMatte::source) {
          const auto* field = effect.tone_matte_source ? document.find_field(*effect.tone_matte_source) : nullptr;
          if (field && spatial_effect_field(field->kind) && !bounds.empty()) {
            // Procedural matte: the Field's world-space value over the owner's bounds.
            FieldAssignment layer; layer.field_id = field->id;
            const auto sampler = prepare_field_stack_sampler(eval_context(), document, inverse(world).value_or(AffineTransform{}), {layer});
            const auto edge = quality_ == EvaluationQuality::interactive ? 128u : quality_ == EvaluationQuality::preview ? 256u : 512u;
            const auto width = std::max(2u, unsigned(std::ceil(edge * bounds.width / std::max(bounds.width, bounds.height))));
            const auto height = std::max(2u, unsigned(std::ceil(edge * bounds.height / std::max(bounds.width, bounds.height))));
            auto pixels = std::make_shared<std::vector<float>>(std::size_t(width) * height);
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
              const Point p{bounds.x + (x + .5) * bounds.width / width, bounds.y + (y + .5) * bounds.height / height};
              (*pixels)[std::size_t(y) * width + x] = float(std::clamp(sampler.evaluate(1, p).weighted(), 0., 1.));
            }
            effect.parameter_maps.push_back({"tone.matte", bounds, width, height, 0, 1, 1, std::move(pixels), 0, 1});
          } else if (field) warn("Tone needs a spatial Field matte");
          else if (effect.tone_matte_source) {
            effect.tone_matte_scene=capture_source(*effect.tone_matte_source,MaskStage::final_output);
            if (!effect.tone_matte_scene) warn("Tone matte source unavailable");
          } else warn("Tone needs a matte source: a drawn object, Drawing Layer or spatial Field");
        } else if (effect.tone.direction==ToneLightDirection::toward_point) {
          const auto target=effect.tone_light_point ? document.world_matrix(*effect.tone_light_point) : std::nullopt;
          const auto owner=inverse(world);
          if (target && owner) effect.tone_light_point_local=transform_point(*owner,transform_point(*target,{}));
          else warn("Toward Point needs a light point object");
        }
        continue;
      }
      if (effect.type == EffectType::refine_matte) {
        effect.refine_matte_keep_scene.reset();effect.refine_matte_remove_scene.reset();
        std::erase_if(effect.parameter_maps, [](const auto& map) {
          return map.property == kRefineMatteKeepMap || map.property == kRefineMatteRemoveMap ||
              map.property == kRefineMatteSegmentationMap;
        });
        if (!effect.enabled) continue;
        const auto warn=[&](const char* message) {
          effect.warning=message;if (!warning) warning=EvaluationWarning{effect.effect,*effect.warning,false};
        };
        // Spatial Fields become owner-space coverage maps; drawn objects render live.
        const auto hint=[&](const std::optional<Uuid>& id,std::string_view map,auto& scene) {
          const auto* field = id ? document.find_field(*id) : nullptr;
          if (field && spatial_effect_field(field->kind) && !bounds.empty()) {
            FieldAssignment layer; layer.field_id = field->id;
            const auto sampler = prepare_field_stack_sampler(eval_context(), document, inverse(world).value_or(AffineTransform{}), {layer});
            const auto edge = quality_ == EvaluationQuality::interactive ? 256u : quality_ == EvaluationQuality::preview ? 512u : 1024u;
            const auto width = std::max(2u, unsigned(std::ceil(edge * bounds.width / std::max(bounds.width, bounds.height))));
            const auto height = std::max(2u, unsigned(std::ceil(edge * bounds.height / std::max(bounds.width, bounds.height))));
            auto pixels = std::make_shared<std::vector<float>>(std::size_t(width) * height);
            for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x) {
              const Point p{bounds.x + (x + .5) * bounds.width / width, bounds.y + (y + .5) * bounds.height / height};
              (*pixels)[std::size_t(y) * width + x] = float(std::clamp(sampler.evaluate(1, p).weighted(), 0., 1.));
            }
            effect.parameter_maps.push_back({std::string(map), bounds, width, height, 0, 1, 1, std::move(pixels), 0, 1});
          } else if (field) warn("Refine Matte hints need a spatial Field");
          else if (id) {
            scene=capture_source(*id,MaskStage::final_output);
            if (!scene) warn("Refine Matte hint source unavailable");
          }
        };
        hint(effect.refine_matte_keep,kRefineMatteKeepMap,effect.refine_matte_keep_scene);
        hint(effect.refine_matte_remove,kRefineMatteRemoveMap,effect.refine_matte_remove_scene);
        if (!effect.refine_matte_keep && !effect.warning)
          warn("Refine Matte needs a Keep hint: a spatial Field, drawn object or Drawing Layer");
        // Scribbles segment the owner's input, rendered with only the FX before this one.
        const bool keeps = effect.refine_matte_keep_scene || std::ranges::any_of(effect.parameter_maps,
            [](const auto& map) { return map.property == kRefineMatteKeepMap; });
        const auto& segment = appearance_probe_renderer_.refine_matte_segmentation;
        // An image still decoding draws a placeholder; it is segmented once it arrives.
        const bool loading = item && !item->image_key.empty() && !item->image_pixels && !item->video_retime;
        if (item && segment && keeps && !loading && effect.refine_matte.hints == RefineMatteHints::scribbles && !bounds.empty()) {
          const auto style_index = std::size_t(&style - styles.data());
          const auto effect_index = std::size_t(&effect - style.effects.data());
          auto source = std::make_shared<DrawItem>(*item);
          auto prefix = source->style_program.view();
          prefix.resize(style_index + 1); prefix.back().effects.resize(effect_index);
          source->style_program = std::move(prefix);
          const auto result = segment({document.id(), document.mutation_revision(), trim_frame_, quality_, effect.effect,
              std::move(source), std::make_shared<const EvaluatedEffect>(effect), bounds});
          if (result.mask) effect.parameter_maps.push_back({std::string(kRefineMatteSegmentationMap), result.bounds,
              result.width, result.height, 0, 1, 1, result.mask, 0, 1});
          if (result.pending) item->image_pending = true;
          if (result.warning && !effect.warning) warn(result.warning->c_str());
        }
        continue;
      }
      if (effect.type == EffectType::lens_flare) {
        // Mask-object occluders: only the captures whose artwork reaches the light's
        // disc are kept, so an occluder far from the light costs nothing.
        effect.lens_flare_occluder_scenes.clear();
        effect.lens_flare_dirt_stage.reset();
        effect.lens_flare_dirt_scene.reset();
        effect.lens_flare_dirt_rect = {};
        const auto* flare = effect.lens_flare_render.data.get();
        if (!effect.enabled || !flare || flare->instances.empty()) continue;
        // A live Dirt Image: an FX output feeds the dirt whatever its own opacity and
        // blend are, so a group at 0 % can drive the dirt without showing in the image.
        // An earlier stage of this stack is reused as it renders, which costs no capture:
        // capturing an FX Layer would evaluate and draw everything it reaches once more.
        // An Image or video covers the lens frame like a still image does, so adding an
        // FX to it never moves it; other artwork is read where it lies over the artboard.
        if (flare->dirt.live_source && effect.lens_flare_dirt_image && !wired(effect, "lens_flare.dirt_image")) {
          const auto& source = *effect.lens_flare_dirt_image;
          const auto* branch = document.find_fx_branch_source(source);
          if (branch) effect.lens_flare_dirt_stage = lens_flare_stack_dirt_stage(styles, style, effect, *branch, binding_owner);
          if (!effect.lens_flare_dirt_stage)
            effect.lens_flare_dirt_scene = capture_source(source, MaskStage::final_output, branch != nullptr);
          if (!effect.lens_flare_dirt_stage && !effect.lens_flare_dirt_scene) {
            effect.warning = "Lens Flare Dirt Image source unavailable";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
          }
          const auto owner = branch ? branch->owner : source;
          const auto* image = document.raster.find_image(owner);
          const auto matrix = image ? document.world_matrix(owner) : std::nullopt;
          // A world rect: the flare's frame is in artboard units.
          const auto world_frame = transformed_bounds(flare->frame, flare->artboard_to_world);
          effect.lens_flare_dirt_rect = matrix
              ? transformed_bounds(Rect{-image->width * .5, -image->height * .5, image->width, image->height}, *matrix)
              : world_frame;
          if (effect.lens_flare_dirt_rect.empty()) effect.lens_flare_dirt_rect = world_frame;
        }
        // A population (LF-4a) keeps the captures that reach any light's disc (in world
        // units, like the captured artwork).
        std::vector<Rect> discs;
        const auto world_disc = [&](Point centre, double radius) {
          return transformed_bounds(Rect{centre.x - radius, centre.y - radius, 2 * radius, 2 * radius},
                                    flare->artboard_to_world);
        };
        if (flare->lights.empty()) discs.push_back(world_disc(flare->light, flare->occlusion.radius));
        for (const auto& light : flare->lights) discs.push_back(world_disc(light.position, light.occlusion.radius));
        for (const auto& occluder : effect.lens_flare_occluders) {
          if (!occluder.object) continue;
          auto captured = capture_source(*occluder.object, MaskStage::final_output);
          if (!captured) {
            effect.warning = "Lens Flare occluder unavailable";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
            continue;
          }
          Rect extent;
          for (const auto& source : captured->items) extent = united(extent, source.visual_bounds);
          for (const auto& scope : captured->paint_scopes) extent = united(extent, scope.visual_bounds);
          const bool reaches = !extent.empty() && std::ranges::any_of(discs, [&](const Rect& disc) {
            return extent.x <= disc.x + disc.width && disc.x <= extent.x + extent.width &&
                extent.y <= disc.y + disc.height && disc.y <= extent.y + extent.height;
          });
          if (reaches) effect.lens_flare_occluder_scenes.push_back(std::move(captured));
        }
        continue;
      }
      // Lens Blur's aperture source.
      if (effect.type == EffectType::lens_blur) {
        effect.lens_scene.reset();
        if (effect.enabled && effect.lens_source && !wired(effect, "lens.source")) {
          effect.lens_scene = capture_source(*effect.lens_source, MaskStage::final_output);
          if (const auto matrix = document.world_matrix(*effect.lens_source))
            effect.lens_origin = transform_point(*matrix, {});
          if (!effect.lens_scene) {
            effect.warning = "Lens Blur aperture unavailable; using a circular aperture";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
          }
        }
        continue;
      }
      if (effect.type == EffectType::hsv_curves) effect.hsv_preview = effect_compare_masks_ &&
          std::ranges::find(effect_compare_targets_, EffectSelection{style.definition, effect.effect}) != effect_compare_targets_.end();
      if (effect.type != EffectType::mask) continue;
      effect.mask_preview = effect_compare_masks_ && std::ranges::find(effect_compare_targets_,
          EffectSelection{style.definition, effect.effect}) != effect_compare_targets_.end();
      // Mask objects display by their own id (the binding's effect and tag).
      effect.mask_display = effect.tag == effect.effect && std::ranges::find(mask_display_targets_, effect.effect) !=
          mask_display_targets_.end() ? mask_display_ : MaskDisplay::none;
      effect.mask_display_combined = effect.mask_display != MaskDisplay::none && mask_display_combined_;
      effect.mask_scene.reset();
      effect.mask_display_scene.reset();
      std::erase_if(effect.parameter_maps, [](const auto& map) { return map.property == "mask.coverage"; });
      if (!effect.enabled || effect.mask.strength <= 0 || !effect.mask_source) continue;
      if (const auto* field = document.find_field(*effect.mask_source)) {
        if (!spatial_effect_field(field->kind) || bounds.empty()) {
          effect.warning = "Mask needs a spatial Field"; continue;
        }
        FieldAssignment layer; layer.field_id = field->id;
        const auto source_world = compose(inverse(effect.mask_offset).value_or(AffineTransform{}), world);
        const auto sampler = prepare_field_stack_sampler(eval_context(), document, inverse(source_world).value_or(AffineTransform{}), {layer});
        // Coverage is the Field's weight of full coverage. The shared FX-parameter
        // raster renders a Noise Field per pixel on the GPU instead of a CPU grid
        // every frame (and every replay step of a temporal FX downstream).
        static constexpr EffectFieldTarget coverage{"mask.coverage", "Coverage", 1, 0, 1, 0};
        EvaluatedEffect::ParameterMap map{"mask.coverage", bounds, 0, 0, 0, 1, 1, {}, 0, 1};
        sample_effect_field_maps(sampler, {&coverage, 1}, {&layer, 1}, {&map, 1}, bounds, quality_, false, true);
        effect.parameter_maps.push_back(std::move(map));
      } else {
        // A render's alpha is captured without its owner's FX (it applies at their input).
        const bool render_alpha = effect.mask.premultiplied && !document.find_fx_branch_source(*effect.mask_source);
        effect.mask_scene = capture_source(*effect.mask_source, effect.mask.stage, render_alpha);
        if (effect.mask_scene && effect.mask.interpretation == MaskInterpretation::cryptomatte) {
          if (const auto preview = std::ranges::find(cryptomatte_preview_, effect.effect,
                  &std::pair<Uuid, std::vector<std::string>>::first); preview != cryptomatte_preview_.end())
            effect.mask_mattes = preview->second;
          const auto captured = effect.mask_scene;
          effect.mask_scene = cryptomatte_scene(captured, effect.mask_mattes, false);
          if (effect.mask_display == MaskDisplay::id_colors)
            effect.mask_display_scene = cryptomatte_scene(captured, effect.mask_mattes, true);
          if (!effect.mask_scene) {
            effect.warning = "A Cryptomatte Mask needs a Cryptomatte layer image as its Source; binding bypassed";
            if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
            continue;
          }
        }
        if (!effect.mask_scene) {
          effect.warning = "Mask source unavailable; binding bypassed";
          if (!warning) warning = EvaluationWarning{effect.effect, *effect.warning, false};
        }
      }
    }
  };
  for (auto& item : scene.items) {
    if (std::ranges::none_of(item.style_program.view(), [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& effect) {
            return is_procedural_texture(effect.type) || effect.type == EffectType::fx_reference || effect.type == EffectType::mask ||
                (effect.type == EffectType::object_image && effect.object_image_source) || effect.type == EffectType::lens_blur || effect.type == EffectType::surface_map || effect.type == EffectType::st_map ||
                effect.type == EffectType::focus_blur ||
                effect.type==EffectType::delta_keyer || effect.type==EffectType::light_wrap || effect.type==EffectType::tone ||
                effect.type==EffectType::refine_matte || effect.type==EffectType::transition ||
                (effect.type == EffectType::lens_flare && (!effect.lens_flare_occluders.empty() || effect.lens_flare_dirt_image));
          });
        })) continue;
    const auto local = inverse(item.world_matrix);
    binding_owner = item.owner;
    bind(item.style_program.edit(), local ? transformed_bounds(item.visual_bounds, *local) : item.local_bounds, item.world_matrix, &item);
    if (std::ranges::any_of(item.style_program.view(), [](const auto& style) {
          return std::ranges::any_of(style.effects, [](const auto& fx) {
            return bool(fx.fx_reference_scene) || (fx.type == EffectType::object_image && fx.object_image_source);
          });
        })) {
      update_appearance_visual_bounds(item);
      bind_effect_fields(eval_context(), document, item, scene.quality);
    }
  }
  for (auto& scope : scene.paint_scopes) {
    binding_owner = scope.owner;
    bind(scope.filters, scope.visual_bounds, {}, nullptr);
  }
  if (reference_bounds_changed) for (std::size_t index = scene.paint_scopes.size(); index-- > 0;) {
    auto& scope = scene.paint_scopes[index];
    for (auto item = scope.begin; item < scope.end; ++item)
      scope.input_bounds = united(scope.input_bounds, scene.items[item].visual_bounds);
    for (auto child = index + 1; child < scene.paint_scopes.size(); ++child) {
      const auto& nested = scene.paint_scopes[child];
      if (nested.begin >= scope.end) break;
      if (nested.begin >= scope.begin && nested.end <= scope.end)
        scope.input_bounds = united(scope.input_bounds, nested.visual_bounds);
    }
    bind_effect_fields(eval_context(), document, scope, scene.quality);
  }
  // A Mask's transform box frames its displayed coverage in Mask-local space.
  if (!document.masks.all().empty()) {
    std::erase_if(scene.manipulation_proxies, [&](const ManipulationProxy& proxy) {
      return document.masks.find(proxy.owner) != nullptr;
    });
    std::vector<Uuid> framed;
    const auto frame = [&](const auto& styles) {
      for (const auto& style : styles) for (const auto& effect : style.effects) {
        if (effect.tag != effect.effect || !effect.mask_scene || std::ranges::find(framed, effect.effect) != framed.end())
          continue;
        const auto world = document.world_matrix(effect.effect);
        const auto local = world ? inverse(*world) : std::nullopt;
        if (!document.masks.find(effect.effect) || !local) continue;
        Rect coverage;
        for (const auto& source : effect.mask_scene->items) coverage = united(coverage, source.visual_bounds);
        if (coverage.empty()) continue;
        framed.push_back(effect.effect);
        ManipulationProxy proxy;
        proxy.owner = effect.effect;
        proxy.local_bounds = transformed_bounds(coverage, compose(*local, effect.mask_offset));
        proxy.world_matrix = *world;
        scene.manipulation_proxies.push_back(std::move(proxy));
      }
    };
    for (const auto& item : scene.items) frame(item.style_program.view());
    for (const auto& scope : scene.paint_scopes) frame(scope.filters);
  }
  scene.fx_stage_previews.clear();
  if (publication_owner)
    for (const auto& source : fx_stage_preview_)
      if (auto captured = capture_source(source.stage.id, MaskStage::final_output, false, &source.stage, source.input))
        scene.fx_stage_previews.emplace_back(source, std::move(captured));
  // Material channels the meshes (and the 3D Preview panel) read (sections 9 and 10 of
  // procedural-materials.md), captured like any source with the Material showing that
  // channel; no pixels are read back.
  scene.material_channels.clear();
  if (publication_owner) {
    auto requests = material_channel_requests(scene);
    for (const auto& request : material_channel_preview_)
      if (std::ranges::find(requests, request.key, &MaterialChannelRequest::key) == requests.end())
        requests.push_back(request);
    std::vector<PackedChannelsEntry> packed_channels;
    for (const auto& request : requests) {
      const auto channel_capture = [&](const std::string& name) -> std::shared_ptr<const EvaluatedScene> {
        if (name.empty()) return nullptr;
        return capture_source(request.material, MaskStage::final_output, true, nullptr, false, name);
      };
      // A packed capture of the same two channel captures keeps its scene, so the renderers
      // keep its texture.
      const auto packed_capture = [&]() -> std::shared_ptr<const EvaluatedScene> {
        auto metallic = channel_capture(request.channel);
        auto roughness = channel_capture(request.secondary);
        const auto kept = std::ranges::find_if(packed_material_channels_, [&](const PackedChannelsEntry& entry) {
          return entry.key == request.key && entry.metallic == metallic && entry.roughness == roughness;
        });
        auto packed = kept != packed_material_channels_.end()
            ? kept->scene
            : pack_material_channels(request.material, metallic, roughness);
        if (packed) packed_channels.push_back({request.key, std::move(metallic), std::move(roughness), packed});
        return packed;
      };
      auto captured = !request.viewer.empty()
          ? capture_source(request.material, MaskStage::final_output, true, nullptr, false, {}, request.viewer)
          : request.packed ? packed_capture()
                           : channel_capture(request.channel);
      if (captured) scene.material_channels.emplace_back(request.key, std::move(captured));
    }
    packed_material_channels_ = std::move(packed_channels);
  }
  // The active scene owns its sources; retain at most sixteen for cross-frame
  // equivalence reuse. Repeated bindings in this publication share one capture.
  if (publication_owner) {
    std::uint64_t bytes{};
    mask_sources_.clear();
    for (auto entry = next.rbegin(); entry != next.rend() && mask_sources_.size() < 16; ++entry) {
      const auto cost = playback_scene_size(*entry->scene);
      if (bytes + cost > 64U * 1024U * 1024U) continue;
      bytes += cost; mask_sources_.push_back(*entry);
    }
    mask_pending_sources_.reset();
  }
}
