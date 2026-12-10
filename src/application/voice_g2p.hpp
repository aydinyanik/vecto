#pragma once
// English text to Kokoro phonemes, after misaki (Apache-2.0): pronunciation dictionaries (gold,
// then silver), simple suffix and possessive rules, numbers spoken as words, and letters spelled
// out for words no dictionary knows. No espeak. The dictionaries are misaki's us_*.json/gb_*.json.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::application {
// Kokoro takes at most this many phoneme tokens per call (its style table has 510 rows).
inline constexpr std::size_t kVoiceMaxTokens = 510;

// One misaki dictionary: word to phonemes. An entry with parts of speech keeps its "DEFAULT".
class VoiceDictionary final {
 public:
  VoiceDictionary() = default;
  // Throws std::runtime_error when the file cannot be read or is not a misaki dictionary.
  static VoiceDictionary load(const std::filesystem::path& file);
  // Parses misaki's JSON: an object whose values are a string, null, or an object of those.
  static VoiceDictionary parse(std::string_view json);
  void add(std::string word, std::string phonemes);
  [[nodiscard]] const std::string* find(std::string_view word) const;
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

 private:
  std::unordered_map<std::string, std::string> entries_;
};

struct VoicePhonemes final {
  std::string phonemes;  // UTF-8, only characters Kokoro's vocabulary has
  std::vector<std::string> unknown_words;
};

// Gold first, then silver. `british` picks GB rules (ɪz/ɪd endings and əʊ).
class VoiceG2p final {
 public:
  VoiceG2p(VoiceDictionary gold, VoiceDictionary silver, bool british);
  [[nodiscard]] VoicePhonemes convert(std::string_view text) const;

 private:
  [[nodiscard]] const std::string* lookup(std::string_view word) const;
  [[nodiscard]] std::string word_phonemes(std::string_view word, std::vector<std::string>& unknown) const;
  [[nodiscard]] std::string stemmed(std::string_view word) const;
  [[nodiscard]] std::string spelled(std::string_view word) const;

  VoiceDictionary gold_, silver_;
  bool british_{};
};

// Numbers, symbols and common abbreviations as words ("12" -> "twelve", "3.5" -> "three point five",
// "1st" -> "first", "%" -> "percent", "&" -> "and"). Other text passes through.
[[nodiscard]] std::string voice_normalize_text(std::string_view text);
[[nodiscard]] std::string voice_number_words(std::uint64_t value);

// Kokoro vocabulary ids for phonemes; characters outside it are dropped.
[[nodiscard]] std::vector<std::int64_t> voice_tokens(std::string_view phonemes);

// Splits phonemes into pieces of at most `limit` tokens, preferring sentence ends, then clause
// punctuation, then spaces. Each piece is trimmed of surrounding spaces; empty pieces are dropped.
[[nodiscard]] std::vector<std::string> voice_chunks(std::string_view phonemes, std::size_t limit = kVoiceMaxTokens);
}  // namespace vecto::application
