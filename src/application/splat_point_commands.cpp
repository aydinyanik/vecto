// Point commands of a Gaussian Splat object (gaussian-splats.md section 12).
#include "vecto/core/splat_point_commands.hpp"

#include "spatial_similarity.hpp"
#include "splat_mesh_job.hpp"
#include "vecto/core/editor.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/gaussian_splat_intent.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/gltf_hierarchy.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/surface_reconstruction.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <iterator>
#include <utility>

namespace vecto::core {
namespace {

constexpr const char* kDiscarded = "Mesh discarded: the Point Cloud changed while it was built";
constexpr const char* kSaveFirst = "Save the document first: the mesh file is stored in its Bakes folder";

std::string percent(double fraction) {
  char text[16];
  std::snprintf(text, sizeof text, "%.0f%%", 100 * std::clamp(fraction, 0.0, 1.0));
  return text;
}

std::string counted(std::size_t count, const char* singular, const char* plural) {
  return std::to_string(count) + " " + (count == 1 ? singular : plural);
}

std::string seconds_text(double seconds) {
  char text[32]{};
  std::snprintf(text, sizeof(text), "%.1f s", seconds);
  return text;
}

// The points the object shows: every point of its capture that its Crop keeps.
std::vector<std::uint32_t> shown_points(const GaussianSplatIntent& settings, const GaussianSplatSource& capture) {
  std::vector<std::uint32_t> points;
  points.reserve(capture.count);
  for (std::size_t index = 0; index < capture.count; ++index) {
    if (settings.crop) {
      const auto centre = splat_at(capture, index).centre;
      bool inside = true;
      for (std::size_t axis = 0; axis < 3; ++axis) {
        const double offset = double(centre[axis]) - settings.crop_center[axis];
        inside = inside && std::abs(offset) <= 0.5 * settings.crop_size[axis];
      }
      if (inside == settings.invert_crop) continue;
    }
    points.push_back(static_cast<std::uint32_t>(index));
  }
  return points;
}

}  // namespace

SplatPointCommands::SplatPointCommands(EditorCore& editor) noexcept : editor_(editor) {}

SplatPointCommands::~SplatPointCommands() = default;

std::span<const std::uint32_t> SplatPointCommands::selected(const Uuid& owner) const {
  if (selection_.empty() || owner != selection_owner_) return {};
  const auto* image = editor_.session_.document.raster.find_image(owner);
  if (!image || !image->splat || !image->splat_source || image->splat_source != selection_capture_.lock()) return {};
  return selection_;
}

ActionResult SplatPointCommands::select(const Uuid& owner, std::vector<std::uint32_t> points, SelectionGesture gesture) {
  const auto* image = editor_.session_.document.raster.find_image(owner);
  if (!image || !image->splat) return {false, "Select a Gaussian Splat"};
  if (!image->splat_source) return {false, "The Gaussian Splat is still loading"};
  if (gesture != SelectionGesture::replace && gesture != SelectionGesture::add && gesture != SelectionGesture::toggle) {
    return {false, "Points are selected by replacing, adding or toggling"};
  }
  const auto count = image->splat_source->count;
  std::sort(points.begin(), points.end());
  points.erase(std::unique(points.begin(), points.end()), points.end());
  if (!points.empty() && points.back() >= count) return {false, "A point index is past the end of the Gaussian Splat"};

  // The selection of another object, or of a capture this object no longer shows, ends here.
  const auto current = selected(owner);
  std::vector<std::uint32_t> next;
  if (gesture == SelectionGesture::replace) {
    next = std::move(points);
  } else if (gesture == SelectionGesture::add) {
    std::set_union(current.begin(), current.end(), points.begin(), points.end(), std::back_inserter(next));
  } else if (!points.empty() && std::includes(current.begin(), current.end(), points.begin(), points.end())) {
    std::set_difference(current.begin(), current.end(), points.begin(), points.end(), std::back_inserter(next));
  } else {
    std::set_union(current.begin(), current.end(), points.begin(), points.end(), std::back_inserter(next));
  }
  selection_ = std::move(next);
  selection_owner_ = owner;
  selection_capture_ = image->splat_source;
  ++selection_revision_;
  return {true, {}};
}

ActionResult SplatPointCommands::select_box(const Uuid& owner, const std::array<double, 3>& minimum,
    const std::array<double, 3>& maximum, SelectionGesture gesture) {
  const auto* image = editor_.session_.document.raster.find_image(owner);
  if (!image || !image->splat) return {false, "Select a Gaussian Splat"};
  if (!image->splat_source) return {false, "The Gaussian Splat is still loading"};
  for (std::size_t axis = 0; axis < 3; ++axis) {
    if (!std::isfinite(minimum[axis]) || !std::isfinite(maximum[axis]) || minimum[axis] > maximum[axis]) {
      return {false, "The box needs finite corners with minimum below maximum"};
    }
  }
  const auto& capture = *image->splat_source;
  std::vector<std::uint32_t> points;
  for (const auto index : shown_points(*image->splat, capture)) {
    const auto centre = splat_at(capture, index).centre;
    bool inside = true;
    for (std::size_t axis = 0; axis < 3; ++axis) {
      inside = inside && double(centre[axis]) >= minimum[axis] && double(centre[axis]) <= maximum[axis];
    }
    if (inside) points.push_back(index);
  }
  return select(owner, std::move(points), gesture);
}

void SplatPointCommands::clear_selection() noexcept {
  if (selection_.empty()) return;
  selection_.clear();
  ++selection_revision_;
}

ActionResult SplatPointCommands::delete_selected(const Uuid& owner) {
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit first"};
  const auto& document = editor_.session_.document;
  const auto* image = document.raster.find_image(owner);
  if (!image || !image->splat) return {false, "Select a Gaussian Splat"};
  if (!image->splat_source) return {false, "The Gaussian Splat is still loading"};
  const auto points = selected(owner);
  if (points.empty()) return {false, "No points are selected: drag over the points with the Node tool first"};
  if (document.effective_lock(owner, LockScope::full_branch)) return {false, "The Gaussian Splat is locked"};
  if (points.size() >= image->splat_source->count) {
    return {false, "Every point is selected: delete the object instead"};
  }

  // The file's whole capture, which the deleted set counts.
  const auto capture = image->splat_source->origin ? image->splat_source->origin : image->splat_source;
  auto edited = *image;
  edited.splat->deleted = image->splat->deleted.with_deleted(points, capture->count);
  edited.splat_source = without_deleted_splats(capture, edited.splat->deleted);
  auto candidate = document;
  if (!candidate.raster.replace_image(owner, std::move(edited))) return {false, "The points could not be deleted"};

  const auto removed = points.size();
  const auto accepted = editor_.structural_action("Delete Points", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!accepted.ok) return accepted;
  clear_selection();
  return {true, "Deleted " + counted(removed, "point", "points")};
}

bool SplatPointCommands::meshing() const noexcept { return mesh_job_ != nullptr || !mesh_file_.empty(); }

ActionResult SplatPointCommands::mesh(const Uuid& owner, bool all) {
  if (!surface_reconstruction_available()) return {false, "Meshing is unavailable in this build"};
  if (meshing()) return {false, "A mesh is being built; stop it first"};
  const auto& document = editor_.session_.document;
  const auto* image = document.raster.find_image(owner);
  if (!image || !image->splat) return {false, "Select a Gaussian Splat"};
  if (!image->splat_source) return {false, "The Gaussian Splat is still loading"};
  if (!document.owning_artboard(owner)) return {false, "The Gaussian Splat is not on an artboard"};
  if (!editor_.session_.path) return {false, kSaveFirst};

  // The saved document's Bakes folder ("<name> Bakes" beside the file), as Dense Point Cloud uses it.
  const auto saved = editor_.session_.path->u8string();
  auto& store = FxBakeStore::instance();
  store.set_document_path(document.id(), std::string(saved.begin(), saved.end()));
  const auto folders = store.document_folders(document.id());
  if (folders.empty()) return {false, kSaveFirst};

  SplatMeshRequest request;
  request.capture = image->splat_source;
  const auto chosen = all ? std::span<const std::uint32_t>{} : selected(owner);
  request.part = !chosen.empty();
  request.points = chosen.empty() ? shown_points(*image->splat, *image->splat_source)
                                  : std::vector<std::uint32_t>(chosen.begin(), chosen.end());
  if (request.points.empty()) return {false, "The Gaussian Splat shows no points to mesh"};
  request.srgb = splat_capture_srgb(*image->splat, *image->splat_source);
  request.folder = reference_file_path(folders.front());
  try {
    mesh_job_ = std::make_unique<SplatMeshJob>(std::move(request));
  } catch (const std::exception& e) {
    return {false, e.what()};
  }
  mesh_file_.clear();
  mesh_document_ = document.id();
  mesh_generation_ = editor_.session.document_session_generation();
  mesh_capture_ = image->splat_source;
  progress_ = {};
  progress_.running = true;
  progress_.owner = owner;
  progress_.message = "Mesh — starting";
  return {true, {}};
}

bool SplatPointCommands::mesh_inputs_kept() const {
  const auto& document = editor_.session_.document;
  if (!editor_.session_.document_open || document.id() != mesh_document_ ||
      mesh_generation_ != editor_.session.document_session_generation()) {
    return false;
  }
  const auto* image = document.raster.find_image(progress_.owner);
  const auto capture = mesh_capture_.lock();
  return image && image->splat && capture && image->splat_source == capture;
}

void SplatPointCommands::end_mesh() {
  mesh_job_.reset();
  mesh_file_.clear();
  mesh_capture_.reset();
  progress_.running = false;
}

void SplatPointCommands::finish_mesh(std::string message) {
  end_mesh();
  progress_.message = std::move(message);
}

void SplatPointCommands::stop_mesh() {
  if (mesh_job_) {
    mesh_job_->stop();
    progress_.message = "Stopping — nothing is kept";
    return;
  }
  if (!mesh_file_.empty()) finish_mesh("Stopped — nothing changed");
}

bool SplatPointCommands::poll() {
  if (!meshing()) return false;
  // Stale-result rejection: only the same document and the capture the job read accept.
  if (!mesh_inputs_kept()) {
    finish_mesh(kDiscarded);
    return true;
  }
  if (!mesh_job_) return false;  // the written mesh waits for the desktop (mesh_file)

  const auto snapshot = mesh_job_->snapshot();
  auto message = "Mesh — " + (snapshot.stage.empty() ? std::string("starting") : snapshot.stage) + " (" +
                 percent(snapshot.fraction) + ")";
  const bool changed = message != progress_.message || snapshot.finished;
  if (!snapshot.finished) {
    // A requested stop keeps its own message until the job ends.
    if (progress_.message.rfind("Stopping", 0) != 0) progress_.message = std::move(message);
    progress_.fraction = snapshot.fraction;
    return changed;
  }

  mesh_job_.reset();
  if (snapshot.stopped) {
    finish_mesh("Stopped — nothing changed");
    return true;
  }
  if (!snapshot.error.empty()) {
    finish_mesh("Mesh failed — " + snapshot.error);
    return true;
  }
  mesh_file_ = snapshot.file;
  mesh_points_ = snapshot.points;
  mesh_triangles_ = snapshot.triangles;
  mesh_seconds_ = snapshot.seconds;
  progress_.fraction = 1;
  progress_.message = "Mesh — loading " + counted(mesh_triangles_, "triangle", "triangles");
  return true;
}

std::optional<std::filesystem::path> SplatPointCommands::mesh_file() const {
  if (mesh_job_ || mesh_file_.empty()) return std::nullopt;
  return mesh_file_;
}

void SplatPointCommands::fail_mesh(const std::string& message) {
  if (mesh_job_ || mesh_file_.empty()) return;
  finish_mesh("Mesh failed — " + message);
}

ActionResult SplatPointCommands::place_mesh(ImageIntent reference, std::shared_ptr<const ImagePixels> pixels) {
  if (mesh_job_ || mesh_file_.empty()) return {false, "No mesh is waiting to be placed"};
  // An open edit ends first: the mesh keeps waiting and the caller tries again.
  if (editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit first"};
  const auto finish = [&](std::string message) {
    finish_mesh(message);
    return ActionResult{false, std::move(message)};
  };
  if (!mesh_inputs_kept()) return finish(kDiscarded);
  if (!reference.gltf || !reference.gltf_source) return finish("Mesh failed — the written mesh could not be read");

  const auto& document = editor_.session_.document;
  const auto owner = progress_.owner;
  const auto* board = document.owning_artboard(owner);
  const auto cloud_world = spatial_world(document, owner);
  const auto* cloud = document.raster.find_image(owner);
  if (!board || !cloud_world || !cloud) return finish("Mesh failed — the Gaussian Splat has no placement on an artboard");
  const auto board_id = board->id;
  const auto cloud_transform = cloud->transform;
  const auto cloud_parent = document.parent_of(owner);
  reference.name = "Mesh";
  reference.relative_path = true;
  if (pixels) editor_.images.publish_image(image_content_key(reference), std::move(pixels));

  // Place's creation path on a staged copy: a glTF reference at the top of the artboard, which
  // joins that artboard's 3D Layer. Nothing reaches history here.
  Editor staged(document);
  staged.session_.active_artboard_id = board_id;
  staged.session_.selection = {};
  const auto created_node = staged.creation.create_node(NodeKind::image, CreationMode::normal, ConstraintKind::hinge, &reference);
  if (!created_node.ok || !staged.session_.selection.primary) {
    return finish("Mesh failed — " + (created_node.message.empty() ? std::string("the mesh could not be created") : created_node.message));
  }
  const auto created = *staged.session_.selection.primary;
  auto& candidate = staged.session_.document;
  std::string hierarchy_error;
  if (!reconcile_gltf_hierarchy(candidate, created, hierarchy_error)) return finish("Mesh failed — " + hierarchy_error);

  // The mesh is written in the splat object's own space: it takes that object's placement.
  const auto parent = candidate.parent_of(created);
  const bool nested = parent && !candidate.find_artboard(*parent);
  if (nested && !document.find_group(*parent)) {
    // A 3D Layer made for this object took over Place's fitted placement: it starts unplaced instead.
    auto* layer = candidate.mutable_transform(*parent);
    if (!layer) return finish("Mesh failed — the new 3D Layer could not be placed");
    *layer = TransformIntent{};
  }
  std::optional<TransformIntent> transform;
  if (parent == cloud_parent) {
    // Beside the splat object: the very same channels, whatever they are.
    transform = cloud_transform;
  } else {
    SpatialMatrix parent_world;
    if (nested) {
      const auto placed = spatial_world(candidate, *parent);
      if (!placed) return finish("Mesh failed — the artboard's 3D Layer has no usable placement");
      parent_world = *placed;
    }
    const auto from_parent = inverse(parent_world);
    if (from_parent) transform = spatial_similarity_transform(compose(*from_parent, *cloud_world));
  }
  const auto* image = candidate.raster.find_image(created);
  if (!transform || !image) {
    return finish("Mesh failed — the Gaussian Splat is sheared or unevenly scaled inside another group, so the mesh "
                  "cannot be aligned with it; the file stays in the Bakes folder and can be placed by hand");
  }
  auto aligned = *image;
  aligned.transform = *transform;
  aligned.transform.spatial.enabled = true;
  if (!candidate.raster.replace_image(created, std::move(aligned))) return finish("Mesh failed — the mesh could not be aligned");

  // The splat object stays selected, with its point selection: the next part is one marquee away.
  const auto accepted = editor_.structural_action("Mesh Points", [&] {
    editor_.session_.document = std::move(candidate);
    return true;
  });
  if (!accepted.ok) return finish("Mesh failed — " + accepted.message);

  const auto points = mesh_points_;
  const auto triangles = mesh_triangles_;
  const auto seconds = mesh_seconds_;
  std::string text = "Mesh — " + counted(triangles, "triangle", "triangles") + " from " + counted(points, "point", "points") +
                     " as the glTF reference “Mesh” · " + seconds_text(seconds);
  finish_mesh(text);
  return {true, std::move(text)};
}

}  // namespace vecto::core
