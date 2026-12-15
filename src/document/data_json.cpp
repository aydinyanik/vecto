// JSON Data Sources (docs/features/data-sources.md 4.5).
#include "vecto/core/data_json.hpp"

#include <algorithm>
#include <charconv>
#include <deque>
#include <unordered_map>
#include <variant>

namespace vecto::core {
namespace {

constexpr std::size_t kMaxDepth = 256;
constexpr std::size_t kMaxVisitedContainers = 20'000;

using PathStep = std::variant<std::string, std::size_t>;

bool digits(std::string_view text) noexcept {
  return !text.empty() && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; });
}

std::optional<std::size_t> item_number(std::string_view text) noexcept {
  std::size_t value{};
  if (!digits(text)) return std::nullopt;
  const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
  if (parsed.ec != std::errc{}) return std::nullopt;
  return value;
}

// A key that a path can hold without quotes.
bool plain_key(std::string_view key) noexcept {
  if (key.empty() || key == "$" || key.front() == ' ' || key.back() == ' ') return false;
  return std::ranges::none_of(key, [](char c) {
    return c == '.' || c == '[' || c == ']' || c == '"' || static_cast<unsigned char>(c) < 0x20;
  });
}

std::string member_path(const std::string& parent, std::string_view key) {
  if (plain_key(key)) return parent.empty() ? std::string(key) : parent + "." + std::string(key);
  auto path = parent + "[\"";
  for (const char c : key) {
    if (c == '"' || c == '\\') path += '\\';
    path += c;
  }
  return path + "\"]";
}

std::string item_path(const std::string& parent, std::size_t item) {
  return parent + "[" + std::to_string(item) + "]";
}

std::optional<std::vector<PathStep>> parse_path(std::string_view path) {
  std::vector<PathStep> steps;
  if (path.size() > kDataJsonMaxPath) return std::nullopt;
  // "$" for the root is accepted, as other tools write it.
  if (path == "$") return steps;
  if (path.starts_with("$.") || path.starts_with("$[")) {
    path.remove_prefix(path[1] == '.' ? 2 : 1);
    if (path.empty()) return std::nullopt;
  }
  std::size_t at = 0;
  while (at < path.size()) {
    if (path[at] != '[') {
      const auto end = std::min(path.find_first_of(".[", at), path.size());
      if (end == at) return std::nullopt;
      steps.emplace_back(std::string(path.substr(at, end - at)));
      at = end;
    } else if (at + 1 < path.size() && path[at + 1] == '"') {
      std::string key;
      at += 2;
      while (at < path.size() && path[at] != '"') {
        if (path[at] == '\\' && at + 1 < path.size()) ++at;
        key += path[at++];
      }
      if (path.substr(at, 2) != "\"]") return std::nullopt;
      at += 2;
      steps.emplace_back(std::move(key));
    } else {
      const auto end = path.find(']', at);
      if (end == std::string_view::npos) return std::nullopt;
      const auto item = item_number(path.substr(at + 1, end - at - 1));
      if (!item) return std::nullopt;
      steps.emplace_back(*item);
      at = end + 1;
    }
    if (at == path.size()) break;
    if (path[at] == '.') {
      ++at;
      if (at == path.size() || path[at] == '[') return std::nullopt;
    } else if (path[at] != '[') {
      return std::nullopt;
    }
  }
  return steps;
}

bool container(DataJson::Kind kind) noexcept {
  return kind == DataJson::Kind::array || kind == DataJson::Kind::object;
}

void append_code_point(std::string& out, std::uint32_t code) {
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

}  // namespace

class DataJsonReader final {
 public:
  explicit DataJsonReader(DataJson& json) : json_(json), text_(json.source_) {}

  bool read(std::string& error) {
    skip_space();
    if (value(json_.root_, 0)) {
      skip_space();
      if (at_ != text_.size()) fail("there is more text after the JSON value");
    }
    if (message_.empty()) return true;
    const auto line = 1 + std::count(text_.begin(), text_.begin() + static_cast<std::ptrdiff_t>(std::min(at_, text_.size())), '\n');
    error = "Not valid JSON. Line " + std::to_string(line) + ": " + message_;
    return false;
  }

 private:
  using Kind = DataJson::Kind;
  using Span = DataJson::Span;

  bool fail(const char* message) {
    if (message_.empty()) message_ = message;
    return false;
  }

  void skip_space() {
    while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\r' || text_[at_] == '\n')) ++at_;
  }

  bool take(char c) {
    if (at_ >= text_.size() || text_[at_] != c) return false;
    ++at_;
    return true;
  }

  static Span span(std::size_t begin, std::size_t end, bool unescaped = false) {
    return {static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(end - begin), unescaped};
  }

  DataJson::Node add(DataJson::Entry entry) {
    json_.nodes_.push_back(entry);
    return static_cast<DataJson::Node>(json_.nodes_.size() - 1);
  }

  bool value(DataJson::Node& out, std::size_t depth) {
    if (at_ >= text_.size()) return fail("the text ends too early");
    const char c = text_[at_];
    if (c == '{' || c == '[') return children(out, c == '{', depth);
    DataJson::Entry entry;
    if (c == '"') {
      entry.kind = Kind::string;
      if (!string(entry.value)) return false;
    } else if (c == 't' || c == 'f' || c == 'n') {
      const std::string_view word = c == 't' ? "true" : c == 'f' ? "false" : "null";
      if (text_.substr(at_, word.size()) != word) return fail("expected a value");
      if (c != 'n') {
        entry.kind = Kind::boolean;
        entry.value = span(at_, at_ + word.size());
      }
      at_ += word.size();
    } else {
      entry.kind = Kind::number;
      if (!number(entry.value)) return false;
    }
    out = add(entry);
    return true;
  }

  bool children(DataJson::Node& out, bool object, std::size_t depth) {
    if (depth >= kMaxDepth) return fail("the data is nested more than 256 levels deep");
    const auto begin = at_++;
    const char close = object ? '}' : ']';
    std::vector<DataJson::Node> items;
    skip_space();
    if (!take(close)) {
      while (true) {
        Span key;
        if (object) {
          if (at_ >= text_.size() || text_[at_] != '"') return fail("expected a name in quotes");
          if (!string(key)) return false;
          skip_space();
          if (!take(':')) return fail("expected ':' after a name");
          skip_space();
        }
        DataJson::Node child{};
        if (!value(child, depth + 1)) return false;
        json_.nodes_[child].key = key;
        items.push_back(child);
        skip_space();
        if (take(close)) break;
        if (!take(',')) return fail(object ? "expected ',' or '}'" : "expected ',' or ']'");
        skip_space();
      }
    }
    DataJson::Entry entry;
    entry.kind = object ? Kind::object : Kind::array;
    entry.value = span(begin, at_);
    entry.first = static_cast<std::uint32_t>(json_.children_.size());
    entry.count = static_cast<std::uint32_t>(items.size());
    json_.children_.insert(json_.children_.end(), items.begin(), items.end());
    out = add(entry);
    return true;
  }

  bool number(Span& out) {
    const auto begin = at_;
    const auto is_digit = [&] { return at_ < text_.size() && text_[at_] >= '0' && text_[at_] <= '9'; };
    const auto run = [&] {
      const auto start = at_;
      while (is_digit()) ++at_;
      return at_ > start;
    };
    (void)take('-');
    if (!run()) return fail("expected a value");
    if (take('.') && !run()) return fail("a number has no digits after its point");
    if (take('e') || take('E')) {
      if (!take('+')) (void)take('-');
      if (!run()) return fail("a number has no digits in its exponent");
    }
    out = span(begin, at_);
    return true;
  }

  std::optional<std::uint32_t> hex() {
    if (at_ + 4 > text_.size()) return std::nullopt;
    std::uint32_t code{};
    const auto parsed = std::from_chars(text_.data() + at_, text_.data() + at_ + 4, code, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != text_.data() + at_ + 4) return std::nullopt;
    at_ += 4;
    return code;
  }

  bool escape(std::string& out) {
    if (at_ >= text_.size()) return fail("a text has no closing quote");
    const char c = text_[at_++];
    switch (c) {
      case '"':
      case '\\':
      case '/': out += c; return true;
      case 'b': out += '\b'; return true;
      case 'f': out += '\f'; return true;
      case 'n': out += '\n'; return true;
      case 'r': out += '\r'; return true;
      case 't': out += '\t'; return true;
      case 'u': break;
      default: return fail("a text has an unknown escape");
    }
    auto code = hex();
    if (!code) return fail("a text has an invalid \\u escape");
    if (*code >= 0xD800 && *code < 0xDC00 && text_.substr(at_, 2) == "\\u") {
      const auto after_high = at_;
      at_ += 2;
      const auto low = hex();
      if (!low) return fail("a text has an invalid \\u escape");
      if (*low >= 0xDC00 && *low < 0xE000) *code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
      else at_ = after_high;
    }
    // Half of a pair alone has no character.
    if (*code >= 0xD800 && *code < 0xE000) *code = 0xFFFD;
    append_code_point(out, *code);
    return true;
  }

  bool string(Span& out) {
    const auto begin = ++at_;
    while (at_ < text_.size() && text_[at_] != '"' && text_[at_] != '\\') {
      if (static_cast<unsigned char>(text_[at_]) < 0x20) return fail("a text has an unescaped line break or control character");
      ++at_;
    }
    if (at_ >= text_.size()) return fail("a text has no closing quote");
    if (text_[at_] == '"') {
      out = span(begin, at_++);
      return true;
    }
    auto& buffer = json_.unescaped_;
    const auto start = buffer.size();
    buffer += text_.substr(begin, at_ - begin);
    while (at_ < text_.size()) {
      const char c = text_[at_++];
      if (c == '"') {
        out = span(start, buffer.size(), true);
        return true;
      }
      if (static_cast<unsigned char>(c) < 0x20) return fail("a text has an unescaped line break or control character");
      if (c != '\\') buffer += c;
      else if (!escape(buffer)) return false;
    }
    return fail("a text has no closing quote");
  }

  DataJson& json_;
  std::string_view text_;
  std::size_t at_{};
  std::string message_;
};

std::shared_ptr<const DataJson> DataJson::parse(std::string text, std::string& error) {
  auto json = std::make_shared<DataJson>();
  json->source_ = std::move(text);
  if (!DataJsonReader(*json).read(error)) return nullptr;
  return json;
}

std::span<const DataJson::Node> DataJson::children(Node node) const noexcept {
  const auto& entry = nodes_[node];
  return std::span(children_).subspan(entry.first, entry.count);
}

std::string DataJson::text(Node node) const {
  const auto items = children(node);
  if (kind(node) != Kind::array || std::ranges::any_of(items, [&](Node item) { return container(kind(item)); }))
    return std::string(view(nodes_[node].value));
  std::string joined;
  for (const auto item : items) {
    if (item != items.front()) joined += ", ";
    joined += view(nodes_[item].value);
  }
  return joined;
}

std::optional<DataJson::Node> DataJson::find(std::string_view path) const {
  const auto steps = parse_path(path);
  if (!steps) return std::nullopt;
  auto node = root_;
  for (const auto& step : *steps) {
    const auto items = children(node);
    const auto* name = std::get_if<std::string>(&step);
    if (kind(node) == Kind::array) {
      const auto item = name ? item_number(*name) : std::optional(std::get<std::size_t>(step));
      if (!item || *item >= items.size()) return std::nullopt;
      node = items[*item];
    } else {
      const auto wanted = name ? *name : std::to_string(std::get<std::size_t>(step));
      const auto found = std::ranges::find_if(items, [&](Node item) { return key(item) == wanted; });
      if (kind(node) != Kind::object || found == items.end()) return std::nullopt;
      node = *found;
    }
  }
  return node;
}

bool valid_data_json_path(std::string_view path) { return parse_path(path).has_value(); }

std::vector<DataJsonArray> data_json_arrays(const DataJson& json) {
  std::vector<DataJsonArray> result;
  std::deque<std::pair<DataJson::Node, std::string>> waiting;
  if (container(json.kind(json.root()))) waiting.emplace_back(json.root(), std::string{});
  std::size_t visited = 0;
  while (!waiting.empty() && result.size() < kDataJsonListedArrays && visited++ < kMaxVisitedContainers) {
    const auto [node, path] = std::move(waiting.front());
    waiting.pop_front();
    const auto items = json.children(node);
    const bool array = json.kind(node) == DataJson::Kind::array;
    if (array) {
      const bool records = std::ranges::any_of(items, [&](DataJson::Node item) { return container(json.kind(item)); });
      result.push_back({path, items.size(), records});
    }
    const auto listed = array ? std::min(items.size(), kDataJsonListedItems) : items.size();
    for (std::size_t at = 0; at < listed; ++at) {
      if (!container(json.kind(items[at]))) continue;
      waiting.emplace_back(items[at], array ? item_path(path, at) : member_path(path, json.key(items[at])));
    }
  }
  return result;
}

std::string detect_data_json_records(const DataJson& json) {
  if (json.kind(json.root()) != DataJson::Kind::object) return {};
  const auto steps = [](const std::string& path) { return parse_path(path).value_or(std::vector<PathStep>{}).size(); };
  const DataJsonArray* best = nullptr;
  const auto arrays = data_json_arrays(json);
  for (const auto& array : arrays) {
    if (!array.records) continue;
    if (best && steps(array.path) > steps(best->path)) break;  // Outermost first.
    if (!best || array.items > best->items) best = &array;
  }
  return best ? best->path : std::string{};
}

std::vector<DataJsonValue> data_json_values(const DataJson& json, std::size_t limit) {
  std::vector<DataJsonValue> result;
  const auto visit = [&](auto&& self, DataJson::Node node, const std::string& path) -> void {
    if (result.size() >= limit) return;
    if (!container(json.kind(node))) {
      result.push_back({path, json.text(node)});
      return;
    }
    const auto items = json.children(node);
    const bool array = json.kind(node) == DataJson::Kind::array;
    const auto listed = array ? std::min(items.size(), kDataJsonListedItems) : items.size();
    for (std::size_t at = 0; at < listed && result.size() < limit; ++at)
      self(self, items[at], array ? item_path(path, at) : member_path(path, json.key(items[at])));
  };
  visit(visit, json.root(), {});
  return result;
}

DataJsonRows data_json_rows(const DataJson& json, std::string_view path, std::size_t max_cells) {
  using Kind = DataJson::Kind;
  DataJsonRows result;
  const auto node = json.find(path);
  if (!node || !container(json.kind(*node))) {
    const std::string shown(path);
    result.error = path.empty() ? "The JSON holds a single value, not records"
        : !node                 ? "Records: nothing at " + shown
                                : "Records: " + shown + " is a single value, not a list";
    return result;
  }
  const DataJson::Node single[] = {*node};
  const auto rows = json.kind(*node) == Kind::array ? json.children(*node) : std::span<const DataJson::Node>(single);
  const auto too_many = [&](std::size_t columns) { return columns > 0 && rows.size() > max_cells / columns; };
  const std::string cells_error = "The table has more than 4 million cells";

  if (!rows.empty() && std::ranges::all_of(rows, [&](DataJson::Node row) { return json.kind(row) == Kind::array; })) {
    std::size_t columns = 0;
    for (const auto row : rows) columns = std::max(columns, json.children(row).size());
    if (too_many(columns)) {
      result.error = cells_error;
      return result;
    }
    for (const auto row : rows) {
      auto& record = result.records.emplace_back();
      for (const auto cell : json.children(row)) record.push_back(json.text(cell));
    }
    return result;
  }

  result.titled = true;
  std::vector<std::string> titles;
  std::unordered_map<std::string, std::size_t> columns;
  // Cells as (column, node) until every title is known, so wide feeds are refused before they expand.
  std::vector<std::vector<std::pair<std::size_t, DataJson::Node>>> cells;
  const auto put = [&](const std::string& title, DataJson::Node value) {
    const auto [found, added] = columns.try_emplace(title, titles.size());
    if (added) titles.push_back(title);
    cells.back().emplace_back(found->second, value);
  };
  const auto flatten = [&](auto&& self, DataJson::Node object, const std::string& prefix) -> void {
    for (const auto member : json.children(object)) {
      auto title = prefix + std::string(json.key(member));
      if (json.kind(member) == Kind::object) self(self, member, title + ".");
      else put(title, member);
    }
  };
  for (const auto row : rows) {
    cells.emplace_back();
    if (json.kind(row) == Kind::object) flatten(flatten, row, {});
    else if (json.kind(row) != Kind::null) put("value", row);
    if (too_many(titles.size())) {
      result.error = cells_error;
      return result;
    }
  }
  result.records.reserve(cells.size() + 1);
  result.records.push_back(titles);
  for (const auto& row : cells) {
    auto& record = result.records.emplace_back(titles.size());
    for (const auto& [column, value] : row) record[column] = json.text(value);
  }
  return result;
}

}  // namespace vecto::core
