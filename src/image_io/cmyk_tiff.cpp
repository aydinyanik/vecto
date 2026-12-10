#include "cmyk_codec.hpp"

#include "byte_source.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace vecto::image_io::detail {
namespace {
void le16(std::vector<std::uint8_t>& out, std::uint32_t value) {
  out.push_back(std::uint8_t(value & 255)); out.push_back(std::uint8_t(value >> 8 & 255));
}
void le32(std::vector<std::uint8_t>& out, std::uint32_t value) {
  le16(out, value & 0xffff); le16(out, value >> 16);
}
// Baseline TIFF 6.0 header and directory for CMYK strips that follow it directly.
std::vector<std::uint8_t> directory(std::uint32_t width, std::uint32_t height, int bits, double ppi,
                                    std::span<const std::uint8_t> icc) {
  enum : std::uint16_t { ascii = 2, short_type = 3, long_type = 4, rational = 5, undefined = 7 };
  struct Entry final { std::uint16_t tag, type; std::uint32_t count; std::vector<std::uint8_t> data; };
  const auto shorts = [](std::initializer_list<std::uint32_t> values) {
    std::vector<std::uint8_t> data; for (auto value : values) le16(data, value); return data;
  };
  const auto longs = [](std::initializer_list<std::uint32_t> values) {
    std::vector<std::uint8_t> data; for (auto value : values) le32(data, value); return data;
  };
  const auto resolution = longs({std::uint32_t(std::lround(ppi * 1000)), 1000});
  const auto b = std::uint32_t(bits);
  const std::uint64_t row_bytes = std::uint64_t(width) * 4 * (bits / 8);
  std::vector<std::uint8_t> counts;
  for (std::uint32_t y = 0; y < height; ++y) le32(counts, std::uint32_t(row_bytes));
  std::vector<Entry> entries{
      {256, long_type, 1, longs({width})}, {257, long_type, 1, longs({height})},
      {258, short_type, 4, shorts({b, b, b, b})}, {259, short_type, 1, shorts({1})},  // Uncompressed.
      {262, short_type, 1, shorts({5})},  // Separated.
      {273, long_type, height, std::vector<std::uint8_t>(std::size_t(height) * 4)},
      {277, short_type, 1, shorts({4})}, {278, long_type, 1, longs({1})},
      {279, long_type, height, std::move(counts)},
      {282, rational, 1, resolution}, {283, rational, 1, resolution},
      {284, short_type, 1, shorts({1})}, {296, short_type, 1, shorts({2})},  // Contiguous; inch.
      {305, ascii, 6, {'V', 'e', 'c', 't', 'o', 0}}, {332, short_type, 1, shorts({1})},  // InkSet CMYK.
      {34675, undefined, std::uint32_t(icc.size()), {icc.begin(), icc.end()}}};
  std::uint64_t cursor = 8 + 2 + entries.size() * 12 + 4;
  std::vector<std::uint32_t> offsets(entries.size());
  for (std::size_t i = 0; i < entries.size(); ++i)
    if (entries[i].data.size() > 4) {
      offsets[i] = std::uint32_t(cursor);
      cursor += entries[i].data.size() + (entries[i].data.size() & 1);  // Word-aligned values.
    }
  if (cursor + row_bytes * height > 0xffffffffULL) throw std::runtime_error("CMYK TIFF exceeds the 4 GiB TIFF limit");
  auto& strips = entries[5].data;
  strips.clear();
  for (std::uint32_t y = 0; y < height; ++y) le32(strips, std::uint32_t(cursor + row_bytes * y));
  std::vector<std::uint8_t> out{'I', 'I'};
  le16(out, 42); le32(out, 8);
  le16(out, std::uint32_t(entries.size()));
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto& entry = entries[i];
    le16(out, entry.tag); le16(out, entry.type); le32(out, entry.count);
    if (entry.data.size() > 4) { le32(out, offsets[i]); continue; }
    auto inline_value = entry.data;
    inline_value.resize(4);
    out.insert(out.end(), inline_value.begin(), inline_value.end());
  }
  le32(out, 0);  // Single directory.
  for (const auto& entry : entries)
    if (entry.data.size() > 4) {
      out.insert(out.end(), entry.data.begin(), entry.data.end());
      if (entry.data.size() & 1) out.push_back(0);
    }
  return out;
}
}  // namespace

std::optional<CmykTiffExtraSamples> read_cmyk_tiff_extra_samples(const ByteSource& source,
                                                                 std::uint32_t subimage) {
  // A directory holds a few dozen tags; more than this is not a file worth walking.
  constexpr std::uint64_t kMaxDirectoryEntries = 4096;
  constexpr std::uint16_t kShort = 3;
  constexpr std::uint16_t kSamplesPerPixel = 277;
  constexpr std::uint16_t kInkSet = 332;
  constexpr std::uint16_t kNumberOfInks = 334;
  constexpr std::uint16_t kExtraSamples = 338;
  constexpr std::uint16_t kAssociatedAlpha = 1;
  constexpr std::uint16_t kUnassociatedAlpha = 2;

  std::array<std::uint8_t, 16> header{};
  if (source.size() < header.size()) return std::nullopt;
  source.read_exact(0, header);
  const bool little = header[0] == 'I' && header[1] == 'I';
  if (!little && !(header[0] == 'M' && header[1] == 'M')) return std::nullopt;
  const auto number = [little](const std::uint8_t* bytes, int size) {
    std::uint64_t value = 0;
    for (int i = 0; i < size; ++i)
      value |= std::uint64_t(bytes[little ? i : size - 1 - i]) << (8 * i);
    return value;
  };
  const auto magic = number(header.data() + 2, 2);
  if (magic != 42 && magic != 43) return std::nullopt;
  // BigTIFF widens the directory's count, entry values and next-directory offset.
  const bool big = magic == 43;
  const int count_size = big ? 8 : 2;
  const int offset_size = big ? 8 : 4;
  const int value_offset = big ? 12 : 8;
  const std::uint64_t entry_size = big ? 20 : 12;

  std::uint64_t directory_offset = big ? number(header.data() + 8, 8) : number(header.data() + 4, 4);
  std::array<std::uint8_t, 8> field{};
  const auto entry_count = [&]() -> std::optional<std::uint64_t> {
    if (directory_offset == 0 || directory_offset >= source.size()) return std::nullopt;
    source.read_exact(directory_offset, std::span(field).first(std::size_t(count_size)));
    const auto count = number(field.data(), count_size);
    if (count > kMaxDirectoryEntries) return std::nullopt;
    return count;
  };
  for (std::uint32_t page = 0; page < subimage; ++page) {
    const auto count = entry_count();
    if (!count) return std::nullopt;
    source.read_exact(directory_offset + std::uint64_t(count_size) + *count * entry_size,
                      std::span(field).first(std::size_t(offset_size)));
    directory_offset = number(field.data(), offset_size);
  }
  const auto count = entry_count();
  if (!count) return std::nullopt;

  // TIFF's defaults: InkSet CMYK with four inks.
  std::uint64_t samples = 0;
  std::uint64_t ink_set = 1;
  std::uint64_t inks = 4;
  std::uint64_t extra_samples = 0;
  std::uint16_t first_extra_sample = 0;
  std::array<std::uint8_t, 20> entry{};
  for (std::uint64_t index = 0; index < *count; ++index) {
    source.read_exact(directory_offset + std::uint64_t(count_size) + index * entry_size,
                      std::span(entry).first(std::size_t(entry_size)));
    const auto tag = number(entry.data(), 2);
    const auto type = number(entry.data() + 2, 2);
    const auto values = number(entry.data() + 4, offset_size);
    const auto* value = entry.data() + value_offset;
    if (tag == kExtraSamples) {
      if (type != kShort || values == 0 || values > 0xffff) return std::nullopt;
      extra_samples = values;
      if (values * 2 <= std::uint64_t(offset_size)) {
        first_extra_sample = std::uint16_t(number(value, 2));
      } else {
        const auto offset = number(value, offset_size);
        if (offset >= source.size()) return std::nullopt;
        source.read_exact(offset, std::span(field).first(2));
        first_extra_sample = std::uint16_t(number(field.data(), 2));
      }
    } else if (tag == kSamplesPerPixel || tag == kInkSet || tag == kNumberOfInks) {
      if (type != kShort || values != 1) return std::nullopt;
      const auto read = number(value, 2);
      if (tag == kSamplesPerPixel) samples = read;
      else if (tag == kInkSet) ink_set = read;
      else inks = read;
    }
  }
  if (ink_set != 1 || inks != 4 || samples <= 4 || extra_samples != samples - 4) return std::nullopt;
  return CmykTiffExtraSamples{first_extra_sample == kAssociatedAlpha || first_extra_sample == kUnassociatedAlpha};
}

CmykTiffWriter::CmykTiffWriter(std::uint32_t width, std::uint32_t height, int bit_depth,
                               const core::OutputColorProfile& profile, double resolution_ppi, ByteSink sink,
                               std::stop_token stop)
    : width_(width), height_(height), bit_depth_(bit_depth), sink_(std::move(sink)), stop_(stop),
      row_(width), ink_(std::size_t(width) * 4) {
  if (!width || !height || width > 16384 || height > 16384 || (bit_depth != 8 && bit_depth != 16) || !sink_)
    throw std::runtime_error("Invalid CMYK TIFF dimensions or bit depth");
  if (!std::isfinite(resolution_ppi) || resolution_ppi <= 0 || resolution_ppi > 1e6)
    throw std::runtime_error("Invalid output print resolution");
  if (!profile.cmyk()) throw std::runtime_error("CMYK TIFF requires a CMYK output ICC profile");
  const auto& resource = *profile.icc.resource;
  const auto loaded = color::icc::load(resource.bytes);
  if (loaded->info.sha256 != resource.sha256)
    throw std::runtime_error("Custom output ICC profile resource is corrupt (content digest mismatch)");
  if (!loaded->info.cmyk_destination)
    throw std::runtime_error("CMYK output ICC profile is unsupported: " +
        (loaded->info.unsupported_reason.empty() ? std::string("it has no B2A table for output") :
                                                   loaded->info.unsupported_reason));
  // Fixed print conversion: relative colorimetric with black-point compensation.
  transform_ = color::icc::shared_transform_cache().get(
      {{}, {loaded}, color::icc::RenderingIntent::relative_colorimetric, true});
  bytes_.reserve(ink_.size() * (bit_depth / 8));
  cancelled(stop_);
  sink_(directory(width, height, bit_depth, resolution_ppi, resource.bytes));
}

void CmykTiffWriter::write(std::uint32_t first, std::span<const color::Pixel> pixels) {
  if (first != next_ || pixels.empty() || pixels.size() % width_ || pixels.size() / width_ > height_ - next_)
    throw std::runtime_error("Output producer must supply consecutive complete scanlines");
  for (std::size_t offset = 0; offset < pixels.size(); offset += width_) {
    cancelled(stop_);
    for (std::uint32_t x = 0; x < width_; ++x) {
      const auto& pixel = pixels[offset + x];
      for (auto value : pixel) if (!std::isfinite(value)) throw std::runtime_error("Export sample is nonfinite");
      if (pixel[3] < 0 || pixel[3] > 1) throw std::runtime_error("Export alpha must be in [0,1]");
      // Premultiplied over unprinted paper (working white): straight = rgb + (1 - alpha).
      const float paper = 1 - pixel[3];
      row_[x] = pixel[3] == 0 ? color::Pixel{1, 1, 1, 1} :
          color::Pixel{pixel[0] + paper, pixel[1] + paper, pixel[2] + paper, 1};
    }
    transform_->rgb_to_cmyk(row_, ink_);
    bytes_.clear();
    for (const float value : ink_) {
      if (bit_depth_ == 8) { bytes_.push_back(std::uint8_t(std::lround(value * 255))); continue; }
      le16(bytes_, std::uint32_t(std::lround(value * 65535)));
    }
    sink_(bytes_);
    ++next_;
  }
}

void CmykTiffWriter::close() {
  if (next_ != height_) throw std::runtime_error("Output producer did not supply the full frame");
  cancelled(stop_);
}
}  // namespace vecto::image_io::detail

namespace vecto::image_io {
std::vector<std::uint8_t> encode_cmyk_tiff(std::uint32_t width, std::uint32_t height,
    std::span<const color::Pixel> working, const core::OutputColorProfile& profile, int bit_depth,
    double resolution_ppi, Limits limits, std::stop_token stop) {
  detail::cancelled(stop);
  if (detail::pixel_count(width, height, limits) != working.size())
    throw std::runtime_error("Export dimensions do not match pixels");
  std::vector<std::uint8_t> bytes;
  detail::CmykTiffWriter rows(width, height, bit_depth, profile, resolution_ppi,
      [&](std::span<const std::uint8_t> chunk) {
        if (bytes.size() + chunk.size() > limits.source_bytes)
          throw std::runtime_error("Encoded image exceeds source byte limit");
        bytes.insert(bytes.end(), chunk.begin(), chunk.end());
      }, stop);
  rows.write(0, working);
  rows.close();
  return bytes;
}
}  // namespace vecto::image_io
