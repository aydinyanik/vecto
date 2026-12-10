  if (primitive_index < 7 && handle_start_primitive_) {
    const auto sample_world = handle_start_projection_.view_to_world({point.x(), point.y()});
    const auto fallback_local = core::transform_point(handle_start_world_inverse_, sample_world);
    const auto& primitive = *handle_start_primitive_;
    const auto sample_local = unmap_parameter_point_from_world(
        primitive.id, sample_world, handle_start_pointer_local_).value_or(fallback_local);
    std::string_view property;
    double value{};
    std::optional<std::pair<std::string_view, double>> secondary_edit;
    switch (primitive.kind) {
      case core::PrimitiveKind::barcode: break;
      case core::PrimitiveKind::rectangle:
        property = primitive_parameter_property(primitive.kind, primitive_index).value();
        value = primitive_index == 0 ? std::abs(sample_local.x) * 2.0
            : primitive_index == 1 ? std::abs(sample_local.y) * 2.0
            : std::clamp(primitive.width * 0.5 - sample_local.x, 0.0,
                         std::min(primitive.width, primitive.height) * 0.5);
        break;
      case core::PrimitiveKind::background:
      case core::PrimitiveKind::material:
      case core::PrimitiveKind::parametric_3d: break;
      case core::PrimitiveKind::qr_code:
        property = "primitive.qr.size";
        value = std::clamp(2.0 * std::max(std::abs(sample_local.x), std::abs(sample_local.y)), 0.0, 1000000.0);
        break;
      case core::PrimitiveKind::pattern_grid:
        if (primitive_index < 2) {
          property = primitive_index == 0 ? core::kPrimitiveWidth : core::kPrimitiveHeight;
          value = std::clamp(2.0 * std::abs(primitive_index == 0 ? sample_local.x : sample_local.y),
              0.0, 1000000.0);
        } else {
          property = "primitive.pattern.rotation";
          value = std::clamp(unwrap_primitive_angle(primitive_angle(sample_local),
              primitive.pattern_grid.rotation), -36000.0, 36000.0);
        }
        break;
      case core::PrimitiveKind::fractal_curve:
        if (primitive_index < 2) {
          property = primitive_index == 0 ? core::kPrimitiveWidth : core::kPrimitiveHeight;
          value = std::clamp(2.0 * std::abs(primitive_index == 0 ? sample_local.x : sample_local.y),
                             0.0, 1000000.0);
        } else if (primitive_index == 2) {
          property = core::kPrimitiveFractalOrder;
          value = std::clamp(std::round(primitive.fractal_order +
              (point.x() - handle_start_view_.x()) / 8.0), 1.0,
              static_cast<double>(core::kFractalCurveMaxOrder));
        } else {
          property = core::kPrimitiveCornerRadius;
          const double x = primitive.width * 0.5, y = primitive.height * 0.5;
          value = primitive_rounding_value({-x, y}, {-x, -y}, {x, y}, sample_local);
        }
        break;
      case core::PrimitiveKind::hypocycloid:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::clamp(std::hypot(sample_local.x, sample_local.y), 0.0, 1000000.0);
        } else if (primitive_index < 3) {
          const bool cusps = primitive_index == 1;
          property = cusps ? core::kPrimitiveHypocycloidCusps : core::kPrimitiveHypocycloidLevels;
          const double current = cusps ? primitive.hypocycloid_cusps : primitive.hypocycloid_levels;
          value = std::clamp(std::round(current + (point.x() - handle_start_view_.x()) / 8.0),
                             cusps ? 3.0 : 1.0, cusps ? 64.0 : 62.0);
        } else {
          property = core::kPrimitiveHypocycloidPhase;
          value = unwrap_primitive_angle(primitive_angle(sample_local), primitive.hypocycloid_phase);
        }
        break;
      case core::PrimitiveKind::lissajous:
        if (primitive_index < 2) {
          property = primitive_index == 0 ? core::kPrimitiveWidth : core::kPrimitiveHeight;
          value = std::clamp(2.0 * std::abs(primitive_index == 0 ? sample_local.x : sample_local.y),
                             0.0, 1000000.0);
        } else if (primitive_index < 4) {
          property = primitive_index == 2 ? core::kPrimitiveLissajousFrequencyX
                                           : core::kPrimitiveLissajousFrequencyY;
          const double current = primitive_index == 2 ? primitive.lissajous_frequency_x
                                                       : primitive.lissajous_frequency_y;
          value = std::clamp(std::round(current +
              (point.x() - handle_start_view_.x()) / 8.0), 1.0, 64.0);
        } else {
          property = core::kPrimitiveLissajousPhase;
          value = unwrap_primitive_angle(primitive_angle(sample_local), primitive.lissajous_phase);
        }
        break;
      case core::PrimitiveKind::rose:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 1 || primitive_index == 2) {
          property = primitive_index == 1 ? core::kPrimitiveRoseNumerator
                                           : core::kPrimitiveRoseDenominator;
          const double current = primitive_index == 1 ? primitive.rose_numerator
                                                       : primitive.rose_denominator;
          value = std::clamp(std::round(current +
              (point.x() - handle_start_view_.x()) / 8.0), 1.0, 64.0);
        } else {
          property = core::kPrimitiveStartAngle;
          value = unwrap_primitive_angle(primitive_angle(sample_local) - 45.0,
                                         primitive.start_angle);
        }
        break;
      case core::PrimitiveKind::maurer_rose:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::clamp(std::hypot(sample_local.x, sample_local.y), 0.0, 1000000.0);
        } else if (primitive_index == 1 || primitive_index == 2) {
          property = primitive_index == 1 ? core::kPrimitiveMaurerRoseN
                                           : core::kPrimitiveMaurerRoseD;
          const double current = primitive_index == 1 ? primitive.maurer_rose_n
                                                       : primitive.maurer_rose_d;
          value = std::clamp(std::round(current +
              (point.x() - handle_start_view_.x()) / 8.0), 1.0, 360.0);
        } else {
          property = core::kPrimitiveStartAngle;
          value = unwrap_primitive_angle(primitive_angle(sample_local) - 45.0,
                                         primitive.start_angle);
        }
        break;
      case core::PrimitiveKind::circle:
        property = primitive_index == 1 ? core::kPrimitiveHeight : core::kPrimitiveWidth;
        value = primitive_index == 1 ? std::abs(sample_local.y) * 2.0
                                     : std::abs(sample_local.x) * 2.0;
        if (primitive_index == 2) {
          const double factor = 2.0 * std::hypot(sample_local.x, sample_local.y) /
              std::max(1e-9, std::hypot(primitive.width, primitive.height));
          value = primitive.width * factor;
          secondary_edit = {core::kPrimitiveHeight, primitive.height * factor};
        }
        break;
      case core::PrimitiveKind::arc:
      case core::PrimitiveKind::pie:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 1) {
          property = core::kPrimitiveStartAngle;
          value = unwrap_primitive_angle(primitive_angle(sample_local), primitive.start_angle);
        } else {
          property = core::kPrimitiveSweepAngle;
          const double end = unwrap_primitive_angle(
              primitive_angle(sample_local), primitive.start_angle + primitive.sweep_angle);
          value = std::clamp(end - primitive.start_angle, -360.0, 360.0);
        }
        break;
      case core::PrimitiveKind::star: {
        const double step = primitive.point_count == 0
            ? 0.0 : 180.0 / primitive.point_count;
        if (primitive_index == 4) {
          property = core::kPrimitivePointCount;
          value = std::clamp(std::round(static_cast<double>(primitive.point_count) +
              (point.x() - handle_start_view_.x()) / 8.0), 3.0, 1024.0);
        } else if (primitive_index < 2) {
          property = primitive_index == 0 ? core::kPrimitiveRadius
                                          : core::kPrimitiveInnerRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 2) {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value(
              primitive_polar(primitive.radius, -90.0),
              primitive_polar(primitive.inner_radius, -90.0 - step),
              primitive_polar(primitive.inner_radius, -90.0 + step), sample_local);
        } else {
          property = core::kPrimitiveInnerCornerRadius;
          value = primitive_rounding_value(
              primitive_polar(primitive.inner_radius, -90.0 + step),
              primitive_polar(primitive.radius, -90.0),
              primitive_polar(primitive.radius, -90.0 + step * 2.0), sample_local);
        }
        break;
      }
      case core::PrimitiveKind::donut:
        property = primitive_index == 0 ? core::kPrimitiveRadius
                                        : core::kPrimitiveInnerRadius;
        value = std::hypot(sample_local.x, sample_local.y);
        break;
      case core::PrimitiveKind::line:
        property = core::kPrimitiveWidth;
        value = std::abs(sample_local.x) * 2.0;
        break;
      case core::PrimitiveKind::arrow: {
        const double x = primitive.width * 0.5;
        const double shaft = std::clamp(primitive.thickness, 0.0, primitive.height) * 0.5;
        const double shoulder = x - std::clamp(primitive.head_length, 0.0, primitive.width);
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveThickness; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 3) {
          property = core::kPrimitiveHeadLength;
          value = std::clamp(x - sample_local.x, 0.0, primitive.width);
        } else {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value({shoulder, primitive.height * 0.5},
                                            {x, 0.0}, {shoulder, shaft},
                                            sample_local);
        }
        break;
      }
      case core::PrimitiveKind::capsule: {
        const double x = primitive.width * 0.5;
        const double y = primitive.height * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value({x, -y}, {-x, -y}, {x, y}, sample_local);
        }
        break;
      }
      case core::PrimitiveKind::cross: {
        const double x = primitive.width * 0.5;
        const double y = primitive.height * 0.5;
        const double arm = std::min({x, y, primitive.thickness * 0.5});
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveThickness;
          value = std::max(std::abs(sample_local.x), std::abs(sample_local.y)) * 2.0;
        } else {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value({arm, -y}, {-arm, -y}, {arm, -arm},
                                            sample_local);
        }
        break;
      }
      case core::PrimitiveKind::spiral:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 1) {
          property = core::kPrimitiveInnerRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else {
          property = core::kPrimitiveSweepAngle;
          const double end = unwrap_primitive_angle(
              primitive_angle(sample_local), -90.0 + primitive.sweep_angle);
          value = std::clamp(end + 90.0, -7200.0, 7200.0);
        }
        break;
      case core::PrimitiveKind::gear: {
        const double step = primitive.point_count == 0 ? 0.0 : 90.0 / primitive.point_count;
        if (primitive_index < 3) {
          property = primitive_index == 0 ? core::kPrimitiveRadius :
              primitive_index == 1 ? core::kPrimitiveInnerRadius
                                   : core::kPrimitiveHoleRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 3) {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value(
              primitive_polar(primitive.radius, -90.0 + step),
              primitive_polar(primitive.inner_radius, -90.0),
              primitive_polar(primitive.radius, -90.0 + step * 2.0), sample_local);
        } else {
          property = core::kPrimitivePointCount;
          value = std::clamp(std::round(static_cast<double>(primitive.point_count) +
              (point.x() - handle_start_view_.x()) / 8.0), 3.0, 1024.0);
        }
        break;
      }
      case core::PrimitiveKind::trapezoid: {
        const double x = primitive.width * 0.5, y = primitive.height * 0.5;
        const double top = std::clamp(primitive.top_width, 0.0, primitive.width) * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveTopWidth; value = std::abs(sample_local.x) * 2.0;
        } else {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value({-top, -y}, {-x, y}, {top, -y}, sample_local);
        }
        break;
      }
      case core::PrimitiveKind::parallelogram: {
        const double x = primitive.width * 0.5, y = primitive.height * 0.5;
        const double shift = std::clamp(primitive.skew, -primitive.width,
                                        primitive.width) * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x + shift) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveSkew; value = sample_local.x * 2.0;
        } else {
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value({-x + shift, -y}, {-x - shift, y},
                                            {x + shift, -y}, sample_local);
        }
        break;
      }
      case core::PrimitiveKind::speech_bubble: {
        const double x = primitive.width * 0.5, y = primitive.height * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveCornerRadius;
          value = std::clamp(x - sample_local.x, 0.0, std::min(x, y));
        } else if (primitive_index == 3 || primitive_index == 4) {
          const double half_tail = std::max(0.0, primitive.top_width) * 0.5;
          const double authored_left = primitive.skew - half_tail;
          const double authored_right = primitive.skew + half_tail;
          const double left = primitive_index == 3
              ? std::min(sample_local.x, authored_right) : authored_left;
          const double right = primitive_index == 4
              ? std::max(sample_local.x, authored_left) : authored_right;
          property = core::kPrimitiveSkew;
          value = (left + right) * 0.5;
          secondary_edit = std::pair{core::kPrimitiveTopWidth, right - left};
        } else {
          property = core::kPrimitiveStartAngle; value = sample_local.x;
          secondary_edit = std::pair{core::kPrimitiveHeadLength,
                                     std::max(0.0, sample_local.y - y)};
        }
        break;
      }
      case core::PrimitiveKind::heart: {
        const double y = primitive.height * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveInnerRadius; value = std::max(0.0, sample_local.y + y);
        } else {
          property = core::kPrimitiveCornerRadius;
          value = std::max(0.0, y - sample_local.y);
        }
        break;
      }
      case core::PrimitiveKind::cloud: {
        const double x = std::max(1.0e-9, primitive.width * 0.5);
        const double y = primitive.height * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitivePointCount;
          value = std::clamp(std::round(static_cast<double>(primitive.point_count) +
              (point.x() - handle_start_view_.x()) / 8.0), 3.0, 1024.0);
        } else if (primitive_index == 3) {
          property = core::kPrimitiveInnerRadius;
          value = std::clamp(std::abs(sample_local.x) / x - 1.0, 0.0, 0.75);
        } else if (primitive_index == 4) {
          property = core::kPrimitiveCornerRadius;
          value = std::clamp(x - sample_local.x, 0.0, std::min(x, std::max(0.0, y)));
        } else {
          property = core::kPrimitiveSeed;
          value = std::clamp(std::round(static_cast<double>(primitive.seed) +
              (point.x() - handle_start_view_.x()) / 8.0), 0.0, 4294967295.0);
        }
        break;
      }
      case core::PrimitiveKind::crescent:
        if (primitive_index == 0) {
          property = core::kPrimitiveRadius; value = std::hypot(sample_local.x, sample_local.y);
        } else if (primitive_index == 1) {
          property = core::kPrimitiveInnerRadius;
          value = std::hypot(sample_local.x - primitive.skew, sample_local.y);
        } else {
          property = core::kPrimitiveSkew; value = sample_local.x;
        }
        break;
      case core::PrimitiveKind::teardrop: {
        const double y = primitive.height * 0.5;
        if (primitive_index == 0) {
          property = core::kPrimitiveWidth; value = std::abs(sample_local.x) * 2.0;
        } else if (primitive_index == 1) {
          property = core::kPrimitiveHeight; value = std::abs(sample_local.y) * 2.0;
        } else if (primitive_index == 2) {
          property = core::kPrimitiveSkew; value = sample_local.x;
        } else {
          property = core::kPrimitiveCornerRadius;
          value = std::max(0.0, (std::abs(sample_local.x - primitive.skew) +
                                 sample_local.y + y) * 0.5);
        }
        break;
      }
      case core::PrimitiveKind::tetromino: {
        const auto outline = core::tetromino_outline(primitive.tetromino_shape);
        if (primitive_index == 0) {
          property = core::kPrimitiveSize;
          value = std::clamp(2.0 * std::hypot(sample_local.x, sample_local.y) /
              std::hypot(outline.extent.x, outline.extent.y), 0.0, 1000000.0);
        } else {
          property = core::kPrimitiveCornerRadius;
          const auto local = [&](core::Point p) {
            return core::Point{p.x * primitive.size, p.y * primitive.size};
          };
          value = std::min(primitive.size * .499999, primitive_rounding_value(
              local(outline.vertices.front()), local(outline.vertices.back()),
              local(outline.vertices[1]), sample_local));
        }
        break;
      }
      case core::PrimitiveKind::grid: {
        const double left = primitive.width * -0.5;
        const double top = primitive.height * -0.5;
        const auto spacing = core::primitive_grid_spacing(primitive);
        const double spacing_x = std::max(1.0e-9, spacing.x);
        const double spacing_y = std::max(1.0e-9, spacing.y);
        if (primitive_index == 0) {
          property = core::kPrimitiveGridSpacingX;
          value = std::max(0.01, sample_local.x - left);
        } else if (primitive_index == 1) {
          property = core::kPrimitiveGridSpacingY;
          value = std::max(0.01, sample_local.y - top);
        } else if (primitive_index == 2) {
          property = core::kPrimitiveGridXSegments;
          value = std::clamp(std::round((sample_local.x - left) / spacing_x),
                             0.0, 256.0);
        } else {
          property = core::kPrimitiveGridYSegments;
          value = std::clamp(std::round((sample_local.y - top) / spacing_y),
                             0.0, 256.0);
        }
        break;
      }
      case core::PrimitiveKind::polygon:
        if (primitive_index == 2) {
          property = core::kPrimitivePointCount;
          value = std::clamp(std::round(static_cast<double>(primitive.point_count) +
              (point.x() - handle_start_view_.x()) / 8.0), 3.0, 1024.0);
        } else if (primitive_index == 0) {
          property = core::kPrimitiveRadius;
          value = std::hypot(sample_local.x, sample_local.y);
        } else {
          const double step = primitive.point_count == 0
              ? 0.0 : 360.0 / primitive.point_count;
          property = core::kPrimitiveCornerRadius;
          value = primitive_rounding_value(
              primitive_polar(primitive.radius, -90.0),
              primitive_polar(primitive.radius, -90.0 - step),
              primitive_polar(primitive.radius, -90.0 + step), sample_local);
        }
        break;
    }
    std::vector<core::PropertyEdit> edits{{std::string(property), value}};
    if (secondary_edit)
      edits.push_back({std::string(secondary_edit->first), secondary_edit->second});
    const auto result = editor_.properties.stream_properties(edits);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); }
    return;
  }
