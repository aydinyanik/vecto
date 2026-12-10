  {
    const auto physical = [&](core::Point world) {
      const auto p = projection.world_to_physical(world);
      return SkPoint::Make(static_cast<float>(p.x), static_cast<float>(p.y));
    };
    for (const auto& path : overlay.motion_paths) {
      if (!path || path->stationary) continue;
      const bool active = overlay.active_motion_path == path->owner;
      paint.setColor(SkColorSetRGB(91, 177, 239));
      paint.setStyle(SkPaint::kStroke_Style);
      paint.setStrokeWidth(static_cast<float>((active ? 1.6 : 1.1)*device_scale));
      {
        RenderStageTimer timer(timings ? &timings->motion_lines_ms : nullptr);
        struct LineChunk final {
          std::array<SkPoint, 65> points;
          std::size_t count;
          bool straight;
          bool starts_contour;
        };
        std::size_t i = 1;
        const auto prepare_chunk = [&](LineChunk& chunk) {
          const auto scan_start = i;
          while (i < path->samples.size()) {
            const auto& a = path->samples[i-1]; const auto& b = path->samples[i];
            if (a.valid && b.valid && !b.break_before) break;
            ++i;
          }
          if (i >= path->samples.size()) return false;
          chunk.starts_contour = i == 1 || i != scan_start;
          const auto& a = path->samples[i-1];
          auto& points = chunk.points;
          points[0] = physical(a.world);
          std::size_t count = 1;
          while (i < path->samples.size() && count < points.size()) {
            const auto& from = path->samples[i-1]; const auto& to = path->samples[i];
            if (!from.valid || !to.valid || to.break_before) break;
            points[count++] = physical(to.world);
            ++i;
            if (!to.keys.empty()) break;
          }
          chunk.count = count;
          chunk.straight = detail::motion_line_chunk_is_straight({points.data(), count});
          return true;
        };
        auto* attribution = timings && timings->motion_line_attribution_enabled ? timings : nullptr;
        PreparedMotionLine prepared;
        {
          RenderStageTimer prepare_timer(attribution ? &attribution->motion_line_prepare_ms : nullptr);
          const auto cached = motion_line_cache ? motion_line_cache->find(path) : std::nullopt;
          if (cached) {
            prepared = *cached;
            if (attribution) ++attribution->motion_line_cache_hits;
          } else {
            if (attribution && motion_line_cache) ++attribution->motion_line_cache_misses;
            // Only unavailable/broken edges start new contours. Key and reduction
            // boundaries remain joined, exactly as in the uncached path.
            SkPathBuilder builder;
            LineChunk chunk;
            while (prepare_chunk(chunk)) {
              if (chunk.starts_contour) builder.moveTo(chunk.points[0]);
              if (chunk.straight) builder.lineTo(chunk.points[chunk.count-1]);
              else for (std::size_t point = 1; point < chunk.count; ++point)
                builder.lineTo(chunk.points[point]);
              prepared.segments += chunk.count - 1;
              ++prepared.chunks;
              prepared.straight_chunks += chunk.straight ? 1 : 0;
            }
            prepared.path = builder.detach();
            if (motion_line_cache) motion_line_cache->insert(path, prepared);
          }
        }
        if (attribution) {
          attribution->motion_line_segments += prepared.segments;
          attribution->motion_line_chunks += prepared.chunks;
          attribution->motion_line_straight_chunks += prepared.straight_chunks;
        }
        if (!prepared.path.isEmpty()) {
          RenderStageTimer submit_timer(attribution ? &attribution->motion_line_submit_ms : nullptr);
          canvas.drawPath(prepared.path, paint);
          if (attribution) {
            ++attribution->motion_line_draws;
            ++attribution->motion_line_batches;
          }
        }
      }
      RenderStageTimer marker_timer(timings ? &timings->motion_markers_ms : nullptr);
      std::vector<SkPoint> dots;
      paint.setStyle(SkPaint::kFill_Style);
      for (const auto& sample : path->samples) {
        if (!sample.valid || (!sample.timing_dot && sample.keys.empty())) continue;
        const auto p = physical(sample.world);
        if (!sample.keys.empty()) {
          const float r = static_cast<float>(5.5*device_scale);
          paint.setColor(SkColorSetRGB(255, 191, 64));
          SkPathBuilder diamond; diamond.moveTo(p.x(),p.y()-r);
          diamond.lineTo(p.x()+r,p.y()); diamond.lineTo(p.x(),p.y()+r);
          diamond.lineTo(p.x()-r,p.y()); diamond.close(); canvas.drawPath(diamond.detach(),paint);
          paint.setColor(SkColorSetRGB(91, 177, 239));
        } else if (!std::ranges::any_of(dots, [&](SkPoint q) {
          return std::hypot(p.x()-q.x(),p.y()-q.y()) < 5*device_scale;
        })) {
          dots.push_back(p); canvas.drawCircle(p,static_cast<float>(2.1*device_scale),paint);
        }
      }
      paint.setStyle(SkPaint::kStroke_Style);
      for (const bool end : {false,true}) {
        if (!(end ? path->clipped_end : path->clipped_start) || path->samples.empty()) continue;
        const auto& sample = end ? path->samples.back() : path->samples.front();
        if (!sample.valid) continue;
        const auto p = physical(sample.world);
        const float r = static_cast<float>(6*device_scale);
        canvas.drawLine(p.x()-r,p.y()-r,p.x()+r,p.y()+r,paint);
        canvas.drawLine(p.x()-r,p.y()-r+3,p.x()+r,p.y()+r+3,paint);
      }
    }
    if (timings && motion_line_cache) {
      timings->motion_line_cache_entries = motion_line_cache->entries();
      timings->motion_line_cache_bytes = motion_line_cache->bytes();
    }
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(static_cast<float>(2*device_scale)); paint.setColor(SK_ColorWHITE);
    for (const auto point : overlay.motion_path_pivots)
      canvas.drawCircle(physical(point),static_cast<float>(6*device_scale),paint);
  }
