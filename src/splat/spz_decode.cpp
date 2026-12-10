// Decoder for Niantic `.spz` captures, versions 1 to 4 (gaussian-splats.md section 11,
// GS-002), written from the format description. Versions 1-3 are one gzip stream holding
// a 16-byte header and the attribute columns; version 4 has a plain 32-byte header, a
// table of contents and one zstd frame per column.
//
// Space: `.spz` stores x right, y up, z back. Captures are decoded into the `.ply`
// convention (y down, z forward; 4.2), a 180-degree turn about X, so a capture converted
// between the formats places the same way.
#include "splat_pack.hpp"
#include "splat_stream.hpp"
#include "vecto/core/half_float.hpp"

#include <zlib.h>
#include <zstd.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

namespace vecto::core {
namespace {

using splat_pack::pack;

constexpr std::uint32_t kMagic = 0x5053474EU;  // "NGSP"
constexpr float kColorScale = 0.15F;
constexpr std::size_t kBlockSplats = 16384;

// Sign of each SH coefficient above degree 0 under the y/z flip: (-1)^(degree of the
// basis function in y and z), degrees 1-4 in the 3DGS coefficient order.
constexpr std::array<float, 24> kShFlip{
    -1, -1, 1,                              // degree 1: y, z, x
    -1, 1, 1, -1, 1,                        // degree 2: xy, yz, 3z^2-1, xz, x^2-y^2
    -1, 1, -1, -1, 1, -1, 1,                // degree 3
    -1, 1, -1, 1, 1, -1, 1, -1, 1};         // degree 4

[[noreturn]] void refuse(const std::string& message) {
  throw GaussianSplatRefused(message);
}

std::uint32_t le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}

std::uint64_t le64(const std::uint8_t* bytes) {
  return static_cast<std::uint64_t>(le32(bytes)) | (static_cast<std::uint64_t>(le32(bytes + 4)) << 32);
}

// Decompressed bytes of one column (v4) or of the whole legacy stream.
class Inflow {
 public:
  virtual ~Inflow() = default;
  virtual void read(std::uint8_t* out, std::size_t count) = 0;
};

class GzipInflow final : public Inflow {
 public:
  explicit GzipInflow(splat_stream::ByteStream& input) : input_(input) {
    if (inflateInit2(&z_, 16 + MAX_WBITS) != Z_OK) refuse("Cannot start .spz decompression");
  }
  ~GzipInflow() override { inflateEnd(&z_); }
  GzipInflow(const GzipInflow&) = delete;
  GzipInflow& operator=(const GzipInflow&) = delete;

  void read(std::uint8_t* out, std::size_t count) override {
    while (count > 0) {
      // At the file's end zlib may still flush buffered output with no input left.
      if (z_.avail_in == 0 && input_.available() > 0) {
        const std::size_t available = input_.available();
        const auto take = static_cast<uInt>(std::min<std::size_t>(available, 1U << 30));
        z_.next_in = const_cast<Bytef*>(input_.current());
        z_.avail_in = take;
        input_.advance(take);
      }
      const auto want = static_cast<uInt>(std::min<std::size_t>(count, 1U << 30));
      z_.next_out = out;
      z_.avail_out = want;
      const int status = inflate(&z_, Z_NO_FLUSH);
      const std::size_t produced = want - z_.avail_out;
      if (produced == 0 && z_.avail_in == 0 && input_.available() == 0) refuse("The .spz file ends early");
      out += produced;
      count -= produced;
      if (status == Z_STREAM_END && count > 0) refuse("The .spz data ends early");
      if (status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) refuse("The .spz data is corrupt");
    }
  }

 private:
  splat_stream::ByteStream& input_;
  z_stream z_{};
};

class ZstdInflow final : public Inflow {
 public:
  ZstdInflow(splat_stream::ByteStream& input, std::uint64_t compressed)
      : input_(input), remaining_(compressed), context_(ZSTD_createDStream()) {
    if (!context_) refuse("Cannot start .spz decompression");
  }
  ~ZstdInflow() override { ZSTD_freeDStream(context_); }
  ZstdInflow(const ZstdInflow&) = delete;
  ZstdInflow& operator=(const ZstdInflow&) = delete;

  void read(std::uint8_t* out, std::size_t count) override {
    ZSTD_outBuffer output{out, count, 0};
    while (output.pos < output.size) {
      // At the column's end zstd may still flush buffered output with no input left.
      if (in_.pos == in_.size) refill();
      const std::size_t produced = output.pos;
      const std::size_t consumed = in_.pos;
      last_status_ = ZSTD_decompressStream(context_, &output, &in_);
      if (ZSTD_isError(last_status_)) refuse("The .spz data is corrupt");
      if (output.pos == produced && in_.pos == consumed) refuse("A .spz column ends early");
    }
  }

  // A column must hold exactly one frame of exactly its contents: read the frame's end.
  void finish() {
    std::uint8_t spare{};
    while (last_status_ != 0) {
      if (in_.pos == in_.size) refill();
      const std::size_t consumed = in_.pos;
      ZSTD_outBuffer output{&spare, 1, 0};
      last_status_ = ZSTD_decompressStream(context_, &output, &in_);
      if (ZSTD_isError(last_status_) || output.pos != 0) refuse("A .spz column is longer than its contents");
      if (last_status_ != 0 && in_.pos == consumed) refuse("A .spz column ends early");
    }
    if (in_.pos != in_.size || remaining_ != 0) refuse("A .spz column has trailing data");
  }

 private:
  bool refill() {
    if (remaining_ == 0) return false;
    const std::size_t available = input_.available();
    if (available == 0) refuse("The .spz file ends early");
    const auto take = static_cast<std::size_t>(std::min<std::uint64_t>(available, remaining_));
    in_ = {input_.current(), take, 0};
    input_.advance(take);
    remaining_ -= take;
    return true;
  }

  splat_stream::ByteStream& input_;
  std::uint64_t remaining_;
  ZSTD_DStream* context_;
  ZSTD_inBuffer in_{nullptr, 0, 0};
  std::size_t last_status_{1};  // ZSTD_decompressStream: 0 once the frame is complete.
};

struct Header final {
  std::uint32_t version{};
  std::size_t count{};
  unsigned degree{};
  unsigned fractional_bits{};
  bool antialiased{};
};

class Columns final {
 public:
  Columns(const Header& header, GaussianSplatSource& out, const std::function<void(float)>& progress)
      : header_(header), out_(out), progress_(progress), total_(header.count * (header.degree > 0 ? 6 : 5)) {}

  void positions(Inflow& in) {
    const bool half = header_.version == 1;
    const std::size_t stride = half ? 6 : 9;
    const float scale = 1.0F / static_cast<float>(1U << header_.fractional_bits);
    splat_pack::Bounds bounds(header_.count);
    blocks(in, stride, [&](const std::uint8_t* bytes, std::size_t index) {
      std::array<float, 3> centre{};
      for (std::size_t axis = 0; axis < 3; ++axis) {
        if (half) {
          const auto* b = bytes + axis * 2;
          centre[axis] = half_to_float(static_cast<std::uint16_t>(b[0] | (b[1] << 8)));
        } else {
          const auto* b = bytes + axis * 3;
          std::int32_t value = static_cast<std::int32_t>(b[0] | (b[1] << 8) | (b[2] << 16));
          if (value & 0x800000) value -= 0x1000000;
          centre[axis] = static_cast<float>(value) * scale;
        }
      }
      centre[1] = -centre[1];
      centre[2] = -centre[2];
      if (!std::isfinite(centre[0]) || !std::isfinite(centre[1]) || !std::isfinite(centre[2])) {
        refuse("Splat " + std::to_string(index) + " has a non-finite value");
      }
      auto* base = word(index);
      base[0] = std::bit_cast<std::uint32_t>(centre[0]);
      base[1] = std::bit_cast<std::uint32_t>(centre[1]);
      base[2] = std::bit_cast<std::uint32_t>(centre[2]);
      bounds.add(centre);
    });
    bounds.finish(out_);
  }

  void alphas(Inflow& in) {
    blocks(in, 1, [&](const std::uint8_t* bytes, std::size_t index) {
      auto* base = word(index);
      base[6] = (base[6] & 0xffffU) | (static_cast<std::uint32_t>(splat_pack::unorm16(bytes[0] / 255.0F)) << 16);
    });
  }

  void colors(Inflow& in) {
    blocks(in, 3, [&](const std::uint8_t* bytes, std::size_t index) {
      const auto dc = [&](std::size_t channel) {
        return float_to_half((static_cast<float>(bytes[channel]) / 255.0F - 0.5F) / kColorScale);
      };
      auto* base = word(index);
      base[7] = pack(dc(0), dc(1));
      base[8] = pack(dc(2), 0);
    });
  }

  void scales(Inflow& in) {
    blocks(in, 3, [&](const std::uint8_t* bytes, std::size_t index) {
      const auto log_scale = [&](std::size_t axis) {
        return float_to_half(static_cast<float>(bytes[axis]) / 16.0F - 10.0F);
      };
      auto* base = word(index);
      base[5] = pack(log_scale(0), log_scale(1));
      base[6] = (base[6] & 0xffff0000U) | log_scale(2);
    });
  }

  void rotations(Inflow& in) {
    const bool smallest_three = header_.version >= 3;
    blocks(in, smallest_three ? 4 : 3, [&](const std::uint8_t* bytes, std::size_t index) {
      std::array<float, 4> xyzw{};
      if (smallest_three) {
        // Largest component index (x, y, z, w) in bits 31..30; the others in ascending
        // order from bit 29 down, each a sign bit over a 9-bit magnitude of value * sqrt(2).
        const std::uint32_t packed = le32(bytes);
        const auto largest = static_cast<std::size_t>(packed >> 30);
        float sum = 0;
        int shift = 20;
        for (std::size_t i = 0; i < 4; ++i) {
          if (i == largest) continue;
          const std::uint32_t field = (packed >> shift) & 1023U;
          const float magnitude = static_cast<float>(field & 511U) / 511.0F * 0.70710678F;
          xyzw[i] = (field & 512U) ? -magnitude : magnitude;
          sum += xyzw[i] * xyzw[i];
          shift -= 10;
        }
        xyzw[largest] = std::sqrt(std::max(0.0F, 1.0F - sum));
      } else {
        float sum = 0;
        for (std::size_t i = 0; i < 3; ++i) {
          xyzw[i] = static_cast<float>(bytes[i]) / 127.5F - 1.0F;
          sum += xyzw[i] * xyzw[i];
        }
        xyzw[3] = std::sqrt(std::max(0.0F, 1.0F - sum));
      }
      // Into the .ply convention: (x, -y, -z, w), stored w, x, y, z.
      std::array<float, 4> rotation{xyzw[3], xyzw[0], -xyzw[1], -xyzw[2]};
      const float length = std::sqrt(rotation[0] * rotation[0] + rotation[1] * rotation[1] +
                                     rotation[2] * rotation[2] + rotation[3] * rotation[3]);
      if (length > 0) {
        for (auto& component : rotation) component /= length;
      } else {
        rotation = {1, 0, 0, 0};
      }
      auto* base = word(index);
      base[3] = pack(splat_pack::snorm16(rotation[0]), splat_pack::snorm16(rotation[1]));
      base[4] = pack(splat_pack::snorm16(rotation[2]), splat_pack::snorm16(rotation[3]));
    });
  }

  void spherical_harmonics(Inflow& in) {
    const std::size_t coefficients = splat_rest_coefficients(header_.degree);
    std::vector<float> rest(coefficients * 3);
    // Coefficient-major with red, green, blue together, as stored here; b stands for (b - 128) / 128.
    blocks(in, coefficients * 3, [&](const std::uint8_t* bytes, std::size_t index) {
      for (std::size_t k = 0; k < coefficients; ++k) {
        for (std::size_t channel = 0; channel < 3; ++channel) {
          rest[k * 3 + channel] = kShFlip[k] * (static_cast<float>(bytes[k * 3 + channel]) - 128.0F) / 128.0F;
        }
      }
      splat_pack::write_rest(out_, index, rest);
    });
  }

 private:
  std::uint32_t* word(std::size_t index) { return out_.base.data() + index * kSplatBaseWords; }

  template <class Each>
  void blocks(Inflow& in, std::size_t stride, const Each& each) {
    block_.resize(kBlockSplats * stride);
    for (std::size_t first = 0; first < header_.count; first += kBlockSplats) {
      const std::size_t n = std::min(kBlockSplats, header_.count - first);
      in.read(block_.data(), n * stride);
      for (std::size_t j = 0; j < n; ++j) each(block_.data() + j * stride, first + j);
      decoded_ += n;
      splat_stream::report(progress_, decoded_, total_, next_report_);
    }
  }

  const Header& header_;
  GaussianSplatSource& out_;
  const std::function<void(float)>& progress_;
  std::size_t total_;
  std::size_t decoded_{};
  std::size_t next_report_{};
  std::vector<std::uint8_t> block_;
};

Header check_header(std::uint32_t magic, std::uint32_t version, std::uint32_t count, unsigned degree,
                    unsigned fractional_bits, unsigned flags, const GaussianSplatLimits& limits) {
  if (magic != kMagic) refuse("Not a .spz file");
  if (version < 1 || version > 4) {
    refuse(".spz version " + std::to_string(version) + " is not supported; versions 1 to 4 are");
  }
  if (count == 0) refuse("The .spz file contains no splats");
  if (count > limits.splats) {
    refuse("The capture has " + std::to_string(count) + " splats; the limit is " + std::to_string(limits.splats));
  }
  if (degree > 4) refuse("The .spz file uses SH degree " + std::to_string(degree) + "; degrees 0 to 4 are supported");
  if (fractional_bits > 24) refuse("The .spz file has an invalid position precision");
  return {version, count, degree, fractional_bits, (flags & 1U) != 0};
}

}  // namespace

std::shared_ptr<const GaussianSplatSource> load_gaussian_splat_spz(
    const std::filesystem::path& path, const ResourceBudget& budget, std::stop_token stop,
    GaussianSplatLimits limits, const std::function<void(float)>& progress) {
  std::ifstream file(path, std::ios::binary);
  if (!file) refuse("Cannot open the .spz file");
  color::icc::Sha256 hash;
  splat_stream::ChunkReader reader(file, hash, stop);
  const std::size_t filled = reader.next();
  splat_stream::ByteStream stream(reader, filled, 0, ".spz");
  if (filled < 4) refuse("Not a .spz file");

  auto result = std::make_shared<GaussianSplatSource>();
  const auto decode = [&](const Header& header, const auto& column) {
    result->antialiased = header.antialiased;
    result->reservation = splat_pack::allocate(*result, header.count, header.degree, 0, budget);
    Columns columns(header, *result, progress);
    column(0, [&](Inflow& in) { columns.positions(in); });
    column(1, [&](Inflow& in) { columns.alphas(in); });
    column(2, [&](Inflow& in) { columns.colors(in); });
    column(3, [&](Inflow& in) { columns.scales(in); });
    column(4, [&](Inflow& in) { columns.rotations(in); });
    if (header.degree > 0) column(5, [&](Inflow& in) { columns.spherical_harmonics(in); });
  };

  if (reader.data()[0] == 0x1f && reader.data()[1] == 0x8b) {
    GzipInflow in(stream);
    std::array<std::uint8_t, 16> bytes{};
    in.read(bytes.data(), bytes.size());
    const auto header = check_header(le32(bytes.data()), le32(bytes.data() + 4), le32(bytes.data() + 8), bytes[12],
                                     bytes[13], bytes[14], limits);
    if (header.version == 4) refuse("A gzip-wrapped .spz file cannot be version 4");
    decode(header, [&](int, const auto& run) { run(in); });
  } else {
    std::array<std::uint8_t, 32> bytes{};
    stream.read(bytes.data(), bytes.size());
    const auto header = check_header(le32(bytes.data()), le32(bytes.data() + 4), le32(bytes.data() + 8), bytes[12],
                                     bytes[13], bytes[14], limits);
    if (header.version != 4) refuse("Uncompressed .spz files must be version 4");
    const unsigned streams = bytes[15];
    const std::uint32_t toc = le32(bytes.data() + 16);
    const unsigned expected = header.degree > 0 ? 6 : 5;
    if (streams != expected) {
      refuse("The .spz file has " + std::to_string(streams) + " columns; " + std::to_string(expected) + " expected");
    }
    if (toc < 32) refuse("The .spz table of contents is misplaced");
    stream.skip(toc - 32);  // Extension records: none is needed to decode.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> sizes(streams);
    for (auto& [compressed, uncompressed] : sizes) {
      std::array<std::uint8_t, 16> entry{};
      stream.read(entry.data(), entry.size());
      compressed = le64(entry.data());
      uncompressed = le64(entry.data() + 8);
    }
    const std::size_t n = header.count;
    const std::array<std::uint64_t, 6> expected_bytes{n * 9, n, n * 3, n * 3, n * 4,
                                                      n * 3 * splat_rest_coefficients(header.degree)};
    for (unsigned i = 0; i < streams; ++i) {
      if (sizes[i].second != expected_bytes[i]) refuse("A .spz column has the wrong size for its splat count");
    }
    decode(header, [&](int column, const auto& run) {
      ZstdInflow in(stream, sizes[static_cast<std::size_t>(column)].first);
      run(in);
      in.finish();
    });
  }
  stream.drain();
  result->fingerprint = hash.hex();
  if (progress) progress(1.0F);
  return result;
}

}  // namespace vecto::core
