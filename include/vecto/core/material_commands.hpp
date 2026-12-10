#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/surface_material.hpp"
#include <functional>
#include <optional>
namespace vecto::core {
class Document;
class EditorCore;
struct ImageIntent;
// One file for MaterialCommands::add_image_textures: an existing Material texture image, or a
// prepared file to store.
struct MaterialTextureFile final {
  Uuid existing;
  std::optional<ImageIntent> prepared;
};
class MaterialCommands final {
 public:
  explicit MaterialCommands(EditorCore& editor):editor_(editor) {}
  ActionResult create(std::string name, Uuid* created=nullptr);
  ActionResult duplicate(const Uuid&, Uuid* created=nullptr);
  ActionResult rename(const Uuid&, std::string);
  ActionResult erase(const std::vector<Uuid>&);
  ActionResult delete_unused();
  ActionResult reset_imported(const std::vector<Uuid>&);
  // `material` is a document Material, or a 2D Material object, which first becomes a document
  // Material reading its channels (shader-graph.md 4.7). Empty makes empty tags.
  ActionResult assign(const std::vector<Uuid>& owners, const Uuid& material={}, std::optional<SurfaceSlot> slot={}, Uuid* created=nullptr);
  ActionResult relink(const std::vector<Uuid>& tags, const Uuid& material);
  // A Material graph texture node's source (shader-graph.md 5.5, 12): a group takes its
  // evaluated bounds; a prepared image becomes a hidden document Image first.
  ActionResult set_graph_texture(const Uuid& material, const Uuid& node, GraphTextureSource,
                                 const ImageIntent* prepared=nullptr);
  ActionResult refresh_graph_texture_bounds(const Uuid& material, const Uuid& node);
  // Calculate on Image Texture nodes (texture_sequence.hpp): Frame Start and Frame End become
  // the first and last numbers of the file series each node's image belongs to, as its folder
  // holds them now. Frame Rate is left as it is. One undo step for every node.
  ActionResult calculate_texture_frames(const Uuid& material, const std::vector<Uuid>& nodes);
  // Reads a texture file as a Material texture image (the caller's image preparation).
  using TexturePreparer = std::function<ImageIntent(const std::string& path, bool embedded)>;
  // Reload on Image Texture nodes: each distinct image the nodes read is read from its file
  // again through `prepare` (an embedded image from the file it came from), and cached frames
  // of its numbered series are dropped. One undo step; unchanged files change nothing.
  ActionResult reload_graph_textures(const Uuid& material, const std::vector<Uuid>& nodes,
                                     const TexturePreparer& prepare);
  // Image files dropped on a Material graph (shader-graph.md 5.5): each becomes a new Image
  // Texture node, stacked down from `position`, reading a Material texture image (not a layer):
  // an existing one the caller found for the file, or one made from the prepared file (reusing
  // an image with the same content). One undo step; `created` receives the nodes in order.
  ActionResult add_image_textures(const Uuid& material, const std::vector<MaterialTextureFile>& files, Point position,
                                  std::vector<Uuid>* created=nullptr);
  // A Surface tab row's texture button (shader-graph.md 10.2): `input` is a Surface Output
  // property id (or kShaderNormalSocket). An input already driven by a texture node of the
  // right kind (through a Normal Map for Normal) takes the new source; otherwise an Image or
  // Canvas Texture node (and a Normal Map for Normal) is added and wired. A source of kind none
  // disconnects the input. One undo step for every Material; `created` receives the texture
  // node of each Material in order.
  ActionResult set_surface_texture(const std::vector<Uuid>& materials, std::string_view input, GraphTextureSource,
                                   const ImageIntent* prepared=nullptr, std::vector<Uuid>* created=nullptr);
  ActionResult set_surface(const std::vector<Uuid>& tags, std::optional<SurfaceSlot>);
  ActionResult make_unique(const Uuid& tag, Uuid* created=nullptr);
  // Output Size of Material objects (procedural-materials.md, MAT-013): one undo step for all
  // of `materials`; not animated.
  ActionResult set_output_size(const std::vector<Uuid>& materials, std::uint32_t size);
  // Preview Size of Material objects (MAT-013): the largest texture the canvas, the 3D
  // Preview and material tags draw them at (0: the full Output Size). One undo step for all
  // of `materials`; not animated.
  ActionResult set_preview_size(const std::vector<Uuid>& materials, std::uint32_t size);
  ActionResult restore_imported(const Uuid& reference);
  ActionResult select_users(const std::vector<Uuid>&);
  void inspect_materials(std::vector<Uuid>);
  const std::vector<Uuid>& inspected_materials() const noexcept;
  const Uuid& selected_material() const noexcept {return selected_;}
  std::uint64_t selection_generation() const noexcept {return selection_generation_;}
 private:
  ActionResult change(std::string, const std::function<ActionResult(Document&)>&);
  void select(const Uuid&);
  EditorCore& editor_;
  Uuid selected_;
  std::vector<Uuid> inspected_; // Transient Attributes selection, never document intent.
  std::uint64_t selection_generation_{};
};
}
