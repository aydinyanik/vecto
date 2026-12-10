#include "vecto/application/native_asset.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <unordered_set>

namespace vecto::application {
namespace {
constexpr std::string_view kInputKinds[]{
    "text", "group", "instance", "deformer", "boolean", "rectangle", "circle", "arc", "pie", "star", "polygon", "donut",
    "line", "arrow", "capsule", "cross", "spiral", "gear", "trapezoid", "parallelogram", "speech_bubble", "heart", "cloud",
    "crescent", "teardrop", "tetromino", "rose", "maurer_rose", "lissajous", "hypocycloid", "fractal_curve", "pattern_grid",
    "qr_code", "barcode", "grid", "parametric_3d", "background", "material", "path", "modifier", "effector", "field", "blend", "point_cloud", "physics_constraint",
    "image", "physics_force", "point_generator", "layout", "paint_layer", "mask", "spline_3d"};
static_assert(std::size(kInputKinds) == static_cast<std::size_t>(core::NodeKind::spline_3d) + 1);
}
std::vector<std::string> setup_input_kinds() { return {std::begin(kInputKinds), std::end(kInputKinds)}; }
std::string_view setup_input_kind(const core::Document& document, const core::Uuid& object) {
  const auto kind = document.node_kind(object);
  return kind ? kInputKinds[static_cast<std::size_t>(*kind)] : std::string_view{};
}
bool setup_input_accepts(const SetupInput& input, const core::Document& document, const core::Uuid& object) {
  return document.contains_node(object) && (input.accepted_kinds.empty() ||
      std::ranges::find(input.accepted_kinds, setup_input_kind(document, object)) != input.accepted_kinds.end());
}
NativeAsset capture_native_asset(const core::Document& source, const std::vector<core::Uuid>& selection,
    core::Point origin, core::Rect preview_bounds, std::int64_t frame, std::vector<SetupInput> inputs,
    SetupInterface controls) {
  NativeAsset result{core::Document::make_new(), {}};
  result.info.source_document = source.id(); result.info.source_roots = source.hierarchy_roots(selection);
  if (result.info.source_roots.empty()) throw std::invalid_argument("Select objects to save to the library");
  const auto* source_board = source.owning_artboard(result.info.source_roots.front());
  if (!source_board) throw std::invalid_argument("The selected artboard is unavailable");
  result.info.source_artboard = source_board->id;
  auto board = *source_board; board.id = result.document.artboard().id; board.children.clear();
  board.output_camera.reset(); board.locks = {};
  (void)result.document.replace_artboard(board);
  (void)result.document.color.set_color_profile(source.color.color_profile());
  (void)result.document.color.set_cmyk_profile(source.color.cmyk_profile());
  (void)result.document.color.set_blend_mode_space(source.color.blend_mode_space());
  (void)result.document.color.set_compositing_precision(source.color.compositing_precision());
  for (const auto& root : result.info.source_roots)
    if (const auto parent = source.parent_of(root))
      throw std::invalid_argument("Include parent '" + std::string(source.name_of(*parent)) +
          "' to preserve inherited appearance and animation");
  const auto dependencies = native_asset_dependencies(source, selection);
  result.info.source_roots.insert(result.info.source_roots.end(), dependencies.begin(), dependencies.end());
  result.info.inputs = std::move(inputs);
  validate_setup_inputs(source, result.info);
  validate_setup_interface(source, controls);
  std::string error;
  std::unordered_map<std::string, core::Uuid> copied;
  // Dependencies keep their artboard placement when their parents stay behind.
  result.info.roots = result.document.import_hierarchy(source, result.info.source_roots, {board.id, {}, 0, true}, error,
      nullptr, &copied);
  if (result.info.roots.empty()) throw std::runtime_error(error);
  for (auto& input : result.info.inputs)
    for (auto& id : input.defaults) id = copied.at(id.text());
  for (const auto& id : dependencies) result.info.dependencies.push_back(copied.at(id.text()));
  const auto targets = [](const SetupInterface& value) {
    std::size_t total{};
    for (const auto& widget : value.widgets) total += widget.targets.size();
    return total;
  };
  const auto exposed = targets(controls);
  result.info.controls = remap_setup_interface(std::move(controls), copied);
  if (targets(result.info.controls) != exposed)
    throw std::invalid_argument("Every exposed parameter must belong to the saved objects");
  discard_setup_target_animation(result.document, result.info.controls);
  result.info.origin = origin; result.info.preview_bounds = preview_bounds; result.info.preview_frame = frame;
  return result;
}
std::vector<core::Uuid> native_asset_dependencies(const core::Document& source, const std::vector<core::Uuid>& selection) {
  const auto selected = source.hierarchy_roots(selection);
  if (selected.empty()) return {};
  const auto* board = source.owning_artboard(selected.front());
  auto included = selected;
  for (std::size_t round = 0; round < 4096; ++round) {
    const auto references = source.external_references(included);
    if (references.empty()) break;
    for (const auto& id : references) {
      if (source.owning_artboard(id) != board)
        throw std::invalid_argument("'" + std::string(source.name_of(id)) +
            "' is used by the selection but lies on another artboard");
      included.push_back(id);
    }
    included = source.hierarchy_roots(included);
  }
  for (const auto& id : selected)
    if (std::ranges::find(included, id) == included.end())
      throw std::invalid_argument("'" + std::string(source.name_of(id)) +
          "' sits inside an object it depends on; save that object instead");
  std::vector<core::Uuid> dependencies;
  for (const auto& id : included)
    if (std::ranges::find(selected, id) == selected.end()) dependencies.push_back(id);
  return dependencies;
}

void validate_setup_inputs(const core::Document& document, const NativeAssetInfo& info) {
  const auto& roots = info.roots.empty() ? info.source_roots : info.roots;
  const std::unordered_set<std::string> root_set = [&] {
    std::unordered_set<std::string> out;
    for (const auto& root : roots) out.insert(root.text());
    return out;
  }();
  std::unordered_set<std::string> ids, defaults;
  for (const auto& input : info.inputs) {
    if (input.id.empty() || !ids.insert(input.id.text()).second)
      throw std::invalid_argument("Setup preset inputs need unique ids");
    if (input.name.empty() || input.name.size() > 128 || input.name.find_first_of("\r\n") != std::string::npos)
      throw std::invalid_argument("Name each setup preset input with up to 128 characters");
    if (input.defaults.empty()) throw std::invalid_argument("Input '" + input.name + "' needs a default object");
    if (input.binding == SetupInputBinding::referenced && (input.collection || input.defaults.size() != 1))
      throw std::invalid_argument("Referenced input '" + input.name + "' takes exactly one object");
    if (!input.collection && input.defaults.size() != 1)
      throw std::invalid_argument("Single input '" + input.name + "' takes exactly one default object");
    for (const auto& kind : input.accepted_kinds)
      if (std::ranges::find(kInputKinds, kind) == std::end(kInputKinds))
        throw std::invalid_argument("Input '" + input.name + "' has an unknown accepted kind");
    const auto parent = document.contains_node(input.defaults.front())
        ? document.parent_of(input.defaults.front()) : std::nullopt;
    for (const auto& id : input.defaults) {
      if (!document.contains_node(id)) throw std::invalid_argument("Input '" + input.name + "' default is missing");
      if (!setup_input_accepts(input, document, id)) throw std::invalid_argument("Input '" + input.name + "' does not accept its default object type");
      if (!defaults.insert(id.text()).second)
        throw std::invalid_argument("An object can be the default of only one input");
      if (input.binding == SetupInputBinding::owned && document.parent_of(id) != parent)
        throw std::invalid_argument("Defaults of input '" + input.name + "' must share one parent");
      auto inside = root_set.contains(id.text());
      for (auto up = document.parent_of(id); up && !inside; up = document.parent_of(*up))
        inside = root_set.contains(up->text());
      if (!inside) throw std::invalid_argument("Input '" + input.name + "' default is outside the saved selection");
    }
  }
  for (const auto& input : info.inputs)
    for (const auto& id : input.defaults)
      for (auto up = document.parent_of(id); up; up = document.parent_of(*up))
        if (defaults.contains(up->text())) throw std::invalid_argument("Input defaults cannot be nested in each other");
}
bool setup_attachment_preset(const NativeAssetInfo& info) {
  if (info.inputs.empty() || info.roots.size() <= info.dependencies.size()) return false;
  return std::ranges::all_of(info.roots, [&](const core::Uuid& root) {
    return std::ranges::find(info.dependencies, root) != info.dependencies.end() ||
        std::ranges::any_of(info.inputs, [&](const SetupInput& input) {
          return input.binding == SetupInputBinding::owned && std::ranges::find(input.defaults, root) != input.defaults.end();
        });
  });
}
void write_native_asset_info(const std::filesystem::path& directory, const NativeAssetInfo& info) {
  std::ofstream stream(directory / "selection.info", std::ios::binary);
  stream << "VECTO-NATIVE-ASSET-1\n" << std::quoted(info.source_document.text()) << ' '
      << std::quoted(info.source_artboard.text()) << '\n' << std::setprecision(17)
      << info.origin.x << ' ' << info.origin.y << '\n'
      << info.preview_bounds.x << ' ' << info.preview_bounds.y << ' ' << info.preview_bounds.width << ' ' << info.preview_bounds.height
      << '\n' << info.preview_frame << '\n' << info.roots.size() << '\n';
  for (std::size_t i = 0; i < info.roots.size(); ++i)
    stream << std::quoted(info.source_roots.at(i).text()) << ' ' << std::quoted(info.roots[i].text()) << '\n';
  if (!info.inputs.empty()) {
    stream << "inputs " << info.inputs.size() << '\n';
    for (const auto& input : info.inputs) {
      stream << std::quoted(input.id.text()) << ' ' << std::quoted(input.name) << ' '
          << (input.binding == SetupInputBinding::owned ? "owned" : "referenced") << ' '
          << int(input.required) << ' ' << int(input.collection) << ' ' << input.defaults.size();
      for (const auto& id : input.defaults) stream << ' ' << std::quoted(id.text());
      stream << ' ' << input.accepted_kinds.size();
      for (const auto& kind : input.accepted_kinds) stream << ' ' << std::quoted(kind);
      stream << '\n';
    }
  }
  if (!info.dependencies.empty()) {
    stream << "dependencies " << info.dependencies.size();
    for (const auto& id : info.dependencies) stream << ' ' << std::quoted(id.text());
    stream << '\n';
  }
  if (!info.controls.empty()) {
    stream << "interface ";
    write_setup_interface(stream, info.controls);
  }
  stream.flush(); if (!stream) throw std::runtime_error("Could not write native asset manifest");
}
NativeAssetInfo read_native_asset_info(const std::filesystem::path& directory) {
  if (std::filesystem::file_size(directory / "selection.info") > (16U << 20))
    throw std::runtime_error("Native asset manifest exceeds its size limit");
  NativeAssetInfo info;
  std::ifstream stream(directory / "selection.info", std::ios::binary);
  std::string signature, document, artboard;
  std::size_t count{};
  // A template-only asset (a character template) holds no roots.
  if (!std::getline(stream, signature) || signature != "VECTO-NATIVE-ASSET-1" ||
      !(stream >> std::quoted(document) >> std::quoted(artboard) >> info.origin.x >> info.origin.y
        >> info.preview_bounds.x >> info.preview_bounds.y >> info.preview_bounds.width >> info.preview_bounds.height
        >> info.preview_frame >> count) || count > 100000 ||
      !std::isfinite(info.origin.x) || !std::isfinite(info.origin.y) ||
      !std::isfinite(info.preview_bounds.x) || !std::isfinite(info.preview_bounds.y) ||
      !std::isfinite(info.preview_bounds.width) || !std::isfinite(info.preview_bounds.height) ||
      info.preview_bounds.width <= 0 || info.preview_bounds.height <= 0)
    throw std::runtime_error("Invalid native asset manifest");
  info.source_document = core::Uuid{document}; info.source_artboard = core::Uuid{artboard};
  for (std::size_t i = 0; i < count; ++i) {
    std::string original, saved;
    if (!(stream >> std::quoted(original) >> std::quoted(saved)) || original.empty() || saved.empty())
      throw std::runtime_error("Native asset hierarchy is incomplete");
    info.source_roots.emplace_back(original); info.roots.emplace_back(saved);
  }
  std::string section;
  std::size_t inputs{};
  while (stream >> section) {
    if (section == "dependencies") {
      std::size_t total{};
      if (!info.dependencies.empty() || !(stream >> total) || !total || total > count)
        throw std::runtime_error("Invalid native asset dependencies");
      for (std::size_t i = 0; i < total; ++i) {
        std::string saved;
        if (!(stream >> std::quoted(saved)) || std::ranges::find(info.roots, core::Uuid{saved}) == info.roots.end())
          throw std::runtime_error("Invalid native asset dependencies");
        info.dependencies.emplace_back(saved);
      }
      continue;
    }
    if (section == "interface") {
      if (!info.controls.empty()) throw std::runtime_error("Invalid setup preset interface");
      info.controls = read_setup_interface(stream);
      continue;
    }
    if (section != "inputs" || !info.inputs.empty() || !(stream >> inputs) || !inputs || inputs > kSetupInputReadLimit)
      throw std::runtime_error("Invalid setup preset inputs");
    for (std::size_t i = 0; i < inputs; ++i) {
      std::string id, name, binding, saved;
      int required{}, collection{};
      std::size_t defaults{};
      if (!(stream >> std::quoted(id) >> std::quoted(name) >> binding >> required >> collection >> defaults) ||
          id.empty() || (binding != "owned" && binding != "referenced") || required < 0 || required > 1 ||
          collection < 0 || collection > 1 || !defaults || defaults > 100000)
        throw std::runtime_error("Invalid setup preset inputs");
      SetupInput input{core::Uuid{id}, std::move(name),
          binding == "owned" ? SetupInputBinding::owned : SetupInputBinding::referenced, required == 1, collection == 1, {}};
      for (std::size_t d = 0; d < defaults; ++d) {
        if (!(stream >> std::quoted(saved)) || saved.empty()) throw std::runtime_error("Invalid setup preset inputs");
        input.defaults.emplace_back(saved);
      }
      std::size_t kinds{};
      if (!(stream >> kinds) || kinds > std::size(kInputKinds)) throw std::runtime_error("Invalid setup input kinds");
      for (std::size_t k = 0; k < kinds; ++k) {
        std::string kind;
        if (!(stream >> std::quoted(kind)) || std::ranges::find(kInputKinds, kind) == std::end(kInputKinds))
          throw std::runtime_error("Invalid setup input kind");
        input.accepted_kinds.push_back(std::move(kind));
      }
      info.inputs.push_back(std::move(input));
    }
  }
  return info;
}
NativeAsset read_native_asset(const std::filesystem::path& file) {
  NativeAsset result;
  const auto decoded = core::DocumentCodec::read(file, result.document);
  if (!decoded.ok) throw std::runtime_error(decoded.message);
  result.info = read_native_asset_info(file.parent_path());
  const auto& info = result.info;
  for (const auto& root : info.roots)
    if (!result.document.contains_node(root)) throw std::runtime_error("Native asset hierarchy is incomplete");
  if (result.document.hierarchy_roots(info.roots) != info.roots)
    throw std::runtime_error("Native asset roots are not normalized");
  try {
    validate_setup_inputs(result.document, info);
    validate_setup_interface(result.document, info.controls);
  } catch (const std::invalid_argument& error) {
    throw std::runtime_error(error.what());
  }
  return result;
}
bool LibraryAsset::is_native_selection() const {
  std::error_code error;
  return is_template() && std::filesystem::is_regular_file(file.parent_path() / "selection.info", error);
}
}  // namespace vecto::application
