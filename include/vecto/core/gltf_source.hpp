#pragma once
#include "vecto/core/resource_budget.hpp"
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>
namespace vecto::core {
// Right-handed, Y-up metres; matrices are row-major column-vector transforms,
// matching SpatialMatrix. Renderer adapters transpose explicitly when required.
using GltfMatrix=std::array<double,16>;
inline constexpr GltfMatrix kGltfIdentity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
struct GltfVertex final {
  std::array<float,3> position{},normal{};
  std::array<float,4> tangent{1,0,0,1},color{1,1,1,1};
  std::array<std::array<float,2>,2> uv{};
  std::array<std::uint16_t,4> joints{};
  std::array<float,4> weights{1,0,0,0};
};
struct GltfMorph final { std::vector<std::array<float,3>> position,normal,tangent; };
struct GltfBounds final { std::array<double,3> minimum{},maximum{}; bool valid{}; };
struct GltfPrimitive final {
  bool generated_normals{},has_tangents{},has_skin_attributes{};
  unsigned uv_sets{};
  GltfBounds bounds;
  std::vector<GltfBounds> joint_bounds;
  std::vector<std::array<double,3>> morph_extent;
  std::vector<GltfVertex> vertices;
  std::vector<std::uint32_t> indices;
  std::vector<GltfMorph> morphs;
  std::optional<std::size_t> material;
};
struct GltfMesh final {
  std::string name;
  std::vector<GltfPrimitive> primitives;
  std::vector<double> weights;
};
struct ImageOriginal;
struct GltfTextureBinding final {
  // Evaluated document image resource; retained immutable bytes, never serialized here.
  std::shared_ptr<const ImageOriginal> image;
  std::string image_revision;
  std::string artboard; // Evaluated artwork cache identity; renderer capture owns pixels.
  Uuid artwork_group{};
  Rect artwork_bounds{};
  std::vector<Uuid> artwork_members{};
  // A Material object's channel (material_object_surface.hpp): the evaluated capture of
  // `material_object` showing `material_channel` (and, packed, `material_secondary_channel`),
  // keyed by `artboard` in EvaluatedScene::material_channels. Empty otherwise.
  Uuid material_object{};
  std::string material_channel{}, material_secondary_channel{};
  bool flip_green{};  // A DirectX normal channel: its green is flipped to the glTF convention.
  unsigned image_input_space{}, image_alpha{};
  unsigned channel{}, secondary_channel{1};
  std::optional<std::size_t> texture;
  unsigned uv{};
  std::array<double,2> offset{},scale{1,1};
  double rotation{},strength{1};
  int wrap_u{-1},wrap_v{-1}; // -1: imported sampler; 0 repeat, 1 clamp, 2 mirror
  // Adapter-only evaluated matrix; never authored or serialized. Preserves shear.
  std::optional<std::array<float,6>> evaluated_transform;
  bool derive_tangent{}; // evaluated normal UV differs from imported tangent basis
  friend bool operator==(const GltfTextureBinding&,const GltfTextureBinding&)=default;
};
enum class GltfAlpha { opaque,mask,blend };
struct GltfMaterial final {
  std::string name;
  std::array<float,4> base_color{1,1,1,1};
  std::array<float,3> emissive{};
  float metallic{1},roughness{1},alpha_cutoff{.5f};
  bool double_sided{},unlit{};
  GltfAlpha alpha{};
  GltfTextureBinding base_map,normal_map,emissive_map,occlusion_map;
  GltfTextureBinding metal_rough_map = [] {GltfTextureBinding b;b.channel=2;return b;}();
  // Advanced surface: the same meaning and ranges as SolidMaterialIntent (solid_intent.hpp).
  // Coat, Transmission and Subsurface 0..1, IOR 1..3. The subsurface radius is a document
  // length; the base color tints the scattering. The defaults add no layer.
  float coat{}, transmission{}, ior{1.5f};
  float subsurface_weight{}, subsurface_radius{10.f};
  friend bool operator==(const GltfMaterial&,const GltfMaterial&)=default;
};
struct GltfImage final { std::string name,mime; std::vector<std::uint8_t> encoded; };
struct GltfTexture final {
  std::size_t image{};
  int min_filter{9987},mag_filter{9729},wrap_s{10497},wrap_t{10497};
};
struct GltfCamera final {
  std::string name;
  bool orthographic{};
  double yfov{},aspect{},xmag{},ymag{},near_plane{},far_plane{}; // far=0 means infinite perspective.
};
struct GltfLight final {
  enum class Kind { directional,point,spot } kind{};
  std::array<float,3> color{1,1,1};
  double intensity{1},range{},inner_angle{},outer_angle{};
};
struct GltfNode final {
  std::string name;
  std::optional<std::size_t> parent,mesh,skin,camera,light;
  std::array<double,3> translation{},scale{1,1,1};
  std::array<double,4> rotation{0,0,0,1};
  std::optional<GltfMatrix> matrix;
  std::vector<double> weights;
};
struct GltfSkin final { std::vector<std::size_t> joints; std::vector<GltfMatrix> inverse_bind; };
struct GltfChannel final {
  enum class Path { translation,rotation,scale,weights } path{};
  enum class Interpolation { step,linear,cubic } interpolation{};
  std::size_t node{},components{};
  std::vector<double> times,values; // Cubic: in-tangent, value, out-tangent per key.
};
struct GltfClip final { std::string name; double start{},end{}; std::vector<GltfChannel> channels; };
struct GltfScene final { std::string name; std::vector<std::size_t> roots; };
// A KHR_gaussian_splatting primitive (gaussian-splats.md section 11, GS-002). Not part of
// GltfMesh::primitives and never read here: the reference hierarchy places a Gaussian
// Splat object for it under each node using the mesh, which streams its own data.
struct GltfSplatPrimitive final {
  std::size_t mesh{},primitive{}; // The file's indices.
  std::size_t count{};
  friend bool operator==(const GltfSplatPrimitive&,const GltfSplatPrimitive&)=default;
};
// Immutable revision shared by history and render jobs. No parser/renderer objects.
struct GltfSource final {
  ResourceBudget::Lease reservation;
  std::string fingerprint;
  std::vector<std::string> dependencies,warnings;
  std::vector<GltfMesh> meshes;
  std::vector<GltfNode> nodes;
  std::vector<GltfSkin> skins;
  std::vector<GltfMaterial> materials;
  std::vector<GltfImage> images;
  std::vector<GltfTexture> textures;
  std::vector<GltfCamera> cameras;
  std::vector<GltfLight> lights;
  std::vector<GltfClip> clips;
  std::vector<GltfScene> scenes;
  std::vector<GltfSplatPrimitive> splats;
  std::size_t default_scene{},triangles{},vertices{};
};
struct GltfImportLimits final {
  std::size_t file_bytes{128ULL<<20},source_bytes{512ULL<<20},vertices{1000000},triangles{1000000};
  std::size_t nodes{10000},joints{256},morphs{8},images{128},animation_values{16000000};
};
class GltfImportCancelled final : public std::runtime_error {
 public: GltfImportCancelled():std::runtime_error("glTF import cancelled") {}
};
[[nodiscard]] std::shared_ptr<const GltfSource> load_gltf_source(const std::filesystem::path&,
    const ResourceBudget&,std::stop_token={},GltfImportLimits={});
struct GltfPose final {
  std::vector<GltfMatrix> world;
  std::vector<std::vector<double>> weights;
};
[[nodiscard]] GltfPose sample_gltf_pose(const GltfSource&,std::optional<std::size_t> clip,double seconds);
// Skin palettes map mesh-local vertices into mesh-local evaluated space.
[[nodiscard]] std::vector<GltfMatrix> gltf_skin_palette(const GltfSource&,const GltfPose&,std::size_t node);
// OpenGL clip convention; explicit source aspect fits without cropping.
[[nodiscard]] GltfMatrix gltf_camera_projection(const GltfCamera&,double output_aspect);
// Conservative mesh-local bounds including sampled skin and signed morph weights.
[[nodiscard]] GltfBounds gltf_node_bounds(const GltfSource&,const GltfPose&,std::size_t node);
} // namespace vecto::core
