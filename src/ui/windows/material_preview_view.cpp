#include "material_preview_view.hpp"

#include "attribute_help.hpp"
#include "canvas_zoom_gesture.hpp"
#include "hotkey_preferences.hpp"
#include "material_preview_tracer.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_theme.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/layer_3d_scene.hpp"

#ifdef VECTO_GLTF_CANVAS
#include "renderer/gltf/canvas_service.hpp"
#endif

#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>
#include <QtGui/QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vecto::ui::windows {

namespace {

constexpr double kFieldOfView = .6;  // radians, vertical
constexpr double kNear = .05, kFar = 60;
constexpr double kMinimumDistance = 2.2, kMaximumDistance = 16;
constexpr double kMaximumElevation = 1.45;  // just short of straight above or below
constexpr double kRadiansPerPixel = .01;
constexpr double kMaximumPan = 4;  // keeps the mesh within reach of the view

using Vec = std::array<double, 3>;

Vec normalized(Vec v) {
  const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  return length > 0 ? Vec{v[0] / length, v[1] / length, v[2] / length} : Vec{0, 0, 1};
}
Vec cross(const Vec& a, const Vec& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// The camera's back (it looks down its -Z), right and up directions on the orbit.
std::array<Vec, 3> orbit_axes(const MaterialPreviewView::Orbit& orbit) {
  const auto back = normalized({std::cos(orbit.elevation) * std::sin(orbit.yaw), std::sin(orbit.elevation),
                                std::cos(orbit.elevation) * std::cos(orbit.yaw)});
  const auto right = normalized(cross({0, 1, 0}, back));
  return {back, right, cross(back, right)};
}

// Row-major camera-to-world matrix of a camera on the orbit, looking at its target.
core::GltfMatrix orbit_camera(const MaterialPreviewView::Orbit& orbit) {
  const auto [back, right, up] = orbit_axes(orbit);
  const Vec position{orbit.target[0] + orbit.distance * back[0], orbit.target[1] + orbit.distance * back[1],
                     orbit.target[2] + orbit.distance * back[2]};
  return {right[0], up[0], back[0], position[0],
          right[1], up[1], back[1], position[1],
          right[2], up[2], back[2], position[2],
          0,        0,     0,       1};
}

// The Filament renderer's live image of `frame`, covering the view.
core::DrawItem filament_image(const core::Uuid& owner, std::shared_ptr<const core::GltfFrame> frame, double width,
                              double height) {
  auto pixels = std::make_shared<core::ImagePixels>();
  pixels->interpretation = "glTF linear-sRGB reference";
  pixels->width = frame->width;
  pixels->height = frame->height;
  pixels->external = std::move(frame);
  core::DrawItem item;
  item.owner = owner;
  item.source = owner;
  item.image_key = "material-preview:" + owner.text();
  item.image_pixels = std::move(pixels);
  item.image_pending = true;  // nothing, not the missing-image placeholder, until it renders
  // The scene draws an item only with an area path: the image's rectangle.
  auto outline = std::make_shared<core::CanonicalPath>();
  outline->bounds = {0, 0, width, height};
  outline->elements = {{core::PathVerb::move, {{{0, 0}}}}, {core::PathVerb::line, {{{width, 0}}}},
                       {core::PathVerb::line, {{{width, height}}}}, {core::PathVerb::line, {{{0, height}}}},
                       {core::PathVerb::close, {}}};
  item.path = std::move(outline);
  item.local_bounds = {0, 0, width, height};
  item.transformed_bounds = item.local_bounds;
  item.visual_bounds = item.local_bounds;
  return item;
}

}  // namespace

MaterialPreviewView::MaterialPreviewView(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("MaterialPreviewView"));
  setAccessibleName(QStringLiteral("3D Preview of the Material"));
  native_geometry_ = NativeCanvasGeometry::install(*this, presenter_);
  setAttribute(Qt::WA_NativeWindow);
  setAttribute(Qt::WA_PaintOnScreen);
  setAttribute(Qt::WA_NoSystemBackground);
  setMinimumSize(160, 120);
  setCursor(Qt::OpenHandCursor);
  setMouseTracking(true);  // hovering the Dolly and Pan buttons highlights them
  setFocusPolicy(Qt::ClickFocus);  // Z and F act on the clicked preview
  overlay_.show_overlays = false;
  overlay_.snap_preferences.show_grid = false;
  update_overlay();
  present_timer_.setSingleShot(true);
  present_timer_.setInterval(0);
  connect(&present_timer_, &QTimer::timeout, this, [this] { present(); });
  pending_timer_.setInterval(16);
  connect(&pending_timer_, &QTimer::timeout, this, [this] {
#ifdef VECTO_GLTF_CANVAS
    const auto error = QString::fromStdString(renderer::gltf::canvas_frame_error(owner_));
    if (error != reported_error_) {
      reported_error_ = error;
      if (failed) failed(error);
    }
    // Displacement detail limited by memory (SG-007) shows in the same message strip; it is
    // not an error and leaves an error message alone.
    const auto notice = QString::fromStdString(renderer::gltf::canvas_frame_notice(owner_));
    if (notice != reported_notice_ && reported_error_.isEmpty()) {
      reported_notice_ = notice;
      if (failed) failed(notice);
    }
#endif
    if (!base_ || renderer_ != Renderer::filament || settled() || !reported_error_.isEmpty()) {
      pending_timer_.stop();
      return;
    }
    redraw();
  });
  resize_settle_timer_.setSingleShot(true);
  resize_settle_timer_.setInterval(150);
  connect(&resize_settle_timer_, &QTimer::timeout, this, [this] {
    rebuild();
    present(false);
  });
}

MaterialPreviewView::~MaterialPreviewView() {
  tracer_.reset();
  (void)presenter_.shutdown();
#ifdef VECTO_GLTF_CANVAS
  renderer::gltf::release_canvas_frame(owner_);
#endif
}

QPaintEngine* MaterialPreviewView::paintEngine() const { return nullptr; }

bool MaterialPreviewView::path_tracer_supported() noexcept { return MaterialPreviewTracer::supported(); }

void MaterialPreviewView::set_renderer(Renderer renderer) {
  if (renderer == Renderer::path_tracer && !path_tracer_supported()) renderer = Renderer::filament;
  if (renderer == renderer_) return;
  renderer_ = renderer;
  pending_timer_.stop();
  reported_error_.clear();
  reported_notice_.clear();
  if (failed) failed({});
  if (renderer_ == Renderer::path_tracer) {
#ifdef VECTO_GLTF_CANVAS
    // The tracer replaces the Filament renderer: free its engine.
    renderer::gltf::release_canvas_frame(owner_);
#endif
    if (released) released();
  } else {
    tracer_.reset();
  }
  rebuild();
  update();
}

void MaterialPreviewView::set_material_channels(const core::EvaluatedScene& scene) {
  if (texture_scene_ && texture_scene_->material_channels == scene.material_channels) return;
  // Only the captures: the published scene itself is not retained.
  auto channels = std::make_shared<core::EvaluatedScene>();
  channels->material_channels = scene.material_channels;
  channels->paint_identity = std::make_shared<const std::uint8_t>(0);
  // An empty 3D Layer publication: the captures are drawn as the 3D Layer path draws them.
  channels->layers_3d = std::make_shared<const core::Layer3DScene>();
  texture_scene_ = std::move(channels);
  if (!tracer_) return;
  tracer_->set_texture_scene(texture_scene_);
  update();
}

MaterialPreviewTracer& MaterialPreviewView::tracer() {
  if (!tracer_) {
    tracer_ = std::make_unique<MaterialPreviewTracer>(
        presenter_, owner_, [this] { redraw(); },
        [this](const std::string& error) {
          if (failed) failed(QString::fromStdString(error));
        });
    tracer_->set_texture_scene(texture_scene_);
  }
  return *tracer_;
}

void MaterialPreviewView::redraw() {
  // Same items, new pixels: an unchanged scene is presented without drawing, so mark it
  // redrawn for the renderer's image to be picked up.
  scene_.generation = ++generation_;
  scene_.document_generation = generation_;
  scene_.full_redraw = true;
  present();
}

void MaterialPreviewView::set_frame(std::shared_ptr<const core::GltfFrame> frame) {
  base_ = std::move(frame);
  reported_error_.clear();
  reported_notice_.clear();
  rebuild();
  update();
}

void MaterialPreviewView::set_orbit(const Orbit& orbit) {
  Orbit next = orbit;
  next.elevation = std::clamp(next.elevation, -kMaximumElevation, kMaximumElevation);
  next.distance = std::clamp(next.distance, kMinimumDistance, kMaximumDistance);
  next.environment = std::remainder(next.environment, 2 * std::numbers::pi);
  for (auto& coordinate : next.target) coordinate = std::clamp(coordinate, -kMaximumPan, kMaximumPan);
  if (next == orbit_) return;
  orbit_ = next;
  rebuild();
  // Input presents at once: no frame of latency behind the pointer.
  present();
}

MaterialPreviewTracer::Diagnostics MaterialPreviewView::trace_diagnostics() const {
  return tracer_ ? tracer_->diagnostics() : MaterialPreviewTracer::Diagnostics{};
}

bool MaterialPreviewView::settled() const {
  if (!shown_) return true;
  if (!frame_submitted_) return false;
  // A deferred present has not drawn the newest scene yet, so the renderer status still
  // describes the previous request. PresentRetry draws it later and asks for the new frame.
  if (presenter_.presentation_pending()) return false;
  if (renderer_ == Renderer::path_tracer) return tracer_ && tracer_->settled();
#ifdef VECTO_GLTF_CANVAS
  const auto status = renderer::gltf::canvas_frame_status(owner_);
  // A redice for the new view (SG-007) brings one more frame: keep redrawing until it lands.
  return status.requested && status.sampled == status.requested && !status.dicing;
#else
  return false;
#endif
}

std::optional<core::ViewOrientationGizmo> MaterialPreviewView::view_buttons() const {
  if (width() < 80 || height() < 80) return {};
  core::ViewOrientationGizmo buttons;
  buttons.show_axes = false;
  buttons.control_count = 2;  // Dolly, Pan: the canvas's places, down the right edge
  buttons.controls[0] = {width() - 24., 24.};
  buttons.controls[1] = {width() - 24., 60.};
  return buttons;
}

void MaterialPreviewView::hover_button(core::SpatialViewControl control) {
  if (control == hover_button_) return;
  hover_button_ = control;
  if (!drag_) setCursor(idle_cursor());
  bind_attribute_help(this, control == core::SpatialViewControl::dolly ? QStringLiteral("MaterialPreviewDolly")
                            : control == core::SpatialViewControl::pan ? QStringLiteral("MaterialPreviewPan")
                                                                       : QStringLiteral("MaterialPreviewView"));
  update_overlay();
  present();
}

void MaterialPreviewView::update_overlay() {
  overlay_.view_orientation = view_buttons();
  overlay_.spatial_view_control = drag_ && drag_button_ != core::SpatialViewControl::none ? drag_button_
                                                                                           : hover_button_;
  overlay_.background_palette = canvas_theme_palette();
  overlay_.light_workspace_background = is_light_theme(ui_theme());
  overlay_.transparency_background = overlay_.light_workspace_background
      ? renderer::TransparencyBackground::checkerboard_light : renderer::TransparencyBackground::checkerboard_dark;
}

void MaterialPreviewView::rebuild() {
  const double width = std::max(1, this->width()), height = std::max(1, this->height());
  const auto ratio = devicePixelRatioF();
  if (!frame_width_ || !resize_settle_timer_.isActive()) {
    // The renderer's size; during a resize the last one is stretched until it settles.
    frame_width_ = unsigned(std::max(1L, std::lround(width * ratio)));
    frame_height_ = unsigned(std::max(1L, std::lround(height * ratio)));
  }
  scene_ = core::EvaluatedScene{};
  scene_.paint_identity = std::make_shared<const std::uint8_t>(0);
  // The view's background is the workspace tone of the Interface theme.
  scene_.artboard_color = overlay_.background_palette.workspace[overlay_.light_workspace_background ? 1 : 0];
  scene_.artboard_bounds = {0, 0, width, height};
  scene_.artboard_width = width;
  scene_.artboard_height = height;
  shown_.reset();
  frame_submitted_ = false;
  if (base_ && renderer_ == Renderer::path_tracer) {
    // The traced image is a 3D Layer of the scene; the tracer receives the frame on present().
    MaterialPreviewTracer::decorate(scene_, owner_, scene_.artboard_bounds);
  }
  if (base_) {
    auto frame = std::make_shared<core::GltfFrame>(*base_);
    frame->owner = owner_;
    frame->width = frame_width_;
    frame->height = frame_height_;
    frame->native_camera = true;
    frame->camera_world = orbit_camera(orbit_);
    core::GltfCamera camera;
    camera.yfov = kFieldOfView;
    camera.aspect = 1;  // the field of view covers the narrower side, so the mesh always fits
    camera.near_plane = kNear;
    camera.far_plane = kFar;
    frame->projection = core::gltf_camera_projection(camera, double(frame_width_) / frame_height_);
    frame->near_plane = kNear;
    frame->far_plane = kFar;
    frame->environment_rotation = orbit_.environment;
    shown_ = frame;
    if (renderer_ == Renderer::filament) scene_.items.push_back(filament_image(owner_, frame, width, height));
  }
  scene_.generation = ++generation_;
  scene_.document_generation = generation_;
  scene_.full_redraw = true;
}

void MaterialPreviewView::paintEvent(QPaintEvent*) {
  if (!present_timer_.isActive()) present_timer_.start();
}

void MaterialPreviewView::resizeEvent(QResizeEvent*) {
  if (frame_width_) resize_settle_timer_.start();
  update_overlay();
  rebuild();
  update();
}

void MaterialPreviewView::hideEvent(QHideEvent*) {
  // A hidden preview keeps no path tracer either: its worker and ring are freed.
  tracer_.reset();
  present_timer_.stop();
  pending_timer_.stop();
  resize_settle_timer_.stop();
  (void)presenter_.shutdown();
  presented_extent_ = {};
  (void)presenter_.submit({}, {}, width(), height(), devicePixelRatioF(), std::nullopt);
#ifdef VECTO_GLTF_CANVAS
  // A hidden preview keeps no Filament renderer: showing it again starts a new one.
  renderer::gltf::release_canvas_frame(owner_);
#endif
  if (released) released();
}

void MaterialPreviewView::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
    update_overlay();
    rebuild();
    update();
  }
}

void MaterialPreviewView::mousePressEvent(QMouseEvent* event) {
  const bool middle = event->button() == Qt::MiddleButton;
  if (event->button() != Qt::LeftButton && !middle) return QWidget::mousePressEvent(event);
  setFocus(Qt::MouseFocusReason);
  if (drag_) {
    // One gesture at a time: a second button waits for the first to be released.
    event->accept();
    return;
  }
  drag_ = event->position();
  drag_mouse_ = event->button();
  drag_environment_ = event->modifiers().testFlag(Qt::ShiftModifier);
  const auto buttons = view_buttons();
  if (middle) {
    // Middle-drag pans, as on the canvas's 3D camera.
    drag_button_ = core::SpatialViewControl::pan;
  } else if (zoom_.mode) {
    zoom_.active = true;
    zoom_.used = true;
    drag_button_ = core::SpatialViewControl::none;
  } else {
    drag_button_ = buttons ? core::hit_spatial_view_control(*buttons, {event->position().x(), event->position().y()})
                           : core::SpatialViewControl::none;
  }
  drag_origin_ = event->position();
  drag_start_ = orbit_;
  if (!zoom_.active)
    setCursor(drag_button_ == core::SpatialViewControl::dolly ? Qt::SizeVerCursor : Qt::ClosedHandCursor);
  update_overlay();
  event->accept();
}

void MaterialPreviewView::mouseMoveEvent(QMouseEvent* event) {
  if (!drag_) {
    const auto buttons = view_buttons();
    hover_button(buttons ? core::hit_spatial_view_control(*buttons, {event->position().x(), event->position().y()})
                         : core::SpatialViewControl::none);
    return QWidget::mouseMoveEvent(event);
  }
  if (zoom_.active) {
    auto next = drag_start_;
    next.distance /= canvas_zoom_factor(event->position() - drag_origin_);
    set_orbit(next);
    event->accept();
    return;
  }
  if (drag_button_ != core::SpatialViewControl::none) {
    // Measured from the press, like the canvas buttons: drag up dollies in, down out.
    const auto moved = event->position() - drag_origin_;
    auto next = drag_start_;
    if (drag_button_ == core::SpatialViewControl::dolly) {
      next.distance *= std::exp(std::clamp(moved.y() * .01, -10., 10.));
    } else {
      // The mesh follows the pointer: one pixel covers this much of the target's plane (the
      // field of view spans the narrower side).
      const double scale =
          2 * next.distance * std::tan(kFieldOfView / 2) / std::max(1, std::min(width(), height()));
      const auto axes = orbit_axes(next);
      const auto& right = axes[1];
      const auto& up = axes[2];
      for (int axis = 0; axis < 3; ++axis)
        next.target[axis] += (up[axis] * moved.y() - right[axis] * moved.x()) * scale;
    }
    set_orbit(next);
    event->accept();
    return;
  }
  const auto delta = event->position() - *drag_;
  drag_ = event->position();
  auto next = orbit_;
  if (drag_environment_) {
    next.environment += delta.x() * kRadiansPerPixel;
  } else {
    next.yaw -= delta.x() * kRadiansPerPixel;
    next.elevation += delta.y() * kRadiansPerPixel;
  }
  set_orbit(next);
  event->accept();
}

void MaterialPreviewView::mouseReleaseEvent(QMouseEvent* event) {
  if (!drag_ || event->button() != drag_mouse_) return QWidget::mouseReleaseEvent(event);
  drag_.reset();
  drag_mouse_ = Qt::NoButton;
  drag_button_ = core::SpatialViewControl::none;
  zoom_.active = false;
  setCursor(idle_cursor());
  update_overlay();
  present();
  if (orbit_committed) orbit_committed();
  event->accept();
}

QCursor MaterialPreviewView::idle_cursor() const {
  if (zoom_.mode) return canvas_zoom_cursor();
  return hover_button_ == core::SpatialViewControl::dolly ? QCursor(Qt::SizeVerCursor) : QCursor(Qt::OpenHandCursor);
}

void MaterialPreviewView::frame_mesh() {
  auto next = orbit_;
  next.target = {};
  next.distance = Orbit{}.distance;
  if (!base_ || !base_->source) {
    set_orbit(next);
    if (orbit_committed) orbit_committed();
    return;
  }
  // The mesh's posed vertices, in world space.
  const auto& source = *base_->source;
  const auto pose = base_->pose ? *base_->pose : core::sample_gltf_pose(source, std::nullopt, 0);
  std::vector<Vec> points;
  for (std::size_t node = 0; node < source.nodes.size() && node < pose.world.size(); ++node) {
    const auto& mesh = source.nodes[node].mesh;
    if (!mesh || *mesh >= source.meshes.size()) continue;
    const auto& world = pose.world[node];
    for (const auto& primitive : source.meshes[*mesh].primitives)
      for (const auto& vertex : primitive.vertices) {
        const auto& p = vertex.position;
        Vec mapped{};
        for (int axis = 0; axis < 3; ++axis)
          mapped[axis] = world[axis * 4] * p[0] + world[axis * 4 + 1] * p[1] + world[axis * 4 + 2] * p[2] +
                         world[axis * 4 + 3];
        points.push_back(mapped);
      }
  }
  if (points.empty()) {
    set_orbit(next);
    if (orbit_committed) orbit_committed();
    return;
  }
  // Seen from the current angle: centre the mesh's extent across the view, then move the
  // camera back just far enough that every vertex fits with a small margin.
  const auto [back, right, up] = orbit_axes(next);
  const auto dot = [](const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  double low_x = dot(points[0], right), high_x = low_x, low_y = dot(points[0], up), high_y = low_y;
  double low_z = dot(points[0], back), high_z = low_z;
  for (const auto& point : points) {
    low_x = std::min(low_x, dot(point, right));
    high_x = std::max(high_x, dot(point, right));
    low_y = std::min(low_y, dot(point, up));
    high_y = std::max(high_y, dot(point, up));
    low_z = std::min(low_z, dot(point, back));
    high_z = std::max(high_z, dot(point, back));
  }
  const double centre_x = (low_x + high_x) / 2, centre_y = (low_y + high_y) / 2, centre_z = (low_z + high_z) / 2;
  for (int axis = 0; axis < 3; ++axis)
    next.target[axis] = right[axis] * centre_x + up[axis] * centre_y + back[axis] * centre_z;
  constexpr double kFill = .85;  // the mesh covers this share of the view's shorter fit
  // The field of view covers the narrower side (rebuild()); the wider side sees further.
  const double tan_narrow = std::tan(kFieldOfView / 2) * kFill;
  const double w = std::max(1, width()), h = std::max(1, height());
  const double tan_x = w < h ? tan_narrow : tan_narrow * w / h;
  const double tan_y = w < h ? tan_narrow * h / w : tan_narrow;
  double distance = 0;
  for (const auto& point : points) {
    const double x = std::abs(dot(point, right) - centre_x);
    const double y = std::abs(dot(point, up) - centre_y);
    const double z = dot(point, back) - centre_z;  // toward the camera
    distance = std::max({distance, z + x / tan_x, z + y / tan_y});
  }
  next.distance = distance;
  set_orbit(next);
  if (orbit_committed) orbit_committed();
}

void MaterialPreviewView::cancel_zoom() {
  if (!zoom_.mode && !zoom_.active) return;
  if (zoom_.active) {
    drag_.reset();
    drag_mouse_ = Qt::NoButton;
    set_orbit(drag_start_);
  }
  zoom_ = {};
  setCursor(idle_cursor());
}

bool MaterialPreviewView::event(QEvent* event) {
  // Z and F act on this preview while it has focus, not on the canvas.
  if (event->type() == QEvent::ShortcutOverride) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool engaged = zoom_.mode || zoom_.active;
    if (hotkeys().matches(QStringLiteral("ZoomTool"), *key) ||
        hotkeys().matches(QStringLiteral("FrameSelected"), *key) || (engaged && key->key() == Qt::Key_Escape)) {
      event->accept();
      return true;
    }
  }
  if (event->type() == QEvent::FocusOut || event->type() == QEvent::WindowDeactivate) cancel_zoom();
  return QWidget::event(event);
}

void MaterialPreviewView::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape && (zoom_.mode || zoom_.active)) {
    cancel_zoom();
    event->accept();
    return;
  }
  if (hotkeys().matches(QStringLiteral("FrameSelected"), *event)) {
    if (!event->isAutoRepeat()) frame_mesh();
    event->accept();
    return;
  }
  if (!hotkeys().matches(QStringLiteral("ZoomTool"), *event)) return QWidget::keyPressEvent(event);
  if (!event->isAutoRepeat() && !zoom_.active && !drag_) {
    if (zoom_.mode && !zoom_.held) {
      // Tapping the key again leaves sticky Zoom.
      cancel_zoom();
    } else {
      zoom_.mode = true;
      zoom_.held = true;
      zoom_.used = false;
      zoom_.key = event->key();
      setCursor(idle_cursor());
    }
  }
  event->accept();
}

void MaterialPreviewView::keyReleaseEvent(QKeyEvent* event) {
  if (!zoom_.held || event->key() != zoom_.key) return QWidget::keyReleaseEvent(event);
  if (!event->isAutoRepeat()) {
    zoom_.held = false;
    // A drag while holding the key was temporary Zoom; a tap stays sticky.
    if (zoom_.used) {
      zoom_.mode = false;
      if (!zoom_.active) setCursor(idle_cursor());
    }
  }
  event->accept();
}

void MaterialPreviewView::leaveEvent(QEvent* event) {
  if (!drag_) hover_button(core::SpatialViewControl::none);
  QWidget::leaveEvent(event);
}

void MaterialPreviewView::wheelEvent(QWheelEvent* event) {
  const double steps = event->angleDelta().y() / 120.;
  if (steps == 0) return QWidget::wheelEvent(event);
  auto next = orbit_;
  next.distance *= std::pow(.9, steps);
  set_orbit(next);
  if (orbit_committed) orbit_committed();
  event->accept();
}

void MaterialPreviewView::present(bool interactive) {
  if (!isVisible() || !windowHandle() || !windowHandle()->isExposed()) return;
  if (renderer_ == Renderer::path_tracer) {
    // Unchanged requests return at once; a new camera or frame restarts the film.
    tracer().trace(shown_, base_, scene_.artboard_bounds);
  }
#ifdef VECTO_GLTF_CANVAS
  if (base_ && renderer_ == Renderer::filament) renderer::gltf::hold_canvas_frame(owner_);
#endif
  NativeCanvasGeometry::synchronize(*this);
  const application::PhysicalSize size{std::uint32_t(std::max(1, qRound(width() * devicePixelRatioF()))),
                                       std::uint32_t(std::max(1, qRound(height() * devicePixelRatioF())))};
  const auto fail = [this] {
    if (failed) failed(QString::fromStdString(presenter_.last_error()));
  };
  if (presenter_.healthy() && (size != presented_extent_ || !interactive)) {
    if (!presenter_.commit_resize(size, interactive)) {
      fail();
      return;
    }
  }
  // Fit the scene's bounds to the whole view: the fit keeps 40 logical pixels of margin.
  core::CanvasCamera camera;
  camera.fit_width = width() + 80.;
  camera.fit_height = height() + 80.;
  if (!presenter_.submit(scene_, camera, width(), height(), devicePixelRatioF(), overlay_)) {
    fail();
    return;
  }
  if (!presenter_.healthy() && !presenter_.initialize(native_canvas_target(*this), size, 1)) {
    fail();
    return;
  }
  presented_extent_ = size;
  frame_submitted_ = true;
  if (base_ && renderer_ == Renderer::filament && !settled() && !pending_timer_.isActive()) pending_timer_.start();
}

}  // namespace vecto::ui::windows
