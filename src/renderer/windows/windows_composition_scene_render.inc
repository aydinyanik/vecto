#ifdef VECTO_PRODUCT_SCENE
  void prepare_product_frame(Generation& generation, UINT index) {
      // Tiles and FX layer identities follow every scene, including cached frames.
      artwork_tiles_.observe(*scene_);
      scope_identities_.observe(*scene_);
      const auto signature = playback_cache_.view(camera_, logical_width_, logical_height_, device_scale_, overlay_ ? &*overlay_ : nullptr);
      if (auto image = playback_cache_.frame(*scene_, signature, context_.get(), {camera_, logical_width_, logical_height_,
              device_scale_, generation.size.width, generation.size.height, overlay_ ? &*overlay_ : nullptr, nullptr})) {
        preview_source_ = std::move(image); invalidate_color_samples(true);
        presented_replays_ = vecto::renderer::datamosh_replays(*scene_);
        view_changed_ = true; // next miss must repaint working buffers
        return;
      }
      vecto::renderer::PlaybackRenderScope playback_scope(playback_cache_, scene_->playback, signature);
      if (view_changed_ || sampled_scene_generation_ != scene_->generation || sampled_scene_identity_ != scene_->paint_identity ||
          sampled_width_ != generation.size.width || sampled_height_ != generation.size.height) {
        invalidate_color_samples(true);
        sampled_scene_generation_ = scene_->generation;
        sampled_scene_identity_ = scene_->paint_identity;
        sampled_width_ = generation.size.width; sampled_height_ = generation.size.height;
      }
      // Overlays and chrome draw on the presented image, so only scene changes,
      // view changes and renderer-side stages invalidate retained working buffers.
      // Positional playback effect addresses need every effect drawn.
      const bool content_reset = (vecto::core::PlaybackCache::instance().valid(scene_->playback) && !signature.empty()) ||
          view_changed_ || provisional_reset_ ||
          vecto::application::HistogramService::instance().needs_render(scene_->playback.session_id);
      const auto* overlay = overlay_ ? &*overlay_ : nullptr;
      auto damage = generation.damage_planner.plan(index, *scene_, overlay,
          {camera_, logical_width_, logical_height_, device_scale_}, content_reset);
      if (damage.skip) {
        // This buffer already shows the scene; only the overlay changed.
        preview_source_ = generation.working_surfaces[index]->makeImageSnapshot();
        presented_replays_ = vecto::renderer::datamosh_replays(*scene_);
        ++metrics_.presentation_only_frames;
        return;
      }
      // A Datamosh catch-up (pause after cached playback, scrub, seek) must not
      // present its intermediate states. While the image on screen shows the same
      // simulated content and view, keep it until the replay converges; edits make
      // new replays and still show progress live, so manipulation is never frozen.
      auto held = !view_changed_ && preview_source_ && vecto::renderer::same_datamosh_replays(presented_replays_, *scene_) &&
          vecto::renderer::datamosh_catch_up_pending(*scene_, *generation.working_surfaces[index]->getCanvas())
          ? preview_source_ : sk_sp<SkImage>{};
      // Release the previous snapshot before drawing so a snapshot of this buffer
      // retained by nothing else cannot force a whole-surface copy-on-write.
      preview_source_.reset();
      const vecto::renderer::ProgressiveDrawScope progressive;
      const vecto::renderer::SceneDrawOverrides overrides{.damage = &damage, .scopes = &scope_identities_};
      auto& working = *generation.working_surfaces[index]->getCanvas();
      // Timeline playback changes every frame; histogram renders draw each item once.
      const bool tiles_allowed = !playback_pacing_ &&
          !vecto::application::HistogramService::instance().needs_render(scene_->playback.session_id);
      const auto tiled = tiles_allowed ? artwork_tiles_.draw(working, *scene_,
          {camera_, logical_width_, logical_height_, device_scale_, generation.size.width, generation.size.height,
           working_sample_count_},
          overlay, damage, &text_raster_cache_, &retained_appearance_cache_, &scope_identities_) : std::nullopt;
      const auto draw = tiled ? *tiled : vecto::renderer::draw_evaluated_scene(
          working, *scene_, generation.size.width, generation.size.height, camera_,
          logical_width_, logical_height_, device_scale_, &text_raster_cache_, &retained_appearance_cache_,
          overlay, false, nullptr, &overrides);
      metrics_.artwork_tile_renders = artwork_tiles_.renders();
      metrics_.artwork_tile_reuses = artwork_tiles_.reuses();
      metrics_.artwork_tile_bytes = artwork_tiles_.bytes();
      if (!damage.full_redraw) ++metrics_.partial_redraw_frames;
      metrics_.scene_items_visited += draw.items_visited;
      metrics_.instance_records += draw.instance_records;
      metrics_.instance_batches += draw.instance_batches;
      metrics_.skia_path_resources_created += draw.path_resources_created;
      metrics_.skia_path_resources_updated += draw.path_resources_updated;
      metrics_.text_raster_cache_hits += draw.text_raster_cache_hits;
      metrics_.text_raster_cache_misses += draw.text_raster_cache_misses;
      metrics_.text_raster_cache_evictions += draw.text_raster_cache_evictions;
      metrics_.text_raster_cache_bytes = draw.text_raster_cache_bytes;
      metrics_.scene_draw_calls += draw.draw_calls;
      metrics_.image_uploads += draw.image_uploads;
      metrics_.paint_refine_pending = draw.paint_refine_pending;
      metrics_.image_upload_bytes += draw.image_upload_bytes;
      metrics_.image_cache_hits += draw.image_cache_hits;
      metrics_.effect_cache_hits += draw.effect_cache_hits;
      metrics_.effect_cache_misses += draw.effect_cache_misses;
      metrics_.effect_cache_evictions += draw.effect_cache_evictions;
      metrics_.effect_surface_allocations += draw.effect_surface_allocations;
      metrics_.effect_surface_failures += draw.effect_surface_failures;
      metrics_.camera_lens_layers = draw.camera_lens_layers; metrics_.camera_lens_fallbacks = draw.camera_lens_fallbacks;
      metrics_.material_cache_misses += draw.material_tile_cache_misses;
      metrics_.material_sampled_pixels += draw.material_sampled_pixels;
      metrics_.interactive_readbacks += draw.gpu_readbacks;
      if (draw.effect_cache_hits || draw.effect_cache_misses)
        metrics_.effect_cache_bytes = draw.effect_cache_bytes;
      if (draw.material_tile_cache_hits || draw.material_tile_cache_misses)
        metrics_.material_cache_bytes = draw.material_tile_cache_bytes;
      metrics_.retained_cache_bytes = retained_appearance_cache_.bytes();
      metrics_.last_renderer_duration_ms = draw.duration_ms;
      generation.damage_planner.drawn(index, *scene_, overlay, damage);
      view_changed_ = false;
      provisional_reset_ = draw.provisional_effect_stages != 0 || draw.paint_refine_pending;
      if (held && draw.provisional_effect_stages) preview_source_ = std::move(held);
      else {
        preview_source_ = generation.working_surfaces[index]->makeImageSnapshot();
        presented_replays_ = vecto::renderer::datamosh_replays(*scene_);
      }
      playback_scope.finish(preview_source_, !draw.effect_surface_failures && !draw.provisional_effect_stages);
  }
  bool service_playback_cache() {
    if (!healthy() || !active_ || !scene_ || active_->working_surfaces.empty()) return false;
    const vecto::renderer::RenderCacheScope caches(shared_->caches);
    playback_cache_.idle(context_.get(), *active_->working_surfaces.front(), *scene_, camera_,
        logical_width_, logical_height_, device_scale_, overlay_ ? &*overlay_ : nullptr);
    return playback_cache_.backlog();
  }
  // Another project: reuse nothing kept for its document (shared renderer caches: TODO_WINDOWS.md).
  void document_changed() {
    playback_cache_.reset(); preview_source_.reset(); text_raster_cache_.clear(); retained_appearance_cache_.clear();
    artwork_tiles_.clear(); scope_identities_.clear();
    if (active_) active_->damage_planner.invalidate();
  }
#endif
