#include "vecto/platform/environment.hpp"
#include "splat_desktop_stress.hpp"
#ifdef __linux__
#pragma push_macro("slots")
#undef slots
#include "renderer/linux/particles_3d_tiles.hpp"
#include "renderer/linux/particles_3d_vulkan.hpp"
#pragma pop_macro("slots")
#include "renderer/particles_3d_draw.hpp"
#include "renderer/skia_output.hpp"
#include "renderer/skia_render_caches.hpp"
#include "renderer/skia_scene_draw.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/length_unit.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/spatial.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#endif
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace vecto_desktop {
namespace {
#ifdef __linux__
using namespace vecto::core;
using namespace vecto::renderer;
using Clock = std::chrono::steady_clock;

constexpr unsigned kWarmups = 5;

double elapsed(Clock::time_point begin) {
  return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

// Nearest rank: the sorted sample ceil(0.95 N), one based.
double p95(std::vector<double> values) {
  std::ranges::sort(values);
  return values.at(std::size_t(std::ceil(.95 * double(values.size()))) - 1);
}

double median(std::vector<double> values) {
  std::ranges::sort(values);
  return values.at(values.size() / 2);
}

unsigned environment_number(const char* name, unsigned fallback) {
  const auto value = vecto::platform::environment_value(name);
  return value ? unsigned(std::max(1, std::atoi(value->c_str()))) : fallback;
}

// A deterministic SH degree 3 capture shaped like a scanned object: 70 % of the splats on a
// noisy unit shell, 30 % on a ground slab below it (Y down), with log-normal scales and a
// wide opacity spread as trained captures have. Written once and reused.
std::filesystem::path synthetic_capture(const std::filesystem::path& directory, std::size_t count) {
  constexpr std::size_t kFloats = 59;  // x y z, f_dc 3, f_rest 45, opacity, scale 3, rot 4
  const auto path = directory / ("synthetic-" + std::to_string(count) + "-sh3.ply");
  std::string head = "ply\nformat binary_little_endian 1.0\ncomment GS-001 synthetic stress capture, seed 173\n";
  head += "element vertex " + std::to_string(count) + "\n";
  for (const char* name : {"x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2"}) head += std::string("property float ") + name + "\n";
  for (int k = 0; k < 45; ++k) head += "property float f_rest_" + std::to_string(k) + "\n";
  for (const char* name : {"opacity", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"}) {
    head += std::string("property float ") + name + "\n";
  }
  head += "end_header\n";
  const auto expected = head.size() + count * kFloats * sizeof(float);
  std::error_code error;
  if (std::filesystem::file_size(path, error) == expected) return path;

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << head;
  std::mt19937 random(173);
  std::normal_distribution<float> unit(0.F, 1.F);
  std::uniform_real_distribution<float> uniform(0.F, 1.F);
  std::vector<float> rows;
  rows.reserve(65536 * kFloats);
  for (std::size_t i = 0; i < count; ++i) {
    std::array<float, 3> centre{};
    if (uniform(random) < .7F) {
      std::array<float, 3> direction{unit(random), unit(random), unit(random)};
      const float length = std::max(std::hypot(direction[0], direction[1], direction[2]), 1e-6F);
      const float radius = 1.F + .02F * unit(random);
      for (int axis = 0; axis < 3; ++axis) centre[axis] = direction[axis] / length * radius;
    } else {
      centre = {3.F * uniform(random) - 1.5F, 1.F + .2F * uniform(random), 3.F * uniform(random) - 1.5F};
    }
    rows.insert(rows.end(), centre.begin(), centre.end());
    for (int k = 0; k < 3; ++k) rows.push_back(.6F * unit(random));
    for (int k = 0; k < 45; ++k) rows.push_back(.08F * unit(random));
    rows.push_back(.5F + 2.F * unit(random));
    const float base = -5.F + .6F * unit(random);
    rows.push_back(base + .3F * unit(random));
    rows.push_back(base + .3F * unit(random));
    rows.push_back(base - 1.F + .3F * unit(random));
    for (int k = 0; k < 4; ++k) rows.push_back(unit(random));
    if (rows.size() == rows.capacity() || i + 1 == count) {
      out.write(reinterpret_cast<const char*>(rows.data()), std::streamsize(rows.size() * sizeof(float)));
      rows.clear();
    }
  }
  if (!out) throw std::runtime_error("Cannot write the synthetic splat capture");
  return path;
}

// One capture framed like a placed splat: its robust bounds 1000 px across, filling 85 % of a
// 1080-pixel-high perspective view, orbiting about its robust centre.
struct Scene final {
  std::string name;
  std::shared_ptr<const GaussianSplatSource> source;
  Uuid owner;
  std::array<double, 3> centre{};
  double scale{}, distance{};
};

CameraView base_camera(unsigned width, unsigned height) {
  CameraView camera;
  camera.width = width;
  camera.height = height;
  camera.clip_depth = false;
  camera.world_to_view = {};
  return camera;
}

Scene frame_scene(std::string name, std::shared_ptr<const GaussianSplatSource> source) {
  Scene scene{std::move(name), std::move(source), make_uuid_v7()};
  double extent = 0;
  for (int axis = 0; axis < 3; ++axis) {
    scene.centre[axis] = .5 * (scene.source->robust.minimum[axis] + scene.source->robust.maximum[axis]);
    extent = std::max(extent, double(scene.source->robust.maximum[axis] - scene.source->robust.minimum[axis]));
  }
  scene.scale = 1000 / std::max(extent, 1e-9);
  scene.distance = camera_intrinsics(base_camera(1920, 1080)).fy * 1000 / (.85 * 1080);
  return scene;
}

std::shared_ptr<Particle3DFrame> scene_frame(const Scene& scene, unsigned width, unsigned height, double degrees,
                                             const GaussianSplatIntent& settings, std::optional<double> focus_cm) {
  auto frame = std::make_shared<Particle3DFrame>();
  frame->owner = scene.owner;
  frame->camera = base_camera(width, height);
  if (focus_cm) {
    frame->camera.lens.depth_of_field = true;
    frame->camera.lens.f_stop = 1.4;
    frame->camera.lens.focus_distance = *focus_cm;
  }
  // T(0, 0, distance) * Ry(degrees) * S(scale) * T(-centre)
  const double angle = degrees * std::numbers::pi / 180, c = std::cos(angle), s = std::sin(angle), k = scene.scale;
  const auto& o = scene.centre;
  SpatialMatrix object;
  object.m = {c * k, 0, s * k, -(c * o[0] + s * o[2]) * k,
              0, k, 0, -o[1] * k,
              -s * k, 0, c * k, (s * o[0] - c * o[2]) * k + scene.distance,
              0, 0, 0, 1};
  frame->output_from_local = object;
  auto splats = std::make_shared<GaussianSplatFrame>();
  splats->source = scene.source;
  splats->settings = settings;
  // Place sets the robust bounds the shadow grid frames (gaussian-splats.md 7).
  for (std::size_t axis = 0; axis < 3; ++axis) {
    splats->settings.robust_minimum[axis] = scene.source->robust.minimum[axis];
    splats->settings.robust_maximum[axis] = scene.source->robust.maximum[axis];
  }
  frame->splats = std::move(splats);
  return frame;
}

// Three Area Lights (3 kW each, 4 x 4 m) around the capture's centre, 15 m out, aimed at it:
// key above-left, fill right, rim behind.
std::vector<Layer3DFrameLight> stress_lights(const Scene& scene) {
  std::vector<Layer3DFrameLight> lights;
  const std::array<std::array<double, 3>, 3> offsets{{{-1100, -700, -800}, {1200, -100, -600}, {0, -600, 1300}}};
  for (const auto& offset : offsets) {
    const std::array<double, 3> at{offset[0], offset[1], scene.distance + offset[2]};
    std::array<double, 3> axis{-offset[0], -offset[1], -offset[2]};
    const double reach = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    for (auto& value : axis) value /= reach;
    // u = normalize(up x axis) with up = -Y, v = axis x u.
    std::array<double, 3> u{-axis[2], 0, axis[0]};
    const double u_length = std::sqrt(u[0] * u[0] + u[2] * u[2]);
    for (auto& value : u) value /= u_length;
    const std::array<double, 3> v{axis[1] * u[2] - axis[2] * u[1], axis[2] * u[0] - axis[0] * u[2],
                                  axis[0] * u[1] - axis[1] * u[0]};
    Layer3DFrameLight light;
    light.world_from_local.m = {u[0], v[0], axis[0], at[0], u[1], v[1], axis[1], at[1],
                                u[2], v[2], axis[2], at[2], 0, 0, 0, 1};
    light.width = light.height = 400;
    light.flux = {3000, 2900, 2700};
    lights.push_back(light);
  }
  return lights;
}

QJsonArray array(const std::vector<double>& values) {
  QJsonArray result;
  for (const double value : values) result.append(value);
  return result;
}

struct Case final {
  std::string name;
  unsigned width{}, height{}, frames{};
  double target_ms{};
  std::function<std::shared_ptr<Particle3DFrame>(unsigned)> frame;
};

QJsonObject measure(OutputRenderer& renderer, const Scene& scene, const Case& test) {
  RenderCaches caches;
  auto& cache = caches.get<particles3d::Cache>();
  cache.render_path = particles3d::RenderPath::tiled;
  auto surface = renderer.layer_surface(int(test.width), int(test.height));
  if (!surface) throw std::runtime_error("Missing native output surface");
  auto* context = GrAsDirectContext(surface->recordingContext());
  const RenderCacheScope scope(caches, context);
  const auto& source = *scene.source;
  QJsonObject result{{"capture", QString::fromStdString(scene.name)}, {"case", QString::fromStdString(test.name)},
                     {"splats", double(source.count)}, {"sh_degree", int(source.sh_degree)},
                     {"width", int(test.width)}, {"height", int(test.height)},
                     {"upload_bytes", double((source.base.size() + source.rest.size() + source.lobe_words.size() + source.normals.size()) * 4)},
                     {"warmups", int(kWarmups)}, {"requested_samples", int(test.frames)}, {"status", "incomplete"}};
  std::vector<double> render, wall;
  for (unsigned i = 0; i < kWarmups + test.frames; ++i) {
    const auto frame = test.frame(i < kWarmups ? 0 : i - kWarmups);
    surface->getCanvas()->clear(SK_ColorTRANSPARENT);
    SceneDrawMetrics metrics;
    const auto begin = Clock::now();
    const bool ok = draw_particles_3d(*surface->getCanvas(), frame, metrics);
    // Harness-only synchronization; no readback in the timed region.
    context->flushAndSubmit(GrSyncCpu::kYes);
    const double frame_ms = elapsed(begin);
    if (i == 0) result["first_frame_including_upload_wall_ms"] = frame_ms;
    if (!ok) {
      result["status"] = "allocation_or_render_failure";
      result["failed_frame"] = int(i);
      result["available_body_budget_bytes"] = double(cache.available_image_bytes());
      break;
    }
    const auto timing = cache.completed_timing();
    if (i < kWarmups || !timing) continue;
    render.push_back(timing->render_ms);
    wall.push_back(frame_ms);
  }
  result["peak_shared_render_reserved_bytes"] = double(cache.peak_bytes());
  result["completed_samples"] = int(render.size());
  if (!render.empty()) {
    if (result["status"].toString() == "incomplete") result["status"] = "complete";
    result["body_render_gpu_ms"] = array(render);
    result["body_render_gpu_p95_ms"] = p95(render);
    result["body_render_gpu_median_ms"] = median(render);
    result["frame_completed_wall_p95_ms"] = p95(wall);
    if (test.target_ms > 0) {
      result["target_gpu_p95_ms"] = test.target_ms;
      result["target_met"] = p95(render) <= test.target_ms;
    }
  }
  std::fprintf(stderr, "%s %s: GPU p95 %.2f ms median %.2f ms, wall p95 %.2f ms\n", scene.name.c_str(), test.name.c_str(),
               render.empty() ? -1. : p95(render), render.empty() ? -1. : median(render), wall.empty() ? -1. : p95(wall));
  return result;
}

QJsonArray measure_scene(OutputRenderer& renderer, const Scene& scene, unsigned orbit_frames) {
  QJsonArray results;
  const std::array<std::pair<SplatBlendSpace, const char*>, 2> blends{
      {{SplatBlendSpace::capture, "capture"}, {SplatBlendSpace::scene_linear, "scene_linear"}}};
  const std::array<std::array<unsigned, 2>, 2> sizes{{{1920, 1080}, {3840, 2160}}};
  for (const auto& [blend, blend_name] : blends) {
    GaussianSplatIntent settings;
    settings.blend_space = static_cast<std::int64_t>(blend);
    for (const auto& [width, height] : sizes) {
      Case orbit{std::string("orbit_") + blend_name + "_" + std::to_string(height) + "p", width, height, orbit_frames,
                 height == 1080 ? 8.3 : 16.6, nullptr};
      orbit.frame = [&, width, height, settings](unsigned i) {
        return scene_frame(scene, width, height, 360. * i / orbit_frames, settings, std::nullopt);
      };
      results.append(measure(renderer, scene, orbit));
    }
  }
  // Relighting (gaussian-splats.md section 6): Light Response 100% with three Area Lights around
  // the capture, Fast and Exact normals; the gate compares them with the unlit capture orbit.
  for (const auto normals : {SplatNormals::fast, SplatNormals::exact}) {
    GaussianSplatIntent settings;
    settings.light_response = 100;
    settings.delight = 50;
    settings.normals = static_cast<std::int64_t>(normals);
    settings.cast_shadows = false;
    const std::string name = normals == SplatNormals::fast ? "fast" : "exact";
    Case lit{"orbit_relit_" + name + "_3_lights_1080p", 1920, 1080, orbit_frames, 8.3 + 2, nullptr};
    lit.frame = [&, settings](unsigned i) {
      auto frame = scene_frame(scene, 1920, 1080, 360. * i / orbit_frames, settings, std::nullopt);
      frame->lights = stress_lights(scene);
      return frame;
    };
    results.append(measure(renderer, scene, lit));
  }
  // Shadows (section 7): the relit Exact orbit with Cast and Receive Shadows (the light-space
  // grid of all three lights, rebuilt every frame as the capture turns under them), then with a
  // Shadow Catcher behind the capture filling the frame, so every pixel also reads the grid.
  for (const bool catcher : {false, true}) {
    GaussianSplatIntent settings;
    settings.light_response = 100;
    settings.delight = 50;
    settings.normals = static_cast<std::int64_t>(SplatNormals::exact);
    Case shadowed{std::string("orbit_shadowed_exact_3_lights") + (catcher ? "_catcher" : "") + "_1080p", 1920, 1080,
                  orbit_frames, 8.3 + 2, nullptr};
    shadowed.frame = [&, settings, catcher](unsigned i) {
      auto frame = scene_frame(scene, 1920, 1080, 360. * i / orbit_frames, settings, std::nullopt);
      frame->lights = stress_lights(scene);
      if (catcher) {
        Layer3DFrameCatcher plane;
        plane.world_from_local.m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, scene.distance + 900, 0, 0, 0, 1};
        plane.width = 8000;
        plane.height = 5000;
        frame->catchers.push_back(plane);
      }
      return frame;
    };
    results.append(measure(renderer, scene, shadowed));
  }
  // One grid per 3D Layer (GS-007): the shadowed orbit with a second copy of the capture between
  // it and the key light casting into the same grid, so every rebuild deposits both.
  {
    GaussianSplatIntent settings;
    settings.light_response = 100;
    settings.delight = 50;
    settings.normals = static_cast<std::int64_t>(SplatNormals::exact);
    Case layer{"orbit_shadowed_exact_3_lights_2_casters_1080p", 1920, 1080, orbit_frames, 8.3 + 2, nullptr};
    layer.frame = [&, settings](unsigned i) {
      auto frame = scene_frame(scene, 1920, 1080, 360. * i / orbit_frames, settings, std::nullopt);
      frame->lights = stress_lights(scene);
      auto second = frame->output_from_local;
      second.m[3] -= 300;
      second.m[7] -= 200;
      second.m[11] -= 250;
      frame->splat_casters = {{frame->owner, frame->splats, frame->output_from_local, frame->origin},
                              {make_uuid_v7(), frame->splats, second, frame->origin}};
      return frame;
    };
    results.append(measure(renderer, scene, layer));
  }
  // A still relit frame drawn again and again (nothing moved, as while editing something else):
  // without shadows, then with them, where the retained grid is copied instead of rebuilt.
  for (const bool shadows : {false, true}) {
    GaussianSplatIntent settings;
    settings.light_response = 100;
    settings.delight = 50;
    settings.normals = static_cast<std::int64_t>(SplatNormals::exact);
    settings.cast_shadows = settings.receive_shadows = shadows;
    Case still{std::string("still_") + (shadows ? "shadowed" : "relit") + "_exact_3_lights_1080p", 1920, 1080,
               orbit_frames, 8.3 + 2, nullptr};
    still.frame = [&, settings](unsigned) {
      auto frame = scene_frame(scene, 1920, 1080, 30, settings, std::nullopt);
      frame->lights = stress_lights(scene);
      return frame;
    };
    results.append(measure(renderer, scene, still));
  }
  // Depth of field focus pull through the capture, and Splat Size scrubs, at 1080p.
  const double focus_cm = scene.distance / length_to_pixels(1, LengthUnit::centimeters);
  Case focus{"dof_focus_pull_1080p", 1920, 1080, 120, 8.3, nullptr};
  focus.frame = [&](unsigned i) {
    return scene_frame(scene, 1920, 1080, 30, {}, focus_cm * (.6 + .8 * i / 119.));
  };
  results.append(measure(renderer, scene, focus));
  Case scrub{"splat_size_scrub_1080p", 1920, 1080, 100, 8.3, nullptr};
  scrub.frame = [&](unsigned i) {
    GaussianSplatIntent settings;
    settings.size = 20 + 180. * i / 99;
    return scene_frame(scene, 1920, 1080, 30, settings, std::nullopt);
  };
  results.append(measure(renderer, scene, scrub));
  return results;
}
#endif
}  // namespace

void run_splat_stress(const QString& output) {
  int exit_code = 1;
  std::string failure;
  std::thread worker([&] {
    try {
      QDir directory(output);
      if (!directory.mkpath(".")) throw std::runtime_error("Cannot create the splat qualification directory");
      QJsonObject report{{"p95_definition", "nearest rank: sorted sample ceil(0.95*N), one based"},
                         {"gpu_scope", "Splat cull/key, scan, scatter, depth sort, projection, tile pairs, blend and output (GPU timestamps)."},
                         {"wall_scope", "Draw call through Ganesh insertion and synchronous flush; isolated output, not UI/vsync throughput."},
                         {"pairs_scope", "Per-frame tile pair counts are internal to the renderer and not reported."}};
#ifdef __linux__
      OutputRenderer renderer;
      const unsigned orbit_frames = environment_number("VECTO_SPLAT_STRESS_FRAMES", 300);
      const unsigned count = environment_number("VECTO_SPLAT_STRESS_COUNT", 6000000);
      const ResourceBudget budget{4ULL << 30};
      std::vector<Scene> scenes;
      const auto synthetic_path = synthetic_capture(directory.absolutePath().toStdString(), count);
      auto begin = Clock::now();
      // Decode, then the relighting derivation (Exact normals, median luminance) every load runs.
      const auto decode = [&](const std::filesystem::path& path, const QString& key) {
        auto source = std::const_pointer_cast<GaussianSplatSource>(load_gaussian_splat_ply(path, budget));
        report[key + "_decode_ms"] = elapsed(begin);
        begin = Clock::now();
        derive_splat_relighting(*source, budget, {});
        report[key + "_relighting_derive_ms"] = elapsed(begin);
        return std::shared_ptr<const GaussianSplatSource>(std::move(source));
      };
      scenes.push_back(frame_scene("synthetic_" + std::to_string(count) + "_sh3", decode(synthetic_path, "synthetic")));
      if (const auto real = vecto::platform::environment_value("VECTO_SPLAT_STRESS_CAPTURE")) {
        begin = Clock::now();
        scenes.push_back(frame_scene(std::filesystem::path(*real).filename().string(), decode(*real, "real")));
      }
      QJsonArray results;
      bool met = true;
      for (const auto& scene : scenes) {
        for (const auto& value : measure_scene(renderer, scene, orbit_frames)) {
          const auto object = value.toObject();
          met = met && object["status"].toString() == "complete" && object["target_met"].toBool(true);
          results.append(value);
        }
      }
      report["cases"] = results;
      report["all_targets_met"] = met;
      QFile file(directory.filePath("splat-stress.json"));
      if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(report).toJson()) < 0) {
        throw std::runtime_error("Cannot write the splat qualification report");
      }
      exit_code = 0;
      failure = met ? "Splat qualification recorded; all targets met. See splat-stress.json."
                    : "Splat qualification recorded; some targets missed. See splat-stress.json.";
#else
      failure = "The splat stress backend is implemented only for Linux Vulkan.";
#endif
    } catch (const std::exception& error) {
      failure = error.what();
    }
  });
  worker.join();
  std::fprintf(stderr, "%s\n", failure.c_str());
  QCoreApplication::exit(exit_code);
}
}  // namespace vecto_desktop
