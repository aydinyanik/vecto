#pragma once
#include "vecto/core/gltf_source.hpp"
#include <cgltf.h>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
namespace vecto::core::gltf_detail {
void require(bool,std::string_view);
// Byte ranges of one file that only splat attributes read: the reference import leaves
// them unread (zero) and unhashed; each splat object streams and hashes its own data.
struct SkippedRanges final {
  std::filesystem::path file; // lexically normal
  std::vector<std::pair<std::uint64_t,std::uint64_t>> ranges; // offset, size; sorted
};
// A file read with skipped ranges: freed by release_file, not the parser allocator.
struct SparseFile final { void* data{}; ResourceBudget::Lease lease; };
struct ImportContext final {
  const ResourceBudget& budget;
  std::stop_token stop;
  GltfImportLimits limits;
  GltfSource& source;
  std::filesystem::path directory;
  std::string digests;
  std::size_t charged{},parser_bytes{};
  cgltf_options options{};
  std::vector<SkippedRanges> skipped;
  std::vector<SparseFile> sparse_files;
  ImportContext(const ResourceBudget&,std::stop_token,GltfImportLimits,GltfSource&,std::filesystem::path);
  void check() const;
  void charge(std::size_t);
  std::string name(const char*);
  template<class T> void resize(std::vector<T>& v,std::size_t count) {
    require(count<=limits.source_bytes/sizeof(T),"glTF array exceeds source budget");
    charge(count*sizeof(T)); v.resize(count);
  }
  std::vector<std::uint8_t> image_bytes(const cgltf_image&);
};
void validate_buffers(ImportContext&,const cgltf_data&);
void extract_meshes(ImportContext&,const cgltf_data&);
void extract_materials(ImportContext&,const cgltf_data&);
void extract_structure(ImportContext&,const cgltf_data&);
void extract_animation(ImportContext&,const cgltf_data&);
void uints(const cgltf_accessor*,std::size_t,cgltf_uint*,std::size_t);
std::size_t index_value(const cgltf_accessor*,std::size_t);
void floats(const cgltf_accessor*,std::size_t,float*,std::size_t);
GltfMatrix matrix(const float*);
// glTF JSON text and, for GLB, where the binary chunk starts in the file.
struct GltfJson final {
  std::vector<std::uint8_t> json;
  std::optional<std::uint64_t> bin_offset;
  std::uint64_t bin_size{};
};
[[nodiscard]] GltfJson read_gltf_json(const std::filesystem::path&);
[[nodiscard]] bool is_splat_primitive(const cgltf_primitive&);
[[nodiscard]] std::vector<SkippedRanges> splat_buffer_ranges(const std::filesystem::path&);
}
