#pragma once
// OpenEXR Core reading shared by render passes and Cryptomatte layers: the headers of every
// part, and a parallel band decode of chosen channels to float planes.

#include "byte_source.hpp"
#include "vecto/image_io/exr_passes.hpp"

#include <OpenEXR/openexr.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

namespace vecto::image_io::detail {

struct ExrChannel final { std::string name; exr_pixel_type_t type{}; };

struct ExrPart final {
  std::string name;
  exr_storage_t storage{};
  exr_attr_box2i_t data{}, display{};
  std::vector<ExrChannel> channels;  // Every channel in file (alphabetical) order; subsampled ones unnamed.
  // String attributes under "cryptomatte/" (key without the prefix, value).
  std::vector<std::pair<std::string, std::string>> cryptomatte;
};

class ExrReader final {
 public:
  explicit ExrReader(std::span<const std::uint8_t> bytes);
  explicit ExrReader(const FileSource& file);
  ~ExrReader();
  ExrReader(const ExrReader&) = delete;
  ExrReader& operator=(const ExrReader&) = delete;
  [[nodiscard]] const std::vector<ExrPart>& parts() const noexcept { return parts_; }
  [[nodiscard]] exr_const_context_t context() const noexcept { return context_; }
  void check(exr_result_t result, const char* what);

 private:
  std::int64_t read(void* buffer, std::uint64_t size, std::uint64_t offset) const noexcept;
  std::uint64_t size() const noexcept;
  void open();
  ExrPart read_part(int index);
  std::span<const std::uint8_t> bytes_;
  const FileSource* file_{};
  exr_context_t context_{};
  std::mutex error_mutex_;  // Chunks decode on several threads.
  std::string error_;
  std::vector<ExrPart> parts_;
};

// Readers opened so far (tests count file opens).
[[nodiscard]] std::uint64_t exr_reader_open_count() noexcept;

// Decodes the channels of part `index` that `needed` maps to a plane (part channel -> plane,
// -1 skips it) as float planes of width x band rows, band by band on up to 32 workers. Each
// band calls `emit(planes, plane_size, first, rows)` on its worker, `first` being its first
// row in the data window. Float channels keep their exact bits. Throws when the workers' planes
// would exceed `working_bytes`, on a decode failure and when `stop` is requested.
using ExrBandEmit = std::function<void(const float* planes, std::size_t plane_size, int first, int rows)>;
void decode_exr_bands(ExrReader& reader, std::uint32_t index, std::span<const int> needed, int planes,
                      std::uint64_t working_bytes, std::stop_token stop, const ExrBandEmit& emit);

// Decodes the Cryptomatte pass `pass` (ExrPass::cryptomatte) into an image whose `cryptomatte`
// holds its ranks and manifest. A manif_file sidecar is read beside `source` when given.
[[nodiscard]] DecodedImage decode_exr_cryptomatte(ExrReader& reader, const ExrPass& pass, const Limits& limits,
                                                  std::stop_token stop, const std::filesystem::path* source);

}  // namespace vecto::image_io::detail
