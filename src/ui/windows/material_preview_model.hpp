#pragma once
// glTF and GLB models in the 3D Preview panel's Mesh choice (docs/features/procedural-materials.md,
// section 10, MAT-007b): a glTF object of the document or a file. The panel shows the model with
// the selected Material on every primitive, centred and scaled into the unit cube of the built-in
// meshes. Loading and fitting run on a worker thread; the UI thread only takes finished models.
// View state only: nothing here is authored or saved. No renderer or Qt types.

#include "vecto/core/gltf_source.hpp"
#include "vecto/core/surface_material.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace vecto::core {
class Document;
}

namespace vecto::ui::windows {

// A model ready to show: its default scene under one root node that centres it and scales its
// longest side to 2, with one plain material and no cameras, lights, images, animations or splats.
struct MaterialPreviewModel final {
  std::shared_ptr<const core::GltfSource> source;
  // Every shown primitive has texture coordinates, so the Material's textures map onto it.
  bool has_uvs{};
};

// Fits `original` as above. Throws when its default scene has no mesh to show.
[[nodiscard]] MaterialPreviewModel fit_material_preview_model(const core::GltfSource& original);

// `surface` on every primitive of every mesh node of `source`, indexed [node][primitive] as
// GltfFrame::surface_materials is.
[[nodiscard]] std::vector<std::vector<core::ResolvedSurfaceMaterial>> material_preview_surfaces(
    const core::GltfSource& source, const core::ResolvedSurfaceMaterial& surface);

// A glTF object of the document, by its name.
struct MaterialPreviewDocumentModel final {
  core::Uuid object;
  std::string name;
  friend bool operator==(const MaterialPreviewDocumentModel&, const MaterialPreviewDocumentModel&) = default;
};

// The document's glTF objects, in document order.
[[nodiscard]] std::vector<MaterialPreviewDocumentModel> material_preview_document_models(const core::Document&);

// The model of the Mesh choice: the chosen document object's or file's, loaded and fitted on a
// worker thread. The newest choice wins; a file model is kept while another mesh is shown.
class MaterialPreviewModels final {
 public:
  MaterialPreviewModels() = default;
  ~MaterialPreviewModels();
  MaterialPreviewModels(const MaterialPreviewModels&) = delete;
  MaterialPreviewModels& operator=(const MaterialPreviewModels&) = delete;

  // Fits `object`'s loaded source, unless it is already fitted. False while the object has no
  // loaded source (or is no glTF object).
  bool show_object(const core::Document& document, const core::Uuid& object);
  // Loads and fits `file` with the glTF import path.
  void show_file(std::filesystem::path file);
  // UI thread: takes a finished fit. True when the object or file model changed.
  bool collect();

  [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_.file; }
  // The fitted model of the current object or file choice; null while it loads or failed.
  [[nodiscard]] const MaterialPreviewModel* object_model() const noexcept;
  [[nodiscard]] const MaterialPreviewModel* file_model() const noexcept;
  [[nodiscard]] bool object_loading() const noexcept { return object_.loading; }
  [[nodiscard]] bool file_loading() const noexcept { return file_.loading; }
  [[nodiscard]] const std::string& object_error() const noexcept { return object_.error; }
  [[nodiscard]] const std::string& file_error() const noexcept { return file_.error; }

 private:
  struct Slot final {
    std::uint64_t serial{};
    core::Uuid object;
    std::weak_ptr<const core::GltfSource> original;  // the object's source this model came from
    std::filesystem::path file;
    std::optional<MaterialPreviewModel> model;
    std::string error;
    bool loading{};
  };
  struct Result final {
    bool file{};
    std::uint64_t serial{};
    std::optional<MaterialPreviewModel> model;
    std::string error;
  };
  void start(bool file, std::shared_ptr<const core::GltfSource> original, std::filesystem::path path);

  Slot object_, file_;
  std::uint64_t serial_{};
  std::mutex mutex_;
  std::vector<Result> finished_;  // guarded by mutex_
  // One worker per slot: a newer choice stops and replaces the running one.
  std::jthread object_worker_, file_worker_;
};

}  // namespace vecto::ui::windows
