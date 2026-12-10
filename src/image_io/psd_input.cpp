#include "psd_input.hpp"
#include "psd_format.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::image_io::detail {
namespace {
// Sequential inflate of one ZIP channel; rows are read in order, so a channel
// never needs a full-size buffer. An out-of-order row restarts the stream.
struct ZipRows final {
  z_stream stream{};
  std::span<const std::uint8_t> data;
  std::vector<std::uint8_t> owned;  // The compressed channel, read from a source on disk.
  std::uint32_t next{};
  bool ready{};
  ZipRows() = default;
  ZipRows(const ZipRows&) = delete;
  ZipRows& operator=(const ZipRows&) = delete;
  ~ZipRows() { if (ready) inflateEnd(&stream); }
  bool restart() {
    if (ready) inflateEnd(&stream);
    stream = {};
    ready = inflateInit(&stream) == Z_OK;
    stream.next_in = const_cast<Bytef*>(data.data());
    stream.avail_in = static_cast<uInt>(data.size());
    next = 0;
    return ready;
  }
  bool row(std::span<std::uint8_t> out) {
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(out.size());
    while (stream.avail_out) {
      const int status = inflate(&stream, Z_SYNC_FLUSH);
      if (status == Z_STREAM_END) break;
      if (status != Z_OK) return false;
    }
    ++next;
    return stream.avail_out == 0;
  }
};
// One stored channel: raw rows at a fixed stride, RLE rows at listed offsets, or a
// ZIP stream (compression 3 adds per-row delta prediction).
struct Plane final {
  std::uint64_t base{};
  std::vector<std::uint64_t> rows;  // RLE row starts followed by the end.
  std::unique_ptr<ZipRows> zip;
  bool predicted{};
};
// Photoshop ZIP prediction: per-row deltas of samples; 32-bit rows store their
// bytes as four planes (all first bytes, then all second bytes, ...).
void unpredict(std::span<std::uint8_t> row, int depth, std::vector<std::uint8_t>& planar) {
  if (depth == 8) {
    for (std::size_t i = 1; i < row.size(); ++i) row[i] = std::uint8_t(row[i] + row[i - 1]);
  } else if (depth == 16) {
    for (std::size_t i = 2; i + 1 < row.size(); i += 2) {
      const auto value = std::uint16_t((row[i] << 8 | row[i + 1]) + (row[i - 2] << 8 | row[i - 1]));
      row[i] = std::uint8_t(value >> 8); row[i + 1] = std::uint8_t(value);
    }
  } else {
    for (std::size_t i = 1; i < row.size(); ++i) row[i] = std::uint8_t(row[i] + row[i - 1]);
    planar.assign(row.begin(), row.end());
    const auto width = row.size() / 4;
    for (std::size_t x = 0; x < width; ++x)
      for (std::size_t b = 0; b < 4; ++b) row[x * 4 + b] = planar[b * width + x];
  }
}

// PackBits row; false when the row is truncated or overruns its width.
bool unpack(std::span<const std::uint8_t> in, std::span<std::uint8_t> out) {
  std::size_t i{}, o{};
  while (o < out.size() && i < in.size()) {
    const auto n = static_cast<std::int8_t>(in[i++]);
    if (n >= 0) {
      const std::size_t count = std::size_t(n) + 1;
      if (count > in.size() - i || count > out.size() - o) return false;
      std::memcpy(out.data() + o, in.data() + i, count);
      i += count; o += count;
    } else if (n != -128) {
      const std::size_t count = 1 - std::size_t(std::ptrdiff_t(n));
      if (i >= in.size() || count > out.size() - o) return false;
      std::fill_n(out.data() + o, count, in[i++]);
      o += count;
    }
  }
  return o == out.size();
}

class PsdInput final : public OIIO::ImageInput {
 public:
  PsdInput(const ByteSource& source, PsdFile file) : source_(source), file_(std::move(file)) {}
  const char* format_name() const override { return "psd"; }
  int supports(OIIO::string_view feature) const override { return feature == "ioproxy"; }
  bool open(const std::string&, OIIO::ImageSpec& spec) override {
    if (!seek_subimage(0, 0)) return false;
    spec = m_spec;
    return true;
  }
  bool close() override { return true; }
  int current_subimage() const override { return subimage_; }
  bool seek_subimage(int subimage, int miplevel) override {
    if (subimage == subimage_ && miplevel == 0) return true;
    subimage_ = -1;  // Selected again only once every plane is valid.
    planes_.clear();
    if (miplevel != 0 || subimage < 0 || std::size_t(subimage) > file_.records.size()) return false;
    const bool composite = subimage == 0;
    const auto* record = composite ? nullptr : &file_.records[std::size_t(subimage) - 1];
    const auto width = composite ? file_.width : record->layer.width;
    const auto height = composite ? file_.height : record->layer.height;
    if (!width || !height) {
      errorfmt("Photoshop layer {} has no pixels", subimage);
      return false;
    }
    const int color = file_.mode == 3 ? 3 : 1;
    row_bytes_ = (std::uint64_t(width) * file_.depth + 7) / 8;
    bool alpha{};
    if (composite) {
      alpha = file_.merged_alpha && file_.channels > color;
      if (!composite_planes(color + int(alpha), height)) return false;
    } else {
      for (int c = 0; c < color; ++c)
        if (!layer_plane(*record, std::int16_t(c), height)) return false;
      alpha = std::ranges::any_of(record->channels, [](const auto& channel) { return channel.id == -1; });
      if (alpha && !layer_plane(*record, -1, height)) return false;
    }
    const auto type = file_.depth == 8 ? OIIO::TypeDesc::UINT8 : file_.depth == 16 ? OIIO::TypeDesc::UINT16 :
        OIIO::TypeDesc::FLOAT;
    OIIO::ImageSpec spec(int(width), int(height), color + int(alpha), type);
    if (alpha) spec.alpha_channel = color;
    spec.x = composite ? 0 : record->layer.left;
    spec.y = composite ? 0 : record->layer.top;
    spec.full_x = spec.full_y = 0;
    spec.full_width = int(file_.width); spec.full_height = int(file_.height);
    if (!file_.icc.empty())
      spec.attribute("ICCProfile", OIIO::TypeDesc(OIIO::TypeDesc::UINT8, int(file_.icc.size())), file_.icc.data());
    // Layers store straight color; the composite is matted on white (removed per row).
    if (alpha && !composite) spec.attribute("oiio:UnassociatedAlpha", 1);
    if (!composite && !record->layer.name.empty()) spec.attribute("oiio:subimagename", record->layer.name);
    m_spec = std::move(spec);
    subimage_ = subimage;
    return true;
  }
  bool read_native_scanline(int subimage, int miplevel, int y, int, void* data) override {
    if (!seek_subimage(subimage, miplevel)) return false;
    const int row = y - m_spec.y;
    if (row < 0 || row >= m_spec.height) return false;
    const auto channels = std::size_t(m_spec.nchannels);
    const auto width = std::size_t(m_spec.width);
    scratch_.resize(static_cast<std::size_t>(row_bytes_));
    for (std::size_t c = 0; c < channels; ++c) {
      const auto& plane = planes_[c];
      if (plane.zip) {
        auto& zip = *plane.zip;
        bool ok = zip.next <= std::uint32_t(row) || zip.restart();
        while (ok && zip.next < std::uint32_t(row)) ok = zip.row(scratch_);
        if (!ok || !zip.row(scratch_)) {
          errorfmt("Corrupt Photoshop ZIP channel data in row {}", row);
          return false;
        }
        if (plane.predicted) unpredict(scratch_, file_.depth, planar_);
      } else if (plane.rows.empty()) {
        if (!read(plane.base + std::uint64_t(row) * row_bytes_, scratch_)) return false;
      } else {
        const auto begin = plane.rows[std::size_t(row)];
        packed_.resize(static_cast<std::size_t>(plane.rows[std::size_t(row) + 1] - begin));
        if (!read(begin, packed_)) return false;
        if (!unpack(packed_, scratch_)) {
          errorfmt("Corrupt Photoshop channel data in row {}", row);
          return false;
        }
      }
      for (std::size_t x = 0; x < width; ++x) {
        const auto* sample = scratch_.data() + x * (file_.depth / 8);
        if (file_.depth == 8) {
          static_cast<std::uint8_t*>(data)[x * channels + c] = sample[0];
        } else if (file_.depth == 16) {
          static_cast<std::uint16_t*>(data)[x * channels + c] = std::uint16_t(sample[0] << 8 | sample[1]);
        } else {
          const std::uint32_t bits = std::uint32_t(sample[0]) << 24 | std::uint32_t(sample[1]) << 16 |
              std::uint32_t(sample[2]) << 8 | sample[3];
          std::memcpy(static_cast<float*>(data) + x * channels + c, &bits, sizeof(float));
        }
      }
    }
    if (subimage == 0 && m_spec.alpha_channel >= 0) remove_matte(data, width, channels);
    return true;
  }

 private:
  // Photoshop composites transparent pixels over white; RGB = C - (1 - alpha).
  template <class T> static void unmatte(T* pixels, std::size_t width, std::size_t channels, double maximum) {
    for (std::size_t x = 0; x < width; ++x) {
      auto* pixel = pixels + x * channels;
      const double white = maximum - double(pixel[channels - 1]);
      for (std::size_t c = 0; c + 1 < channels; ++c)
        pixel[c] = T(std::clamp(double(pixel[c]) - white, 0.0, std::numeric_limits<T>::is_integer ? maximum : 1e30));
    }
  }
  void remove_matte(void* data, std::size_t width, std::size_t channels) const {
    if (file_.depth == 8) unmatte(static_cast<std::uint8_t*>(data), width, channels, 255.0);
    else if (file_.depth == 16) unmatte(static_cast<std::uint16_t*>(data), width, channels, 65535.0);
    else unmatte(static_cast<float*>(data), width, channels, 1.0);
  }
  // Positioned reads report a source that ends early or changed as a decode error.
  bool read(std::uint64_t at, std::span<std::uint8_t> out) {
    try { source_.read_exact(at, out); return true; }
    catch (const std::exception& error) { errorfmt("{}", error.what()); return false; }
  }
  std::optional<std::uint64_t> big(std::uint64_t at, int count) {
    std::array<std::uint8_t, 8> bytes{};
    if (!read(at, std::span(bytes).first(std::size_t(count)))) return std::nullopt;
    std::uint64_t value{};
    for (int i = 0; i < count; ++i) value = value << 8 | bytes[std::size_t(i)];
    return value;
  }
  // Compression 0 (raw) rows from begin, or 1 (RLE) with per-row byte counts at
  // `counts` and row data from `data`; everything must lie before end.
  std::optional<Plane> plane(int compression, std::uint64_t begin, std::uint64_t end, std::uint32_t height,
                             std::uint64_t counts, std::uint64_t data) {
    Plane plane;
    if (compression == 2 || compression == 3) {
      plane.zip = std::make_unique<ZipRows>();
      if (const auto memory = source_.memory(); !memory.empty()) {
        plane.zip->data = memory.subspan(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin));
      } else {
        plane.zip->owned.resize(static_cast<std::size_t>(end - begin));
        if (!read(begin, plane.zip->owned)) return std::nullopt;
        plane.zip->data = plane.zip->owned;
      }
      plane.predicted = compression == 3;
      if (!plane.zip->restart()) return std::nullopt;
      return plane;
    }
    if (compression == 0) {
      if (row_bytes_ && height > (end - begin) / row_bytes_) return std::nullopt;
      plane.base = begin;
      return plane;
    }
    const int size = file_.psb ? 4 : 2;
    if (counts > end || height > (end - counts) / std::uint64_t(size)) return std::nullopt;
    // The row byte counts in one read.
    std::vector<std::uint8_t> table(std::size_t(height) * std::size_t(size));
    if (!read(counts, table)) return std::nullopt;
    plane.rows.reserve(std::size_t(height) + 1);
    plane.rows.push_back(data);
    for (std::uint32_t y = 0; y < height; ++y) {
      std::uint64_t count{};
      for (int i = 0; i < size; ++i) count = count << 8 | table[std::size_t(y) * std::size_t(size) + std::size_t(i)];
      plane.rows.push_back(plane.rows.back() + count);
      if (plane.rows.back() > end) return std::nullopt;
    }
    return plane;
  }
  bool unsupported(int compression) {
    if (compression >= 0 && compression <= 3) return false;
    errorfmt("Unknown Photoshop channel compression {}", compression);
    return true;
  }
  bool layer_plane(const PsdRecord& record, std::int16_t id, std::uint32_t height) {
    const auto found = std::ranges::find(record.channels, id, &PsdChannel::id);
    if (found == record.channels.end() || found->length < 2 || found->offset + found->length > source_.size()) {
      errorfmt("Photoshop layer {} lacks its color channels", record.layer.subimage);
      return false;
    }
    const auto word = big(found->offset, 2);
    if (!word) return false;
    const auto compression = int(*word);
    if (unsupported(compression)) return false;
    const auto begin = found->offset + 2, end = found->offset + found->length;
    const auto counts_end = begin + std::uint64_t(height) * (file_.psb ? 4 : 2);
    auto result = plane(compression, begin, end, height, begin, counts_end);
    if (!result) { errorfmt("Truncated Photoshop layer {}", record.layer.subimage); return false; }
    planes_.push_back(std::move(*result));
    return true;
  }
  bool composite_planes(int count, std::uint32_t height) {
    const auto end = source_.size();
    if (file_.image_data + 2 > end || count > file_.channels) { errorfmt("Missing Photoshop composite"); return false; }
    const auto word = big(file_.image_data, 2);
    if (!word) return false;
    const auto compression = int(*word);
    if (unsupported(compression)) return false;
    if (compression > 1) { errorfmt("ZIP-compressed Photoshop composites are not supported"); return false; }
    const auto begin = file_.image_data + 2;
    const int size = file_.psb ? 4 : 2;
    const auto rows = std::uint64_t(file_.channels) * height;
    if (compression == 1 && rows > (end - begin) / std::uint64_t(size)) { errorfmt("Truncated Photoshop composite"); return false; }
    auto data = begin + rows * std::uint64_t(size);
    for (int c = 0; c < count; ++c) {
      const auto counts = begin + std::uint64_t(c) * height * std::uint64_t(size);
      const auto start = compression == 0 ? begin + std::uint64_t(c) * height * row_bytes_ : data;
      auto result = plane(compression, start, end, height, counts, data);
      if (!result) { errorfmt("Truncated Photoshop composite"); return false; }
      if (compression == 1) data = result->rows.back();
      planes_.push_back(std::move(*result));
    }
    return true;
  }

  const ByteSource& source_;
  PsdFile file_;
  std::vector<Plane> planes_;
  std::vector<std::uint8_t> scratch_, planar_, packed_;
  std::uint64_t row_bytes_{};
  int subimage_{-1};
};
}  // namespace

std::unique_ptr<OIIO::ImageInput> make_psd_input(const ByteSource& source) {
  auto file = parse_psd(source);
  if ((file.mode != 1 && file.mode != 3) || (file.depth != 8 && file.depth != 16 && file.depth != 32)) return {};
  return std::make_unique<PsdInput>(source, std::move(file));
}

}  // namespace vecto::image_io::detail
