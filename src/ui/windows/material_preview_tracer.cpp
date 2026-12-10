#include "material_preview_tracer.hpp"

#ifdef VECTO_HAS_SOLID_RENDER
#include "path_tracer_artwork.hpp"
#include "path_tracer_worker.hpp"

#include "../../renderer/linux/linux_vulkan_context.hpp"
#include "../../renderer/skia_traced_layer.hpp"

#include "solid/render/environment_presets.hpp"
#include "solid/render/ray_camera_view.hpp"
#include "solid/render/scheduler.hpp"
#include "solid/render/solid_frame_gather.hpp"

#include "vecto/core/gltf_spatial.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QMetaObject>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#endif

namespace vecto::ui::windows {

#ifdef VECTO_HAS_SOLID_RENDER

namespace {

using Vec = std::array<double, 3>;

// The traced scene's units: 100 per metre, the path tracer's own scale (area light power and
// distances are physical there). Artboard spatial is (x, -y, -z) of glTF's Y-up metres.
constexpr double kUnitsPerMetre = 100;
constexpr std::array<double, 3> kFlip{1, -1, -1};

// The reference camera's fixed exposure (aperture 16, 1/125 s, ISO 100) the Filament preview
// renders through (RenderSession lifts its environment by the same factor). The tracer has no
// camera exposure: a light of illuminance E lights it like E / kFilamentExposure in Filament.
constexpr double kFilamentExposure = 1.2 * 16 * 16 * 125;
// Studio Lights' directional key light becomes an area light this far from the origin, this wide.
constexpr double kStudioLightDistance = 5;  // metres
constexpr double kStudioLightSize = 1.5;    // metres

// A first image of a new pose is awaited this long before a newer pose replaces its request.
constexpr double kFirstImageWaitSeconds = .5;

Vec normalized(Vec v) {
  const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  return length > 0 ? Vec{v[0] / length, v[1] / length, v[2] / length} : Vec{0, 0, 1};
}

Vec cross(const Vec& a, const Vec& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// Artboard spatial from glTF metres.
core::SpatialMatrix spatial_from_gltf() {
  core::SpatialMatrix result;
  for (unsigned axis = 0; axis < 3; ++axis) result.m[axis * 5] = kFlip[axis] * kUnitsPerMetre;
  return result;
}

// The frame's native camera as the path tracer's view: `camera_world` is the row-major glTF
// camera-to-world (columns right, up, back, position) and `projection` the glTF perspective.
core::CameraView preview_camera(const core::GltfFrame& frame) {
  const auto& c = frame.camera_world;
  const Vec right{c[0], c[4], c[8]}, up{c[1], c[5], c[9]}, back{c[2], c[6], c[10]};
  const Vec position{c[3], c[7], c[11]};
  core::CameraView view;
  view.width = frame.width;
  view.height = frame.height;
  // View rows are right, down and forward (away from the camera) in artboard spatial.
  for (unsigned axis = 0; axis < 3; ++axis) {
    view.world_to_view.m[axis] = kFlip[axis] * right[axis];
    view.world_to_view.m[4 + axis] = -kFlip[axis] * up[axis];
    view.world_to_view.m[8 + axis] = -kFlip[axis] * back[axis];
  }
  for (unsigned row = 0; row < 3; ++row) {
    double translation = 0;
    for (unsigned axis = 0; axis < 3; ++axis)
      translation -= view.world_to_view.m[row * 4 + axis] * kFlip[axis] * position[axis] * kUnitsPerMetre;
    view.world_to_view.m[row * 4 + 3] = translation;
  }
  // The glTF projection's half-angle tangents give a film gate of the same aspect as the view.
  const double tan_x = 1 / frame.projection[0], tan_y = 1 / frame.projection[5];
  auto& lens = view.lens;
  lens.horizontal_aperture = 3.6;  // centimetres
  lens.vertical_aperture = lens.horizontal_aperture * tan_y / tan_x;
  lens.focal_length = 10 * lens.horizontal_aperture / (2 * tan_x);  // millimetres
  return view;
}

// Studio Lights: each enabled directional light of the reference scene as a square area light
// facing the origin from its direction, as bright on a facing surface as Filament shows it.
std::vector<solid::SolidLight> studio_lights(const core::GltfFrame& frame, const std::array<core::Uuid, 3>& owners) {
  std::vector<solid::SolidLight> lights;
  for (std::size_t index = 0; index < frame.settings.lights.size() && index < owners.size(); ++index) {
    const auto& light = frame.settings.lights[index];
    if (!light.enabled || light.type != 0) continue;
    const double yaw = light.yaw * std::numbers::pi / 180, pitch = light.pitch * std::numbers::pi / 180;
    // The direction the light travels, in glTF (reference_scene.cpp), then in artboard spatial.
    const Vec travel{std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
    const auto axis = normalized({travel[0] * kFlip[0], travel[1] * kFlip[1], travel[2] * kFlip[2]});
    const Vec hint = std::abs(axis[1]) > .99 ? Vec{1, 0, 0} : Vec{0, 1, 0};
    const auto x = normalized(cross(hint, axis));
    const auto y = cross(axis, x);
    solid::SolidLight area;
    area.owner = owners[index];
    for (unsigned row = 0; row < 3; ++row) {
      area.placement.m[row * 4] = x[row];
      area.placement.m[row * 4 + 1] = y[row];
      area.placement.m[row * 4 + 2] = axis[row];
      area.placement.m[row * 4 + 3] = -axis[row] * kStudioLightDistance * kUnitsPerMetre;
    }
    area.light.owner = area.owner;
    area.light.color = light.color;
    area.light.color.alpha = 1;
    area.light.width = area.light.height = kStudioLightSize * kUnitsPerMetre;
    // A small panel of power P at distance d gives a facing surface P / (pi d^2) irradiance.
    const double irradiance = light.intensity / kFilamentExposure;
    area.light.power = irradiance * std::numbers::pi * kStudioLightDistance * kStudioLightDistance;
    lights.push_back(std::move(area));
  }
  return lights;
}

bool has_artboard_bindings(const core::GltfFrame& frame) {
  for (const auto& node : frame.surface_materials)
    for (const auto& assignment : node)
      for (const auto& texture : assignment.program_textures)
        if (!texture.binding.artboard.empty()) return true;
  return false;
}

}  // namespace

struct MaterialPreviewTracer::Impl final {
  renderer::NativeCompositionPresenter& presenter;
  std::function<void()> refresh;
  std::function<void(const std::string&)> report;
  std::shared_ptr<bool> alive = std::make_shared<bool>(true);
  std::shared_ptr<std::atomic_bool> queued = std::make_shared<std::atomic_bool>(false);
  std::shared_ptr<renderer::TracedLayer> layer = std::make_shared<renderer::TracedLayer>();
  std::unique_ptr<solid::Scheduler> scheduler;
  std::optional<std::array<unsigned char, 16>> device_uuid;
  bool interop{}, host_artwork{}, ring_failed{};
  std::uint64_t ring_serial{};
  unsigned ring_width{}, ring_height{};
  PathTracerArtwork artwork{[token = std::weak_ptr<bool>(alive), this] {
    // Host copies of the artboard textures arrived on their thread: trace with them.
    QMetaObject::invokeMethod(QCoreApplication::instance(), [token, this] {
      if (const auto guard = token.lock(); guard && *guard && frame) {
        content_changed = textures_stale = pending = true;
        submit();
      }
    }, Qt::QueuedConnection);
  }};
  // The layer the view's scene draws, on the scene's only (default) artboard.
  core::Layer3DKey key;
  std::array<core::Uuid, 3> light_owners{core::make_uuid_v7(), core::make_uuid_v7(), core::make_uuid_v7()};
  static constexpr std::uint64_t kSession = 1;

  // The newest request and what the worker traces.
  std::shared_ptr<const core::GltfFrame> frame;
  std::shared_ptr<const core::GltfFrame> content;
  std::shared_ptr<const core::EvaluatedScene> texture_scene;
  core::Rect world;
  bool content_changed{true}, film_changed{true}, pending{};
  // The textures are drawn again from the texture scene before the next request.
  bool textures_stale{true};
  std::uint64_t generation{}, film_epoch{};
  std::optional<solid::LayerRenderIdentity> submitted;
  double submitted_seconds{};
  bool awaiting_first_image{};
  std::vector<solid::SolidMaterialArtwork> material_artwork;
  std::shared_ptr<const core::GltfPose> pose;
  std::shared_ptr<const core::GltfSource> posed_source;

  // What the layer shows.
  std::optional<solid::LayerRenderIdentity> shown;
  unsigned shown_divisor{}, shown_samples{};
  // Each request's statistics count once, at its first shown image.
  std::uint64_t counted_generation{};
  MaterialPreviewTracer::Diagnostics diagnostics{};
  std::uint64_t presentation{};
  std::string reported;

  QTimer retry;     // The worker briefly held its handoff lock.
  QTimer pace;      // Refinement samples redraw at most once per display refresh.
  QTimer deferred;  // A newer pose waits this long at most for the current one's first image.
  double last_refresh_seconds{};

  Impl(renderer::NativeCompositionPresenter& p, const core::Uuid& owner, std::function<void()> r,
       std::function<void(const std::string&)> e)
      : presenter(p), refresh(std::move(r)), report(std::move(e)) {
    key.owner = owner;
    retry.setSingleShot(true);
    retry.setInterval(1);
    QObject::connect(&retry, &QTimer::timeout, &retry, [this] { on_ready(); });
    pace.setSingleShot(true);
    pace.setTimerType(Qt::PreciseTimer);
    QObject::connect(&pace, &QTimer::timeout, &pace, [this] { refresh_paced(true); });
    deferred.setSingleShot(true);
    deferred.setInterval(int(kFirstImageWaitSeconds * 1000));
    QObject::connect(&deferred, &QTimer::timeout, &deferred, [this] { submit(); });
  }

  ~Impl() {
    *alive = false;
    layer->set_released_callback({});
    if (scheduler) {
      scheduler->stop();
      solid::PresentedFrame presented;
      std::vector<solid::RingSlot> lost;
      while (scheduler->take(presented, lost) == solid::Scheduler::Take::frame)
        if (presented.written) layer->written(presented.written->ring, presented.written->slot, 0, 0, {}, 0, false);
      for (const auto& slot : lost) layer->lost(slot.ring, slot.slot);
      scheduler.reset();
    }
    presenter.set_traced_layer(nullptr);
  }

  void fail(const std::string& message) {
    if (message.empty() || message == reported) return;
    reported = message;
    if (report) report(message);
  }

  void ensure_scheduler() {
    if (scheduler) return;
    auto worker = make_path_tracer_worker();
    device_uuid = worker.device_uuid;
    interop = worker.interop;
    host_artwork = !interop;
    scheduler = std::move(worker.scheduler);
    scheduler->set_ready_callback([token = std::weak_ptr<bool>(alive), flag = queued, this] {
      if (flag->exchange(true)) return;  // One queued hand-over at a time.
      QMetaObject::invokeMethod(QCoreApplication::instance(), [token, flag, this] {
        flag->store(false);
        if (const auto guard = token.lock(); guard && *guard) on_ready();
      }, Qt::QueuedConnection);
    });
    layer->set_released_callback([this] { offer_slots(); });
    presenter.set_traced_layer(layer);
  }

  void offer_slots() {
    if (!scheduler) return;
    const auto ring = layer->ring_id();
    for (const auto slot : layer->take_offers()) scheduler->offer(ring, slot);
  }

  // The ring holds the largest frame; it grows with headroom like the canvas's and shrinks only
  // once it is four times larger than needed.
  void ensure_ring(unsigned width, unsigned height) {
    if (!interop) return;
    const bool fits = width <= ring_width && height <= ring_height;
    const bool oversized = std::size_t(width) * height * 4 < std::size_t(ring_width) * ring_height;
    if ((layer->ring() || ring_failed) && fits && !oversized) return;
    const auto padded = [](unsigned extent) { return (extent + extent / 8 + 63) / 64 * 64; };
    ring_width = padded(width);
    ring_height = padded(height);
    std::string error;
    auto made = make_path_tracer_ring(ring_width, ring_height, ++ring_serial, *device_uuid, scheduler->budget(), error);
    if (!made) {
      // Frames still arrive, as host pixels.
      ring_failed = true;
      for (const auto slot : scheduler->set_ring(nullptr)) layer->revoked(layer->ring_id(), slot);
      return;
    }
    ring_failed = false;
    const auto previous = layer->ring_id();
    layer->set_ring(std::move(made->ring), made->exported->id);
    for (const auto slot : scheduler->set_ring(std::move(made->exported))) layer->revoked(previous, slot);
    offer_slots();
  }

  // The frame with the pose its primitives are placed by (the panel's meshes carry none).
  std::shared_ptr<const core::GltfFrame> posed(const std::shared_ptr<const core::GltfFrame>& source) {
    if (source->pose) return source;
    if (posed_source != source->source) {
      const auto clip = source->settings.clip < 0 ? std::nullopt : std::optional<std::size_t>(source->settings.clip);
      pose = std::make_shared<const core::GltfPose>(core::sample_gltf_pose(*source->source, clip, source->seconds));
      posed_source = source->source;
    }
    auto result = std::make_shared<core::GltfFrame>(*source);
    result->pose = pose;
    return result;
  }

  // One object per drawn mesh primitive of `traced`.
  std::vector<solid::SolidFrameObject> objects(const std::shared_ptr<const core::GltfFrame>& traced) const {
    std::vector<solid::SolidFrameObject> result;
    const auto placement = spatial_from_gltf();
    const auto& source = *traced->source;
    std::uint32_t fragment{};
    for (std::size_t node = 0; node < source.nodes.size(); ++node) {
      const auto& source_node = source.nodes[node];
      if (!source_node.mesh || !core::gltf_scene_node(*traced, node) ||
          (node < traced->node_visibility.size() && !traced->node_visibility[node]))
        continue;
      const auto bounds = core::gltf_node_bounds(source, *traced->pose, node);
      for (std::size_t primitive = 0; primitive < source.meshes[*source_node.mesh].primitives.size(); ++primitive) {
        solid::SolidFrameObject object;
        object.owner = key.owner;
        object.instance = fragment++;
        object.gltf = traced;
        object.gltf_node = node;
        object.gltf_primitive = primitive;
        object.gltf_bounds = bounds;
        object.placement = core::compose(placement, core::SpatialMatrix{traced->pose->world.at(node)});
        // Object space in the preview's own pixels (spatial_from_gltf), not the canvas import scale.
        object.object_pixels_per_unit = kUnitsPerMetre;
        result.push_back(std::move(object));
      }
    }
    return result;
  }

  // The textures of `traced`'s Material bindings, drawn from the texture scene's captures. An
  // unchanged capture keeps its texture (PathTracerArtwork).
  std::vector<solid::SolidMaterialArtwork> textures(const core::GltfFrame& traced, const solid::SolidFrameInput& input) {
    std::vector<solid::SolidMaterialArtwork> result;
    if (!texture_scene || !has_artboard_bindings(traced)) return result;
    solid::SolidGather gather;
    gather.objects = input.objects;
    gather.rendering_space = input.rendering_space;
    // A texture that cannot be drawn leaves its slot's factor; the mesh is still traced.
    try {
      result = artwork.material_textures(*texture_scene, gather, input.camera,
          interop ? device_uuid : std::nullopt, host_artwork, {}, scheduler->budget());
      if (!artwork.error().empty()) fail(artwork.error());
    } catch (const std::exception& error) {
      fail(error.what());
    }
    return result;
  }

  // Draws the textures of `source` again from the newest captures. True when they differ from
  // the ones the trace shows.
  bool refresh_textures(const std::shared_ptr<const core::GltfFrame>& source) {
    const auto traced = posed(source);
    solid::SolidFrameInput input;
    input.objects = objects(traced);
    input.camera = preview_camera(*traced);
    auto drawn = textures(*traced, input);
    textures_stale = false;
    if (drawn == material_artwork) return false;
    material_artwork = std::move(drawn);
    return true;
  }

  solid::SolidFrameInput request() {
    const auto traced = posed(frame);
    solid::SolidFrameInput input;
    input.objects = objects(traced);
    input.camera = preview_camera(*traced);
    input.film = solid::artboard_film(input.camera);
    input.width = traced->width;
    input.height = traced->height;
    input.artboard_width = traced->width;
    input.artboard_height = traced->height;
    // The panel's Dicing Rate (SG-007): displaced meshes are diced to it on the panel's film.
    input.settings.dicing_rate =
        std::isfinite(traced->dicing_rate) ? float(std::clamp(traced->dicing_rate, 0.5, 64.0)) : 1.f;
    input.device_uuid = device_uuid;
    if (traced->environment_preset && *traced->environment_preset < solid::environment_presets.size()) {
      // The bundled presets follow core::EnvironmentSource from its first preset on.
      input.environment_source = solid::SolidEnvironmentSource{
          static_cast<core::EnvironmentSource>(*traced->environment_preset + 1), {}, {}};
    } else {
      input.environment_source = solid::SolidEnvironmentSource{core::EnvironmentSource::none, {}, {}};
      input.lights = studio_lights(*traced, light_owners);
    }
    // Filament lifts the preset by its camera's exposure; the tracer shows radiance as is.
    input.environment_gain = 1;
    input.environment_rotation = float(traced->environment_rotation);
    if (textures_stale) {
      material_artwork = textures(*traced, input);
      textures_stale = false;
    }
    input.material_artwork = material_artwork;
    return input;
  }

  void submit() {
    deferred.stop();
    if (!frame || !pending) return;
    try {
      ensure_scheduler();
      ensure_ring(frame->width, frame->height);
      auto input = request();
      if (content_changed) {
        ++generation;
        ++diagnostics.restarts;
      }
      if (content_changed || film_changed) ++film_epoch;
      content_changed = film_changed = pending = false;
      input.generation = generation;
      input.input_seconds = solid::monotonic_seconds();
      solid::SolidFrameCompletion completion;
      completion.generation = generation;
      completion.session = kSession;
      completion.layer = key;
      completion.world = world;
      input.completion = std::make_shared<const solid::SolidFrameCompletion>(std::move(completion));
      input.identity = solid::LayerRenderIdentity{{{{kSession, key}, generation, 0}, {}, film_epoch}, input.film, {}};
      solid::bind_frame_identity(input);
      submitted = input.identity;
      submitted_seconds = solid::monotonic_seconds();
      awaiting_first_image = true;
      scheduler->submit(std::move(input));
    } catch (const std::exception& error) {
      fail(error.what());
    }
  }

  void on_ready() {
    if (!scheduler) return;
    bool adopted_any{}, first_image{};
    unsigned count{};
    for (; count < 16; ++count) {
      solid::PresentedFrame presented;
      std::vector<solid::RingSlot> lost;
      const auto taken = scheduler->take(presented, lost);
      for (const auto& slot : lost) layer->lost(slot.ring, slot.slot);
      if (taken != solid::Scheduler::Take::frame) {
        if (taken == solid::Scheduler::Take::busy && !retry.isActive()) retry.start();
        break;
      }
      const auto& completion = presented.completion;
      const bool current = frame && completion && submitted && completion->identity == submitted &&
                           presented.stats.generation == completion->generation;
      bool adopted{};
      if (presented.written) {
        std::string error;
        const auto context = current ? renderer::linux_platform::shared_canvas_context(error) : nullptr;
        layer->written(presented.written->ring, presented.written->slot, presented.stats.width,
                       presented.stats.height, current ? completion->world : core::Rect{},
                       presented.stats.generation, current && bool(context));
        adopted = current && context && layer->prepare(*context->context) &&
                  layer->generation() == presented.stats.generation;
      } else if (current && !presented.host.empty()) {
        adopted = layer->upload(reinterpret_cast<const std::uint16_t*>(presented.host.data()), presented.stats.width,
                                presented.stats.height, completion->world, presented.stats.generation);
      }
      offer_slots();
      if (!current) continue;
      if (!adopted) {
        fail("The path tracer frame could not be shown");
        continue;
      }
      // GPU artboard textures need the NVIDIA renderer: a CPU frame traces with host copies.
      if (presented.stats.active_device == solid::PreviewDevice::cpu && !host_artwork) {
        host_artwork = true;
        if (!material_artwork.empty()) {
          content_changed = textures_stale = pending = true;
          submit();
          continue;
        }
      }
      // A finer frame replaces a coarse one even though its accumulation restarts.
      const auto divisor = presented.stats.resolution_divisor;
      if (shown == submitted && shown_divisor &&
          (divisor > shown_divisor || (divisor == shown_divisor && presented.stats.samples < shown_samples)))
        continue;
      first_image |= shown != submitted;
      awaiting_first_image = false;
      shown = submitted;
      shown_divisor = divisor;
      shown_samples = presented.stats.samples;
      if (presented.stats.generation != counted_generation) {
        counted_generation = presented.stats.generation;
        diagnostics.mesh_rebuilds += presented.stats.gpu_mesh_rebuilds;
        diagnostics.scene_upload_ms = presented.stats.scene_upload_ms;
      }
      diagnostics.samples = presented.stats.samples;
      renderer::PreparedLayer3DBody body;
      body.key = key;
      body.session = kSession;
      body.state = renderer::Layer3DBodyState::ready;
      body.generation = presented.stats.generation;
      body.presentation_revision = ++presentation;
      body.film_epoch = submitted->film.epoch;
      body.world = completion->world;
      body.image = layer->prepared_image();
      body.mapping = submitted->mapping;
      if (body.image) layer->adopt_body(std::move(body));
      adopted_any = true;
    }
    if (count == 16 && !retry.isActive()) retry.start();
    std::string error = scheduler->error();
    if (!error.empty()) error = "Path tracer stopped: " + error;
    if (error.empty()) error = scheduler->scene_error();
    if (error.empty()) error = scheduler->environment_error();
    if (!error.empty()) {
      fail(error);
    } else if (adopted_any && !reported.empty()) {
      // A shown image clears the previous error.
      reported.clear();
      if (report) report({});
    }
    // The pose that waited for this one's first image goes now.
    if (pending && !awaiting_first_image) submit();
    if (adopted_any) refresh_paced(first_image);
  }

  // A pose's first image is drawn at once; further samples of it wait for the next display
  // refresh: drawing them faster than the display shows them only delays the next input.
  void refresh_paced(bool immediate) {
    const auto* screen = QGuiApplication::primaryScreen();
    const double refresh_hz = screen && screen->refreshRate() > 1 ? screen->refreshRate() : 60.0;
    const double wait = last_refresh_seconds + 1.0 / refresh_hz - solid::monotonic_seconds();
    if (!immediate && wait > 0) {
      if (!pace.isActive()) pace.start(std::max(1, int(std::ceil(wait * 1000))));
      return;
    }
    pace.stop();
    last_refresh_seconds = solid::monotonic_seconds();
    if (refresh) refresh();
  }

  void trace(std::shared_ptr<const core::GltfFrame> next, const std::shared_ptr<const core::GltfFrame>& next_content,
             core::Rect next_world) {
    if (!next) {
      deferred.stop();
      frame.reset();
      content.reset();
      pending = false;
      if (scheduler) scheduler->suspend({kSession, key});
      layer->hide();
      shown.reset();
      return;
    }
    if (!frame || next_content != content) {
      content_changed = true;
      textures_stale = true;
    } else if (next->environment_rotation != frame->environment_rotation) {
      content_changed = true;
    }
    if (!frame || next->width != frame->width || next->height != frame->height ||
        next->camera_world != frame->camera_world || next->projection != frame->projection || next_world != world)
      film_changed = true;
    // An evaluation publishes the captures again even when nothing in them changed: the trace
    // restarts only for textures that differ from the ones it shows.
    if (textures_stale && !content_changed && scheduler && refresh_textures(next)) content_changed = true;
    if (!content_changed && !film_changed) return;
    if (scheduler) scheduler->suspend({kSession, key}, false);
    frame = std::move(next);
    content = next_content;
    world = next_world;
    pending = true;
    // One pose in flight: while the submitted pose has not shown its first image, a newer one
    // waits for it (briefly), so a drag keeps showing poses instead of restarting every sample.
    if (awaiting_first_image && solid::monotonic_seconds() - submitted_seconds < kFirstImageWaitSeconds) {
      if (!deferred.isActive()) deferred.start();
      return;
    }
    submit();
  }

  bool settled() const {
    return !frame || (!pending && submitted && shown == submitted && shown_divisor == 1);
  }
};

MaterialPreviewTracer::MaterialPreviewTracer(renderer::NativeCompositionPresenter& presenter, const core::Uuid& owner,
                                             std::function<void()> refresh,
                                             std::function<void(const std::string&)> report)
    : impl_(std::make_unique<Impl>(presenter, owner, std::move(refresh), std::move(report))) {}

MaterialPreviewTracer::~MaterialPreviewTracer() = default;

bool MaterialPreviewTracer::supported() noexcept { return true; }

void MaterialPreviewTracer::trace(std::shared_ptr<const core::GltfFrame> frame,
                                  const std::shared_ptr<const core::GltfFrame>& content, core::Rect world) {
  impl_->trace(std::move(frame), content, world);
}

void MaterialPreviewTracer::set_texture_scene(std::shared_ptr<const core::EvaluatedScene> scene) {
  if (scene == impl_->texture_scene) return;
  impl_->texture_scene = std::move(scene);
  impl_->textures_stale = true;
}

void MaterialPreviewTracer::decorate(core::EvaluatedScene& scene, const core::Uuid& owner, core::Rect world) {
  core::EvaluatedPaintScope scope;
  scope.owner = owner;
  scope.begin = scope.end = scene.items.size();
  scope.input_bounds = scope.visual_bounds = world;
  scene.paint_scopes.push_back(std::move(scope));
  core::Layer3DScope traced;
  traced.key.owner = owner;
  traced.boundary_scope = scene.paint_scopes.size() - 1;
  traced.source_bounds = world;
  auto layers = std::make_shared<core::Layer3DScene>();
  layers->layers.push_back(std::move(traced));
  layers->outer_program.push_back({core::Layer3DPaintOperation::draw_layer, 0});
  scene.layers_3d = std::move(layers);
}

bool MaterialPreviewTracer::settled() const { return impl_->settled(); }

MaterialPreviewTracer::Diagnostics MaterialPreviewTracer::diagnostics() const { return impl_->diagnostics; }

#else

struct MaterialPreviewTracer::Impl {};

MaterialPreviewTracer::MaterialPreviewTracer(renderer::NativeCompositionPresenter&, const core::Uuid&,
                                             std::function<void()>, std::function<void(const std::string&)>) {}

MaterialPreviewTracer::~MaterialPreviewTracer() = default;

bool MaterialPreviewTracer::supported() noexcept { return false; }

void MaterialPreviewTracer::trace(std::shared_ptr<const core::GltfFrame>, const std::shared_ptr<const core::GltfFrame>&,
                                  core::Rect) {}

void MaterialPreviewTracer::set_texture_scene(std::shared_ptr<const core::EvaluatedScene>) {}

void MaterialPreviewTracer::decorate(core::EvaluatedScene&, const core::Uuid&, core::Rect) {}

bool MaterialPreviewTracer::settled() const { return true; }

MaterialPreviewTracer::Diagnostics MaterialPreviewTracer::diagnostics() const { return {}; }

#endif

}  // namespace vecto::ui::windows
