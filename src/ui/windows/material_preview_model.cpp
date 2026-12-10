#include "material_preview_model.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/resource_budget.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::ui::windows {

namespace {

// Shared by the panel's file loads; a document object's source is already charged.
const core::ResourceBudget& file_budget() {
  static const core::ResourceBudget budget{512ULL << 20};
  return budget;
}

bool in_scene(const core::GltfSource& source, const std::vector<std::size_t>& roots, std::size_t node) {
  while (source.nodes[node].parent) node = *source.nodes[node].parent;
  return std::ranges::find(roots, node) != roots.end();
}

// Grows `out` by the eight corners of `local` placed by the row-major `world`.
void include_corners(core::GltfBounds& out, const core::GltfBounds& local, const core::GltfMatrix& world) {
  if (!local.valid) return;
  for (unsigned corner = 0; corner < 8; ++corner) {
    std::array<double, 3> point{};
    for (unsigned axis = 0; axis < 3; ++axis)
      point[axis] = (corner & (1U << axis)) ? local.maximum[axis] : local.minimum[axis];
    std::array<double, 3> mapped{};
    for (unsigned axis = 0; axis < 3; ++axis)
      mapped[axis] = world[axis * 4] * point[0] + world[axis * 4 + 1] * point[1] + world[axis * 4 + 2] * point[2] +
                     world[axis * 4 + 3];
    if (!out.valid) {
      out.minimum = out.maximum = mapped;
      out.valid = true;
      continue;
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
      out.minimum[axis] = std::min(out.minimum[axis], mapped[axis]);
      out.maximum[axis] = std::max(out.maximum[axis], mapped[axis]);
    }
  }
}

}  // namespace

MaterialPreviewModel fit_material_preview_model(const core::GltfSource& original) {
  if (original.scenes.empty()) throw std::runtime_error("This model has no scene to show.");
  const auto& roots = original.scenes.at(std::min(original.default_scene, original.scenes.size() - 1)).roots;
  auto fitted = std::make_shared<core::GltfSource>();
  fitted->fingerprint = "material-preview-model:" + original.fingerprint;
  fitted->meshes = original.meshes;
  fitted->nodes = original.nodes;
  fitted->skins = original.skins;
  fitted->triangles = original.triangles;
  fitted->vertices = original.vertices;
  // The Material replaces every material; the source's own lights and cameras stay out.
  fitted->materials.emplace_back();
  for (auto& mesh : fitted->meshes)
    for (auto& primitive : mesh.primitives) primitive.material = 0;
  for (auto& node : fitted->nodes) node.camera = node.light = std::nullopt;

  // The base pose's bounds of the default scene's meshes.
  const auto pose = core::sample_gltf_pose(original, std::nullopt, 0);
  core::GltfBounds bounds;
  bool has_uvs = true;
  for (std::size_t node = 0; node < original.nodes.size(); ++node) {
    const auto& mesh = original.nodes[node].mesh;
    if (!mesh || !in_scene(original, roots, node)) continue;
    include_corners(bounds, core::gltf_node_bounds(original, pose, node), pose.world[node]);
    for (const auto& primitive : original.meshes[*mesh].primitives) has_uvs = has_uvs && (primitive.uv_sets & 1U);
  }
  if (!bounds.valid) throw std::runtime_error("This model has no mesh to show.");

  // One new root centres the scene and scales its longest side to the built-in meshes' 2.
  double extent = 0;
  std::array<double, 3> centre{};
  for (unsigned axis = 0; axis < 3; ++axis) {
    extent = std::max(extent, bounds.maximum[axis] - bounds.minimum[axis]);
    centre[axis] = (bounds.minimum[axis] + bounds.maximum[axis]) / 2;
  }
  const double scale = extent > 1e-12 ? 2 / extent : 1;
  core::GltfNode root;
  root.name = "3D Preview fit";
  root.scale = {scale, scale, scale};
  for (unsigned axis = 0; axis < 3; ++axis) root.translation[axis] = -centre[axis] * scale;
  const auto root_index = fitted->nodes.size();
  for (const auto child : roots) fitted->nodes[child].parent = root_index;
  fitted->nodes.push_back(std::move(root));
  fitted->scenes.push_back({"3D Preview", {root_index}});
  fitted->default_scene = 0;
  return {std::move(fitted), has_uvs};
}

std::vector<std::vector<core::ResolvedSurfaceMaterial>> material_preview_surfaces(
    const core::GltfSource& source, const core::ResolvedSurfaceMaterial& surface) {
  std::vector<std::vector<core::ResolvedSurfaceMaterial>> out(source.nodes.size());
  for (std::size_t node = 0; node < source.nodes.size(); ++node)
    if (const auto& mesh = source.nodes[node].mesh)
      out[node].assign(source.meshes.at(*mesh).primitives.size(), surface);
  return out;
}

std::vector<MaterialPreviewDocumentModel> material_preview_document_models(const core::Document& document) {
  std::vector<MaterialPreviewDocumentModel> out;
  for (const auto& image : document.raster.images())
    if (image.gltf) out.push_back({image.id, image.name});
  return out;
}

MaterialPreviewModels::~MaterialPreviewModels() = default;

bool MaterialPreviewModels::show_object(const core::Document& document, const core::Uuid& object) {
  const auto* image = document.raster.find_image(object);
  if (!image || !image->gltf || !image->gltf_source) return false;
  // The same object with the same accepted source: its model is fitted or on its way.
  if (object_.object == object && object_.original.lock() == image->gltf_source) return true;
  object_ = {};
  object_.object = object;
  object_.original = image->gltf_source;
  start(false, image->gltf_source, {});
  return true;
}

void MaterialPreviewModels::show_file(std::filesystem::path file) {
  file_ = {};
  file_.file = file;
  start(true, nullptr, std::move(file));
}

void MaterialPreviewModels::start(bool file, std::shared_ptr<const core::GltfSource> original,
                                  std::filesystem::path path) {
  auto& slot = file ? file_ : object_;
  slot.serial = ++serial_;
  slot.loading = true;
  const auto serial = slot.serial;
  // Assigning stops and joins the previous worker of this slot first.
  (file ? file_worker_ : object_worker_) = std::jthread(
      [this, file, serial, original = std::move(original), path = std::move(path)](std::stop_token stop) {
        Result result{file, serial, std::nullopt, {}};
        try {
          const auto source = original ? original : core::load_gltf_source(path, file_budget(), stop);
          if (stop.stop_requested()) return;
          result.model = fit_material_preview_model(*source);
        } catch (const core::GltfImportCancelled&) {
          return;
        } catch (const std::exception& error) {
          result.error = error.what();
        }
        const std::scoped_lock lock(mutex_);
        finished_.push_back(std::move(result));
      });
}

bool MaterialPreviewModels::collect() {
  std::vector<Result> finished;
  {
    const std::scoped_lock lock(mutex_);
    finished.swap(finished_);
  }
  bool changed = false;
  for (auto& result : finished) {
    auto& slot = result.file ? file_ : object_;
    if (result.serial != slot.serial) continue;  // a newer choice replaced it
    slot.model = std::move(result.model);
    slot.error = std::move(result.error);
    slot.loading = false;
    changed = true;
  }
  return changed;
}

const MaterialPreviewModel* MaterialPreviewModels::object_model() const noexcept {
  return object_.model ? &*object_.model : nullptr;
}

const MaterialPreviewModel* MaterialPreviewModels::file_model() const noexcept {
  return file_.model ? &*file_.model : nullptr;
}

}  // namespace vecto::ui::windows
