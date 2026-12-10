#pragma once
#include "vecto/core/surface_material.hpp"
#include "vecto/core/shader_camera.hpp"
#include <filesystem>
#include <memory>
#include "vecto/image_io/texture_pixels.hpp"
namespace filament { class Engine; class MaterialInstance; class Texture; }
namespace vecto::renderer::gltf {
// Caller admits all decoded/GPU texture storage before construction. Engine-thread only.
class Materials final {
 public:
  using TextureLoader=std::function<image_io::TexturePixels(std::size_t,bool)>;
  // Returns an owned texture (Materials destroys it), or nullptr to use TextureLoader.
  using TextureProvider=std::function<filament::Texture*(std::size_t,bool)>;
  using FieldProvider=std::function<filament::Texture*(const std::shared_ptr<const core::MaterialFieldMap>&)>;
  void field_provider(FieldProvider);
  // A live artwork texture for the `artboard` texture bindings: a Material channel capture
  // rasterized on the canvas device (procedural-materials.md 9 and 10). `identity` names its
  // current image; `import` returns an owned texture of it for a color (true) or data slot.
  struct LiveArtwork final {
    std::string artboard, identity;
    unsigned width{}, height{};
    std::function<filament::Texture*(bool color)> import;
  };
  // Replaces the live artwork; a binding without one keeps its factors. Rebind afterwards.
  void live_artwork(std::vector<LiveArtwork>);
  Materials(filament::Engine&,const core::GltfSource&,const std::filesystem::path& packages,TextureLoader = {},TextureProvider = {});
  ~Materials();
  // Layer snapshots replace callbacks and scene-index-to-resource keys together.
  void texture_callbacks(TextureLoader,TextureProvider);
  void texture_keys(std::vector<std::string>);
  // Rebind all live renderables between these calls. Keep one inactive update
  // for alternating display modes; retire older instances before their textures.
  void begin_update();
  void end_update();
  std::size_t instance_count() const;
  std::size_t texture_count() const;
  std::size_t field_texture_bytes() const;
  // A Material (shader-graph.md 7.3): its program through the six interpreter packages, the
  // tag's Field mapping included; a Material whose outputs fold to constants (no program)
  // takes the fixed packages with its constants and no maps.
  // `diced`: the instance draws a diced mesh (dicing_mesh.hpp), whose vertex stage runs the
  // program's displacement segment; base meshes take a constant Displacement's offset only.
  filament::MaterialInstance* get(const core::ResolvedSurfaceMaterial&,const std::string& identity,bool unlit=false,bool maps=true,bool premultiplied=false,bool diced=false);
  // A renderer-owned descriptor on the fixed packages, its maps from this table's source
  // (layer solids that are not Materials: canvas artwork, solid textures). GPU artwork inputs
  // already carry associated color; others are straight.
  filament::MaterialInstance* get(const core::GltfMaterial& fixed,const std::string& identity,bool unlit=false,bool maps=true,bool premultiplied=false);
  // Texture Coordinate (shader-graph.md 5.3) on a Material graph instance (others ignore it):
  // Generated's scale and offset (solid::Material::program_generated), then the Object axes
  // (program_object: document pixels per mesh-local unit), and the 3D Layer's camera; null
  // keeps the view's own camera (cameraMode 0). get() resets them.
  static void coordinates(filament::MaterialInstance&,const float generated[9],const core::shader::ShaderCamera*);
  // Object Info Location and Clone Info (shader-graph.md 5.3) on a Material graph instance
  // (others ignore it): the object's origin in document pixels and its
  // solid::Material::program_clone rows. get() resets them.
  static void object(filament::MaterialInstance&,const float position[3],const float clone[24]);
  Materials(const Materials&)=delete;
  Materials& operator=(const Materials&)=delete;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
