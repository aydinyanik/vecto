const auto& initial = *handle_start_effect_;
const auto bounds = handle_start_effect_bounds_;
const auto shadow = core::projected_shadow_layout(initial, bounds);
const double across = dx * shadow.side.x + dy * shadow.side.y;
const double along = dx * shadow.direction.x + dy * shadow.direction.y;
switch (*active_handle_) {
  case TransformHandle::projected_light: {
    const double angle = initial.projected_rotation * std::numbers::pi / 180.0;
    const double x = std::cos(angle) * dx + std::sin(angle) * dy;
    const double y = -std::sin(angle) * dx + std::cos(angle) * dy;
    if (std::abs(x) > 1e-9) properties.projected_light_x = std::clamp(initial.projected_light_x + x, -100000.0, 100000.0);
    if (std::abs(y) > 1e-9) properties.projected_light_y = std::clamp(initial.projected_light_y + y, -100000.0, 100000.0);
    break;
  }
  case TransformHandle::projected_anchor:
    if (std::abs(dx) > 1e-9 && bounds.width > 0)
      properties.projected_anchor_x = std::clamp(initial.projected_anchor_x + dx / bounds.width, -10.0, 10.0);
    if (std::abs(dy) > 1e-9 && bounds.height > 0)
      properties.projected_anchor_y = std::clamp(initial.projected_anchor_y + dy / bounds.height, -10.0, 10.0);
    break;
  case TransformHandle::projected_reach:
    properties.projected_length = std::clamp(initial.projected_length + along, 0.0, 10000.0);
    break;
  case TransformHandle::projected_spread: {
    const double distance = std::max(1.0, shadow.length + shadow.separation);
    const double slope = std::max(0.0, shadow.spread_slope + across / distance);
    properties.projected_spread_angle = std::clamp(360.0 * std::atan(slope) / std::numbers::pi, 0.0, 90.0);
    break;
  }
  case TransformHandle::projected_rotation: {
    const auto start = shadow.at(shadow.width * .5 + 48, std::max(32.0, shadow.length * .4));
    const double x = start.x - shadow.origin.x, y = start.y - shadow.origin.y;
    const double delta = std::remainder(std::atan2(y + dy, x + dx) - std::atan2(y, x), 2 * std::numbers::pi);
    properties.projected_rotation = std::clamp(initial.projected_rotation + delta * 180 / std::numbers::pi,
                                              -360000.0, 360000.0);
    break;
  }
  default: break;
}
