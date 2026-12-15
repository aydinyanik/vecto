#pragma once
// A parsed JSON Data Source (docs/features/data-sources.md 4.5): an immutable tree that keeps
// member order and numbers as written, so a cell reads exactly what the feed sent. Addressed by
// paths such as `groups[0].teams`; keys with other characters are quoted: `["a.b"]`.
// Session runtime state, never stored in Document. Framework-free.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Bounds of the lists the desktop and the bridge show.
inline constexpr std::size_t kDataJsonListedArrays = 200;
inline constexpr std::size_t kDataJsonListedValues = 20'000;
inline constexpr std::size_t kDataJsonListedItems = 100;  // Items looked into per array.
inline constexpr std::size_t kDataJsonMaxPath = 4096;

class DataJson final {
 public:
  using Node = std::uint32_t;
  enum class Kind : std::uint8_t { null, boolean, number, string, array, object };

  // Parses UTF-8 text; null with `error` ("Line 3: …") when it is not valid JSON.
  [[nodiscard]] static std::shared_ptr<const DataJson> parse(std::string text, std::string& error);

  [[nodiscard]] Node root() const noexcept { return root_; }
  [[nodiscard]] Kind kind(Node node) const noexcept { return nodes_[node].kind; }
  // An array's items or an object's members, in document order.
  [[nodiscard]] std::span<const Node> children(Node node) const noexcept;
  // The member name of an object's child.
  [[nodiscard]] std::string_view key(Node node) const noexcept { return view(nodes_[node].key); }
  // The node as cell text: a string's content, a number or Boolean as written, nothing for null,
  // the items of a plain array joined with ", ", and other arrays and objects as JSON.
  [[nodiscard]] std::string text(Node node) const;

  // The node at `path` from the root; an empty path is the root.
  [[nodiscard]] std::optional<Node> find(std::string_view path) const;

 private:
  friend class DataJsonReader;
  struct Span final {
    std::uint32_t begin{};
    std::uint32_t size{};
    bool unescaped{};  // In `unescaped_` instead of `source_`.
  };
  struct Entry final {
    Kind kind{Kind::null};
    Span key;
    Span value;  // Scalars: the content. Containers: the JSON text.
    std::uint32_t first{};
    std::uint32_t count{};
  };
  [[nodiscard]] std::string_view view(const Span& span) const noexcept {
    return std::string_view(span.unescaped ? unescaped_ : source_).substr(span.begin, span.size);
  }

  std::string source_;
  std::string unescaped_;
  std::vector<Entry> nodes_;
  std::vector<Node> children_;
  Node root_{};
};

// Whether `path` is written correctly (an empty path is).
[[nodiscard]] bool valid_data_json_path(std::string_view path);

// An array a Records path can select.
struct DataJsonArray final {
  std::string path;
  std::size_t items{};
  bool records{};  // Its items are objects or arrays, not plain values.
};
// The document's arrays, outermost first, bounded by kDataJsonListedArrays.
[[nodiscard]] std::vector<DataJsonArray> data_json_arrays(const DataJson&);
// The Records path of a new source: the whole document when it is an array, else the outermost
// array of objects (the longest of several), else the whole document as one row.
[[nodiscard]] std::string detect_data_json_records(const DataJson&);

// The single values of the document with their paths, in document order (Row by Path).
struct DataJsonValue final {
  std::string path;
  std::string text;
};
[[nodiscard]] std::vector<DataJsonValue> data_json_values(const DataJson&, std::size_t limit = kDataJsonListedValues);

// The records at `path` as table rows, the column titles first when `titled`.
struct DataJsonRows final {
  std::vector<std::vector<std::string>> records;
  bool titled{};  // Titles come from keys; otherwise the rows are arrays of cells.
  std::string error;
};
// Objects become rows and nested keys dotted titles, in the order first seen; plain values fill a
// "value" column. An object at `path` is one row. `max_cells` bounds rows times columns.
[[nodiscard]] DataJsonRows data_json_rows(const DataJson&, std::string_view path, std::size_t max_cells);

}  // namespace vecto::core
