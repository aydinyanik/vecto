      if (const auto* video = document.raster.find_image(node); video && video->video &&
          !video_source_time(document, *video, trim_frame_ / document.timeline(artboard.id).fps)) return {};
      if (const auto* group = document.find_group(node); !root_transform && group && group->recording) {
        const auto& overlay = *group->recording;
        const auto* video = document.raster.find_image(overlay.video);
        if (!video || !video->video || !video->recording_source) {
          set_nonfatal({node, "Recording input unavailable — relink the Video to a complete take", false}); return {};
        }
        const auto time = video_source_time(document, *video, trim_frame_ / document.timeline(artboard.id).fps);
        if (!time) return {};
        const auto input = video->recording_source->sample(*time, overlay.click_duration);
        if (!input.error.empty()) { set_nonfatal({node, input.error, false}); return {}; }
        const auto world = document.world_matrix(video->id);
        if (!world) return {};
        std::optional<RecordingMotionPoint> cleaned;
        if (overlay.kind == RecordingOverlayKind::cursor && recording_cleanup_active(overlay.cleanup) &&
            (!overlay.cleanup.range || (*time >= overlay.cleanup.range->first && *time <= overlay.cleanup.range->last))) {
          // One bounded disposable tile per evaluation thread, keyed by immutable
          // source identity, sampled settings, clip bounds and source neighborhood.
          thread_local RecordingMotionCache cache;
          const auto motion=cache.evaluate(video->recording_source,overlay.cleanup,*time,
              video->video->source_in,video_source_out(*video->video));
          if (!motion->error.empty()) { set_nonfatal({node,motion->error,false}); return {}; }
          cleaned=motion->at(*time);
        }
        EvaluatedBranch output;
        auto events = overlay.kind == RecordingOverlayKind::cursor ? std::vector<RecordingInput>{} : input.presses;
        if (overlay.kind == RecordingOverlayKind::cursor && input.pointer) events.push_back(*input.pointer);
        if (events.size() > 256) { set_nonfatal({node, "Click artwork exceeds the 256 simultaneous-pulse budget", false}); return {}; }
        for (const auto& event : events) {
          if (!event.width || !event.height || (overlay.kind == RecordingOverlayKind::clicks && event.microseconds < video->video->source_in*1000000.)) continue;
          TransformIntent placement;
          const auto desktop=cleaned && recording_same_mapping(event,cleaned->input)
              ? cleaned->clean : Point{double(event.x),double(event.y)};
          placement.position = recording_video_point(event,desktop,video->width,video->height);
          const double age = std::clamp((*time-event.microseconds/1000000.)/overlay.click_duration, 0., 1.);
          if (overlay.kind == RecordingOverlayKind::clicks) placement.scale = {1+age, 1+age};
          TransformIntent hotspot; hotspot.position = {-overlay.hotspot.x, -overlay.hotspot.y};
          const auto matrix = compose(compose(compose(*world, affine_from(placement)), affine_from(group->transform)), affine_from(hotspot));
          auto branch = evaluate_node(node, matrix, owner_override, true, false, include_hidden, parent_paint_visible);
          if (overlay.kind == RecordingOverlayKind::clicks)
            for (auto& item : branch.items.edit()) item.composite_scopes.push_back({node, 1-age, BlendMode::normal});
          output.items.append(std::move(branch.items));
          output.manipulation_proxies.insert(output.manipulation_proxies.end(),
              std::make_move_iterator(branch.manipulation_proxies.begin()), std::make_move_iterator(branch.manipulation_proxies.end()));
        }
        return output;
      }
