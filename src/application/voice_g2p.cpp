#include "voice_g2p.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <utility>

namespace vecto::application {
namespace {
// Kokoro v1.0's phoneme vocabulary (onnx-community/Kokoro-82M-v1.0-ONNX tokenizer.json, Apache-2.0).
// Id 0 ('$') pads both ends of every call and is never produced from text.
struct VocabEntry final {
  char32_t code;
  std::int64_t id;
};
constexpr std::array kVocab{
    VocabEntry{U';', 1},    VocabEntry{U':', 2},    VocabEntry{U',', 3},    VocabEntry{U'.', 4},
    VocabEntry{U'!', 5},    VocabEntry{U'?', 6},    VocabEntry{U'—', 9}, VocabEntry{U'…', 10},
    VocabEntry{U'"', 11},   VocabEntry{U'(', 12},   VocabEntry{U')', 13},   VocabEntry{U'“', 14},
    VocabEntry{U'”', 15}, VocabEntry{U' ', 16}, VocabEntry{U'̃', 17}, VocabEntry{U'ʣ', 18},
    VocabEntry{U'ʥ', 19}, VocabEntry{U'ʦ', 20}, VocabEntry{U'ʨ', 21}, VocabEntry{U'ᵝ', 22},
    VocabEntry{U'ꭧ', 23}, VocabEntry{U'A', 24},  VocabEntry{U'I', 25},   VocabEntry{U'O', 31},
    VocabEntry{U'Q', 33},   VocabEntry{U'S', 35},   VocabEntry{U'T', 36},   VocabEntry{U'W', 39},
    VocabEntry{U'Y', 41},   VocabEntry{U'ᵊ', 42}, VocabEntry{U'a', 43}, VocabEntry{U'b', 44},
    VocabEntry{U'c', 45},   VocabEntry{U'd', 46},   VocabEntry{U'e', 47},   VocabEntry{U'f', 48},
    VocabEntry{U'h', 50},   VocabEntry{U'i', 51},   VocabEntry{U'j', 52},   VocabEntry{U'k', 53},
    VocabEntry{U'l', 54},   VocabEntry{U'm', 55},   VocabEntry{U'n', 56},   VocabEntry{U'o', 57},
    VocabEntry{U'p', 58},   VocabEntry{U'q', 59},   VocabEntry{U'r', 60},   VocabEntry{U's', 61},
    VocabEntry{U't', 62},   VocabEntry{U'u', 63},   VocabEntry{U'v', 64},   VocabEntry{U'w', 65},
    VocabEntry{U'x', 66},   VocabEntry{U'y', 67},   VocabEntry{U'z', 68},   VocabEntry{U'ɑ', 69},
    VocabEntry{U'ɐ', 70}, VocabEntry{U'ɒ', 71}, VocabEntry{U'æ', 72}, VocabEntry{U'β', 75},
    VocabEntry{U'ɔ', 76}, VocabEntry{U'ɕ', 77}, VocabEntry{U'ç', 78}, VocabEntry{U'ɖ', 80},
    VocabEntry{U'ð', 81}, VocabEntry{U'ʤ', 82}, VocabEntry{U'ə', 83}, VocabEntry{U'ɚ', 85},
    VocabEntry{U'ɛ', 86}, VocabEntry{U'ɜ', 87}, VocabEntry{U'ɟ', 90}, VocabEntry{U'ɡ', 92},
    VocabEntry{U'ɥ', 99}, VocabEntry{U'ɨ', 101}, VocabEntry{U'ɪ', 102}, VocabEntry{U'ʝ', 103},
    VocabEntry{U'ɯ', 110}, VocabEntry{U'ɰ', 111}, VocabEntry{U'ŋ', 112}, VocabEntry{U'ɳ', 113},
    VocabEntry{U'ɲ', 114}, VocabEntry{U'ɴ', 115}, VocabEntry{U'ø', 116}, VocabEntry{U'ɸ', 118},
    VocabEntry{U'θ', 119}, VocabEntry{U'œ', 120}, VocabEntry{U'ɹ', 123}, VocabEntry{U'ɾ', 125},
    VocabEntry{U'ɻ', 126}, VocabEntry{U'ʁ', 128}, VocabEntry{U'ɽ', 129}, VocabEntry{U'ʂ', 130},
    VocabEntry{U'ʃ', 131}, VocabEntry{U'ʈ', 132}, VocabEntry{U'ʧ', 133}, VocabEntry{U'ʊ', 135},
    VocabEntry{U'ʋ', 136}, VocabEntry{U'ʌ', 138}, VocabEntry{U'ɣ', 139}, VocabEntry{U'ɤ', 140},
    VocabEntry{U'χ', 142}, VocabEntry{U'ʎ', 143}, VocabEntry{U'ʒ', 147}, VocabEntry{U'ʔ', 148},
    VocabEntry{U'ˈ', 156}, VocabEntry{U'ˌ', 157}, VocabEntry{U'ː', 158}, VocabEntry{U'ʰ', 162},
    VocabEntry{U'ʲ', 164}, VocabEntry{U'↓', 169}, VocabEntry{U'→', 171}, VocabEntry{U'↗', 172},
    VocabEntry{U'↘', 173}, VocabEntry{U'ᵻ', 177}};

std::optional<std::int64_t> vocab_id(char32_t code) {
  for (const auto& entry : kVocab) {
    if (entry.code == code) return entry.id;
  }
  return std::nullopt;
}

// Decodes one UTF-8 code point at `position` and advances it; invalid bytes become U+FFFD.
char32_t next_code(std::string_view text, std::size_t& position) {
  const auto lead = static_cast<unsigned char>(text[position++]);
  if (lead < 0x80) return lead;
  int extra = 0;
  char32_t code = 0;
  if ((lead & 0xE0) == 0xC0) {
    extra = 1;
    code = lead & 0x1F;
  } else if ((lead & 0xF0) == 0xE0) {
    extra = 2;
    code = lead & 0x0F;
  } else if ((lead & 0xF8) == 0xF0) {
    extra = 3;
    code = lead & 0x07;
  } else {
    return U'�';
  }
  for (int i = 0; i < extra; ++i) {
    if (position >= text.size()) return U'�';
    const auto byte = static_cast<unsigned char>(text[position]);
    if ((byte & 0xC0) != 0x80) return U'�';
    code = (code << 6) | (byte & 0x3F);
    ++position;
  }
  return code;
}

void append_utf8(std::string& out, char32_t code) {
  if (code < 0x80) {
    out += static_cast<char>(code);
  } else if (code < 0x800) {
    out += static_cast<char>(0xC0 | (code >> 6));
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else if (code < 0x10000) {
    out += static_cast<char>(0xE0 | (code >> 12));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (code >> 18));
    out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (code & 0x3F));
  }
}

std::vector<char32_t> codes_of(std::string_view text) {
  std::vector<char32_t> codes;
  std::size_t position = 0;
  while (position < text.size()) codes.push_back(next_code(text, position));
  return codes;
}

char32_t last_code(std::string_view text) {
  const auto codes = codes_of(text);
  return codes.empty() ? U'\0' : codes.back();
}

bool contains(std::u32string_view set, char32_t code) { return set.find(code) != std::u32string_view::npos; }

// ---- Dictionary JSON ----------------------------------------------------------------------

class DictionaryReader final {
 public:
  explicit DictionaryReader(std::string_view json) : json_(json) {}

  void read(VoiceDictionary& dictionary) {
    space();
    expect('{');
    space();
    if (consume('}')) return;
    for (;;) {
      auto word = string();
      space();
      expect(':');
      space();
      auto phonemes = entry();
      if (phonemes) dictionary.add(std::move(word), std::move(*phonemes));
      space();
      if (consume('}')) break;
      expect(',');
      space();
    }
    space();
    if (position_ != json_.size()) fail();
  }

 private:
  // A string, null, or an object of part of speech to string or null: its DEFAULT, else the first.
  std::optional<std::string> entry() {
    if (peek() == '"') return string();
    if (consume_literal("null")) return std::nullopt;
    expect('{');
    space();
    std::optional<std::string> chosen, first;
    if (consume('}')) return std::nullopt;
    for (;;) {
      const auto key = string();
      space();
      expect(':');
      space();
      std::optional<std::string> value;
      if (!consume_literal("null")) value = string();
      if (value && !first) first = value;
      if (value && key == "DEFAULT") chosen = value;
      space();
      if (consume('}')) break;
      expect(',');
      space();
    }
    return chosen ? chosen : first;
  }

  std::string string() {
    expect('"');
    std::string out;
    for (;;) {
      if (position_ >= json_.size()) fail();
      const char c = json_[position_++];
      if (c == '"') return out;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (position_ >= json_.size()) fail();
      const char escape = json_[position_++];
      switch (escape) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          char32_t code = hex4();
          if (code >= 0xD800 && code <= 0xDBFF && json_.substr(position_, 2) == "\\u") {
            position_ += 2;
            const char32_t low = hex4();
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
          }
          append_utf8(out, code);
          break;
        }
        default: fail();
      }
    }
  }

  char32_t hex4() {
    if (position_ + 4 > json_.size()) fail();
    char32_t code = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = json_[position_++];
      code <<= 4;
      if (c >= '0' && c <= '9') code |= char32_t(c - '0');
      else if (c >= 'a' && c <= 'f') code |= char32_t(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') code |= char32_t(c - 'A' + 10);
      else fail();
    }
    return code;
  }

  void space() {
    while (position_ < json_.size() && std::isspace(static_cast<unsigned char>(json_[position_]))) ++position_;
  }
  char peek() const { return position_ < json_.size() ? json_[position_] : '\0'; }
  bool consume(char c) {
    if (peek() != c) return false;
    ++position_;
    return true;
  }
  bool consume_literal(std::string_view literal) {
    if (json_.substr(position_, literal.size()) != literal) return false;
    position_ += literal.size();
    return true;
  }
  void expect(char c) {
    if (!consume(c)) fail();
  }
  [[noreturn]] void fail() const {
    throw std::runtime_error("The pronunciation dictionary is not valid (near byte " + std::to_string(position_) + ")");
  }

  std::string_view json_;
  std::size_t position_{};
};

// ---- Text normalization -------------------------------------------------------------------

constexpr std::array<std::string_view, 20> kOnes{
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
    "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
constexpr std::array<std::string_view, 10> kTens{
    "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

std::string below_thousand(std::uint64_t value) {
  std::string out;
  if (value >= 100) {
    out += kOnes[value / 100];
    out += " hundred";
    value %= 100;
    if (value) out += ' ';
  }
  if (value >= 20) {
    out += kTens[value / 10];
    if (value % 10) {
      out += ' ';
      out += kOnes[value % 10];
    }
  } else if (value || out.empty()) {
    out += kOnes[value];
  }
  return out;
}

std::string ordinal_words(std::uint64_t value) {
  auto words = voice_number_words(value);
  const auto space = words.find_last_of(' ');
  const auto last = space == std::string::npos ? words : words.substr(space + 1);
  const auto head = space == std::string::npos ? std::string() : words.substr(0, space + 1);
  static constexpr std::array<std::pair<std::string_view, std::string_view>, 9> kIrregular{{
      {"one", "first"}, {"two", "second"}, {"three", "third"}, {"five", "fifth"}, {"eight", "eighth"},
      {"nine", "ninth"}, {"twelve", "twelfth"}, {"zero", "zeroth"}, {"twenty", "twentieth"}}};
  for (const auto& [plain, ordinal] : kIrregular) {
    if (last == plain) return head + std::string(ordinal);
  }
  if (last.ends_with('y')) return head + last.substr(0, last.size() - 1) + "ieth";
  return words + "th";
}

// "1999" -> "nineteen ninety nine", "1900" -> "nineteen hundred", "2024" -> "twenty twenty four".
std::optional<std::string> year_words(std::uint64_t value) {
  if (value < 1100 || value > 2099 || (value >= 2000 && value < 2010)) return std::nullopt;
  const auto high = value / 100, low = value % 100;
  std::string out = below_thousand(high);
  if (low == 0) return out + " hundred";
  out += ' ';
  if (low < 10) out += "oh ";
  return out + below_thousand(low);
}

struct Replacement final {
  std::string_view from, to;
};
// Matched case-sensitively as whole words; the period is part of the abbreviation.
constexpr std::array kAbbreviations{
    Replacement{"Mr.", "Mister"},  Replacement{"Mrs.", "Missus"},   Replacement{"Ms.", "Miz"},
    Replacement{"Dr.", "Doctor"},  Replacement{"St.", "Saint"},     Replacement{"Jr.", "Junior"},
    Replacement{"Sr.", "Senior"},  Replacement{"vs.", "versus"},    Replacement{"etc.", "et cetera"},
    Replacement{"e.g.", "for example"}, Replacement{"i.e.", "that is"}, Replacement{"Prof.", "Professor"},
    Replacement{"Capt.", "Captain"}, Replacement{"Lt.", "Lieutenant"}, Replacement{"Sgt.", "Sergeant"}};

bool word_byte(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || static_cast<unsigned char>(c) >= 0x80;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Reads a number at `position`: digits with optional thousands commas and one decimal part.
std::string number_at(std::string_view text, std::size_t& position) {
  std::string integer, fraction;
  bool commas = false;
  while (position < text.size()) {
    const char c = text[position];
    if (is_digit(c)) {
      integer += c;
      ++position;
    } else if (c == ',' && !integer.empty() && position + 3 < text.size() && is_digit(text[position + 1]) &&
               is_digit(text[position + 2]) && is_digit(text[position + 3]) &&
               (position + 4 >= text.size() || !is_digit(text[position + 4]))) {
      // A thousands separator: exactly three digits follow.
      commas = true;
      ++position;
    } else {
      break;
    }
  }
  if (position + 1 < text.size() && text[position] == '.' && is_digit(text[position + 1])) {
    ++position;
    while (position < text.size() && is_digit(text[position])) fraction += text[position++];
  }
  // Very long digit runs are read digit by digit.
  if (integer.size() > 15) {
    std::string out;
    for (const char c : integer) {
      if (!out.empty()) out += ' ';
      out += kOnes[std::size_t(c - '0')];
    }
    return out;
  }
  const std::uint64_t value = integer.empty() ? 0 : std::stoull(integer);
  std::string out;
  // Ordinals: 1st, 2nd, 3rd, 4th.
  const auto rest = text.substr(position, 2);
  const bool ordinal = fraction.empty() && (rest == "st" || rest == "nd" || rest == "rd" || rest == "th") &&
                       (position + 2 >= text.size() || !word_byte(text[position + 2]));
  if (ordinal) {
    position += 2;
    return ordinal_words(value);
  }
  const auto year = (!commas && fraction.empty() && integer.size() == 4) ? year_words(value) : std::nullopt;
  out = year ? *year : voice_number_words(value);
  if (!fraction.empty()) {
    out += " point";
    for (const char c : fraction) {
      out += ' ';
      out += kOnes[std::size_t(c - '0')];
    }
  }
  return out;
}
}  // namespace

// ---- Dictionary ---------------------------------------------------------------------------

VoiceDictionary VoiceDictionary::load(const std::filesystem::path& file) {
  std::ifstream stream(file, std::ios::binary);
  if (!stream) throw std::runtime_error("Cannot read the pronunciation dictionary " + file.filename().string());
  const std::string json((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
  return parse(json);
}

VoiceDictionary VoiceDictionary::parse(std::string_view json) {
  VoiceDictionary dictionary;
  dictionary.entries_.reserve(json.size() / 24);
  DictionaryReader(json).read(dictionary);
  return dictionary;
}

void VoiceDictionary::add(std::string word, std::string phonemes) { entries_[std::move(word)] = std::move(phonemes); }

const std::string* VoiceDictionary::find(std::string_view word) const {
  const auto found = entries_.find(std::string(word));
  return found == entries_.end() ? nullptr : &found->second;
}

// ---- Numbers ------------------------------------------------------------------------------

std::string voice_number_words(std::uint64_t value) {
  if (value == 0) return "zero";
  static constexpr std::array<std::string_view, 5> kScales{"", " thousand", " million", " billion", " trillion"};
  std::vector<std::string> groups;
  std::size_t scale = 0;
  while (value > 0 && scale < kScales.size()) {
    const auto group = value % 1000;
    if (group) groups.push_back(below_thousand(group) + std::string(kScales[scale]));
    value /= 1000;
    ++scale;
  }
  std::string out;
  for (auto it = groups.rbegin(); it != groups.rend(); ++it) {
    if (!out.empty()) out += ' ';
    out += *it;
  }
  return out;
}

std::string voice_normalize_text(std::string_view text) {
  std::string out;
  out.reserve(text.size() + 16);
  std::size_t position = 0;
  while (position < text.size()) {
    const bool word_start = position == 0 || !word_byte(text[position - 1]);
    if (word_start) {
      bool replaced = false;
      for (const auto& [from, to] : kAbbreviations) {
        if (text.substr(position, from.size()) == from &&
            (position + from.size() >= text.size() || !word_byte(text[position + from.size()]))) {
          out += to;
          position += from.size();
          replaced = true;
          break;
        }
      }
      if (replaced) continue;
    }
    const char c = text[position];
    if (c == '$' && position + 1 < text.size() && is_digit(text[position + 1])) {
      ++position;
      const auto amount = number_at(text, position);
      out += amount;
      out += amount == "one" ? " dollar" : " dollars";
      continue;
    }
    if (is_digit(c) && word_start) {
      out += number_at(text, position);
      // Clock times: "7:30" -> "seven thirty", "7:05" -> "seven oh five", "7:00" -> "seven o'clock".
      if (position + 2 < text.size() && text[position] == ':' && is_digit(text[position + 1]) &&
          is_digit(text[position + 2]) &&
          (position + 3 >= text.size() || !is_digit(text[position + 3]))) {
        const auto minutes = std::uint64_t((text[position + 1] - '0') * 10 + (text[position + 2] - '0'));
        position += 3;
        if (minutes == 0) out += " o'clock";
        else if (minutes < 10) out += " oh " + voice_number_words(minutes);
        else out += ' ' + voice_number_words(minutes);
        continue;
      }
      if (position < text.size() && text[position] == '%') {
        out += " percent";
        ++position;
      }
      continue;
    }
    if (c == '&') {
      out += " and ";
      ++position;
      continue;
    }
    if (c == '%') {
      out += " percent";
      ++position;
      continue;
    }
    if (c == '+' && (position + 1 >= text.size() || !is_digit(text[position + 1]))) {
      out += " plus ";
      ++position;
      continue;
    }
    if (c == '@') {
      out += " at ";
      ++position;
      continue;
    }
    out += c;
    ++position;
  }
  return out;
}

// ---- G2P ----------------------------------------------------------------------------------

VoiceG2p::VoiceG2p(VoiceDictionary gold, VoiceDictionary silver, bool british)
    : gold_(std::move(gold)), silver_(std::move(silver)), british_(british) {}

const std::string* VoiceG2p::lookup(std::string_view word) const {
  if (word.empty()) return nullptr;
  std::string lower(word), title(word);
  std::ranges::transform(lower, lower.begin(), [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); });
  title = lower;
  title[0] = char(std::toupper(static_cast<unsigned char>(title[0])));
  for (const std::string_view form : {std::string_view(word), std::string_view(lower), std::string_view(title)}) {
    if (const auto* found = gold_.find(form)) return found;
    if (const auto* found = silver_.find(form)) return found;
  }
  return nullptr;
}

namespace {
// misaki's suffix rules, applied to the stem's phonemes.
std::string plural_s(std::string stem, bool british) {
  const auto last = last_code(stem);
  if (contains(U"ptkfθ", last)) return stem + "s";
  if (contains(U"szʃʒʧʤ", last)) return stem + (british ? "ɪz" : "ᵻz");
  return stem + "z";
}
std::string past_ed(std::string stem, bool british) {
  const auto last = last_code(stem);
  if (contains(U"td", last)) return stem + (british ? "ɪd" : "ᵻd");
  if (contains(U"pkfθʃsʧ", last)) return stem + "t";
  return stem + "d";
}
}  // namespace

// Suffixes misaki strips when a word is missing: -'s, -s/-es/-ies, -ed, -ing (with a silent e or a
// doubled consonant restored). Empty when no stem is known.
std::string VoiceG2p::stemmed(std::string_view word) const {
  const auto try_stem = [&](std::string_view stem) -> const std::string* {
    return stem.size() >= 2 ? lookup(stem) : nullptr;
  };
  if (word.size() > 2 && (word.ends_with("'s") || word.ends_with("'S"))) {
    const auto stem = word.substr(0, word.size() - 2);
    if (const auto* found = lookup(stem)) return plural_s(*found, british_);
    const auto inner = stemmed(stem);
    if (!inner.empty()) return plural_s(inner, british_);
  }
  if (word.size() > 2 && word.ends_with("s'")) {
    if (const auto* found = lookup(word.substr(0, word.size() - 1))) return *found;
  }
  if (word.size() > 3 && (word.ends_with('s') || word.ends_with('S')) && !word.ends_with("ss")) {
    if (word.ends_with("ies")) {
      const auto stem = std::string(word.substr(0, word.size() - 3)) + "y";
      if (const auto* found = try_stem(stem)) return plural_s(*found, british_);
    }
    if (const auto* found = try_stem(word.substr(0, word.size() - 1))) return plural_s(*found, british_);
    if (word.ends_with("es")) {
      if (const auto* found = try_stem(word.substr(0, word.size() - 2))) return plural_s(*found, british_);
    }
  }
  if (word.size() > 4 && word.ends_with("ed")) {
    if (const auto* found = try_stem(word.substr(0, word.size() - 1))) return past_ed(*found, british_);
    if (const auto* found = try_stem(word.substr(0, word.size() - 2))) return past_ed(*found, british_);
    if (word[word.size() - 3] == word[word.size() - 4]) {
      if (const auto* found = try_stem(word.substr(0, word.size() - 3))) return past_ed(*found, british_);
    }
    if (word.ends_with("ied")) {
      const auto stem = std::string(word.substr(0, word.size() - 3)) + "y";
      if (const auto* found = try_stem(stem)) return past_ed(*found, british_);
    }
  }
  if (word.size() > 5 && word.ends_with("ing")) {
    const auto base = word.substr(0, word.size() - 3);
    if (const auto* found = try_stem(base)) return *found + "ɪŋ";
    if (const auto* found = try_stem(std::string(base) + "e")) return *found + "ɪŋ";
    if (base.size() > 2 && base[base.size() - 1] == base[base.size() - 2]) {
      if (const auto* found = try_stem(base.substr(0, base.size() - 1))) return *found + "ɪŋ";
    }
  }
  return {};
}

// Letter names from the dictionary ("A" -> ˈA), joined by spaces; other characters are skipped.
std::string VoiceG2p::spelled(std::string_view word) const {
  std::string out;
  for (const char c : word) {
    if (!std::isalpha(static_cast<unsigned char>(c))) continue;
    const std::string letter(1, char(std::toupper(static_cast<unsigned char>(c))));
    const auto* found = gold_.find(letter);
    if (!found) found = silver_.find(letter);
    if (!found) continue;
    if (!out.empty()) out += ' ';
    out += *found;
  }
  return out;
}

std::string VoiceG2p::word_phonemes(std::string_view word, std::vector<std::string>& unknown) const {
  if (word == "a") return "ɐ";
  if (const auto* found = lookup(word)) return *found;
  auto stem = stemmed(word);
  if (!stem.empty()) return stem;
  // Hyphenated and slash-joined words are read part by part.
  for (const char separator : {'-', '/'}) {
    if (word.find(separator) == std::string_view::npos) continue;
    std::string out;
    std::size_t start = 0;
    while (start <= word.size()) {
      const auto end = std::min(word.find(separator, start), word.size());
      const auto part = word.substr(start, end - start);
      if (!part.empty()) {
        const auto phonemes = word_phonemes(part, unknown);
        if (!phonemes.empty()) {
          if (!out.empty()) out += ' ';
          out += phonemes;
        }
      }
      start = end + 1;
    }
    return out;
  }
  // Without the apostrophe ("rock'n'roll").
  if (word.find('\'') != std::string_view::npos) {
    std::string bare(word);
    std::erase(bare, '\'');
    if (const auto* found = lookup(bare)) return *found;
  }
  const bool has_letters = std::ranges::any_of(word, [](char c) { return std::isalpha(static_cast<unsigned char>(c)); });
  if (has_letters) unknown.emplace_back(word);
  return spelled(word);
}

VoicePhonemes VoiceG2p::convert(std::string_view text) const {
  const auto normalized = voice_normalize_text(text);
  // Pieces: a word, or punctuation Kokoro reads (one vocabulary character).
  struct Piece final {
    std::string text;
    bool word{};
  };
  std::vector<Piece> pieces;
  const auto punctuation = [&](std::string mark) {
    pieces.push_back({std::move(mark), false});
  };
  std::size_t position = 0;
  std::string word;
  const auto flush_word = [&] {
    // Apostrophes and hyphens hang on a word only between letters (or as a plural possessive).
    while (!word.empty() && (word.front() == '\'' || word.front() == '-')) word.erase(word.begin());
    while (!word.empty() && (word.back() == '-' || (word.back() == '\'' && !word.ends_with("s'")))) word.pop_back();
    if (!word.empty()) pieces.push_back({word, true});
    word.clear();
  };
  while (position < normalized.size()) {
    const auto start = position;
    const char32_t code = next_code(normalized, position);
    const bool letter = (code < 0x80 && std::isalnum(static_cast<int>(code))) ||
                        (code >= 0xC0 && code < 0x2000 && code != U'×' && code != U'÷');
    if (letter) {
      word.append(normalized, start, position - start);
      continue;
    }
    if (code == U'\'' || code == U'’' || code == U'‘') {
      word += '\'';
      continue;
    }
    if (code == U'-' && !word.empty() && position < normalized.size() && word_byte(normalized[position])) {
      word += '-';
      continue;
    }
    if (code == U'/' && !word.empty() && position < normalized.size() && word_byte(normalized[position])) {
      word += '/';
      continue;
    }
    flush_word();
    switch (code) {
      case U'.':
        if (normalized.substr(position, 2) == "..") {
          position += 2;
          punctuation("…");
        } else {
          punctuation(".");
        }
        break;
      case U'!': case U'?': case U',': case U';': case U':': case U'(': case U')':
        punctuation(std::string(1, static_cast<char>(code)));
        break;
      case U'…': punctuation("…"); break;
      case U'—': case U'–': punctuation("—"); break;
      case U'-':
        if (normalized.substr(position, 1) == "-") ++position;
        punctuation("—");
        break;
      case U'"': case U'“': case U'”': punctuation("\""); break;
      default: break;
    }
  }
  flush_word();

  VoicePhonemes result;
  std::vector<std::string> spoken(pieces.size());
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    if (pieces[i].word) spoken[i] = word_phonemes(pieces[i].text, result.unknown_words);
  }
  // "the" before a vowel sound is ði, else ðə.
  constexpr std::u32string_view kVowels = U"AIOQWYaeiouæɑɐɒɔəɚɛɜɪʊʌᵊ";
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    if (!pieces[i].word) continue;
    std::string lower = pieces[i].text;
    std::ranges::transform(lower, lower.begin(), [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); });
    if (lower != "the") continue;
    bool vowel = false;
    for (std::size_t j = i + 1; j < pieces.size(); ++j) {
      if (!pieces[j].word) break;
      for (const char32_t code : codes_of(spoken[j])) {
        if (code == U'ˈ' || code == U'ˌ') continue;
        vowel = contains(kVowels, code);
        break;
      }
      break;
    }
    spoken[i] = vowel ? "ði" : "ðə";
  }
  // Words are separated by spaces; punctuation joins the word before it.
  std::string& out = result.phonemes;
  for (std::size_t i = 0; i < pieces.size(); ++i) {
    const bool opening = !pieces[i].word && (pieces[i].text == "(" ||
                                             (pieces[i].text == "\"" && (i + 1 < pieces.size() && pieces[i + 1].word) &&
                                              (i == 0 || !pieces[i - 1].word)));
    const auto& piece = pieces[i].word ? spoken[i] : pieces[i].text;
    if (piece.empty()) continue;
    const bool joins = !pieces[i].word && !opening;
    if (!out.empty() && !joins && !out.ends_with(' ') && !out.ends_with('(') && !out.ends_with('"')) out += ' ';
    if (!out.empty() && opening && !out.ends_with(' ')) out += ' ';
    out += piece;
  }
  // Keep only what Kokoro's vocabulary has.
  std::string filtered;
  position = 0;
  while (position < out.size()) {
    const char32_t code = next_code(out, position);
    if (vocab_id(code)) append_utf8(filtered, code);
  }
  out = std::move(filtered);
  return result;
}

// ---- Tokens -------------------------------------------------------------------------------

std::vector<std::int64_t> voice_tokens(std::string_view phonemes) {
  std::vector<std::int64_t> ids;
  std::size_t position = 0;
  while (position < phonemes.size()) {
    if (const auto id = vocab_id(next_code(phonemes, position))) ids.push_back(*id);
  }
  return ids;
}

std::vector<std::string> voice_chunks(std::string_view phonemes, std::size_t limit) {
  limit = std::max<std::size_t>(limit, 8);
  // Units: sentences (ending . ! ? …), each later split at clause marks, then spaces, when too long.
  const auto codes = codes_of(phonemes);
  const auto split_at = [&](std::size_t begin, std::size_t end, std::u32string_view marks) {
    std::vector<std::pair<std::size_t, std::size_t>> parts;
    std::size_t start = begin;
    for (std::size_t i = begin; i < end; ++i) {
      if (contains(marks, codes[i])) {
        parts.emplace_back(start, i + 1);
        start = i + 1;
      }
    }
    if (start < end) parts.emplace_back(start, end);
    return parts;
  };
  std::vector<std::pair<std::size_t, std::size_t>> units;
  for (const auto& sentence : split_at(0, codes.size(), U".!?…")) {
    if (sentence.second - sentence.first <= limit) {
      units.push_back(sentence);
      continue;
    }
    for (const auto& clause : split_at(sentence.first, sentence.second, U",;:—")) {
      if (clause.second - clause.first <= limit) {
        units.push_back(clause);
        continue;
      }
      for (const auto& word : split_at(clause.first, clause.second, U" ")) {
        // A single word longer than the limit is cut.
        for (std::size_t start = word.first; start < word.second; start += limit) {
          units.emplace_back(start, std::min(word.second, start + limit));
        }
      }
    }
  }
  std::vector<std::string> chunks;
  std::u32string current;
  const auto emit = [&] {
    while (!current.empty() && current.front() == U' ') current.erase(current.begin());
    while (!current.empty() && current.back() == U' ') current.pop_back();
    if (!current.empty()) {
      std::string text;
      for (const char32_t code : current) append_utf8(text, code);
      chunks.push_back(std::move(text));
    }
    current.clear();
  };
  for (const auto& [begin, end] : units) {
    if (current.size() + (end - begin) > limit) emit();
    current.append(codes.begin() + static_cast<std::ptrdiff_t>(begin), codes.begin() + static_cast<std::ptrdiff_t>(end));
  }
  emit();
  return chunks;
}
}  // namespace vecto::application
