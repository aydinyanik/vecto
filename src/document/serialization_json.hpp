#pragma once
using vecto::core::Json;

class JsonParser final {
 public:
  explicit JsonParser(std::string_view source) : source_(source) {}

  bool parse(Json& output, std::string& error) {
    skip_space();
    if (!value(output, error)) return false;
    skip_space();
    if (position_ != source_.size()) return fail(error, "trailing data after JSON value");
    return true;
  }

 private:
  bool value(Json& output, std::string& error, std::size_t depth = 0) {
    if (position_ >= source_.size()) return fail(error, "unexpected end of JSON");
    const char current = source_[position_];
    if (current == '{' || current == '[') {
      // Bound both parser recursion and destruction of the resulting Json tree.
      if (depth >= 256) return fail(error, "JSON container nesting exceeds 256 levels");
      return current == '{' ? object(output, error, depth + 1) : array(output, error, depth + 1);
    }
    if (current == '"') {
      output.kind = Json::Kind::string;
      return string(output.string, error);
    }
    if (current == 't' || current == 'f') return boolean(output, error);
    if (current == 'n') {
      if (source_.substr(position_, 4) != "null") return fail(error, "invalid null literal");
      position_ += 4;
      output.kind = Json::Kind::null;
      return true;
    }
    return number(output, error);
  }

  bool object(Json& output, std::string& error, std::size_t depth) {
    output.kind = Json::Kind::object;
    ++position_;
    skip_space();
    if (consume('}')) return true;
    while (true) {
      std::string key;
      if (!string(key, error)) return false;
      skip_space();
      if (!consume(':')) return fail(error, "expected ':' after object key");
      skip_space();
      Json child;
      if (!value(child, error, depth)) return false;
      if (!output.object.emplace(std::move(key), std::move(child)).second) {
        return fail(error, "duplicate object key");
      }
      skip_space();
      if (consume('}')) return true;
      if (!consume(',')) return fail(error, "expected ',' or '}' in object");
      skip_space();
    }
  }

  bool array(Json& output, std::string& error, std::size_t depth) {
    output.kind = Json::Kind::array;
    ++position_;
    skip_space();
    if (consume(']')) return true;
    while (true) {
      Json child;
      if (!value(child, error, depth)) return false;
      output.array.push_back(std::move(child));
      skip_space();
      if (consume(']')) return true;
      if (!consume(',')) return fail(error, "expected ',' or ']' in array");
      skip_space();
    }
  }

  bool string(std::string& output, std::string& error) {
    if (!consume('"')) return fail(error, "expected JSON string");
    while (position_ < source_.size()) {
      const char value = source_[position_++];
      if (value == '"') return true;
      if (static_cast<unsigned char>(value) < 0x20U) {
        return fail(error, "control character in JSON string");
      }
      if (value != '\\') {
        output.push_back(value);
        continue;
      }
      if (position_ >= source_.size()) return fail(error, "unterminated JSON escape");
      const char escaped = source_[position_++];
      switch (escaped) {
        case '"': output.push_back('"'); break;
        case '\\': output.push_back('\\'); break;
        case '/': output.push_back('/'); break;
        case 'b': output.push_back('\b'); break;
        case 'f': output.push_back('\f'); break;
        case 'n': output.push_back('\n'); break;
        case 'r': output.push_back('\r'); break;
        case 't': output.push_back('\t'); break;
        case 'u': {
          if (position_ + 4 > source_.size()) return fail(error, "short Unicode escape");
          unsigned code{};
          for (int index = 0; index < 4; ++index) {
            const char digit = source_[position_++];
            code <<= 4U;
            if (digit >= '0' && digit <= '9') code += static_cast<unsigned>(digit - '0');
            else if (digit >= 'a' && digit <= 'f') code += static_cast<unsigned>(digit - 'a' + 10);
            else if (digit >= 'A' && digit <= 'F') code += static_cast<unsigned>(digit - 'A' + 10);
            else return fail(error, "invalid Unicode escape");
          }
          if (code > 0x7fU) return fail(error, "only escaped control bytes are supported");
          output.push_back(static_cast<char>(code));
          break;
        }
        default: return fail(error, "unsupported JSON escape");
      }
    }
    return fail(error, "unterminated JSON string");
  }

  bool boolean(Json& output, std::string& error) {
    output.kind = Json::Kind::boolean;
    if (source_.substr(position_, 4) == "true") {
      output.boolean = true;
      position_ += 4;
      return true;
    }
    if (source_.substr(position_, 5) == "false") {
      position_ += 5;
      return true;
    }
    return fail(error, "invalid Boolean literal");
  }

  bool number(Json& output, std::string& error) {
    const std::size_t start = position_;
    while (position_ < source_.size()) {
      const char value = source_[position_];
      if ((value >= '0' && value <= '9') || value == '-' || value == '+' || value == '.' ||
          value == 'e' || value == 'E') {
        ++position_;
      } else {
        break;
      }
    }
    if (start == position_) return fail(error, "expected JSON value");
    const auto token = source_.substr(start, position_ - start);
    double result{};
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != token.data() + token.size() ||
        !is_finite(result)) {
      return fail(error, "invalid finite JSON number");
    }
    output.kind = Json::Kind::number;
    output.number = result;
    return true;
  }

  bool consume(char expected) noexcept {
    if (position_ < source_.size() && source_[position_] == expected) {
      ++position_;
      return true;
    }
    return false;
  }

  void skip_space() noexcept {
    while (position_ < source_.size() &&
           (source_[position_] == ' ' || source_[position_] == '\n' ||
            source_[position_] == '\r' || source_[position_] == '\t')) {
      ++position_;
    }
  }

  bool fail(std::string& error, std::string message) const {
    error = std::move(message) + " at byte " + std::to_string(position_);
    return false;
  }

  std::string_view source_;
  std::size_t position_{};
};
