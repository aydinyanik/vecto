// LOTTIE-008: decoded structure of a serialized Lottie candidate. A small strict
// JSON reader; it measures what a player instantiates, not authored intent.
#include "vecto/application/lottie_delivery.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>

namespace vecto::application {
namespace {
struct Value final {
  enum class Kind { null, boolean, number, string, array, object } kind{Kind::null};
  double number{};
  std::string text;
  std::vector<Value> items;
  std::vector<std::pair<std::string, Value>> fields;
  [[nodiscard]] const Value* find(std::string_view key) const {
    for(const auto& [name, value] : fields) if(name == key) return &value;
    return nullptr;
  }
  [[nodiscard]] bool is_array() const noexcept { return kind == Kind::array; }
  [[nodiscard]] bool is_object() const noexcept { return kind == Kind::object; }
};
class Reader final {
 public:
  explicit Reader(std::string_view text) : text_(text) {}
  Value document() {
    auto value = parse(0);
    skip();
    if(at_ != text_.size()) fail();
    return value;
  }
 private:
  std::string_view text_;
  std::size_t at_{};
  [[noreturn]] void fail() const { throw std::runtime_error("Malformed Lottie JSON at byte " + std::to_string(at_)); }
  void skip() { while(at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\n' || text_[at_] == '\r' || text_[at_] == '\t')) ++at_; }
  bool take(char c) { skip(); if(at_ < text_.size() && text_[at_] == c) { ++at_; return true; } return false; }
  void expect(char c) { if(!take(c)) fail(); }
  std::string string() {
    expect('"');
    std::string out;
    while(at_ < text_.size() && text_[at_] != '"') {
      if(text_[at_] == '\\') { if(++at_ >= text_.size()) fail(); out.push_back(text_[at_] == 'u' ? '?' : text_[at_]); if(text_[at_] == 'u') at_ += 4; }
      else out.push_back(text_[at_]);
      ++at_;
    }
    expect('"');
    return out;
  }
  Value parse(int depth) {
    if(depth > 256) fail();
    skip();
    if(at_ >= text_.size()) fail();
    Value value;
    const char c = text_[at_];
    if(c == '{') {
      ++at_; value.kind = Value::Kind::object;
      if(take('}')) return value;
      do { auto key = string(); expect(':'); value.fields.emplace_back(std::move(key), parse(depth + 1)); } while(take(','));
      expect('}');
    } else if(c == '[') {
      ++at_; value.kind = Value::Kind::array;
      if(take(']')) return value;
      do value.items.push_back(parse(depth + 1)); while(take(','));
      expect(']');
    } else if(c == '"') {
      value.kind = Value::Kind::string; value.text = string();
    } else if(text_.substr(at_, 4) == "true" || text_.substr(at_, 5) == "false") {
      value.kind = Value::Kind::boolean; value.number = c == 't'; at_ += c == 't' ? 4 : 5;
    } else if(text_.substr(at_, 4) == "null") {
      at_ += 4;
    } else {
      const auto begin = at_;
      while(at_ < text_.size() && (std::isdigit(static_cast<unsigned char>(text_[at_])) || text_[at_] == '-' || text_[at_] == '+' ||
          text_[at_] == '.' || text_[at_] == 'e' || text_[at_] == 'E')) ++at_;
      if(begin == at_) fail();
      value.kind = Value::Kind::number; value.number = std::stod(std::string(text_.substr(begin, at_ - begin)));
    }
    return value;
  }
};
struct Walker final {
  LottieComplexity& result;
  std::map<std::string, const Value*> precomps;
  void properties(const Value& value) {
    if(value.is_array()) { for(const auto& item : value.items) properties(item); return; }
    if(!value.is_object()) return;
    const auto* animated = value.find("a");
    const auto* keys = value.find("k");
    if(animated && animated->kind == Value::Kind::number && animated->number == 1 && keys && keys->is_array()) {
      ++result.animated_properties; result.keyframes += keys->items.size();
    }
    for(const auto& [name, field] : value.fields) properties(field);
  }
  void shapes(const Value& list) {
    if(!list.is_array()) return;
    for(const auto& item : list.items) {
      if(!item.is_object()) continue;
      ++result.shape_items;
      const auto* type = item.find("ty");
      if(type && type->text == "sh") {
        ++result.paths;
        if(const auto* ks = item.find("ks"); ks && ks->find("k")) {
          const auto& k = *ks->find("k");
          const Value* shape = k.is_object() ? &k : nullptr;
          if(k.is_array() && !k.items.empty()) if(const auto* s = k.items.front().find("s"); s && s->is_array() && !s->items.empty()) shape = &s->items.front();
          if(shape) if(const auto* v = shape->find("v"); v && v->is_array()) result.path_vertices += v->items.size();
        }
      }
      if(const auto* children = item.find("it")) shapes(*children);
    }
  }
  void layers(const Value& list, std::size_t depth, bool unique) {
    if(!list.is_array()) return;
    result.max_depth = std::max(result.max_depth, depth);
    for(const auto& layer : list.items) {
      if(!layer.is_object()) continue;
      ++result.instantiated_layers;
      const auto* type = layer.find("ty");
      const int ty = type && type->kind == Value::Kind::number ? int(type->number) : -1;
      if(unique) {
        ++result.layers;
        if(ty == 0) ++result.precomp_layers; else if(ty == 2) ++result.image_layers;
        else if(ty == 3) ++result.null_layers; else if(ty == 4) ++result.shape_layers;
        if(const auto* s = layer.find("shapes")) shapes(*s);
      }
      if(ty == 0) if(const auto* ref = layer.find("refId"); ref) if(const auto found = precomps.find(ref->text); found != precomps.end()) {
        if(depth > 64) throw std::runtime_error("Lottie precomposition nesting exceeds 64");
        layers(*found->second, depth + 1, false);
      }
    }
  }
};
} // namespace

LottieComplexity decode_lottie_complexity(std::string_view json) {
  LottieComplexity result;
  if(json.empty()) return result;
  const auto root = Reader(json).document();
  Walker walker{result, {}};
  if(const auto* assets = root.find("assets"); assets && assets->is_array())
    for(const auto& asset : assets->items) {
      const auto* id = asset.find("id");
      if(const auto* inner = asset.find("layers"); inner && id) {
        ++result.precomps; walker.precomps.emplace(id->text, inner);
      } else if(asset.find("p")) ++result.image_assets;
    }
  // Unique layers inside precompositions are counted once; references add instances.
  for(const auto& [id, inner] : walker.precomps) {
    const auto instances = result.instantiated_layers;
    walker.layers(*inner, 1, true);
    result.instantiated_layers = instances;
  }
  if(const auto* top = root.find("layers")) walker.layers(*top, 0, true);
  walker.properties(root);
  return result;
}
} // namespace vecto::application
