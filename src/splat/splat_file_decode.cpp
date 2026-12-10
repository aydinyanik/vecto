// Decoder for `.splat` captures (gaussian-splats.md section 11, GS-002): headerless
// 32-byte little-endian records, SH degree 0, in the `.ply` space they were converted
// from. Written from the format description. Also the extension dispatch of every
// supported capture file.
#include "splat_pack.hpp"
#include "splat_stream.hpp"

#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>

namespace vecto::core {
namespace {

constexpr std::size_t kRecordBytes = 32;
constexpr std::size_t kBlockSplats = 16384;
constexpr float kShC0 = 0.28209479177387814F;

[[noreturn]] void refuse(const std::string& message) {
  throw GaussianSplatRefused(message);
}

float le_float(const std::uint8_t* bytes) {
  return std::bit_cast<float>(static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
                              (static_cast<std::uint32_t>(bytes[2]) << 16) |
                              (static_cast<std::uint32_t>(bytes[3]) << 24));
}

std::string lowercase_extension(const std::filesystem::path& path) {
  auto extension = path.extension().string();
  for (auto& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return extension;
}

}  // namespace

std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_splat(
    const std::filesystem::path& path, const ResourceBudget& budget, std::stop_token stop,
    GaussianSplatLimits limits, const std::function<void(float)>& progress) {
  std::error_code error;
  const auto bytes = std::filesystem::file_size(path, error);
  if (error) refuse("Cannot open the .splat file");
  if (bytes == 0) refuse("The .splat file contains no splats");
  if (bytes % kRecordBytes != 0) refuse("The .splat file is not a whole number of 32-byte splats");
  const std::size_t count = bytes / kRecordBytes;
  if (count > limits.splats) {
    refuse("The capture has " + std::to_string(count) + " splats; the limit is " + std::to_string(limits.splats));
  }
  std::ifstream file(path, std::ios::binary);
  if (!file) refuse("Cannot open the .splat file");
  color::icc::Sha256 hash;
  splat_stream::ChunkReader reader(file, hash, stop);
  splat_stream::ByteStream stream(reader, 0, 0, ".splat");

  auto result = std::make_shared<GaussianSplatSource>();
  result->reservation = splat_pack::allocate(*result, count, 0, 0, budget);
  splat_pack::Bounds bounds(count);
  std::vector<std::uint8_t> block(kBlockSplats * kRecordBytes);
  std::size_t next_report = 0;
  for (std::size_t first = 0; first < count; first += kBlockSplats) {
    const std::size_t n = std::min(kBlockSplats, count - first);
    stream.read(block.data(), n * kRecordBytes);
    for (std::size_t j = 0; j < n; ++j) {
      const auto* record = block.data() + j * kRecordBytes;
      splat_pack::SplatValues splat;
      for (std::size_t axis = 0; axis < 3; ++axis) {
        splat.centre[axis] = le_float(record + axis * 4);
        // Linear scales; a zero axis stays degenerate rather than becoming -infinity.
        const float scale = std::abs(le_float(record + 12 + axis * 4));
        splat.log_scale[axis] = std::isfinite(scale) ? std::log(std::max(scale, 1e-12F)) : scale;
        splat.dc[axis] = (static_cast<float>(record[24 + axis]) / 255.0F - 0.5F) / kShC0;
      }
      splat.opacity = static_cast<float>(record[27]) / 255.0F;
      // w, x, y, z bytes of (q * 128 + 128).
      for (std::size_t i = 0; i < 4; ++i) splat.rotation[i] = (static_cast<float>(record[28 + i]) - 128.0F) / 128.0F;
      splat_pack::write_base(*result, first + j, splat);
      bounds.add(splat.centre);
    }
    splat_stream::report(progress, first + n, count, next_report);
  }
  bounds.finish(*result);
  stream.drain();
  result->fingerprint = hash.hex();
  if (progress) progress(1.0F);
  return result;
}

bool is_gaussian_splat_extension(std::string_view lowercase) noexcept {
  return lowercase == ".ply" || lowercase == ".splat" || lowercase == ".spz";
}

std::shared_ptr<const GaussianSplatSource> load_gaussian_splat(
    const std::filesystem::path& path, const ResourceBudget& budget, std::stop_token stop,
    GaussianSplatLimits limits, const std::function<void(float)>& progress) {
  const auto extension = lowercase_extension(path);
  std::shared_ptr<const GaussianSplatSource> decoded;
  if (extension == ".splat") decoded = load_gaussian_splat_splat(path, budget, stop, limits, progress);
  else if (extension == ".spz") decoded = load_gaussian_splat_spz(path, budget, stop, limits, progress);
  else if (extension == ".ply") decoded = load_gaussian_splat_ply(path, budget, stop, limits, progress);
  else refuse("\"" + extension + "\" files are not Gaussian Splat captures; use .ply, .spz, .splat or a glTF reference");
  // The decoder created the source and nothing else holds it yet. Relighting data (section 6)
  // is derived here, inside the decode job, so it is cached with the records.
  auto source = std::const_pointer_cast<GaussianSplatSource>(decoded);
  derive_splat_relighting(*source, budget, stop);
  return source;
}

}  // namespace vecto::core
