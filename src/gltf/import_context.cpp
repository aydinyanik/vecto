#include "import_context.hpp"
#include "vecto/color/icc.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <fstream>
#include <limits>
#include <new>
#include <memory>
namespace vecto::core::gltf_detail {
void require(bool value,std::string_view message) { if (!value) throw std::runtime_error(std::string(message)); }
namespace {
struct alignas(std::max_align_t) Allocation final { ResourceBudget::Lease lease; ImportContext* context; std::size_t bytes; };
void* allocate(void* user,cgltf_size size) noexcept {
  auto& c=*static_cast<ImportContext*>(user);
  try {
    c.check();
    if (size>c.limits.source_bytes || c.parser_bytes>c.limits.source_bytes-size || size>std::numeric_limits<std::size_t>::max()-sizeof(Allocation)) return nullptr;
    auto lease=c.budget.reserve(size+sizeof(Allocation),"glTF parser");
    void* block=std::malloc(size+sizeof(Allocation)); if (!block) return nullptr;
    new(block) Allocation{std::move(lease),&c,size}; c.parser_bytes+=size;
    return static_cast<Allocation*>(block)+1;
  } catch (...) { return nullptr; }
}
void release(void*,void* pointer) noexcept {
  if (!pointer) return;
  auto* block=static_cast<Allocation*>(pointer)-1; block->context->parser_bytes-=block->bytes; block->~Allocation(); std::free(block);
}
// Reads a file leaving its splat-only ranges zero and unread. Untouched zero pages of the
// large allocation cost no memory; only the bytes read count against the budget.
void read_sparse(ImportContext& c,std::ifstream& input,const SkippedRanges& skip,std::size_t count,void*& buffer) {
  std::vector<std::pair<std::uint64_t,std::uint64_t>> keep;
  std::uint64_t at=0,kept=0;
  for (const auto& [offset,length]:skip.ranges) {
    if (offset>at) {keep.emplace_back(at,std::min<std::uint64_t>(offset,count)-at);}
    at=std::max<std::uint64_t>(at,std::min<std::uint64_t>(offset+length,count));
  }
  if (at<count) keep.emplace_back(at,count-at);
  for (const auto& [offset,length]:keep) kept+=length;
  require(kept<=c.limits.file_bytes,"glTF file exceeds import limit");
  require(kept<=c.limits.source_bytes && c.parser_bytes<=c.limits.source_bytes-kept,"glTF source exceeds import budget");
  auto lease=c.budget.reserve(kept,"glTF parser");
  struct FreeDeleter final {
    void operator()(void* pointer) const noexcept {
      std::free(pointer);
    }
  };
  std::unique_ptr<void, FreeDeleter> pending(std::calloc(count ? count : 1, 1));
  require(pending != nullptr, "Out of memory reading glTF resource");
  c.sparse_files.push_back({pending.get(), std::move(lease)});
  buffer = pending.release();
  for (const auto& [offset,length]:keep) {
    input.seekg(std::streamoff(offset));
    for (std::uint64_t done=0;done<length;) {
      c.check(); const auto n=std::size_t(std::min<std::uint64_t>(length-done,65536));
      input.read(static_cast<char*>(buffer)+offset+done,std::streamsize(n));
      require(bool(input),"Cannot read complete glTF resource"); done+=n;
    }
    c.digests+=color::icc::sha256_hex({static_cast<const std::uint8_t*>(buffer)+offset,std::size_t(length)});
  }
  for (const auto& [offset,length]:skip.ranges) c.digests+="skip:"+std::to_string(offset)+","+std::to_string(length)+";";
}
bool release_sparse(ImportContext& c,void* pointer) noexcept {
  const auto found=std::ranges::find(c.sparse_files,pointer,&SparseFile::data);
  if (found==c.sparse_files.end()) return false;
  std::free(pointer); c.sparse_files.erase(found); return true;
}
cgltf_result read_file(const cgltf_memory_options* mem,const cgltf_file_options* file,
                      const char* name,cgltf_size* size,void** data) noexcept {
  auto& c=*static_cast<ImportContext*>(file->user_data);
  void* buffer{};
  try {
    c.check(); std::string path(name);
    const auto colon=path.find(':');
    require(colon==std::string::npos || (colon==1 && path.size()>2 && (path[2]=='/' || path[2]=='\\')),
            "glTF network and URI file sources are unsupported");
    std::ifstream input(std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()),path.size())),std::ios::binary|std::ios::ate);
    if (!input) return cgltf_result_file_not_found;
    const auto end=input.tellg();
    require(end>=0,"Cannot read glTF resource");
    const auto actual=std::size_t(end);
    if (*size && *size>actual) return cgltf_result_io_error;
    const auto count=*size?*size:actual;
    const auto file_path=std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()),path.size())).lexically_normal();
    const auto skip=std::ranges::find(c.skipped,file_path,&SkippedRanges::file);
    // Splat-only ranges do not count: their objects stream them (read_sparse).
    require(skip!=c.skipped.end() || std::uintmax_t(end)<=c.limits.file_bytes,"glTF file exceeds import limit");
    if (skip!=c.skipped.end()) {
      read_sparse(c,input,*skip,count,buffer);
      c.charge(path.size()+sizeof(std::string)+65); c.source.dependencies.push_back(path);
      *size=count; *data=buffer; return cgltf_result_success;
    }
    buffer=mem->alloc_func(mem->user_data,count); if (!buffer) return cgltf_result_out_of_memory;
    input.seekg(0);
    for (std::size_t offset=0;offset<count;) {
      c.check(); const auto n=std::min<std::size_t>(count-offset,65536);
      input.read(static_cast<char*>(buffer)+offset,std::streamsize(n));
      require(bool(input),"Cannot read complete glTF resource"); offset+=n;
    }
    c.digests+=color::icc::sha256_hex({static_cast<const std::uint8_t*>(buffer),count});
    c.charge(path.size()+sizeof(std::string)+65); c.source.dependencies.push_back(path);
    *size=count; *data=buffer; return cgltf_result_success;
  } catch (...) {
    if (buffer && !release_sparse(c,buffer)) mem->free_func(mem->user_data,buffer);
    return cgltf_result_io_error;
  }
}
void release_file(const cgltf_memory_options* mem,const cgltf_file_options* file,void* pointer) {
  if (!release_sparse(*static_cast<ImportContext*>(file->user_data),pointer)) mem->free_func(mem->user_data,pointer);
}
}
ImportContext::ImportContext(const ResourceBudget& b,std::stop_token s,GltfImportLimits l,GltfSource& out,std::filesystem::path dir)
    :budget(b),stop(s),limits(l),source(out),directory(std::move(dir)) {
  source.reservation=budget.reserve(0,"glTF source");
  options.memory={allocate,release,this}; options.file={read_file,release_file,this};
}
void ImportContext::check() const { if (stop.stop_requested()) throw GltfImportCancelled(); }
void ImportContext::charge(std::size_t bytes) {
  check(); require(bytes<=limits.source_bytes && charged<=limits.source_bytes-bytes,"glTF source exceeds import budget");
  charged+=bytes; source.reservation.resize(charged,"glTF immutable source");
}
std::string ImportContext::name(const char* value) {
  if (!value) return {};
  const auto n=std::strlen(value); require(n<=4096,"glTF name exceeds limit"); charge(n+1); return value;
}
std::vector<std::uint8_t> ImportContext::image_bytes(const cgltf_image& image) {
  std::vector<std::uint8_t> result;
  if (image.buffer_view) {
    const auto& view=*image.buffer_view; resize(result,view.size);
    require(view.buffer && view.buffer->data,"Missing glTF image buffer");
    std::copy_n(static_cast<const std::uint8_t*>(view.buffer->data)+view.offset,view.size,result.begin());
  } else {
    require(image.uri,"Missing glTF image source"); const std::string_view uri=image.uri;
    void* decoded{}; std::size_t bytes{};
    if (uri.starts_with("data:")) {
      const auto marker=uri.find(";base64,"); require(marker!=std::string::npos,"Only base64 glTF data images supported");
      const auto encoded=uri.substr(marker+8); require(encoded.size()%4==0,"Invalid glTF image base64");
      bytes=encoded.size()/4*3;
      if (!encoded.empty() && encoded.back()=='=') --bytes;
      if (encoded.size()>1 && encoded[encoded.size()-2]=='=') --bytes;
      require(cgltf_load_buffer_base64(&options,bytes,encoded.data(),&decoded)==cgltf_result_success,"Cannot decode glTF image");
    } else {
      require(uri.find(':')==std::string::npos,"Network glTF images are unsupported");
      require(uri.size()<=4096,"glTF image path exceeds limit"); std::string decoded_uri(uri); decoded_uri.resize(cgltf_decode_uri(decoded_uri.data()));
      const auto file=(directory/std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(decoded_uri.data()),decoded_uri.size()))).u8string();
      require(read_file(&options.memory,&options.file,reinterpret_cast<const char*>(file.c_str()),&bytes,&decoded)==cgltf_result_success,
              "Cannot read local glTF image");
    }
    std::unique_ptr<void,void(*)(void*)> guard(decoded,[](void* p){release(nullptr,p);});
    resize(result,bytes); std::copy_n(static_cast<const std::uint8_t*>(decoded),bytes,result.begin());
  }
  require(!result.empty(),"Empty glTF image"); return result;
}
namespace {
cgltf_accessor resolve(const cgltf_accessor* a,std::size_t& index) {
  require(a && index<a->count,"glTF accessor index out of range");
  auto value=*a; value.is_sparse=false;
  if (!a->is_sparse) return value;
  const auto& sparse=a->sparse;
  cgltf_accessor indices{}; indices.buffer_view=sparse.indices_buffer_view;
  indices.offset=sparse.indices_byte_offset; indices.count=sparse.count;
  indices.component_type=sparse.indices_component_type; indices.type=cgltf_type_scalar;
  indices.stride=cgltf_component_size(indices.component_type);
  std::size_t low=0,high=sparse.count;
  while (low<high) {
    const auto mid=low+(high-low)/2;
    if (cgltf_accessor_read_index(&indices,mid)<index) low=mid+1; else high=mid;
  }
  if (low<sparse.count && cgltf_accessor_read_index(&indices,low)==index) {
    value.buffer_view=sparse.values_buffer_view; value.offset=sparse.values_byte_offset;
    value.count=sparse.count; value.stride=cgltf_calc_size(value.type,value.component_type); index=low;
  }
  return value;
}
}
void floats(const cgltf_accessor* a,std::size_t index,float* out,std::size_t n) {
  const auto value=resolve(a,index);
  require(cgltf_accessor_read_float(&value,index,out,n),"Invalid glTF attribute accessor");
  for (std::size_t k=0;k<n;++k) require(std::isfinite(out[k]),"Nonfinite glTF attribute");
}
void uints(const cgltf_accessor* a,std::size_t index,cgltf_uint* out,std::size_t n) {
  const auto value=resolve(a,index); require(cgltf_accessor_read_uint(&value,index,out,n),"Invalid glTF joint accessor");
}
std::size_t index_value(const cgltf_accessor* a,std::size_t index) {
  const auto value=resolve(a,index); return cgltf_accessor_read_index(&value,index);
}
void validate_buffers(ImportContext& context,const cgltf_data& data) {
  for (std::size_t i=0;i<data.buffer_views_count;++i) {
    const auto& v=data.buffer_views[i];
    require(v.buffer && v.buffer->data && v.offset<=v.buffer->size && v.size<=v.buffer->size-v.offset,
            "glTF buffer view exceeds loaded buffer");
  }
  const auto bounds=[](const cgltf_buffer_view* view,std::size_t offset,std::size_t count,std::size_t stride,std::size_t element) {
    require(view && element && stride>=element && offset<=view->size,"Invalid glTF accessor layout");
    const auto bytes=view->size-offset;
    require(count>0 && element<=bytes && count-1<=(bytes-element)/stride,"glTF accessor exceeds buffer view");
  };
  for (std::size_t i=0;i<data.accessors_count;++i) {
    context.check(); const auto& a=data.accessors[i]; const auto element=cgltf_calc_size(a.type,a.component_type);
    require(element && a.count && a.count<=context.limits.animation_values,"Invalid or excessive glTF accessor count");
    if (a.buffer_view) bounds(a.buffer_view,a.offset,a.count,a.stride,element);
    else require(a.offset==0,"glTF accessor offset requires a buffer view");
    if (!a.is_sparse) continue;
    const auto& sparse=a.sparse;
    require(sparse.count && sparse.count<=a.count,"Invalid sparse glTF count");
    require(sparse.indices_component_type==cgltf_component_type_r_8u || sparse.indices_component_type==cgltf_component_type_r_16u ||
            sparse.indices_component_type==cgltf_component_type_r_32u,"Invalid sparse glTF index type");
    const auto stride=cgltf_component_size(sparse.indices_component_type);
    bounds(sparse.indices_buffer_view,sparse.indices_byte_offset,sparse.count,stride,stride);
    bounds(sparse.values_buffer_view,sparse.values_byte_offset,sparse.count,element,element);
    cgltf_accessor indices{}; indices.type=cgltf_type_scalar; indices.component_type=sparse.indices_component_type;
    indices.buffer_view=sparse.indices_buffer_view; indices.offset=sparse.indices_byte_offset; indices.count=sparse.count; indices.stride=stride;
    std::size_t previous=0;
    for (std::size_t j=0;j<sparse.count;++j) {
      if (j%4096==0) context.check();
      const auto value=cgltf_accessor_read_index(&indices,j);
      require(value<a.count && (!j || value>previous),"Sparse glTF indices must be increasing and in range"); previous=value;
    }
  }
}
GltfMatrix matrix(const float* values) {
  GltfMatrix result{};
  for (unsigned r=0;r<4;++r) for (unsigned c=0;c<4;++c) result[r*4+c]=values[c*4+r];
  return result;
}
}
