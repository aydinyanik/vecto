#include "json_value.hpp"

#include <cstdint>

namespace vecto_runtime::tools::json {

Value::Value() = default;
Value::~Value() = default;
Value::Value(const Value&) = default;
Value::Value(Value&&) noexcept = default;
Value& Value::operator=(const Value&) = default;
Value& Value::operator=(Value&&) noexcept = default;

namespace {

constexpr int kMaximumDepth = 64;

class Parser final {
 public:
  explicit Parser(std::string_view text) : text_(text) {}

  bool document(Value& out, std::string& error) {
    skip_space();
    if (!value(out, 0)) {
      error = error_;
      return false;
    }
    skip_space();
    if (position_ != text_.size()) {
      fail("unexpected text after the document");
      error = error_;
      return false;
    }
    return true;
  }

 private:
  bool fail(const std::string& message) {
    if (error_.empty()) {
      error_ = "line " + std::to_string(line_) + ", column " + std::to_string(column()) + ": " + message;
    }
    return false;
  }

  std::size_t column() const {
    return position_ - line_start_ + 1;
  }

  void skip_space() {
    while (position_ < text_.size()) {
      const char character = text_[position_];
      if (character == '\n') {
        ++line_;
        line_start_ = position_ + 1;
      } else if (character != ' ' && character != '\t' && character != '\r') {
        return;
      }
      ++position_;
    }
  }

  bool literal(std::string_view word) {
    if (text_.substr(position_, word.size()) != word) {
      return fail("unknown literal");
    }
    position_ += word.size();
    return true;
  }

  bool value(Value& out, int depth) {
    if (depth > kMaximumDepth) {
      return fail("nesting is too deep");
    }
    out.line = line_;
    out.column = column();
    if (position_ >= text_.size()) {
      return fail("unexpected end of text");
    }
    const char character = text_[position_];
    switch (character) {
      case '{':
        return object(out, depth);
      case '[':
        return array(out, depth);
      case '"':
        out.type = Type::string;
        return string(out.text);
      case 't':
        out.type = Type::boolean;
        out.boolean = true;
        return literal("true");
      case 'f':
        out.type = Type::boolean;
        out.boolean = false;
        return literal("false");
      case 'n':
        out.type = Type::null;
        return literal("null");
      default:
        return number(out);
    }
  }

  bool object(Value& out, int depth) {
    out.type = Type::object;
    ++position_;
    skip_space();
    if (position_ < text_.size() && text_[position_] == '}') {
      ++position_;
      return true;
    }
    while (true) {
      skip_space();
      if (position_ >= text_.size() || text_[position_] != '"') {
        return fail("expected a member name");
      }
      std::string key;
      if (!string(key)) {
        return false;
      }
      skip_space();
      if (position_ >= text_.size() || text_[position_] != ':') {
        return fail("expected ':'");
      }
      ++position_;
      skip_space();
      out.members.emplace_back(std::move(key), Value{});
      if (!value(out.members.back().second, depth + 1)) {
        return false;
      }
      skip_space();
      if (position_ < text_.size() && text_[position_] == ',') {
        ++position_;
        continue;
      }
      if (position_ < text_.size() && text_[position_] == '}') {
        ++position_;
        return true;
      }
      return fail("expected ',' or '}'");
    }
  }

  bool array(Value& out, int depth) {
    out.type = Type::array;
    ++position_;
    skip_space();
    if (position_ < text_.size() && text_[position_] == ']') {
      ++position_;
      return true;
    }
    while (true) {
      skip_space();
      out.items.emplace_back();
      if (!value(out.items.back(), depth + 1)) {
        return false;
      }
      skip_space();
      if (position_ < text_.size() && text_[position_] == ',') {
        ++position_;
        continue;
      }
      if (position_ < text_.size() && text_[position_] == ']') {
        ++position_;
        return true;
      }
      return fail("expected ',' or ']'");
    }
  }

  bool digits() {
    const std::size_t start = position_;
    while (position_ < text_.size() && text_[position_] >= '0' && text_[position_] <= '9') {
      ++position_;
    }
    return position_ > start;
  }

  bool number(Value& out) {
    const std::size_t start = position_;
    if (text_[position_] == '-') {
      ++position_;
    }
    if (position_ < text_.size() && text_[position_] == '0') {
      ++position_;
    } else if (!digits()) {
      return fail("invalid value");
    }
    if (position_ < text_.size() && text_[position_] == '.') {
      ++position_;
      if (!digits()) {
        return fail("invalid number");
      }
    }
    if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
      ++position_;
      if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) {
        ++position_;
      }
      if (!digits()) {
        return fail("invalid number");
      }
    }
    out.type = Type::number;
    out.text.assign(text_.substr(start, position_ - start));
    return true;
  }

  bool hex4(std::uint32_t& code) {
    if (text_.size() - position_ < 4) {
      return fail("incomplete \\u escape");
    }
    code = 0;
    for (int index = 0; index < 4; ++index) {
      const char character = text_[position_++];
      code <<= 4;
      if (character >= '0' && character <= '9') {
        code |= static_cast<std::uint32_t>(character - '0');
      } else if (character >= 'a' && character <= 'f') {
        code |= static_cast<std::uint32_t>(character - 'a' + 10);
      } else if (character >= 'A' && character <= 'F') {
        code |= static_cast<std::uint32_t>(character - 'A' + 10);
      } else {
        return fail("invalid \\u escape");
      }
    }
    return true;
  }

  static void append_utf8(std::string& out, std::uint32_t code) {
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

  bool string(std::string& out) {
    ++position_;  // opening quote
    out.clear();
    while (true) {
      if (position_ >= text_.size()) {
        return fail("unterminated string");
      }
      const char character = text_[position_++];
      if (character == '"') {
        return true;
      }
      if (static_cast<unsigned char>(character) < 0x20) {
        return fail("control character in a string");
      }
      if (character != '\\') {
        out += character;
        continue;
      }
      if (position_ >= text_.size()) {
        return fail("unterminated escape");
      }
      const char escape = text_[position_++];
      switch (escape) {
        case '"':
        case '\\':
        case '/':
          out += escape;
          break;
        case 'b':
          out += '\b';
          break;
        case 'f':
          out += '\f';
          break;
        case 'n':
          out += '\n';
          break;
        case 'r':
          out += '\r';
          break;
        case 't':
          out += '\t';
          break;
        case 'u': {
          std::uint32_t code = 0;
          if (!hex4(code)) {
            return false;
          }
          if (code >= 0xD800 && code <= 0xDBFF) {
            std::uint32_t low = 0;
            if (text_.substr(position_, 2) != "\\u") {
              return fail("unpaired surrogate escape");
            }
            position_ += 2;
            if (!hex4(low) || low < 0xDC00 || low > 0xDFFF) {
              return fail("unpaired surrogate escape");
            }
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
          } else if (code >= 0xDC00 && code <= 0xDFFF) {
            return fail("unpaired surrogate escape");
          }
          append_utf8(out, code);
          break;
        }
        default:
          return fail("invalid escape");
      }
    }
  }

  std::string_view text_;
  std::size_t position_ = 0;
  std::size_t line_ = 1;
  std::size_t line_start_ = 0;
  std::string error_;
};

}  // namespace

bool parse(std::string_view text, Value& out, std::string& error) {
  out = Value{};
  return Parser(text).document(out, error);
}

}  // namespace vecto_runtime::tools::json
