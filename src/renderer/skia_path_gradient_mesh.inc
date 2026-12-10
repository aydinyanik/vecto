    std::vector<SkPoint> vertices;
    std::vector<SkColor4f> colors;
    std::vector<SkPoint> seam_overlay_vertices;
    std::vector<SkColor4f> seam_overlay_colors;
    vertices.reserve(coordinates.size() * 8U + contour.segments.size() * 48U);
    colors.reserve(vertices.capacity());
    seam_overlay_vertices.reserve(6U);
    seam_overlay_colors.reserve(6U);
    const auto add_triangle = [&](core::Point a, core::Point b, core::Point c,
                                  SkColor4f ca, SkColor4f cb, SkColor4f cc) {
      vertices.push_back({static_cast<float>(a.x), static_cast<float>(a.y)});
      vertices.push_back({static_cast<float>(b.x), static_cast<float>(b.y)});
      vertices.push_back({static_cast<float>(c.x), static_cast<float>(c.y)});
      colors.push_back(ca); colors.push_back(cb); colors.push_back(cc);
    };
    const auto add_disc = [&](core::Point center, double radius, SkColor4f color) {
      constexpr std::size_t sides = 16U;
      const double covered_radius = radius /
          std::cos(std::numbers::pi / static_cast<double>(sides));
      for (std::size_t side = 0; side < sides; ++side) {
        const double first = 2.0 * std::numbers::pi * side / sides;
        const double second = 2.0 * std::numbers::pi * (side + 1U) / sides;
        add_triangle(center,
            {center.x + std::cos(first) * covered_radius,
             center.y + std::sin(first) * covered_radius},
            {center.x + std::cos(second) * covered_radius,
             center.y + std::sin(second) * covered_radius}, color, color, color);
      }
    };
    const auto add_inner_join = [&](core::Point center, double extent,
                                    core::Point incoming, core::Point outgoing,
                                    double incoming_length, double outgoing_length,
                                    SkColor4f before, SkColor4f corner, SkColor4f after) {
      const auto blend = [](SkColor4f first, SkColor4f last, double amount) {
        const auto mix = [amount](float a, float b) { return static_cast<float>(a + (b-a)*amount); };
        return SkColor4f{mix(first.fR,last.fR), mix(first.fG,last.fG),
                         mix(first.fB,last.fB), mix(first.fA,last.fA)};
      };
      constexpr std::size_t angular_steps = 32U;
      constexpr std::size_t radial_steps = 8U;
      const double turn = incoming.x * outgoing.y - incoming.y * outgoing.x;
      if (std::abs(turn) <= 1.0e-8 || extent <= 0.0) return;
      const double inner_side = turn > 0.0 ? 1.0 : -1.0;
      const core::Point first_offset{
          center.x - incoming.y * inner_side * extent,
          center.y + incoming.x * inner_side * extent};
      const core::Point last_offset{
          center.x - outgoing.y * inner_side * extent,
          center.y + outgoing.x * inner_side * extent};
      const core::Point difference{last_offset.x - first_offset.x,
                                   last_offset.y - first_offset.y};
      const double parameter =
          (difference.x * outgoing.y - difference.y * outgoing.x) / turn;
      const core::Point origin{first_offset.x + incoming.x * parameter,
                                first_offset.y + incoming.y * parameter};
      const double first_angle = std::atan2(-outgoing.y, -outgoing.x);
      const double last_angle = std::atan2(incoming.y, incoming.x);
      double sweep = last_angle - first_angle;
      while (sweep <= -std::numbers::pi) sweep += 2.0 * std::numbers::pi;
      while (sweep > std::numbers::pi) sweep -= 2.0 * std::numbers::pi;
      // Feather only the overlap of the two incident stroke bodies. The full
      // Stroke clip also contains unrelated nearby runs, so it cannot trim an
      // oversized corner fan safely (notably on space-filling Hilbert curves).
      // These owner-local slabs form a convex region; every radial triangle
      // remains inside it without extra draw calls or per-triangle clipping.
      struct Slab {
        core::Point axis;
        double minimum;
        double maximum;
        double origin_coordinate{};
      };
      std::array<Slab, 4> slabs{{
          {incoming, -incoming_length, 0.0},
          {{-incoming.y, incoming.x}, -extent, extent},
          {outgoing, 0.0, outgoing_length},
          {{-outgoing.y, outgoing.x}, -extent, extent}}};
      for (auto& slab : slabs) {
        slab.origin_coordinate = (origin.x - center.x) * slab.axis.x +
                                 (origin.y - center.y) * slab.axis.y;
        if (slab.origin_coordinate < slab.minimum - 1.0e-10 ||
            slab.origin_coordinate > slab.maximum + 1.0e-10) return;
      }
      std::array<core::Point, angular_steps + 1U> boundary;
      for (std::size_t wedge = 0; wedge <= angular_steps; ++wedge) {
        const double angle = first_angle + sweep * static_cast<double>(wedge) / angular_steps;
        const core::Point direction{std::cos(angle), std::sin(angle)};
        double radius = extent * 3.0;
        for (const auto& slab : slabs) {
          const double rate = direction.x * slab.axis.x + direction.y * slab.axis.y;
          if (rate > 1.0e-12)
            radius = std::min(radius, (slab.maximum - slab.origin_coordinate) / rate);
          else if (rate < -1.0e-12)
            radius = std::min(radius, (slab.minimum - slab.origin_coordinate) / rate);
        }
        radius = std::max(0.0, radius);
        boundary[wedge] = {direction.x * radius, direction.y * radius};
      }
      const auto color_at = [&](double amount) {
        if (amount < 0.5) {
          double local = amount * 2.0;
          local = local * local * (3.0 - 2.0 * local);
          return blend(before, corner, local);
        }
        double local = (amount - 0.5) * 2.0;
        local = local * local * (3.0 - 2.0 * local);
        return blend(corner, after, local);
      };
      const auto point_at = [&](double radial, std::size_t wedge) {
        return core::Point{origin.x + boundary[wedge].x * radial,
                           origin.y + boundary[wedge].y * radial};
      };
      for (std::size_t ring = 0; ring < radial_steps; ++ring) {
        const double first_radius = static_cast<double>(ring) / radial_steps;
        const double last_radius = static_cast<double>(ring + 1U) / radial_steps;
        for (std::size_t wedge = 0; wedge < angular_steps; ++wedge) {
          const double first_amount = static_cast<double>(wedge) / angular_steps;
          const double last_amount = static_cast<double>(wedge + 1U) / angular_steps;
          const auto first = point_at(first_radius, wedge);
          const auto second = point_at(last_radius, wedge);
          const auto third = point_at(last_radius, wedge + 1U);
          const auto fourth = point_at(first_radius, wedge + 1U);
          const auto first_color = ring == 0U ? corner : color_at(first_amount);
          const auto last_color = ring == 0U ? corner : color_at(last_amount);
          const auto outer_first_color = color_at(first_amount);
          const auto outer_last_color = color_at(last_amount);
          add_triangle(first, second, third,
                       first_color, outer_first_color, outer_last_color);
          add_triangle(first, third, fourth,
                       first_color, outer_last_color, last_color);
        }
      }
    };
    const double guard = 2.0 / device_scale;
    const double coverage = half_width + guard;
    const auto tangent = [](const std::array<core::Point, 4>& cubic,
                            bool outgoing) {
      const core::Point endpoint = outgoing ? cubic[0] : cubic[3];
      for (std::size_t step = 1U; step < cubic.size(); ++step) {
        const core::Point candidate = outgoing ? cubic[step]
                                               : cubic[3U - step];
        core::Point direction = outgoing
            ? core::Point{candidate.x - endpoint.x, candidate.y - endpoint.y}
            : core::Point{endpoint.x - candidate.x, endpoint.y - candidate.y};
        const double length = std::hypot(direction.x, direction.y);
        if (length > 1.0e-12)
          return core::Point{direction.x / length, direction.y / length};
      }
      return core::Point{1.0, 0.0};
    };
    const auto join_radius = [&](const auto& incoming, const auto& outgoing) {
      if (entry.stroke_join != core::StrokeJoin::miter) return coverage;
      const auto first = tangent(incoming.cubic, false);
      const auto second = tangent(outgoing.cubic, true);
      const double dot = std::clamp(first.x * second.x + first.y * second.y,
                                    -1.0, 1.0);
      const double cosine = std::sqrt(std::max(0.0, (1.0 + dot) * 0.5));
      const double allowed = half_width * std::max(1.0, entry.miter_limit);
      return std::min(allowed, half_width / std::max(1.0e-6, cosine)) + guard;
    };
    const auto mix_color = [](SkColor4f first, SkColor4f last, double amount) {
      const auto mix = [amount](float a, float b) { return static_cast<float>(a + (b-a)*amount); };
        return SkColor4f{mix(first.fR,last.fR), mix(first.fG,last.fG),
                         mix(first.fB,last.fB), mix(first.fA,last.fA)};
    };
    const auto contour_color = [&](double u) { return vertex_color(u); };
    for (std::size_t index = 0; index + 1U < contour.segments.size(); ++index) {
      const auto& segment = contour.segments[index];
      const double u = (segment.cumulative + segment.length) / contour.length;
      add_disc(segment.cubic[3],
               join_radius(segment, contour.segments[index + 1U]),
               contour_color(u));
    }
    const std::size_t first_disc = contour.closed ? 1U : 0U;
    const std::size_t last_disc = contour.closed
        ? centers.size() - 1U : centers.size();
    for (std::size_t index = first_disc; index < last_disc; ++index)
      add_disc(centers[index], coverage, contour_color(coordinates[index]));
    core::Point seam_offset{};
    bool have_seam_offset{};
    if (contour.closed && contour.segments.size() >= 2U) {
      const auto incoming = tangent(contour.segments.back().cubic, false);
      const auto outgoing = tangent(contour.segments.front().cubic, true);
      const core::Point incoming_normal{-incoming.y, incoming.x};
      const core::Point outgoing_normal{-outgoing.y, outgoing.x};
      seam_offset = {incoming_normal.x + outgoing_normal.x,
                     incoming_normal.y + outgoing_normal.y};
      const double bisector_length = std::hypot(seam_offset.x, seam_offset.y);
      if (bisector_length > 1.0e-8) {
        seam_offset.x /= bisector_length;
        seam_offset.y /= bisector_length;
        const double denominator = std::abs(
            seam_offset.x * outgoing_normal.x +
            seam_offset.y * outgoing_normal.y);
        const double length = std::min(
            coverage / std::max(denominator, 1.0e-6),
            join_radius(contour.segments.back(), contour.segments.front()));
        seam_offset.x *= length;
        seam_offset.y *= length;
        have_seam_offset = true;
      }
    }
    for (std::size_t index = 1; index < centers.size(); ++index) {
      const auto& first = centers[index - 1U];
      const auto& last = centers[index];
      const double length = std::hypot(last.x - first.x, last.y - first.y);
      if (length <= 1.0e-12) continue;
      const core::Point normal{-(last.y - first.y) * coverage / length,
                                (last.x - first.x) * coverage / length};
      const core::Point first_offset = have_seam_offset && index == 1U
          ? seam_offset : normal;
      const core::Point last_offset = have_seam_offset &&
          index + 1U == centers.size() ? seam_offset : normal;
      const bool seam_interval = have_seam_offset &&
          (index == 1U || index + 1U == centers.size());
      const std::size_t slices = seam_interval ? 24U : 1U;
      for (std::size_t slice = 0; slice < slices; ++slice) {
        const double first_amount = static_cast<double>(slice) / slices;
        const double last_amount = static_cast<double>(slice + 1U) / slices;
        const auto interpolate_point = [](core::Point first_value,
                                          core::Point last_value,
                                          double amount) {
          return core::Point{
              first_value.x + (last_value.x - first_value.x) * amount,
              first_value.y + (last_value.y - first_value.y) * amount};
        };
        const auto slice_first = interpolate_point(first, last, first_amount);
        const auto slice_last = interpolate_point(first, last, last_amount);
        const auto slice_first_offset = interpolate_point(
            first_offset, last_offset, first_amount);
        const auto slice_last_offset = interpolate_point(
            first_offset, last_offset, last_amount);
        const core::Point first_left{
            slice_first.x + slice_first_offset.x,
            slice_first.y + slice_first_offset.y};
        const core::Point first_right{
            slice_first.x - slice_first_offset.x,
            slice_first.y - slice_first_offset.y};
        const core::Point last_left{
            slice_last.x + slice_last_offset.x,
            slice_last.y + slice_last_offset.y};
        const core::Point last_right{
            slice_last.x - slice_last_offset.x,
            slice_last.y - slice_last_offset.y};
        const double first_u = coordinates[index - 1U] +
            (coordinates[index] - coordinates[index - 1U]) * first_amount;
        const double last_u = coordinates[index - 1U] +
            (coordinates[index] - coordinates[index - 1U]) * last_amount;
        const SkColor4f first_color = contour_color(first_u);
        const SkColor4f last_color = contour_color(last_u);
        if (seam_interval) {
          struct ColoredPoint {
            core::Point point;
            SkColor4f color;
          };
          const std::array<ColoredPoint, 4> quad{{
              {first_left, first_color}, {first_right, first_color},
              {last_right, last_color}, {last_left, last_color}}};
          const auto seam_distance = [&](core::Point point) {
            const auto relative = core::Point{
                point.x - centers.front().x, point.y - centers.front().y};
            return seam_offset.x * relative.y - seam_offset.y * relative.x;
          };
          const core::Point reference = index == 1U ? last : first;
          const double keep_sign = seam_distance(reference) >= 0.0 ? 1.0 : -1.0;
          std::vector<ColoredPoint> clipped;
          clipped.reserve(6U);
          ColoredPoint previous = quad.back();
          double previous_distance = seam_distance(previous.point) * keep_sign;
          bool previous_inside = previous_distance >= -1.0e-10;
          for (const auto& current : quad) {
            const double current_distance =
                seam_distance(current.point) * keep_sign;
            const bool current_inside = current_distance >= -1.0e-10;
            if (current_inside != previous_inside) {
              const double amount = previous_distance /
                  (previous_distance - current_distance);
              clipped.push_back({
                  {previous.point.x +
                       (current.point.x - previous.point.x) * amount,
                   previous.point.y +
                       (current.point.y - previous.point.y) * amount},
                  mix_color(previous.color, current.color, amount)});
            }
            if (current_inside) clipped.push_back(current);
            previous = current;
            previous_distance = current_distance;
            previous_inside = current_inside;
          }
          for (std::size_t triangle = 2U; triangle < clipped.size(); ++triangle)
            add_triangle(clipped[0].point, clipped[triangle - 1U].point,
                         clipped[triangle].point, clipped[0].color,
                         clipped[triangle - 1U].color,
                         clipped[triangle].color);
        } else {
          add_triangle(first_left, first_right, last_right,
                       first_color, first_color, last_color);
          add_triangle(first_left, last_right, last_left,
                       first_color, last_color, last_color);
        }
      }
    }
    const double join_feather = std::min(0.15, coverage / contour.length);
    for (std::size_t index = 0; index + 1U < contour.segments.size(); ++index) {
      const auto& incoming_segment = contour.segments[index];
      const auto& outgoing_segment = contour.segments[index + 1U];
      const double u = (incoming_segment.cumulative + incoming_segment.length) /
                       contour.length;
      const double delta = std::min({join_feather, u, 1.0 - u});
      add_inner_join(incoming_segment.cubic[3], half_width,
                     tangent(incoming_segment.cubic, false),
                     tangent(outgoing_segment.cubic, true),
                     incoming_segment.length, outgoing_segment.length,
                     contour_color(u - delta), contour_color(u),
                     contour_color(u + delta));
    }
    if (have_seam_offset) {
      const auto incoming = tangent(contour.segments.back().cubic, false);
      const auto outgoing = tangent(contour.segments.front().cubic, true);
      const double turn = incoming.x * outgoing.y - incoming.y * outgoing.x;
      const double outward_side = turn >= 0.0 ? -1.0 : 1.0;
      const core::Point outgoing_outward{
          -outgoing.y * outward_side, outgoing.x * outward_side};
      const double offset_direction =
          seam_offset.x * outgoing_outward.x +
                  seam_offset.y * outgoing_outward.y >= 0.0
              ? 1.0 : -1.0;
      const core::Point outer_miter{
          centers.front().x + seam_offset.x * offset_direction,
          centers.front().y + seam_offset.y * offset_direction};
      const core::Point outgoing_outer{
          centers.front().x + outgoing_outward.x * coverage,
          centers.front().y + outgoing_outward.y * coverage};
      const core::Point inner_miter{
          centers.front().x - seam_offset.x * offset_direction,
          centers.front().y - seam_offset.y * offset_direction};
      const core::Point incoming_outward{
          -incoming.y * outward_side, incoming.x * outward_side};
      const core::Point incoming_inner{
          centers.front().x - incoming_outward.x * coverage,
          centers.front().y - incoming_outward.y * coverage};
      const SkColor4f start_color = vertex_color(0.0);
      const auto add_seam_overlay_point = [&](core::Point point) {
        seam_overlay_vertices.push_back(
            {static_cast<float>(point.x), static_cast<float>(point.y)});
        seam_overlay_colors.push_back(start_color);
      };
      add_seam_overlay_point(centers.front());
      add_seam_overlay_point(outer_miter);
      add_seam_overlay_point(outgoing_outer);
      add_seam_overlay_point(centers.front());
      add_seam_overlay_point(incoming_inner);
      add_seam_overlay_point(inner_miter);
    }
