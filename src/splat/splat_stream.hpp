#pragma once
// Streaming file input shared by the Gaussian Splat decoders (gaussian-splats.md 4.3):
// fixed-size chunks, every byte hashed for the capture's identity, cancellation checked
// per chunk. No decoder keeps a second full copy of the file.
#include "vecto/color/icc.hpp"
#include "vecto/core/gaussian_splat_source.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core::splat_stream {

inline constexpr std::size_t kChunkBytes = 4U << 20;

class ChunkReader final {
 public:
  ChunkReader(std::ifstream& file, color::icc::Sha256& hash, std::stop_token stop)
      : file_(file), hash_(hash), stop_(stop), chunk_(kChunkBytes) {}

  // Reads the next chunk, hashing every byte. Zero at the end of the file.
  std::size_t next() {
    if (stop_.stop_requested()) throw GaussianSplatCancelled();
    file_.read(reinterpret_cast<char*>(chunk_.data()), static_cast<std::streamsize>(chunk_.size()));
    const auto got = static_cast<std::size_t>(file_.gcount());
    hash_.update({chunk_.data(), got});
    return got;
  }
  [[nodiscard]] const std::uint8_t* data() const noexcept { return chunk_.data(); }

 private:
  std::ifstream& file_;
  color::icc::Sha256& hash_;
  std::stop_token stop_;
  std::vector<std::uint8_t> chunk_;
};

// Sequential reads over a ChunkReader starting at `offset` of an already filled chunk.
class ByteStream final {
 public:
  ByteStream(ChunkReader& reader, std::size_t filled, std::size_t offset, std::string format)
      : reader_(reader), filled_(filled), offset_(offset), format_(std::move(format)) {}

  // Copies `count` bytes; refuses when the file ends first.
  void read(std::uint8_t* out, std::size_t count) {
    while (count > 0) {
      refill();
      const std::size_t take = std::min(count, filled_ - offset_);
      std::copy_n(reader_.data() + offset_, take, out);
      offset_ += take;
      out += take;
      count -= take;
    }
  }

  void skip(std::size_t count) {
    while (count > 0) {
      refill();
      const std::size_t take = std::min(count, filled_ - offset_);
      offset_ += take;
      count -= take;
    }
  }

  // The bytes left in the current chunk (refilled when empty); zero at the end of the file.
  std::size_t available() {
    if (offset_ >= filled_) {
      filled_ = reader_.next();
      offset_ = 0;
    }
    return filled_ - offset_;
  }
  [[nodiscard]] const std::uint8_t* current() const noexcept { return reader_.data() + offset_; }
  void advance(std::size_t count) noexcept { offset_ += count; }

  // Hashes the rest of the file so the identity covers every byte.
  void drain() {
    while (reader_.next() > 0) {
    }
    filled_ = 0;
    offset_ = 0;
  }

 private:
  void refill() {
    if (available() == 0) throw GaussianSplatRefused("The " + format_ + " file ends early");
  }

  ChunkReader& reader_;
  std::size_t filled_{};
  std::size_t offset_{};
  std::string format_;
};

inline void report(const std::function<void(float)>& progress, std::size_t decoded, std::size_t count,
                   std::size_t& next_report) {
  if (!progress || decoded < next_report || count == 0) return;
  progress(static_cast<float>(decoded) / static_cast<float>(count));
  next_report = decoded + std::max<std::size_t>(count / 100, 1);
}

}  // namespace vecto::core::splat_stream
