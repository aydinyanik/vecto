layout.projected = true;
layout.source_bounds = bounds;
if (const auto* item = find_selected_item()) {
  for (const auto& style : item->style_program) for (const auto& fx : style.effects)
    if (fx.effect == found->id && !fx.projected_source_bounds.empty())
      layout.source_bounds = fx.projected_source_bounds;
}
const auto shadow = core::projected_shadow_layout(*found, layout.source_bounds);
const auto world = [&](core::Point p) { return core::transform_point(layout.owner_to_world, p); };
layout.world_anchor = world(shadow.origin);
layout.world_points[0] = world(shadow.light);
layout.world_points[1] = world(shadow.anchor);
layout.world_points[2] = world(shadow.at(shadow.skew, shadow.length));
layout.world_points[3] = world(shadow.at(shadow.skew + shadow.width * shadow.fan * .5 +
    3 * shadow.sigma(shadow.length) + 24, shadow.length));
const auto quad = shadow.quad();
for (std::size_t i = 0; i < quad.size(); ++i) layout.world_quad[i] = world(quad[i]);
layout.world_points[4] = world(shadow.at(shadow.width * .5 + 48, std::max(32.0, shadow.length * .4)));
layout.count = 5;
