#include "vecto/geometry/brush.hpp"
#include "brush_dynamics.hpp"
#include "vecto/core/brush_grain.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace vecto::geometry {
namespace {
constexpr double pi = std::numbers::pi;
double random(std::uint64_t seed, std::size_t index, std::size_t lane) {
  auto x = seed + index * 0x9e3779b97f4a7c15ULL + lane * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return double((x ^ (x >> 31)) >> 11) / 9007199254740992.0;
}
double pressure_at(const core::EvaluatedAppearanceEntry& entry, double u) {
  const auto& profile = entry.source_pressure_profile;
  if (profile.empty()) return 1.0;
  auto right = std::ranges::lower_bound(profile, u, {}, &core::PathPressureKnot::position);
  double pressure = right == profile.end() ? profile.back().pressure : right->pressure;
  if (right != profile.begin() && right != profile.end()) {
    const auto& left = *(right - 1);
    const double span = right->position - left.position;
    if (span > 1e-12) pressure = std::lerp(left.pressure, right->pressure, (u - left.position) / span);
  }
  return std::lerp(1.0, pressure, entry.stroke_pressure_influence);
}
bool dash_on(const core::EvaluatedAppearanceEntry& entry, double distance) {
  if (entry.dash_pattern.empty()) return true;
  double period{};
  for (double value : entry.dash_pattern) period += value;
  const auto count = entry.dash_pattern.size() * (entry.dash_pattern.size() % 2 ? 2 : 1);
  if (entry.dash_pattern.size() % 2) period *= 2;
  if (period <= 0) return true;
  double phase = std::fmod(distance + entry.dash_offset, period);
  if (phase < 0) phase += period;
  for (std::size_t i = 0; i < count; ++i) {
    phase -= entry.dash_pattern[i % entry.dash_pattern.size()];
    if (phase < 0) return i % 2 == 0;
  }
  return true;
}
std::vector<std::pair<double,double>> art_ranges(const core::EvaluatedAppearanceEntry& entry,
    double length, std::size_t limit, bool& approximate) {
  std::vector<std::pair<double,double>> ranges;
  if (entry.dash_pattern.empty()) ranges.push_back({0,1});
  else {
    double period{};
    for (double value : entry.dash_pattern) period += value;
    const auto count = entry.dash_pattern.size() * (entry.dash_pattern.size()%2 ? 2 : 1);
    if (entry.dash_pattern.size()%2) period *= 2;
    double phase = std::fmod(entry.dash_offset,period);
    if (phase<0) phase+=period;
    std::size_t index{};
    while (phase>=entry.dash_pattern[index%entry.dash_pattern.size()] && index+1<count)
      phase-=entry.dash_pattern[index++%entry.dash_pattern.size()];
    double distance{}, remaining=entry.dash_pattern[index%entry.dash_pattern.size()]-phase;
    while (distance<length && ranges.size()<limit) {
      const double end=std::min(length,distance+remaining);
      if (index%2==0 && end>distance) ranges.push_back({distance/length,end/length});
      if (end<=distance) { approximate=true; break; }
      distance=end; index=(index+1)%count;
      remaining=entry.dash_pattern[index%entry.dash_pattern.size()];
    }
    approximate |= distance<length;
  }
  // Subdivide the stretched artwork for Along Curve color sampling, using the
  // same coverage for rendering and picking rather than a renderer-only mask.
  const bool dynamic = std::ranges::any_of(entry.brush_behavior.get().mappings.begin()+1, entry.brush_behavior.get().mappings.end(),
      [](const auto& mapping){return mapping.active();}) ||
      entry.brush_behavior.get().mappings[core::kBrushSizeChannel].varies() ||
      entry.brush_scatter > 0 || entry.brush_scatter_x > 0;
  if (dynamic || !entry.stroke_width_modulations.empty() || (!entry.brush_preserve_color && entry.path_length_material &&
      entry.path_length_material->mode==core::PathGradientMode::along_curve)) {
    std::vector<std::pair<double,double>> colored;
    for (const auto& [begin,end] : ranges) {
      const int count=std::max(1,static_cast<int>(std::ceil((end-begin)*128)));
      for (int i=0;i<count && colored.size()<limit;++i)
        colored.push_back({std::lerp(begin,end,double(i)/count),std::lerp(begin,end,double(i+1)/count)});
      if (colored.size()==limit) {approximate=true;break;}
    }
    return colored;
  }
  return ranges;
}
StrokeCoverageContour clip_art(const StrokeCoverageContour& source, double low, double high) {
  auto result=source;
  for (const bool left : {true,false}) {
    StrokeCoverageContour clipped;
    const double boundary=left ? low : high;
    for (std::size_t i=0;i<result.size();++i) {
      const auto a=result[i], b=result[(i+1)%result.size()];
      const bool inside_a=left ? a.x>=boundary : a.x<=boundary;
      const bool inside_b=left ? b.x>=boundary : b.x<=boundary;
      if (inside_a) clipped.push_back(a);
      if (inside_a!=inside_b) clipped.push_back({boundary,std::lerp(a.y,b.y,(boundary-a.x)/(b.x-a.x))});
    }
    result=std::move(clipped);
  }
  return result;
}
}  // namespace

StrokeCoverageContour brush_tip_contour(core::BrushTip kind, int resolution) {
  StrokeCoverageContour points;
  if (kind == core::BrushTip::stripe) return {{-0.12,-0.5},{0.12,-0.5},{0.12,0.5},{-0.12,0.5}};
  if (kind == core::BrushTip::leaf) {
    for (int i = 0; i < resolution; ++i) {
      const double t = 2 * pi * i / resolution;
      points.push_back({0.75 * std::cos(t), 0.5 * std::sin(t) * std::sin(t / 2)});
    }
  } else {
    if (kind == core::BrushTip::star) resolution = 10;
    for (int i = 0; i < resolution; ++i) {
      const double t = 2 * pi * i / resolution;
      const double r = kind == core::BrushTip::star && i % 2 ? 0.22 : 0.5;
      points.push_back({r * std::cos(t), r * std::sin(t)});
    }
  }
  return points;
}

double brush_taper(const core::EvaluatedAppearanceEntry& e, double p, double u, bool closed, core::Point tangent, std::size_t contour,
    std::size_t stamp) noexcept {
  if (closed || e.brush_family == core::BrushFamily::none) return 1;
  const double start = std::clamp(brush_channel(e, core::kBrushTaperStartChannel, e.brush_taper_start, p, u, tangent, false, contour, stamp), 0., 1.);
  const double end = e.brush_taper_linked ? start :
      std::clamp(brush_channel(e, core::kBrushTaperEndChannel, e.brush_taper_end, p, u, tangent, false, contour, stamp), 0., 1.);
  double shape=u;
  if(e.brush_family!=core::BrushFamily::art && e.path_length_table && contour<e.path_length_table->contours.size())
    shape=brush_shape_position(e,u,e.path_length_table->contours[contour].length);
  if(shape<0 || shape>1)return 0;
  double taper = 1;
  if (start > 0) taper *= brush_taper_shape(shape / start, e.brush_taper_sharpness, p, e.brush_taper_pressure);
  if (end > 0) taper *= brush_taper_shape((1 - shape) / end, e.brush_taper_sharpness, p, e.brush_taper_pressure);
  return taper;
}
StrokeCoverageContour brush_image_tip_contour(const core::BrushTextureImage& image) {
  const double w = std::max(1U, image.width), h = std::max(1U, image.height), side = std::max(w, h);
  const double x = .5 * w / side, y = .5 * h / side;
  return {{-x, -y}, {x, -y}, {x, y}, {-x, y}};
}
bool uses_image_tip(const core::EvaluatedAppearanceEntry& entry) noexcept {
  return entry.brush_tip == core::BrushTip::image && !entry.brush_behavior.get().tip_image.pixels.empty() &&
      entry.brush_art.empty() && entry.brush_family != core::BrushFamily::art;
}

double brush_pressure(const core::EvaluatedAppearanceEntry& e, double p, double u, bool closed, core::Point tangent, std::size_t contour,
    std::size_t stamp) noexcept {
  if (e.brush_family == core::BrushFamily::none) return p;
  double width = 1;
  if (e.brush_behavior.get().mappings[0].active())
    width = std::clamp(brush_channel(e, 0, e.stroke_width, p, u, tangent, true, contour, stamp) / std::max(.01, e.stroke_width), 0., 10.);
  return width * brush_tilt_compression(e, u) * brush_taper(e, p, u, closed, tangent, contour, stamp);
}
double brush_nib_width(const core::EvaluatedAppearanceEntry& e, core::Point tangent) noexcept {
  if (e.brush_family == core::BrushFamily::none) return 1.0;
  const double a = (e.brush_angle+(e.brush_direction==core::BrushDirection::up || e.brush_direction==core::BrushDirection::down ? 90 : 0)) * pi / 180.0;
  const double x = e.brush_follow_path
      ? std::sin(a) : -tangent.y * std::cos(a) + tangent.x * std::sin(a);
  const double roundness=1-e.brush_flattening;
  return std::sqrt(x * x + roundness * roundness * (1 - x * x));
}

bool uses_continuous_brush(const core::EvaluatedAppearanceEntry& entry) noexcept {
  if (entry.brush_tilt_shading > 0) return false;
  if (std::ranges::any_of(entry.brush_behavior.get().textures, [](const auto& layer) {
        return layer.enabled && layer.opacity > 0 && layer.space == core::BrushMappingSpace::tip;
      })) return false;
  const auto& mappings = entry.brush_behavior.get().mappings;
  for (std::size_t i = 1; i < core::brush_channels.size(); ++i)
    if (i != core::kBrushTaperStartChannel && i != core::kBrushTaperEndChannel && mappings[i].active()) return false;
  // Size that changes independently per dab needs separate dabs; smooth size
  // variation stays one continuous ribbon.
  const auto& size = mappings[core::kBrushSizeChannel];
  if (size.varies() && size.variation_method == core::BrushVariationMethod::independent) return false;
  return (entry.brush_family == core::BrushFamily::basic || entry.brush_family == core::BrushFamily::calligraphic ||
          entry.brush_family == core::BrushFamily::textured) && entry.brush_texture_amount == 0 &&
      entry.brush_spacing <= .25 && entry.brush_scatter == 0 && entry.brush_scatter_x == 0 &&
      entry.brush_tip == core::BrushTip::round &&
      std::lround(entry.brush_shape_count) <= 1 && entry.brush_taper_opacity == 0;
}
namespace {
struct PlannedTile final {
  double distance{};
  core::BrushTilePart tile{core::BrushTilePart::middle};
  double stretch{1};
};
// Pattern placement: start/end tiles sit flush with open path ends, and the middle
// holds a whole number of tiles. Touching or overlapping tiles stretch slightly so
// seamless designs still meet; tiles with gaps keep their shape and share the slack.
std::vector<PlannedTile> plan_pattern_tiles(bool enabled, double length, bool closed, double width,
    double tile_length, double step, const std::array<double, 2>& end_extent) {
  std::vector<PlannedTile> tiles;
  if (!enabled || length <= 1e-9 || step <= 1e-9) return tiles;
  const double overlap = tile_length - step;
  if (closed) {
    const double count = std::max(1.0, std::round(length / step));
    if (count > 65536) return {};
    const double spacing = length / count;
    for (double i = 0; i < count; ++i) tiles.push_back({i * spacing, core::BrushTilePart::middle, overlap >= 0 ? spacing / step : 1});
    return tiles;
  }
  double start = width * end_extent[0], end = width * end_extent[1], cap = 1;
  if (start + end > length) { cap = length / (start + end); start *= cap; end *= cap; }
  const double middle = length - start - end;
  if (start > 0) tiles.push_back({start / 2, core::BrushTilePart::start, cap});
  if (middle > 1e-9) {
    const double count = std::max(1.0, std::round((middle - overlap) / step));
    if (count > 65536) return {};
    if (overlap >= 0) {
      const double stretch = middle / (count * step + overlap);
      for (double i = 0; i < count; ++i) tiles.push_back({start + stretch * (tile_length / 2 + i * step), core::BrushTilePart::middle, stretch});
    } else if (count == 1) {
      tiles.push_back({start + middle / 2, core::BrushTilePart::middle, 1});
    } else {
      const double spacing = (middle - tile_length) / (count - 1);
      for (double i = 0; i < count; ++i) tiles.push_back({start + tile_length / 2 + i * spacing, core::BrushTilePart::middle, 1});
    }
  }
  if (end > 0) tiles.push_back({length - end / 2, core::BrushTilePart::end, cap});
  return tiles;
}
}  // namespace
BrushCoverage evaluate_brush(const core::EvaluatedAppearanceEntry& source,
    const core::CanonicalPath& path, const ArcLengthTable& local_table,
    const core::AffineTransform& world) {
  BrushCoverage result;
  auto entry=source;
  if (entry.brush_family == core::BrushFamily::none || entry.stroke_width <= 0) return result;
  ArcLengthTable world_table;
  const ArcLengthTable* table = &local_table;
  std::optional<core::AffineTransform> inverse;
  if (!entry.brush_scale_with_object) {
    inverse = core::inverse(world);
    if (!inverse) return result;
    auto world_path = path;
    for (auto& element : world_path.elements)
      for (auto& point : element.points) point = core::transform_point(world, point);
    world_table = build_arc_length_table(world_path, local_table.quality);
    table = &world_table;
  }
  const auto family = entry.brush_family;
  entry.brush_angle += brush_start_angle(entry.brush_angle_randomize, static_cast<std::uint64_t>(entry.brush_seed));
  entry.path_length_table=std::shared_ptr<const ArcLengthTable>(table,[](const auto*){});
  core::for_each_brush_mapping(entry.brush_behavior.write(),[](const auto&,auto& mapping){core::bound_sampled_profile(mapping.curve);});
  const bool textured = entry.brush_texture_amount > 0;
  if (uses_continuous_brush(entry)) {
    result.marks.push_back({variable_width_stroke_coverage(entry, *table)});
  } else {
    const std::size_t budget = table->quality == core::EvaluationQuality::final ? 32768 : 8192;
    const std::size_t vertex_budget = table->quality == core::EvaluationQuality::final ? 1048576 : 262144;
    const int resolution = table->quality == core::EvaluationQuality::final ? 32 : 16;
    // Image tips stamp the tip image's quad; each mark records its image frame.
    const bool image_tip = uses_image_tip(entry);
    if (image_tip) result.tip_image = entry.brush_behavior.get().tip_image;
    auto default_tip = image_tip ? brush_image_tip_contour(entry.brush_behavior.get().tip_image)
                                 : brush_tip_contour(entry.brush_tip, resolution);
    for (auto& p : default_tip) p = brush_source_point(entry, p);
    double tile_width = 1;
    // Pattern start/end artwork is placed once at open ends around the repeating
    // middle tile; other families stamp only middle artwork.
    std::array<std::vector<core::BrushArtShape>, 2> end_art;
    std::array<double, 2> end_extent{};
    for (auto& shape : entry.brush_art) if (shape.part != core::BrushTilePart::middle && family == core::BrushFamily::pattern)
      end_art[shape.part == core::BrushTilePart::start ? 0 : 1].push_back(shape);
    std::erase_if(entry.brush_art, [](const auto& shape) { return shape.part != core::BrushTilePart::middle; });
    // Direction and flips are invariant across stamps. Transform the evaluation
    // copy once rather than allocate a directed outline for every placement.
    for (auto& shape : entry.brush_art) for (auto& outline : shape.contours) for (auto& p : outline) {
      p = brush_source_point(entry, p);
      tile_width = std::max(tile_width, std::abs(p.x) * 2);
    }
    // End tiles are centred on their own bounds so they can sit flush with the path ends.
    for (std::size_t side = 0; side < 2; ++side) {
      double low = std::numeric_limits<double>::infinity(), high = -low;
      for (auto& shape : end_art[side]) for (auto& outline : shape.contours) for (auto& p : outline) {
        p = brush_source_point(entry, p); low = std::min(low, p.x); high = std::max(high, p.x);
      }
      if (high <= low) { end_art[side].clear(); continue; }
      end_extent[side] = high - low;
      for (auto& shape : end_art[side]) for (auto& outline : shape.contours) for (auto& p : outline) p.x -= (low + high) / 2;
    }
    // Variant groups: every shape at once, or one group of shapes per stamp.
    std::vector<std::vector<std::size_t>> variants;
    if (entry.brush_variants == core::BrushVariants::all || family == core::BrushFamily::art) {
      variants.emplace_back();
      for (std::size_t i = 0; i < entry.brush_art.size(); ++i) variants.back().push_back(i);
    } else {
      std::map<std::uint32_t, std::vector<std::size_t>> groups;
      for (std::size_t i = 0; i < entry.brush_art.size(); ++i) groups[entry.brush_art[i].variant].push_back(i);
      for (auto& [id, members] : groups) variants.push_back(std::move(members));
    }
    // Shape Count multiplies the marks per step; budgets resample the stroke evenly.
    const auto shape_count = family == core::BrushFamily::art ? std::size_t{1} :
        static_cast<std::size_t>(std::clamp(std::lround(entry.brush_shape_count), 1L, 16L));
    const std::size_t marks_per_stamp = shape_count * (!entry.brush_art.empty() ? std::max({entry.brush_art.size(), end_art[0].size(), end_art[1].size()}) : !textured ? 1 :
        entry.brush_texture==core::BrushTexture::soft ? 8 : entry.brush_texture==core::BrushTexture::watercolor ? 2 : 5);
    std::size_t vertices_per_stamp=default_tip.size()*marks_per_stamp;
    if (!entry.brush_art.empty()) {
      vertices_per_stamp=0;
      for (const auto& shape:entry.brush_art) for (const auto& outline:shape.contours) vertices_per_stamp+=outline.size();
      for (const auto& tile:end_art) {
        std::size_t count{};
        for (const auto& shape:tile) for (const auto& outline:shape.contours) count+=outline.size();
        vertices_per_stamp=std::max(vertices_per_stamp,count);
      }
      vertices_per_stamp*=shape_count;
    }
    const auto seed = static_cast<std::uint64_t>(entry.brush_seed);
    std::size_t vertices{}, stamp_index{}, middle_index{};
    double mark_alpha = 1;  // Taper Opacity of the current dab
    const bool contact_grain = entry.brush_tilt_shading > 0 || std::ranges::any_of(entry.brush_behavior.get().textures,
        [](const auto& layer) { return layer.enabled && layer.opacity > 0 && layer.space == core::BrushMappingSpace::tip; });
    const bool lean_contact = core::brush_lean_shapes_contact(entry.brush_tilt_shading, entry.brush_behavior.get().textures);
    std::optional<core::AffineTransform> contact_frame;
    const auto append = [&](BrushMark mark) {
      mark.opacity *= mark_alpha;
      mark.cap *= mark_alpha;
      std::erase_if(mark.contours,[](const auto& contour) {return contour.size()<3;});
      if (mark.contours.empty()) return;
      if (image_tip) {
        const auto& q = mark.contours.front();
        mark.tip_frame = core::AffineTransform{q[1].x - q[0].x, q[1].y - q[0].y, q[3].x - q[0].x, q[3].y - q[0].y, q[0].x, q[0].y};
      } else if (contact_grain) mark.tip_frame = contact_frame;
      std::size_t count{};
      for (const auto& c : mark.contours) count += c.size();
      if (vertices + count > vertex_budget || result.marks.size() >= budget) {
        result.approximate = true; return;
      }
      vertices += count;
      result.marks.push_back(std::move(mark));
    };
    for (std::size_t ci = 0; ci < table->contours.size(); ++ci) {
      const auto profile = prepare_width_profile(entry.stroke_width_profile, table->contours[ci].source_contour);
      const auto width_at = [&](double u) {return .5 * sample_stroke_width_modulation(entry,ci,u) *
          (sample_width_profile(profile,u,true) + sample_width_profile(profile,u,false));};
      const auto offset_at = [&](double u) {return .25 * sample_stroke_width_modulation(entry,ci,u) *
          (sample_width_profile(profile,u,true) - sample_width_profile(profile,u,false));};
      const auto& contour = table->contours[ci];
      if (contour.length <= 1e-9) continue;
      const bool art = family == core::BrushFamily::art;
      // Pattern repeats bend along the path like art brushes, so tiles that are
      // designed to join stay connected through curves instead of kinking.
      const bool bend = family == core::BrushFamily::pattern && entry.brush_follow_path && !image_tip;
      const bool variable_spacing = entry.brush_behavior.get().mappings[3].active();
      // Mapped spacing may fall to 1 %, or to the base spacing when it is finer.
      const double spacing_floor = std::min(.01, entry.brush_spacing);
      const double minimum_step = entry.brush_spacing < .01 ? .001 : .01;
      const double requested_step = std::max(minimum_step, entry.stroke_width *
          (variable_spacing ? spacing_floor : textured ? std::min(entry.brush_spacing, 0.15) : entry.brush_spacing) * tile_width);
      const auto requested = std::max(1.0, std::ceil(contour.length / requested_step));
      const auto remaining_contours=table->contours.size()-ci;
      const auto capacity=std::min((budget-result.marks.size())/marks_per_stamp,
          (vertex_budget-vertices)/vertices_per_stamp)/remaining_contours;
      if (capacity<(contour.closed || art ? 1U : 2U)) {result.approximate=true;continue;}
      const auto ranges=art ? art_ranges(entry,contour.length,capacity,result.approximate) : std::vector<std::pair<double,double>>{};
      const auto max_intervals=capacity-(contour.closed ? 0 : 1);
      const auto count = art ? ranges.size() : static_cast<std::size_t>(std::min(requested, double(max_intervals)));
      result.marks.reserve(std::min(budget, result.marks.size() +
          (count + (contour.closed || art ? 0 : 1)) * marks_per_stamp));
      const bool resampled=!art && requested>double(max_intervals);
      // Closed contours fit a whole number of tiles and omit the duplicated seam.
      const double step = contour.closed || resampled ? contour.length / std::max(std::size_t{1},count) : requested_step;
      const auto planned = plan_pattern_tiles(family == core::BrushFamily::pattern && !variable_spacing && !textured,
          contour.length, contour.closed, entry.stroke_width, entry.stroke_width * tile_width, requested_step, end_extent);
      const bool fitted = !planned.empty() && planned.size() <= capacity;
      result.approximate |= resampled && !fitted;
      double distance = 0;
      const std::size_t stamps = fitted ? planned.size() : count + (contour.closed || art ? 0 : 1);
      for (std::size_t i = 0; i < stamps; ++i, ++stamp_index) {
        if (result.marks.size() >= budget || vertices >= vertex_budget) { result.approximate=true; break; }
        if (fitted) distance = planned[i].distance;
        if (!art && distance > contour.length + 1e-8) break;
        const auto tile = fitted ? planned[i].tile : core::BrushTilePart::middle;
        const double stretch_x = fitted ? planned[i].stretch : 1;
        const double u = art ? .5*(ranges[i].first+ranges[i].second) : std::min(1.0, distance / contour.length);
        const double pressure = pressure_at(entry, u);
        const auto coordinate = path_coordinate_at(*table, ci, u);
        const auto center = coordinate.point;
        const auto tangent = path_tangent_at(*table, coordinate);
        if (!fitted) distance += variable_spacing && !resampled ? std::max(minimum_step, entry.stroke_width * tile_width *
            std::clamp(brush_channel(entry, 3, entry.brush_spacing, pressure, u, tangent, false, ci, stamp_index), spacing_floor, 10.)) : step;
        if (!art && !dash_on(entry, u * contour.length)) continue;
        // Shape Count stamps extra dabs at this step, each with its own jitter.
        const std::size_t copies = art || tile != core::BrushTilePart::middle ? 1 :
            brush_shape_copies(entry.brush_shape_count, entry.brush_shape_count_jitter, seed, stamp_index);
        for (std::size_t copy = 0; copy < copies; ++copy) {
          const std::size_t stamp = brush_copy_stamp(stamp_index, copy);
          mark_alpha = entry.brush_taper_opacity > 0 ? brush_taper_alpha(brush_taper(entry, pressure, u,
              contour.closed, tangent, ci, stamp), entry.brush_taper_opacity) : 1;
          const auto channel = [&](std::size_t n, double base, double low, double high) {
            return std::clamp(brush_channel(entry, n, base, pressure, u, tangent, false, ci, stamp), low, high);
          };
          const double nominal_size = entry.stroke_width * brush_pressure(entry, pressure, u, contour.closed, tangent, ci, stamp);
          const double size = nominal_size * width_at(u);
          if (!art && size <= 1e-8) continue;
          const double angle = channel(core::kBrushAngleChannel, entry.brush_angle, -360000, 360000) * pi / 180 +
              (entry.brush_follow_path ? std::atan2(tangent.y, tangent.x) : 0);
          const double scatter_amount = channel(core::kBrushScatterYChannel, entry.brush_scatter, 0, 10);
          const double scatter_x_amount = channel(core::kBrushScatterXChannel, entry.brush_scatter_x, 0, 10);
          const double scatter = entry.stroke_width * scatter_amount *
              (scatter_amount==0 ? 0:2*brush_variation(entry,core::kBrushScatterYChannel,u,stamp)-1) + nominal_size * offset_at(u);
          const double scatter_x = entry.stroke_width * scatter_x_amount *
              (scatter_x_amount==0 ? 0:2*brush_variation(entry,core::kBrushScatterXChannel,u,stamp)-1);
          const double roundness = 1 - channel(core::kBrushFlatteningChannel, entry.brush_flattening, 0, .99);
          core::Point shifted{center.x - tangent.y * scatter + tangent.x * scatter_x,
              center.y + tangent.x * scatter + tangent.y * scatter_x};
          if (lean_contact) {
            // The point's edge stays under the pen; the contact extends below its side.
            const auto tilt = brush_input(entry, pressure, u, tangent, ci, core::BrushControl::tilt_direction);
            const double lean = (tilt.tilt_direction * 2 - 1) * pi;
            const double reach = size / 2 * core::brush_lean_offset(
                core::brush_tilt_shading_amount(tilt.tilt, entry.brush_tilt_shading, entry.brush_tilt_cutoff));
            shifted.x += std::cos(lean) * reach;
            shifted.y += std::sin(lean) * reach;
          }
          const double ca = std::cos(angle), sa = std::sin(angle);
          // Flip jitter mirrors this dab's tip or artwork (art brushes stay whole).
          const double flip_x = brush_flip_jitter(entry.brush_flip_x_jitter, seed, stamp, 72) ? -1 : 1;
          const double flip_y = brush_flip_jitter(entry.brush_flip_y_jitter, seed, stamp, 73) ? -1 : 1;
          const auto place = [&](const StrokeCoverageContour& source, double scale, double lateral) {
            StrokeCoverageContour points;
            StrokeCoverageContour samples;
            const auto clipped=art ? clip_art(source,(ranges[i].first-.5)*tile_width,(ranges[i].second-.5)*tile_width) : StrokeCoverageContour{};
            if(bend) for(std::size_t k=0;k<source.size();++k) {
              const auto a=source[k], b=source[(k+1)%source.size()];
              const int divisions=std::clamp(static_cast<int>(std::ceil(std::hypot(b.x-a.x,b.y-a.y)/.05)),1,64);
              for(int j=0;j<divisions;++j) samples.push_back({std::lerp(a.x,b.x,double(j)/divisions),std::lerp(a.y,b.y,double(j)/divisions)});
            }
            if(art) for(std::size_t k=0;k<clipped.size();++k) {
              const auto a=clipped[k], b=clipped[(k+1)%clipped.size()];
              const int divisions=std::clamp(static_cast<int>(std::ceil(std::abs(b.x-a.x)/tile_width * (resolution*8))),1,4096);
              if(samples.size()+divisions>vertex_budget-vertices) {result.approximate=true;break;}
              for(int j=0;j<divisions;++j) samples.push_back({std::lerp(a.x,b.x,double(j)/divisions),std::lerp(a.y,b.y,double(j)/divisions)});
            }
            const auto& outline = art || bend ? samples : source;
            const double local = angle - std::atan2(tangent.y, tangent.x);
            const double la = std::cos(local), lb = std::sin(local);
            points.reserve(outline.size());
            for (const auto p : outline) {
              if (art) {
                const double at = brush_art_position(entry, std::clamp(p.x / tile_width + 0.5, 0.0, 1.0),
                    entry.stroke_width * tile_width, contour.length);
                const auto sample = path_coordinate_at(*table, ci, at);
                const auto pos = sample.point;
                const auto direction = path_tangent_at(*table, sample);
                const double w = entry.stroke_width * brush_pressure(entry, pressure_at(entry,at), at, contour.closed, direction, ci, stamp);
                const double fit = entry.brush_fitting == core::BrushFitting::proportional
                    ? std::min(1., contour.length / std::max(.0001, entry.stroke_width * tile_width)) : 1.;
                const double y = w * fit * (p.y * width_at(at) * roundness + offset_at(at)) + scatter;
                const double x = p.y * w * std::sin(angle - std::atan2(tangent.y, tangent.x)) + scatter_x;
                points.push_back({pos.x - direction.y * y + direction.x * x, pos.y + direction.x * y + direction.y * x});
              } else if (bend) {
                const double lx = p.x * flip_x * size * scale * stretch_x, ly = p.y * flip_y * size * scale * roundness + lateral;
                const double along = u * contour.length + scatter_x + la * lx - lb * ly, across = lb * lx + la * ly + scatter;
                const double wrapped = contour.closed ? along - std::floor(along / contour.length) * contour.length
                                                      : std::clamp(along, 0.0, contour.length);
                const auto sample = path_coordinate_at(*table, ci, wrapped / contour.length);
                const auto direction = path_tangent_at(*table, sample);
                // Open ends extend along the end tangent rather than folding back.
                const double overflow = contour.closed ? 0 : along - wrapped;
                points.push_back({sample.point.x + direction.x * overflow - direction.y * across,
                                  sample.point.y + direction.y * overflow + direction.x * across});
              } else {
                const double x = p.x * flip_x * size * scale * stretch_x, y = p.y * flip_y * size * scale * roundness + lateral;
                points.push_back({shifted.x + ca * x - sa * y, shifted.y + sa * x + ca * y});
              }
            }
            return points;
          };
          const auto stamp_shape = [&](const core::BrushArtShape& shape) {
            BrushMark mark; mark.position=u; mark.even_odd=shape.even_odd; mark.contour=ci;
            if(entry.brush_preserve_color || entry.brush_colorization != core::BrushColorization::original) mark.color=shape.color;
            for(const auto& outline:shape.contours) mark.contours.push_back(place(outline,1,0));
            append(std::move(mark));
          };
          if (contact_grain) {
            const double a = ca*size*stretch_x*flip_x, b = sa*size*stretch_x*flip_x;
            const double c = -sa*size*roundness*flip_y, d = ca*size*roundness*flip_y;
            contact_frame = core::AffineTransform{a,b,c,d,shifted.x-.5*(a+c),shifted.y-.5*(b+d)};
          }
          if (tile != core::BrushTilePart::middle) {
            for (const auto& shape : end_art[tile == core::BrushTilePart::start ? 0 : 1]) stamp_shape(shape);
          } else if (!entry.brush_art.empty()) {
            const auto group = entry.brush_variants == core::BrushVariants::random ?
                std::min(variants.size() - 1, std::size_t(random(seed, stamp, 60) * double(variants.size()))) :
                middle_index % variants.size();
            ++middle_index;
            for (const auto index : variants[group]) stamp_shape(entry.brush_art[index]);
          } else if (!art && textured && entry.brush_texture == core::BrushTexture::soft) {
            const int layers = 8;
            for (int layer = layers; layer > 0; --layer) {
              const double radius = double(layer) / layers;
              const double alpha = std::lerp(1.0 / layers, 0.035 * (1.1 - radius) /
                  std::max(0.02, 1 - entry.brush_spacing), entry.brush_texture_amount);
              append({{place(default_tip, radius, 0)}, {}, alpha, u, false, ci});
            }
          } else if (!art && textured) {
            const double amount = entry.brush_texture_amount;
            const bool wash = entry.brush_texture == core::BrushTexture::watercolor;
            const int grains = wash ? 2 : 5;
            for (int grain = 0; grain < grains; ++grain) {
              const double r = random(seed, stamp, 10 + grain);
              if (r < amount * 0.22) continue;
              const double lateral = (random(seed, stamp, 20 + grain) - 0.5) * size * amount;
              double scale = wash ? 0.8 + r * 0.35 : 0.12 + (1 - amount) * 0.65 + r * 0.12;
              if (entry.brush_texture == core::BrushTexture::charcoal) scale *= 1.6;
              if (entry.brush_texture == core::BrushTexture::dry) scale *= 0.55;
              const double alpha = wash ? 0.06 : (entry.brush_texture == core::BrushTexture::chalk ? 0.4 : 0.6);
              append({{place(default_tip, scale, lateral)}, {}, alpha * (0.5 + r * 0.5), u, false, ci});
            }
          } else append({{place(default_tip, 1, 0)}, {}, 1, u, false, ci});
        }
      }
    }
  }
  BrushCoverage secondary;
  if (entry.brush_dual_enabled) {
    auto mask = entry;
    mask.brush_dual_enabled = false; mask.brush_behavior = core::SharedBrushBehavior{};
    mask.brush_family = core::BrushFamily::pattern;
    mask.brush_art = entry.brush_behavior.get().secondary.art;
    mask.brush_tip = entry.brush_behavior.get().secondary.tip;
    mask.brush_texture = entry.brush_behavior.get().secondary.texture;
    mask.brush_texture_amount = entry.brush_behavior.get().secondary.texture_amount;
    mask.brush_flattening = entry.brush_behavior.get().secondary.flattening;
    mask.brush_angle = entry.brush_behavior.get().secondary.angle + entry.brush_dual_angle;
    mask.brush_spacing = entry.brush_dual_spacing; mask.brush_scatter = entry.brush_dual_scatter;
    mask.stroke_width *= entry.brush_dual_size;
    mask.brush_scale_with_object = true; mask.brush_colorization = core::BrushColorization::original;
    mask.brush_flow = 1;
    mask.brush_scatter_x = 0;
    // The secondary tip's own dynamics and grain; everything else is constant.
    {
      auto& mappings = mask.brush_behavior.write().mappings;
      mappings[core::kBrushSizeChannel].variation_minus = entry.brush_dual_size_jitter;
      mappings[core::kBrushAngleChannel].variation_minus = entry.brush_dual_angle_jitter;
      mappings[core::kBrushAngleChannel].variation_plus = entry.brush_dual_angle_jitter;
      mappings[core::kBrushOpacityChannel].variation_minus = entry.brush_dual_opacity_jitter * mask.opacity;
    }
    if (entry.brush_behavior.get().dual_texture.enabled) mask.brush_behavior.write().textures = {entry.brush_behavior.get().dual_texture};
    mask.brush_behavior.write().tip_image = entry.brush_behavior.get().secondary.image;
    mask.brush_taper_start = mask.brush_taper_end = 0; mask.stroke_width_profile.clear();
    mask.brush_hue = 0; mask.brush_saturation = mask.brush_brightness = 1;
    mask.brush_direction = core::BrushDirection::right; mask.brush_flip_along = mask.brush_flip_across = false;
    mask.brush_shape_count = 1; mask.brush_flip_x_jitter = mask.brush_flip_y_jitter = 0;
    mask.brush_angle_randomize = false; mask.brush_taper_opacity = 0;
    mask.brush_rendering = core::BrushRendering::build_up; mask.brush_burnt_edges = 0;
    mask.brush_secondary_mix = 0; mask.brush_tilt_size_compression = 0; mask.brush_tilt_shading = 0;
    secondary = evaluate_brush(mask, path, *table, {});
  }
  // Non-scaling brushes evaluate in world space; their texture field stays there.
  finish_brush_coverage(result, entry, *table, entry.brush_dual_enabled ? &secondary : nullptr,
      inverse ? world : core::AffineTransform{});
  // Glazes keep each point's strongest generated mark, which is independent of
  // order; captured artwork keeps its layered shapes in Build Up.
  if (entry.brush_rendering != core::BrushRendering::build_up && entry.brush_art.empty() &&
      entry.brush_family != core::BrushFamily::art) {
    // Layers of one stroke exist on Paint Layers only; a vector stroke glazes.
    result.rendering = entry.brush_rendering == core::BrushRendering::layered_glaze ? core::BrushRendering::glaze
                                                                                    : entry.brush_rendering;
    const bool intense = entry.brush_rendering == core::BrushRendering::intense_glaze;
    std::ranges::stable_sort(result.marks, {}, [intense](const BrushMark& mark) { return intense ? mark.cap : mark.opacity; });
  }
  double min_x = std::numeric_limits<double>::infinity(), min_y = min_x;
  double max_x = -min_x, max_y = -min_x;
  for (auto& mark : result.marks) {
    if (inverse && mark.tip_frame) mark.tip_frame = core::compose(*inverse, *mark.tip_frame);
  }
  for (auto& mark : result.marks) for (auto& contour : mark.contours) for (auto& p : contour) {
    if (inverse) p = core::transform_point(*inverse, p);
    min_x = std::min(min_x, p.x); min_y = std::min(min_y, p.y);
    max_x = std::max(max_x, p.x); max_y = std::max(max_y, p.y);
  }
  if (std::isfinite(min_x)) result.bounds = {min_x, min_y, max_x - min_x, max_y - min_y};
  return result;
}
}  // namespace vecto::geometry
