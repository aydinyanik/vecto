#pragma once

#include <bit>
#include <concepts>
#include <cstdint>
#include <cstring>
#include <ios>
#include <string>
#include <string_view>
#include <type_traits>

namespace vecto::core {

// A 128-bit content fingerprint. Cache keys use it instead of text keys or
// object addresses: equal content gives equal keys, and an accidental
// collision between different content is negligible at this width.
struct ContentFingerprint final {
  std::uint64_t low{};
  std::uint64_t high{};
  friend bool operator==(const ContentFingerprint&, const ContentFingerprint&) = default;
};

struct ContentFingerprintHash final {
  std::size_t operator()(const ContentFingerprint& value) const noexcept {
    return static_cast<std::size_t>(value.low ^ (value.high * 0x9e3779b97f4a7c15ULL));
  }
};

// Streams fields into a fingerprint (MurmurHash3 x64-128 mixing over 64-bit
// words). The `<<` interface matches the former text key writer so key
// builders read the same; float manipulators are accepted and ignored because
// doubles are hashed by their exact bits. Raw pointers are rejected: an
// address is not content and can be reused by a different object.
class ContentHasher final {
public:
  ContentHasher& operator<<(std::ios_base& (*)(std::ios_base&)) noexcept { return *this; }
  ContentHasher& operator<<(double value) noexcept { return word(std::bit_cast<std::uint64_t>(value)); }
  ContentHasher& operator<<(float value) noexcept { return *this << static_cast<double>(value); }
  ContentHasher& operator<<(bool value) noexcept { return word(value ? 1U : 0U); }
  ContentHasher& operator<<(char value) noexcept {
    return word(0x100U | static_cast<unsigned char>(value));
  }
  template <std::integral T>
    requires(!std::same_as<T, bool> && !std::same_as<T, char>)
  ContentHasher& operator<<(T value) noexcept {
    return word(static_cast<std::uint64_t>(value));
  }
  template <class T>
    requires std::is_enum_v<T>
  ContentHasher& operator<<(T value) noexcept {
    return word(static_cast<std::uint64_t>(value));
  }
  ContentHasher& operator<<(std::string_view value) noexcept {
    word(value.size());
    for (std::size_t at = 0; at < value.size(); at += 8) {
      std::uint64_t chunk = 0;
      std::memcpy(&chunk, value.data() + at, value.size() - at < 8 ? value.size() - at : 8);
      word(chunk);
    }
    return *this;
  }
  ContentHasher& operator<<(const std::string& value) noexcept { return *this << std::string_view(value); }
  ContentHasher& operator<<(const char* value) noexcept { return *this << std::string_view(value); }
  ContentHasher& operator<<(const ContentFingerprint& value) noexcept {
    return word(value.low).word(value.high);
  }
  template <class T>
    requires(!std::is_same_v<std::remove_cv_t<T>, char>)
  ContentHasher& operator<<(T*) = delete;

  [[nodiscard]] ContentFingerprint finish() const noexcept {
    auto h1 = h1_, h2 = h2_;
    if (pending_count_) {
      auto k1 = pending_;
      k1 *= kC1; k1 = std::rotl(k1, 31); k1 *= kC2; h1 ^= k1;
    }
    const auto length = words_ * 8U;
    h1 ^= length; h2 ^= length;
    h1 += h2; h2 += h1;
    h1 = mix(h1); h2 = mix(h2);
    h1 += h2; h2 += h1;
    return {h1, h2};
  }

private:
  static constexpr std::uint64_t kC1 = 0x87c37b91114253d5ULL;
  static constexpr std::uint64_t kC2 = 0x4cf5ad432745937fULL;
  static constexpr std::uint64_t mix(std::uint64_t value) noexcept {
    value ^= value >> 33; value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33; value *= 0xc4ceb9fe1a85ec53ULL;
    return value ^ (value >> 33);
  }
  ContentHasher& word(std::uint64_t value) noexcept {
    ++words_;
    if (!pending_count_) { pending_ = value; pending_count_ = 1; return *this; }
    auto k1 = pending_, k2 = value;
    pending_count_ = 0;
    k1 *= kC1; k1 = std::rotl(k1, 31); k1 *= kC2; h1_ ^= k1;
    h1_ = std::rotl(h1_, 27); h1_ += h2_; h1_ = h1_ * 5 + 0x52dce729;
    k2 *= kC2; k2 = std::rotl(k2, 33); k2 *= kC1; h2_ ^= k2;
    h2_ = std::rotl(h2_, 31); h2_ += h1_; h2_ = h2_ * 5 + 0x38495ab5;
    return *this;
  }
  std::uint64_t h1_{0x9368e53c2f6af274ULL};
  std::uint64_t h2_{0x586dcd208f7cd3fdULL};
  std::uint64_t pending_{};
  std::uint64_t words_{};
  unsigned pending_count_{};
};

}  // namespace vecto::core
