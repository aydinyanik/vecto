// Gaussian Splat resources of the tiled particle renderer (gaussian-splats.md 4.3, 5): the
// capture's static records, uploaded once per decoded source and shared by every frame and
// every object linking it, and the per-frame splat table (splat.glsl).
#include "particles_3d_vulkan.hpp"

#include "particles_3d_layers.hpp"
#include "particles_3d_lighting.hpp"
#include "particles_3d_shadows.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/length_unit.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numbers>

namespace vecto::renderer::particles3d {

bool splat_blends_linearised(const core::GaussianSplatIntent& settings, const core::GaussianSplatSource& source) noexcept {
  return core::splat_capture_srgb(settings, source) &&
         settings.blend_space == static_cast<std::int64_t>(core::SplatBlendSpace::scene_linear);
}

namespace {

// Words 720-749: the environment light record (lighting.glsl environmentIrradiance).
constexpr std::size_t kSplatEnvironmentWords = 720, kSplatTableWords = kSplatEnvironmentWords + kEnvironmentWords;
constexpr std::uint32_t kGaussianSplatFieldLanes = 3;
constexpr std::size_t kSplatLightWords = 116, kSplatLightStride = kAreaLightWords;

using Vector3 = std::array<double, 3>;

Vector3 column(const core::SpatialMatrix& m, std::size_t c) {
  return {m.m[c], m.m[4 + c], m.m[8 + c]};
}
Vector3 cross(const Vector3& a, const Vector3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double dot(const Vector3& a, const Vector3& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
double length(const Vector3& a) {
  return std::sqrt(dot(a, a));
}

// Relighting words 96-435 (gaussian-splats.md section 6, splat.glsl). Off (word 96 zero) at
// Light Response 0%, so an unlit capture runs none of it.
void put_relighting(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame) {
  const auto& splats = *frame.splats;
  const auto& settings = splats.settings;
  const auto& source = *splats.source;
  const auto put = [&](std::size_t at, double value) { table[at] = std::bit_cast<std::uint32_t>(float(value)); };
  if (!(settings.light_response > 0)) return;
  table[96] = 1U;
  put(98, std::clamp(settings.light_response, 0.0, 100.0) / 100);
  put(99, std::clamp(settings.delight, 0.0, 100.0) / 100);
  put(100, std::clamp(settings.captured_specular, 0.0, 100.0) / 100);
  const bool exact = settings.normals == static_cast<std::int64_t>(core::SplatNormals::exact) &&
                     source.normals.size() == source.count;
  table[101] = exact ? 1U : 0U;
  const bool srgb = core::splat_capture_srgb(settings, source);
  table[103] = srgb ? 1U : 0U;
  put(104, srgb ? source.median_luminance_srgb : source.median_luminance_linear);
  put(105, kLayerMetresPerUnit);
  // Normals map to the layer through the inverse transpose of object -> layer (rows 80-91).
  const auto& m = frame.output_from_local.m;
  const Vector3 x{m[0], m[4], m[8]}, y{m[1], m[5], m[9]}, z{m[2], m[6], m[10]};
  const auto yz = cross(y, z), zx = cross(z, x), xy = cross(x, y);
  const double determinant = dot(x, yz);
  if (std::abs(determinant) > 1e-30) {
    // Rows of (M^-1)^T: the cofactor columns over the determinant.
    for (std::size_t row = 0; row < 3; ++row) {
      put(106 + 3 * row, yz[row] / determinant);
      put(107 + 3 * row, zx[row] / determinant);
      put(108 + 3 * row, xy[row] / determinant);
    }
  }
  table[97] = put_area_lights(std::span(table).subspan(kSplatLightWords, kSplatLightStride * kMaximumAreaLights),
                              frame.lights, frame.origin);
  put_environment(std::span(table).subspan(kSplatEnvironmentWords, kEnvironmentWords), frame);
}

// Shadows (section 7, GS-005), words 436-719 (splat_shadow_grid.glsl): one light-space opacity
// grid per lit Area Light, framed around the capture's robust bounds as the light sees them,
// and the 3D Layer's Shadow Catchers it darkens. Built only while relit with Cast Shadows on;
// `grid_base` is its first word in `live`.
// Columns per side come from the 3D Layer's Shadow Quality (frame.shadow_columns, decision D20).
constexpr std::uint32_t kShadowColumns = 128, kShadowSlices = 64;
constexpr std::size_t kShadowFrameWords = 444, kShadowFrameStride = 12;
constexpr std::size_t kShadowCatcherCount = 636, kShadowCatcherWords = 640, kShadowCatcherStride = 20;
constexpr std::size_t kShadowMaximumCatchers = 4;

// Words 636-719: the catchers, as rectangles in origin-relative layer space.
void put_shadow_catchers(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame) {
  const std::span words(table.data() + kShadowCatcherWords, kShadowCatcherStride * kShadowMaximumCatchers);
  table[kShadowCatcherCount] = particles3d::put_shadow_catchers(words, frame.catchers, frame.origin);
}

// The casters of `frame`'s layer grid (GS-007): its 3D Layer's casting captures, or the capture
// alone when its frame lists none (a frame built outside the evaluator).
std::vector<core::GaussianSplatCaster> shadow_casters(const core::Particle3DFrame& frame) {
  if (!frame.splat_casters.empty()) return frame.splat_casters;
  if (!frame.splats->settings.cast_shadows) return {};
  return {{frame.owner, frame.splats, frame.output_from_local, frame.origin}};
}

// The casters' boxes in `frame`'s origin-relative layer space: each robust bounds (inside a
// Keep Inside crop, the overlap) as its corners; false when none is left.
bool caster_corners(const core::Particle3DFrame& frame, std::span<const core::GaussianSplatCaster> casters,
                    std::vector<Vector3>& corners, double& offset) {
  for (const auto& caster : casters) {
    const auto& settings = caster.splats->settings;
    std::array<double, 3> low = settings.robust_minimum, high = settings.robust_maximum;
    bool empty = false;
    if (settings.crop && !settings.invert_crop) {
      for (std::size_t axis = 0; axis < 3; ++axis) {
        low[axis] = std::max(low[axis], settings.crop_center[axis] - 0.5 * settings.crop_size[axis]);
        high[axis] = std::min(high[axis], settings.crop_center[axis] + 0.5 * settings.crop_size[axis]);
        empty |= low[axis] > high[axis];
      }
    }
    if (empty) continue;
    const auto& m = caster.output_from_local.m;
    const Vector3 shift{caster.origin.x - frame.origin.x, caster.origin.y - frame.origin.y,
                        caster.origin.z - frame.origin.z};
    for (std::size_t k = 0; k < 8; ++k) {
      const Vector3 c{(k & 1) ? high[0] : low[0], (k & 2) ? high[1] : low[1], (k & 4) ? high[2] : low[2]};
      Vector3 corner{};
      for (std::size_t row = 0; row < 3; ++row)
        corner[row] = m[4 * row] * c[0] + m[4 * row + 1] * c[1] + m[4 * row + 2] * c[2] + shift[row];
      corners.push_back(corner);
    }
    offset = std::max(offset, std::abs(settings.offset));
  }
  return !corners.empty();
}

// `caster`: the table one caster deposits with (every grid word, whatever it receives);
// otherwise the drawn capture's, which reads the grid only to receive or to darken the layer's
// surfaces (the first caster does, once for the layer).
void put_shadows(std::vector<std::uint32_t>& table, const core::Particle3DFrame& frame, std::uint32_t grid_base,
                 bool caster) {
  const auto& settings = frame.splats->settings;
  const auto put = [&](std::size_t at, double value) { table[at] = std::bit_cast<std::uint32_t>(float(value)); };
  const auto read = [&](std::size_t at) { return double(std::bit_cast<float>(table[at])); };
  const std::uint32_t lights = table[96] ? table[97] : 0U;
  if (!lights) return;
  // Words 632-635: whether the capture reads the 3D Layer's particle shadows (particles-3d.md
  // 8.6) and its origin, which turns its origin-relative points into that grid's space.
  table[632] = settings.receive_shadows && settings.light_response > 0 ? 1U : 0U;
  put(633, frame.origin.x);
  put(634, frame.origin.y);
  put(635, frame.origin.z);
  const auto casters = shadow_casters(frame);
  if (casters.empty()) return;
  // Bit 4: the 3D Layer's surfaces (Shadow Catchers and meshes) receive through the front slab.
  const bool surfaces = casters.front().owner == frame.owner;
  if (!caster && !settings.receive_shadows && !surfaces) return;
  std::vector<Vector3> corners;
  double offset = 0;
  if (!caster_corners(frame, casters, corners, offset)) return;
  table[436] = 1U | (settings.receive_shadows ? 2U : 0U) | (surfaces ? 4U : 0U);
  table[437] = grid_base;
  const std::uint32_t side = frame.shadow_columns ? frame.shadow_columns : kShadowColumns;
  table[438] = side;
  table[439] = kShadowSlices;
  table[440] = lights;
  if (surfaces) put_shadow_catchers(table, frame);
  // Bias: a receiver reads the optical depth a slice in front of its own, a quarter of a column
  // off its surface toward the light, so its own deposit never shadows it.
  put(441, 1.0);
  put(442, 0.25);
  // The casters' boxes, grown by the largest Offset.
  double extent = 0;
  for (std::size_t k = 1; k < corners.size(); ++k) {
    const Vector3 span{corners[k][0] - corners[0][0], corners[k][1] - corners[0][1], corners[k][2] - corners[0][2]};
    extent = std::max(extent, length(span));
  }
  const double grow = 0.02 * extent + offset * read(46);
  for (std::uint32_t light = 0; light < lights; ++light) {
    const std::size_t axes = kSplatLightWords + kSplatLightStride * light;
    const std::size_t at = kShadowFrameWords + kShadowFrameStride * light;
    const Vector3 centre{read(axes), read(axes + 1), read(axes + 2)};
    const Vector3 axis{read(axes + 3), read(axes + 4), read(axes + 5)};
    const Vector3 u{read(axes + 6), read(axes + 7), read(axes + 8)};
    const Vector3 v{read(axes + 9), read(axes + 10), read(axes + 11)};
    // The apex the light's rays leave from: behind the panel by its half size over the tangent
    // of its half spread, so the frame's cone matches the light's; a narrow light is parallel.
    const double cone = read(axes + 17);
    const double half = cone > 0 ? std::acos(std::clamp(cone, -1.0, 1.0)) : std::numbers::pi / 2;
    const bool orthographic = half < 0.25 * std::numbers::pi / 180;
    const double back = half >= 0.499 * std::numbers::pi || orthographic
                            ? 0.0
                            : std::max(read(axes + 12), read(axes + 13)) / std::tan(half);
    const Vector3 apex{centre[0] - axis[0] * back, centre[1] - axis[1] * back, centre[2] - axis[2] * back};
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, z0 = 1e300, z1 = -1e300;
    const double nearest = std::max(1e-3 * extent, 1e-6);
    bool clipped = false;
    for (const auto& corner : corners) {
      const Vector3 q{corner[0] - apex[0], corner[1] - apex[1], corner[2] - apex[2]};
      const double depth = dot(q, axis);
      z0 = std::min(z0, depth - grow);
      z1 = std::max(z1, depth + grow);
      double x = dot(q, u), y = dot(q, v);
      if (!orthographic) {
        if (depth <= nearest) {
          clipped = true;
          continue;
        }
        // Grown on the far side of the corner's depth, so the box's growth stays inside.
        const double shrink = std::max(depth - grow, nearest);
        x = (x + (x < 0 ? -grow : grow)) / shrink;
        y = (y + (y < 0 ? -grow : grow)) / shrink;
      } else {
        x += x < 0 ? -grow : grow;
        y += y < 0 ? -grow : grow;
      }
      x0 = std::min(x0, x);
      x1 = std::max(x1, x);
      y0 = std::min(y0, y);
      y1 = std::max(y1, y);
    }
    if (!orthographic) {
      // Corners at or behind the apex: the frame covers the 150 degrees in front of it.
      constexpr double kWidest = 3.7320508075688772;
      if (clipped) {
        x0 = -kWidest;
        y0 = -kWidest;
        x1 = kWidest;
        y1 = kWidest;
      }
      x0 = std::max(x0, -kWidest);
      y0 = std::max(y0, -kWidest);
      x1 = std::min(x1, kWidest);
      y1 = std::min(y1, kWidest);
      z0 = std::max(z0, nearest);
    }
    if (!(x1 > x0) || !(y1 > y0) || !(z1 > z0)) continue;
    // One spare column each side, so bilinear reads at the box's edge stay inside the grid.
    const double sx = (side - 2.0) / (x1 - x0), sy = (side - 2.0) / (y1 - y0);
    for (std::size_t i = 0; i < 3; ++i) put(at + i, apex[i]);
    table[at + 3] = orthographic ? 1U : 0U;
    put(at + 4, x0 - 1 / sx);
    put(at + 5, y0 - 1 / sy);
    put(at + 6, sx);
    put(at + 7, sy);
    put(at + 8, z0);
    put(at + 9, kShadowSlices / (z1 - z0));
    table[at + 10] = 1U;
    put(at + 11, back);
  }
}

std::uint64_t shadow_grid_words(const std::vector<std::uint32_t>& table) {
  if (!(table[436] & 1U)) return 0;
  return std::uint64_t(table[440]) * table[438] * table[438] * (kShadowSlices + 1);
}

// The identity of the inputs a shadow grid is built from: every table word except the view
// (projection rows 0-15, camera 32-38, motion blur 44 and 48-79) and the Shadow Catchers
// (636-719), which only its readers use. Words after the fixed ones are Field programs; a
// frame with Field targets is never reused (a Field may sample changing images).
std::uint64_t shadow_grid_key(const std::vector<std::uint32_t>& table) {
  std::uint64_t hash = 14695981039346656037ULL;
  for (std::size_t word = 0; word < std::min<std::size_t>(table.size(), kSplatTableWords); ++word) {
    const bool view = word < 16 || (word >= 32 && word <= 38) || word == 44 || (word >= 48 && word < 80);
    if (view || word >= 636) continue;
    hash = (hash ^ table[word]) * 1099511628211ULL;
  }
  return hash;
}

// Kept layer grids across every 3D Layer (GS-007): two per layer for two layers.
constexpr std::size_t kRetainedShadowGrids = 4;
// The captures one layer grid deposits (a layer with more casts from its first ones).
constexpr std::uint32_t kMaximumShadowCasters = 16;

// The lights a grid of `grid_words` holds at `side` columns per side.
std::uint32_t frame_lights(std::uint32_t grid_words, std::uint32_t side) {
  return grid_words / (side * side * (kShadowSlices + 1));
}

// Words 92-94 hold each Field target's program offset (0: none) after this call. `caster`
// writes every shadow grid word (put_shadows).
std::vector<std::uint32_t> splat_table(const core::Particle3DFrame& frame, bool caster = false) {
  const auto& splats = *frame.splats;
  const auto& source = *splats.source;
  const auto& settings = splats.settings;
  std::vector<std::uint32_t> table(kSplatTableWords);
  const auto put = [&](std::size_t at, double value) { table[at] = std::bit_cast<std::uint32_t>(float(value)); };

  const auto rows = projection_rows(frame.camera, frame.output_from_local);
  for (std::size_t i = 0; i < rows.size(); ++i) table[i] = std::bit_cast<std::uint32_t>(rows[i]);

  // The object's largest axis scale maps object units to world (document pixels).
  const auto& m = frame.output_from_local.m;
  double object_scale = 0;
  for (int column = 0; column < 3; ++column) {
    object_scale = std::max(object_scale, std::hypot(m[column], m[4 + column], m[8 + column]));
  }
  put(16, std::clamp(settings.opacity, 0.0, 100.0) / 100);
  put(17, std::clamp(settings.size, 0.0, 400.0) / 100);
  put(18, std::clamp(settings.min_opacity, 0.0, 100.0) / 100);
  const double max_world = core::length_to_pixels(settings.max_size * 100, core::LengthUnit::centimeters);
  put(19, settings.max_size > 0 && object_scale > 0 ? max_world / object_scale : 0.0);
  table[20] = settings.crop ? (settings.invert_crop ? 2U : 1U) : 0U;
  for (std::size_t axis = 0; axis < 3; ++axis) {
    put(21 + axis, settings.crop_center[axis] - 0.5 * settings.crop_size[axis]);
    put(24 + axis, settings.crop_center[axis] + 0.5 * settings.crop_size[axis]);
  }
  const bool diffuse = settings.view_dependence == static_cast<std::int64_t>(core::SplatViewDependence::diffuse_only);
  table[27] = diffuse ? 0U : source.sh_degree;
  table[28] = diffuse ? 0U : source.lobes;
  const auto rest_words = static_cast<std::uint32_t>(core::splat_rest_words(source.sh_degree));
  table[29] = rest_words;
  table[30] = static_cast<std::uint32_t>(source.count) * rest_words;
  table[31] = static_cast<std::uint32_t>(source.count);

  // The SH view direction is camera-to-centre in object space (4.2), so rotating the
  // object rotates its view-dependent colour with no SH rotation.
  const auto view_to_world = core::inverse(frame.camera.world_to_view);
  const auto world_to_object = core::inverse(frame.output_from_local);
  const bool orthographic = frame.camera.lens.projection == core::CameraProjection::orthographic;
  table[35] = orthographic ? 1U : 0U;
  if (view_to_world && world_to_object) {
    const auto camera = world_to_object->map(view_to_world->map({}));
    put(32, camera.x);
    put(33, camera.y);
    put(34, camera.z);
    const auto ahead = world_to_object->map(view_to_world->map({0, 0, 1}));
    double dx = ahead.x - camera.x, dy = ahead.y - camera.y, dz = ahead.z - camera.z;
    const double length = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-30);
    put(36, dx / length);
    put(37, dy / length);
    put(38, dz / length);
  }
  // Classic captures were trained with a 0.3 px^2 screen filter; antialiased ones with
  // 0.1 px^2 and an opacity compensation (section 10, items 2 and 9).
  put(39, source.antialiased ? 0.1 : 0.3);
  table[40] = source.antialiased ? 1U : 0U;
  // Colour (5.4): Scene Linear converts each sRGB splat before blending; Capture blends in
  // the capture's space and the body converts once after (particles_3d_draw.cpp).
  table[41] = splat_blends_linearised(settings, source) ? 1U : 0U;
  put(42, 1.3);
  put(43, object_scale);
  // Motion blur (5.2): projection rows at shutter open and close (words 48-79).
  if (frame.shutter > 0) {
    table[44] = 1U;
    for (std::size_t side = 0; side < 2; ++side) {
      const auto& camera = frame.shutter_cameras[side];
      const bool usable = camera.width > 0 && camera.height > 0;
      const auto ends = projection_rows(usable ? camera : frame.camera, frame.shutter_output_from_local[side]);
      for (std::size_t i = 0; i < ends.size(); ++i) table[48 + 16 * side + i] = std::bit_cast<std::uint32_t>(ends[i]);
    }
  }
  // Offset (section 8): metres to world pixels, along each splat's Fast normal.
  const double pixels_per_metre = core::length_to_pixels(100, core::LengthUnit::centimeters);
  put(46, pixels_per_metre);
  put(47, settings.offset);
  // Field targets: object space to origin-relative layer space (the frame's origin is the
  // placement's translation), the rows field.comp and the Offset length conversion read.
  for (std::size_t row = 0; row < 3; ++row)
    for (std::size_t column = 0; column < 3; ++column) put(80 + 4 * row + column, m[4 * row + column]);
  // Exact normals (section 6) follow the SH-rest and lobe words in `trails`.
  table[102] = table[30] + static_cast<std::uint32_t>(source.count * source.lobes * core::kSplatLobeWords);
  put_relighting(table, frame);
  // Programs follow the fixed words; Path Field curve tables once each, patched in.
  std::vector<std::pair<const core::Particle3DPath*, std::uint32_t>> paths;
  for (std::size_t target = 0; target < splats.fields.size(); ++target) {
    const auto& program = splats.fields[target];
    if (!program.words || program.words->empty()) continue;
    std::vector<std::uint32_t> path_offsets;
    for (const auto& [word, path] : program.paths) {
      auto found = std::ranges::find_if(paths, [&](const auto& entry) { return entry.first == path.get(); });
      if (found == paths.end()) {
        paths.push_back({path.get(), static_cast<std::uint32_t>(table.size())});
        found = paths.end() - 1;
        table.insert(table.end(), path->words.begin(), path->words.end());
      }
      path_offsets.push_back(found->second);
    }
    const auto at = static_cast<std::uint32_t>(table.size());
    table.insert(table.end(), program.words->begin(), program.words->end());
    for (std::size_t index = 0; index < program.paths.size(); ++index)
      table[at + program.paths[index].first] = path_offsets[index];
    table[92 + target] = at;
    table[45] |= 1U << target;
  }
  // The shadow grid follows the Field lanes in `live`.
  put_shadows(table, frame, table[45] ? kGaussianSplatFieldLanes * static_cast<std::uint32_t>(source.count) : 0U, caster);
  return table;
}

}  // namespace

Cache::StagedSplats Cache::stage_splats(VulkanDevices gpu, std::shared_ptr<solid::RenderBudget> budget,
                                        const core::GaussianSplatSource& source) {
  StagedSplats staged;
  auto state = std::make_shared<State>();
  const VkDeviceSize base_bytes = source.base.size() * sizeof(std::uint32_t);
  const VkDeviceSize rest_bytes = source.rest.size() * sizeof(std::uint32_t);
  const VkDeviceSize lobe_bytes = source.lobe_words.size() * sizeof(std::uint32_t);
  const VkDeviceSize normal_bytes = source.normals.size() * sizeof(std::uint32_t);
  const VkDeviceSize extra_bytes = rest_bytes + lobe_bytes + normal_bytes;
  staged.base_bytes = base_bytes;
  staged.extra_bytes = extra_bytes;
  auto staging = std::make_unique<Buffer>();
  if (!state->channels.allocate(gpu, base_bytes, false, budget) ||
      (extra_bytes && !state->trails.allocate(gpu, extra_bytes, false, budget)) ||
      !staging->allocate(gpu, base_bytes + extra_bytes, true, budget)) {
    return staged;
  }
  staged.allocated = true;
  void* mapped{};
  if (vkMapMemory(gpu.device, staging->memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) return staged;
  auto* bytes = static_cast<std::uint8_t*>(mapped);
  std::memcpy(bytes, source.base.data(), base_bytes);
  if (rest_bytes) std::memcpy(bytes + base_bytes, source.rest.data(), rest_bytes);
  if (lobe_bytes) std::memcpy(bytes + base_bytes + rest_bytes, source.lobe_words.data(), lobe_bytes);
  if (normal_bytes) {
    std::memcpy(bytes + base_bytes + rest_bytes + lobe_bytes, source.normals.data(), normal_bytes);
  }
  vkUnmapMemory(gpu.device, staging->memory);
  // Never read in splat mode; tiles.comp still binds it.
  if (!state->batches.allocate(gpu, 16, true, budget)) return staged;
  const std::array<std::uint32_t, 4> zero{};
  if (!state->batches.write(zero.data(), sizeof(zero))) return staged;
  state->count = static_cast<std::uint32_t>(source.count);
  staged.state = std::move(state);
  staged.staging = std::move(staging);
  staged.ok = true;
  return staged;
}

bool Cache::splat_records_staged(const std::shared_ptr<const core::GaussianSplatSource>& source, bool wait) {
  if (!source) return true;
  auto& entry = splats_[source.get()];
  if (entry.source.lock() != source) entry = {};
  if (entry.state) return true;
  if (!entry.staging.valid()) {
    entry.source = source;
    // The worker holds the decoded capture until it finished reading it.
    entry.staging = std::async(std::launch::async, [gpu = gpu, budget = budget_, source] {
      return stage_splats(gpu, budget, *source);
    });
  }
  if (wait) {
    entry.staging.wait();
    return true;
  }
  return entry.staging.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

std::shared_ptr<State> Cache::splat_records(Slot& slot, const std::shared_ptr<const core::GaussianSplatSource>& source_ptr,
                                            std::unique_ptr<Buffer>& staging_holder, std::string& diagnostic,
                                            bool& uploaded) {
  uploaded = false;
  if (!source_ptr) return {};
  const auto& source = *source_ptr;
  auto& entry = splats_[source_ptr.get()];
  if (entry.source.lock() != source_ptr) entry = {};
  if (!entry.state) {
    // First use of this decoded capture: device-local records through one staging copy,
    // kept alive by the slot until its submission completes. The draw normally waited for
    // the worker's staging (splat_records_staged); without it, stage here.
    auto staged = entry.staging.valid() ? entry.staging.get() : stage_splats(gpu, budget_, source);
    if (!staged.ok) {
      if (!staged.allocated) {
        diagnostic = "Gaussian Splat capture needs " + std::to_string(2 * (staged.base_bytes + staged.extra_bytes)) +
                     " GPU bytes to upload; " + std::to_string(available_image_bytes()) +
                     " budget bytes available. Use Diffuse Only or a smaller capture.";
      }
      return {};
    }
    const VkBufferCopy base_copy{0, 0, staged.base_bytes};
    vkCmdCopyBuffer(slot.command, staged.staging->buffer, staged.state->channels.buffer, 1, &base_copy);
    if (staged.extra_bytes) {
      const VkBufferCopy extra_copy{staged.base_bytes, 0, staged.extra_bytes};
      vkCmdCopyBuffer(slot.command, staged.staging->buffer, staged.state->trails.buffer, 1, &extra_copy);
    }
    VkMemoryBarrier ready{};
    ready.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(slot.command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                         &ready, 0, nullptr, 0, nullptr);
    staging_holder = std::move(staged.staging);
    entry.source = source_ptr;
    entry.state = std::move(staged.state);
    uploaded = true;
  }
  return entry.state;
}

bool Cache::prepare_splat_births(Slot& slot, const core::Particle3DFrame& frame, std::string& diagnostic,
                                 bool& uploaded) {
  slot.splat_capture = splat_records(slot, frame.splat_births, slot.splat_staging, diagnostic, uploaded);
  return slot.splat_capture != nullptr;
}

bool Cache::prepare_splats(Slot& slot, const core::Particle3DFrame& frame, std::string& diagnostic, bool& uploaded) {
  uploaded = false;
  if (!frame.splats || !frame.splats->source) return false;
  auto state = splat_records(slot, frame.splats->source, slot.scratch, diagnostic, uploaded);
  if (!state) return false;
  slot.state = std::move(state);
  slot.table_ticks = 0;
  const auto table = splat_table(frame);
  const VkDeviceSize table_bytes = table.size() * sizeof(std::uint32_t);
  slot.forces = std::make_unique<Buffer>();
  slot.live = std::make_unique<Buffer>();
  if (!slot.forces->allocate(gpu, table_bytes, true, budget_, pool_) || !slot.forces->write(table.data(), table_bytes)) {
    diagnostic = "Gaussian Splat frame allocation failed.";
    return false;
  }
  if (!table[45] && !shadow_grid_words(table)) {
    // No Field targets and no shadow grid: tiles.comp binds a placeholder it never reads.
    const std::array<std::uint32_t, 4> live{};
    if (!slot.live->allocate(gpu, sizeof(live), true, budget_, pool_) || !slot.live->write(live.data(), sizeof(live))) {
      diagnostic = "Gaussian Splat frame allocation failed.";
      return false;
    }
    return true;
  }
  return record_splat_prepasses(slot, frame, table, diagnostic);
}

bool Cache::splat_shadow_layer(const core::Particle3DFrame& frame, std::vector<std::uint32_t>& header,
                               VkDeviceSize& offset, VkDeviceSize& bytes) const {
  if (!frame.splats || !frame.splats->source) return false;
  const auto table = splat_table(frame);
  const auto words = shadow_grid_words(table);
  if (!words) return false;
  // particle_shadow_grid.glsl's layer header: the same frame words, with the apex moved from
  // the capture's origin-relative space to grid space, and each light's axes and panel.
  header.assign(kParticleShadowHeaderWords, 0U);
  const auto put = [&](std::size_t at, double value) { header[at] = std::bit_cast<std::uint32_t>(float(value)); };
  const auto read = [&](std::size_t at) { return double(std::bit_cast<float>(table[at])); };
  header[0] = table[440];
  header[1] = table[438];
  header[2] = table[439];
  const std::array<double, 3> origin{frame.origin.x, frame.origin.y, frame.origin.z};
  for (std::uint32_t light = 0; light < table[440]; ++light) {
    const std::size_t from = kShadowFrameWords + kShadowFrameStride * light, axes = kSplatLightWords + kSplatLightStride * light;
    const std::size_t at = 8 + 40 * std::size_t(light);
    for (std::size_t i = 0; i < kShadowFrameStride; ++i) header[at + i] = table[from + i];
    for (std::size_t i = 0; i < 3; ++i) put(at + i, read(from + i) + origin[i]);
    for (std::size_t i = 0; i < 9; ++i) header[at + 12 + i] = table[axes + 3 + i];
    header[at + 21] = table[axes + 12];
    header[at + 22] = table[axes + 13];
  }
  offset = VkDeviceSize(table[437]) * sizeof(std::uint32_t);
  bytes = VkDeviceSize(words) * sizeof(std::uint32_t);
  return true;
}

// Field targets (gaussian-splats.md 8): field.comp evaluates each target's stack once per splat
// into its lane of `live` (one float per splat), which the splat stages of tiles.comp read. Then
// the shadow grid (section 7), after the lanes in `live`: cleared, then splat_shadow.comp deposits
// the casting splats (reading the Field lanes) and sums each column.
bool Cache::record_splat_prepasses(Slot& slot, const core::Particle3DFrame& frame,
                                   const std::vector<std::uint32_t>& table, std::string& diagnostic) {
  const auto count = slot.state->count;
  const VkDeviceSize lanes = table[45] ? VkDeviceSize(kGaussianSplatFieldLanes) * count * sizeof(std::uint32_t) : 0;
  const auto grid_words = shadow_grid_words(table);
  const VkDeviceSize grid = grid_words * sizeof(std::uint32_t);
  if (!slot.live->allocate(gpu, std::max<VkDeviceSize>(lanes + grid, 16), false, budget_, pool_)) {
    diagnostic = "Gaussian Splat " + std::string(grid ? "shadows" : "Fields") + " need " + std::to_string(lanes + grid) +
                 " GPU bytes; " + std::to_string(available_image_bytes()) + " budget bytes available.";
    return false;
  }
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 14};
  VkDescriptorPoolCreateInfo pool{};
  pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets = 1;
  pool.poolSizeCount = 1;
  pool.pPoolSizes = &size;
  if (!slot.descriptors && vkCreateDescriptorPool(gpu.device, &pool, nullptr, &slot.descriptors) != VK_SUCCESS) return false;
  VkDescriptorSetAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool = slot.descriptors;
  allocation.descriptorSetCount = 1;
  allocation.pSetLayouts = &bindings;
  if (vkAllocateDescriptorSets(gpu.device, &allocation, &slot.set) != VK_SUCCESS) return false;
  // field.comp reads the static records (1), the table (2) and binds the batches (7); its
  // lanes (3) are the results. splat_shadow.comp also reads the Exact normals (4, `trails`, or
  // the records when the capture has none) for Offset. No other binding is used.
  const Buffer* trails = slot.state->trails.buffer ? &slot.state->trails : &slot.state->channels;
  const std::array<std::pair<std::uint32_t, const Buffer*>, 5> used{{{1, &slot.state->channels},
                                                                      {2, slot.forces.get()},
                                                                      {3, slot.live.get()},
                                                                      {4, trails},
                                                                      {7, &slot.state->batches}}};
  std::array<VkDescriptorBufferInfo, 5> buffers{};
  std::array<VkWriteDescriptorSet, 5> writes{};
  for (std::size_t i = 0; i < used.size(); ++i) {
    buffers[i] = {used[i].second->buffer, 0, used[i].second->size};
    auto& write = writes[i];
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = slot.set;
    write.dstBinding = used[i].first;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &buffers[i];
  }
  vkUpdateDescriptorSets(gpu.device, std::uint32_t(writes.size()), writes.data(), 0, nullptr);

  const auto& settings = frame.splats->settings;
  const std::array<double, kGaussianSplatFieldLanes> bases{settings.opacity, settings.size, settings.offset};
  SimulationPush push{};
  for (std::size_t column = 0; column < 3; ++column) {
    push.x[column] = std::bit_cast<float>(table[80 + column]);
    push.y[column] = std::bit_cast<float>(table[84 + column]);
    push.z[column] = std::bit_cast<float>(table[88 + column]);
  }
  push.slots[0] = count;
  const auto barrier = [&] {
    VkMemoryBarrier ready{};
    ready.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    ready.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(slot.command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1,
                         &ready, 0, nullptr, 0, nullptr);
  };
  const auto dispatch = [&](std::uint64_t threads) {
    vkCmdPushConstants(slot.command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push),
                       &push);
    vkCmdDispatch(slot.command, static_cast<std::uint32_t>((threads + 255) / 256), 1, 1);
  };
  vkCmdBindDescriptorSets(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &slot.set, 0, nullptr);
  if (table[45]) {
    vkCmdBindPipeline(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, fields_pipeline);
    for (std::uint32_t target = 0; target < kGaussianSplatFieldLanes; ++target) {
      if (!table[92 + target]) continue;
      push.ids = {table[92 + target], target, 0, 16};
      push.emission[0] = float(bases[target]);
      dispatch(count);
    }
    barrier();
  }
  if (grid_words) return record_splat_shadow_grid(slot, frame, lanes, grid, diagnostic);
  return true;
}

// The 3D Layer's shadow grid (section 7, GS-007) into the slot's `live` after its Field lanes:
// copied from a kept grid whose casters' inputs did not change (an orbit, a still frame, a
// second capture of the same layer), or built by depositing every caster with its own table
// and records into one grid, which is then summed per column once.
bool Cache::record_splat_shadow_grid(Slot& slot, const core::Particle3DFrame& frame, VkDeviceSize lanes,
                                     VkDeviceSize grid, std::string& diagnostic) {
  const auto memory_barrier = [&](VkAccessFlags src_access, VkPipelineStageFlags src_stage, VkAccessFlags dst_access,
                                  VkPipelineStageFlags dst_stage) {
    VkMemoryBarrier ready{};
    ready.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    ready.srcAccessMask = src_access;
    ready.dstAccessMask = dst_access;
    vkCmdPipelineBarrier(slot.command, src_stage, dst_stage, 0, 1, &ready, 0, nullptr, 0, nullptr);
  };
  const auto copy_in = [&](const Buffer& from, VkDeviceSize offset) {
    // Written by compute (a build) or a copy in this or an earlier submission on this queue.
    memory_barrier(VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT);
    const VkBufferCopy copy{offset, lanes, grid};
    vkCmdCopyBuffer(slot.command, from.buffer, slot.live->buffer, 1, &copy);
    memory_barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  };
  const auto grid_words = static_cast<std::uint32_t>(grid / sizeof(std::uint32_t));
  const auto columns = grid_words / (kShadowSlices + 1);

  // Each caster's deposit table: its own words (crop, opacity and size, Offset, placement, Field
  // programs) with the layer's light frames, in its own origin-relative space.
  struct Caster final {
    std::shared_ptr<const core::GaussianSplatFrame> splats;
    std::vector<std::uint32_t> table;
    std::shared_ptr<State> state;
    VkDeviceSize offset{};  // Its `live` binding in the build: its Field lanes, else the grid.
    VkDescriptorSet set{};
  };
  const auto layer = shadow_casters(frame);
  std::vector<Caster> casters;
  bool reusable = true;
  std::uint64_t key = 14695981039346656037ULL;
  for (const auto& caster : layer) {
    if (casters.size() == kMaximumShadowCasters) break;
    core::Particle3DFrame view;
    view.owner = caster.owner;
    view.camera = frame.camera;
    view.lights = frame.lights;
    view.origin = caster.origin;
    view.output_from_local = caster.output_from_local;
    view.splats = caster.splats;
    view.splat_casters = layer;
    view.shadow_columns = frame.shadow_columns;
    auto table = splat_table(view, true);
    if (!(table[436] & 1U) || table[440] != frame_lights(grid_words, table[438])) continue;
    // A Field may sample changing images under the same words: such a grid is never kept.
    reusable &= !table[45];
    // Equal settings and bounds do not identify the capture's opacity records.
    const auto& fingerprint = caster.splats->source->fingerprint;
    reusable &= !fingerprint.empty();
    for (const char byte : fingerprint)
      key = (key ^ static_cast<unsigned char>(byte)) * 1099511628211ULL;
    key = (key ^ shadow_grid_key(table)) * 1099511628211ULL;
    Caster entry;
    entry.splats = caster.splats;
    entry.table = std::move(table);
    casters.push_back(std::move(entry));
  }
  if (casters.empty()) {
    // Nothing casts: zero optical depth everywhere.
    vkCmdFillBuffer(slot.command, slot.live->buffer, lanes, grid, 0);
    memory_barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    return true;
  }
  if (reusable) {
    const auto found = std::ranges::find(shadow_grids_, key, &ShadowGrid::key);
    if (found != shadow_grids_.end() && found->buffer && found->buffer->size >= found->offset + grid) {
      copy_in(*found->buffer, found->offset);
      slot.shadow_grid = found->buffer;
      std::rotate(shadow_grids_.begin(), found, found + 1);
      return true;
    }
  }

  // The build: each caster with Field targets has its lanes, then the grid, each 256-byte
  // aligned (the largest storage buffer offset alignment Vulkan allows).
  constexpr VkDeviceSize kAlignment = 256;
  const auto aligned = [&](VkDeviceSize bytes) { return (bytes + kAlignment - 1) / kAlignment * kAlignment; };
  VkDeviceSize grid_offset = 0;
  for (auto& caster : casters) {
    if (!caster.table[45]) continue;
    caster.offset = grid_offset;
    grid_offset = aligned(grid_offset + VkDeviceSize(kGaussianSplatFieldLanes) * caster.table[31] * sizeof(std::uint32_t));
  }
  for (auto& caster : casters) {
    if (!caster.table[45]) caster.offset = grid_offset;
    caster.table[437] = static_cast<std::uint32_t>((grid_offset - caster.offset) / sizeof(std::uint32_t));
  }
  auto built = std::make_shared<Buffer>();
  if (!built->allocate(gpu, grid_offset + grid, false, budget_, pool_)) {
    diagnostic = "Gaussian Splat shadows need " + std::to_string(grid_offset + grid) + " GPU bytes; " +
                 std::to_string(available_image_bytes()) + " budget bytes available.";
    return false;
  }
  for (auto& caster : casters) {
    if (caster.splats->source == frame.splats->source) {
      caster.state = slot.state;
      continue;
    }
    // Another capture's first use: its upload is recorded here, ahead of the deposit.
    std::unique_ptr<Buffer> staging;
    bool uploaded = false;
    caster.state = splat_records(slot, caster.splats->source, staging, diagnostic, uploaded);
    if (!caster.state) return false;
    if (staging) slot.shadow_buffers.push_back(std::move(staging));
    if (uploaded) slot.shadow_uploads.push_back(caster.splats->source.get());
    slot.shadow_states.push_back(caster.state);
  }

  // One descriptor set per caster: records (1), table (2), its `live` view of the build (3),
  // Exact normals (4) and the batches field.comp binds (7).
  if (!slot.shadow_descriptors) {
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5 * kMaximumShadowCasters};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = kMaximumShadowCasters;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    if (vkCreateDescriptorPool(gpu.device, &pool, nullptr, &slot.shadow_descriptors) != VK_SUCCESS) return false;
  }
  for (auto& caster : casters) {
    auto table = std::make_unique<Buffer>();
    const VkDeviceSize bytes = caster.table.size() * sizeof(std::uint32_t);
    if (!table->allocate(gpu, bytes, true, budget_, pool_) || !table->write(caster.table.data(), bytes)) {
      diagnostic = "Gaussian Splat shadow allocation failed.";
      return false;
    }
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = slot.shadow_descriptors;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &bindings;
    if (vkAllocateDescriptorSets(gpu.device, &allocation, &caster.set) != VK_SUCCESS) return false;
    const Buffer* trails = caster.state->trails.buffer ? &caster.state->trails : &caster.state->channels;
    const std::array<VkDescriptorBufferInfo, 5> buffers{{{caster.state->channels.buffer, 0, caster.state->channels.size},
                                                         {table->buffer, 0, table->size},
                                                         {built->buffer, caster.offset, VK_WHOLE_SIZE},
                                                         {trails->buffer, 0, trails->size},
                                                         {caster.state->batches.buffer, 0, caster.state->batches.size}}};
    constexpr std::array<std::uint32_t, 5> binding{1, 2, 3, 4, 7};
    std::array<VkWriteDescriptorSet, 5> writes{};
    for (std::size_t i = 0; i < writes.size(); ++i) {
      auto& write = writes[i];
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = caster.set;
      write.dstBinding = binding[i];
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      write.pBufferInfo = &buffers[i];
    }
    vkUpdateDescriptorSets(gpu.device, std::uint32_t(writes.size()), writes.data(), 0, nullptr);
    slot.shadow_buffers.push_back(std::move(table));
  }

  const auto barrier = [&] {
    memory_barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                   VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  };
  const auto dispatch = [&](const SimulationPush& push, std::uint64_t threads) {
    vkCmdPushConstants(slot.command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push),
                       &push);
    vkCmdDispatch(slot.command, static_cast<std::uint32_t>((threads + 255) / 256), 1, 1);
  };
  const auto caster_push = [&](const Caster& caster) {
    SimulationPush push{};
    for (std::size_t column = 0; column < 3; ++column) {
      push.x[column] = std::bit_cast<float>(caster.table[80 + column]);
      push.y[column] = std::bit_cast<float>(caster.table[84 + column]);
      push.z[column] = std::bit_cast<float>(caster.table[88 + column]);
    }
    push.slots = {caster.table[31], grid_words, columns, 0};
    return push;
  };
  vkCmdFillBuffer(slot.command, built->buffer, grid_offset, grid, 0);
  memory_barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                 VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  if (!reusable) {
    // The casters' Field lanes (field.comp), which their deposits read.
    vkCmdBindPipeline(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, fields_pipeline);
    for (const auto& caster : casters) {
      if (!caster.table[45]) continue;
      const auto& settings = caster.splats->settings;
      const std::array<double, kGaussianSplatFieldLanes> bases{settings.opacity, settings.size, settings.offset};
      vkCmdBindDescriptorSets(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &caster.set, 0, nullptr);
      auto push = caster_push(caster);
      push.slots = {caster.table[31], 0, 0, 0};
      for (std::uint32_t target = 0; target < kGaussianSplatFieldLanes; ++target) {
        if (!caster.table[92 + target]) continue;
        push.ids = {caster.table[92 + target], target, 0, 16};
        push.emission[0] = float(bases[target]);
        dispatch(push, caster.table[31]);
      }
    }
    barrier();
  }
  vkCmdBindPipeline(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, splat_shadow_pipeline);
  for (const auto& caster : casters) {
    vkCmdBindDescriptorSets(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &caster.set, 0, nullptr);
    auto push = caster_push(caster);
    push.ids = {0, 0, 0, 0};
    dispatch(push, caster.table[31]);
  }
  barrier();
  // Every caster's table addresses the same grid: the first one's set sums its columns.
  vkCmdBindDescriptorSets(slot.command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &casters.front().set, 0,
                          nullptr);
  auto sums = caster_push(casters.front());
  sums.ids = {1, 0, 0, 0};
  dispatch(sums, columns);
  copy_in(*built, grid_offset);
  slot.shadow_grid = built;
  if (reusable) {
    // A fresh buffer per build: an earlier submission may still read the one it replaces, which
    // its slot keeps alive.
    std::erase_if(shadow_grids_, [&](const auto& kept) { return kept.key == key; });
    shadow_grids_.insert(shadow_grids_.begin(), {key, std::move(built), grid_offset});
    if (shadow_grids_.size() > kRetainedShadowGrids) shadow_grids_.resize(kRetainedShadowGrids);
  }
  return true;
}

void Cache::discard_splats(const core::GaussianSplatSource* source) {
  splats_.erase(source);
}

void Cache::retain_splats() {
  std::erase_if(splats_, [](const auto& item) { return item.second.source.expired(); });
}

}  // namespace vecto::renderer::particles3d
