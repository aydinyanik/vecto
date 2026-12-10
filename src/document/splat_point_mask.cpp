#include "vecto/core/splat_point_mask.hpp"

#include "motion_tracking_codec.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <exception>
#include <utility>

namespace vecto::core {
namespace {

// The document limit of a capture (GaussianSplatLimits::splats is 16 million).
constexpr std::size_t kMaximumCount = std::size_t(1) << 26;

std::size_t word_count(std::size_t count) { return (count + 63) / 64; }

}  // namespace

SplatPointMask::SplatPointMask(std::vector<std::uint64_t> bits, std::size_t count) {
  bits.resize(word_count(count));
  if (count % 64 != 0 && !bits.empty()) bits.back() &= (std::uint64_t(1) << (count % 64)) - 1;

  Data data;
  data.count = count;
  // FNV-1a over the words: equal masks have equal digests within and across sessions.
  data.digest = 0xCBF29CE484222325ull ^ count;
  for (const auto word : bits) {
    data.deleted += static_cast<std::size_t>(std::popcount(word));
    data.digest = (data.digest ^ word) * 0x100000001B3ull;
  }
  if (data.deleted == 0) return;
  data.bits = std::move(bits);
  data_ = std::make_shared<const Data>(std::move(data));
}

SplatPointMask SplatPointMask::with_deleted(std::span<const std::uint32_t> shown, std::size_t count) const {
  // A mask made for another file deletes nothing of this one.
  const bool applies = data_ && data_->count == count;
  std::vector<std::uint64_t> bits = applies ? data_->bits : std::vector<std::uint64_t>(word_count(count));

  // `shown` counts only the splats this mask keeps: walk the file once, numbering them.
  std::size_t next{};
  std::uint32_t rank{};
  for (std::size_t index = 0; index < count && next < shown.size(); ++index) {
    if (applies && ((data_->bits[index / 64] >> (index % 64)) & 1u) != 0) continue;
    if (shown[next] == rank) {
      bits[index / 64] |= std::uint64_t(1) << (index % 64);
      ++next;
    }
    ++rank;
  }
  return SplatPointMask(std::move(bits), count);
}

std::string SplatPointMask::encode() const {
  if (!data_) return {};
  std::string raw(sizeof(std::uint64_t) * (1 + data_->bits.size()), '\0');
  const std::uint64_t count = data_->count;
  std::memcpy(raw.data(), &count, sizeof(count));
  std::memcpy(raw.data() + sizeof(count), data_->bits.data(), sizeof(std::uint64_t) * data_->bits.size());
  return encode_tracking_blob(std::move(raw));
}

std::optional<SplatPointMask> SplatPointMask::decode(std::string_view text) {
  if (text.empty()) return SplatPointMask{};
  std::string raw;
  try {
    raw = decode_tracking_blob(text);
  } catch (const std::exception&) {
    return std::nullopt;
  }
  if (raw.size() < sizeof(std::uint64_t) || raw.size() % sizeof(std::uint64_t) != 0) return std::nullopt;
  std::uint64_t count{};
  std::memcpy(&count, raw.data(), sizeof(count));
  if (count > kMaximumCount || raw.size() != sizeof(std::uint64_t) * (1 + word_count(static_cast<std::size_t>(count)))) {
    return std::nullopt;
  }
  std::vector<std::uint64_t> bits(word_count(static_cast<std::size_t>(count)));
  std::memcpy(bits.data(), raw.data() + sizeof(count), sizeof(std::uint64_t) * bits.size());
  return SplatPointMask(std::move(bits), static_cast<std::size_t>(count));
}

bool operator==(const SplatPointMask& a, const SplatPointMask& b) noexcept {
  if (a.data_ == b.data_) return true;
  if (!a.data_ || !b.data_) return false;
  return a.data_->count == b.data_->count && a.data_->digest == b.data_->digest && a.data_->bits == b.data_->bits;
}

}  // namespace vecto::core
