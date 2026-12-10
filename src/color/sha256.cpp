// FIPS 180-4 SHA-256 for ICC resource identity (content digests, not security).
#include "vecto/color/icc.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#if defined(__x86_64__) || defined(_M_X64)
#define VECTO_SHA256_X86 1
#include <immintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

namespace vecto::color::icc {
namespace {
constexpr std::array<std::uint32_t, 64> kRound{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
constexpr std::uint32_t rotr(std::uint32_t x, int n) noexcept { return (x >> n) | (x << (32 - n)); }
void block(std::array<std::uint32_t, 8>& h, const std::uint8_t* p) noexcept {
  std::array<std::uint32_t, 64> w{};
  for (int i = 0; i < 16; ++i)
    w[i] = std::uint32_t(p[i * 4]) << 24 | std::uint32_t(p[i * 4 + 1]) << 16 |
        std::uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
  for (int i = 16; i < 64; ++i) {
    const auto s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const auto s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  auto [a, b, c, d, e, f, g, k] = h;
  for (int i = 0; i < 64; ++i) {
    const auto t1 = k + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kRound[i] + w[i];
    const auto t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  const std::array<std::uint32_t, 8> add{a, b, c, d, e, f, g, k};
  for (int i = 0; i < 8; ++i) h[i] += add[i];
}

#ifdef VECTO_SHA256_X86
// SHA extensions (Intel SHA-NI, AMD Zen) hash about ten times faster than the scalar
// rounds; image sources hash hundreds of megabytes on placement.
bool sha_extensions() noexcept {
#ifdef _MSC_VER
  int leaf1[4]{}, leaf7[4]{};
  __cpuid(leaf1, 1);
  __cpuidex(leaf7, 7, 0);
  return (leaf1[2] & (1 << 19)) && (leaf7[1] & (1 << 29));
#else
  unsigned a{}, b{}, c{}, d{};
  if (!__get_cpuid(1, &a, &b, &c, &d) || !(c & bit_SSE4_1)) return false;
  return __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1U << 29));
#endif
}
#if !defined(_MSC_VER) || defined(__clang__)
__attribute__((target("sha,sse4.1")))
#endif
void blocks_sha(std::array<std::uint32_t, 8>& h, const std::uint8_t* p, std::size_t count) noexcept {
  const auto mask = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
  auto tmp = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(&h[0])), 0xB1);  // CDAB
  auto state1 = _mm_shuffle_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(&h[4])), 0x1B);  // EFGH
  auto state0 = _mm_alignr_epi8(tmp, state1, 8);  // ABEF
  state1 = _mm_blend_epi16(state1, tmp, 0xF0);    // CDGH
  for (; count > 0; --count, p += 64) {
    const auto abef = state0, cdgh = state1;
    __m128i message[4];
    for (int group = 0; group < 16; ++group) {
      auto& current = message[group & 3];
      if (group < 4) {
        current = _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(p + group * 16)), mask);
      } else {
        // W[t..t+3] from W[t-16..t-1]: msg1 adds sigma0, alignr gives W[t-7..t-4], msg2 adds sigma1.
        const auto& last = message[(group - 1) & 3];
        current = _mm_sha256msg2_epu32(
            _mm_add_epi32(_mm_sha256msg1_epu32(current, message[(group + 1) & 3]),
                          _mm_alignr_epi8(last, message[(group - 2) & 3], 4)),
            last);
      }
      const auto words =
          _mm_add_epi32(current, _mm_loadu_si128(reinterpret_cast<const __m128i*>(&kRound[std::size_t(group) * 4])));
      state1 = _mm_sha256rnds2_epu32(state1, state0, words);
      state0 = _mm_sha256rnds2_epu32(state0, state1, _mm_shuffle_epi32(words, 0x0E));
    }
    state0 = _mm_add_epi32(state0, abef);
    state1 = _mm_add_epi32(state1, cdgh);
  }
  tmp = _mm_shuffle_epi32(state0, 0x1B);        // FEBA
  state1 = _mm_shuffle_epi32(state1, 0xB1);     // DCHG
  state0 = _mm_blend_epi16(tmp, state1, 0xF0);  // DCBA
  state1 = _mm_alignr_epi8(state1, tmp, 8);     // HGFE
  _mm_storeu_si128(reinterpret_cast<__m128i*>(&h[0]), state0);
  _mm_storeu_si128(reinterpret_cast<__m128i*>(&h[4]), state1);
}
#endif
void blocks(std::array<std::uint32_t, 8>& h, const std::uint8_t* p, std::size_t count) noexcept {
#ifdef VECTO_SHA256_X86
  static const bool extensions = sha_extensions();
  if (extensions) return blocks_sha(h, p, count);
#endif
  for (; count > 0; --count, p += 64) block(h, p);
}
}  // namespace

void Sha256::update(std::span<const std::uint8_t> bytes) noexcept {
  length_ += bytes.size();
  if (buffered_) {
    const auto take = std::min(bytes.size(), pending_.size() - buffered_);
    std::copy_n(bytes.data(), take, pending_.data() + buffered_);
    buffered_ += take; bytes = bytes.subspan(take);
    if (buffered_ < pending_.size()) return;
    blocks(h_, pending_.data(), 1); buffered_ = 0;
  }
  const auto whole = bytes.size() / 64;
  blocks(h_, bytes.data(), whole);
  buffered_ = bytes.size() - whole * 64;
  std::copy_n(bytes.data() + whole * 64, buffered_, pending_.data());
}

std::string Sha256::hex() noexcept {
  std::array<std::uint8_t, 128> tail{};
  const std::size_t rest = buffered_ % pending_.size();  // Always below one block.
  std::copy_n(pending_.data(), rest, tail.data());
  tail[rest] = 0x80;
  const std::size_t length = rest < 56 ? 64 : 128;
  const std::uint64_t bits = length_ * 8;
  for (int i = 0; i < 8; ++i) tail[length - 1 - i] = std::uint8_t(bits >> (8 * i));
  blocks(h_, tail.data(), length / 64);
  static constexpr char digits[] = "0123456789abcdef";
  std::string hex;
  hex.reserve(64);
  for (const auto word : h_)
    for (int shift = 28; shift >= 0; shift -= 4) hex.push_back(digits[(word >> shift) & 15]);
  return hex;
}

std::string sha256_hex(std::span<const std::uint8_t> bytes) {
  Sha256 hash;
  hash.update(bytes);
  return hash.hex();
}
}  // namespace vecto::color::icc
